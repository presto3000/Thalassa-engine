#pragma once

#include <memory>
#include <vector>

#include "thalassa/core/assert.hpp"
#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/random.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/events.hpp"
#include "thalassa/sim/nav/nav_map.hpp"
#include "thalassa/sim/nav/path_planner.hpp"
#include "thalassa/sim/spatial_index.hpp"
#include "thalassa/sim/systems/chase.hpp"
#include "thalassa/sim/systems/combat.hpp"
#include "thalassa/sim/systems/crowd.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/stats.hpp"
#include "thalassa/sim/systems/movement.hpp"

// SimWorld: the deterministic simulation state for one match/instance.
// Wraps thalassa_core's ECS World with the pieces every simulation needs
// regardless of gameplay content (a seeded Rng, the current tick counter,
// a spatial index) so thalassa_server can host N independent SimWorld
// instances per process (Milestone 3's "multiple concurrent game
// instances" requirement) without any shared mutable state between them.
//
// tick() runs, in this fixed order every tick:
//   1. apply_commands   — Command buffer -> World mutations (spawns, move orders)
//      (with a nav map: each MoveTo is routed here, see set_nav_map)
//   1a. obstacle sync   — new/removed Obstacles update the nav working grids; broken routes are replanned
//   1b. chase_system     — attack orders: walk toward / stop at range of the target
//   2. steering_system   — Destination (+ Path) -> desired Velocity
//   3. integration_system — Velocity -> Position (moves units AND projectiles)
//   4. spatial index rebuild — so the rest of this tick's queries see
//      this tick's post-movement positions
//   4b. crowd_system     — units with a Radius push apart; stalled orders end. If anyone was
//      moved the spatial index is rebuilt once more (see systems/crowd.hpp)
//   5. combat_system     — cooldowns tick down, in-range attacks fire (may spawn projectiles)
//   6. projectile_collision_system — moving projectiles check for hits, apply damage, expire
//   7. death_system      — remove anything whose Health reached zero
// Every later milestone's systems insert into this same fixed sequence,
// never run in parallel with it — see determinism rule 4 in
// docs/floating_point_policy.md.

namespace thalassa::sim {

class SimWorld {
public:
    explicit SimWorld(std::uint64_t rng_seed) : rng_(rng_seed) {}

    // --- Navigation ----------------------------------------------------------
    // Gives the world a nav map: from then on every MoveTo is routed around obstacles
    // (components::Path) instead of walking in a straight line. The map is match
    // configuration like the seed: set it before the first tick, identical on every
    // participant (compare nav_hash()). Without a map the world behaves exactly as before.
    void set_nav_map(std::shared_ptr<const nav::NavMap> map) {
        THALASSA_ASSERT_MSG(ticks_simulated_ == 0, "SimWorld::set_nav_map: set the nav map before the first tick");
        nav_map_ = std::move(map);
        planner_ = nav_map_ ? std::make_unique<nav::PathPlanner>(nav_map_) : nullptr;
    }
    // The match's content: unit definitions and status-effect definitions (game_data.hpp). Match setup like the
    // nav map: set before the first tick, identical on every peer (the hash goes into snapshots and the
    // handshake). Defaults to GameData::builtin().
    void set_game_data(std::shared_ptr<const GameData> data) {
        game_data_ = data ? std::move(data) : GameData::builtin();
    }
    [[nodiscard]] const std::shared_ptr<const GameData>& game_data() const noexcept { return game_data_; }
    [[nodiscard]] std::uint64_t data_hash() const noexcept { return game_data_->hash(); }

    // Everything apply_commands needs besides the world (map, rules, events, game data). Callers that apply
    // commands by hand (tests, ReplayRecorder::submit) should pass this so PlaceBuilding / spawn-from-def /
    // ApplyModifier behave exactly as inside tick().
    [[nodiscard]] CommandContext command_context() {
        CommandContext context;
        context.map = nav_map_.get();
        context.rules = placement_rules_;
        context.events = &events_;
        context.data = game_data_.get();
        context.tick_duration_seconds = tick_duration_seconds_;
        return context;
    }

    // Rules PlaceBuilding is checked against. Part of the match setup (not of snapshots): every peer
    // and a replay must use the same values.
    void set_placement_rules(const PlacementRules& rules) noexcept { placement_rules_ = rules; }
    [[nodiscard]] const PlacementRules& placement_rules() const noexcept { return placement_rules_; }
    // "Could a building with this footprint go here right now?" (same function the tick runs; for server
    // pre-checks and client placement previews).
    [[nodiscard]] PlacementResult check_placement(const core::math::Vec3& center,
                                                  const components::Obstacle& footprint) const {
        return sim::check_placement(ecs_world_, nav_map_.get(), center, footprint, placement_rules_);
    }
    [[nodiscard]] const std::shared_ptr<const nav::NavMap>& nav_map() const noexcept { return nav_map_; }
    [[nodiscard]] std::uint64_t nav_hash() const noexcept { return nav_map_ ? nav_map_->hash() : 0; }
    [[nodiscard]] const nav::PathPlanner* path_planner() const noexcept { return planner_.get(); }
    // Terrain + dynamic obstacles (null without a nav map). Brought up to date at the start of every tick.
    [[nodiscard]] const nav::NavWorld* nav_world() const noexcept { return planner_ ? &planner_->nav_world() : nullptr; }
    // Re-derives obstacle state from the components (called after loading a snapshot).
    void resync_nav() {
        if (planner_) (void)planner_->nav_world().sync(ecs_world_);
    }

    // Convenience overload for callers with no commands this tick (e.g.
    // Milestone 1's movement-only tests/sandbox) — equivalent to
    // tick(current_tick, {}).
    void tick(core::SimTick current_tick) { tick(current_tick, {}); }

    // Advances the simulation by exactly one fixed tick, applying
    // `commands` first. Must remain a pure function of (current world
    // state, commands applied this tick) per the determinism requirement —
    // no wall-clock reads, no non-deterministic container iteration, no
    // floating-point outside thalassa::core::math::strictfp.
    void tick(core::SimTick current_tick, const std::vector<Command>& commands) {
        (void)current_tick;
        events_.set_current_tick(ticks_simulated_);
        const core::Scalar dt = tick_duration_seconds_;

        const CommandContext context = command_context();
        (void)apply_commands(ecs_world_, commands, &context);

        // Effects tick (periodic damage, expiry), then every unit's current stats (base + modifiers) are refreshed,
        // once per tick, before anything reads them.
        systems::modifier_system(ecs_world_, game_data_->modifiers());
        systems::stats_system(ecs_world_, &game_data_->modifiers());
        systems::ability_system(ecs_world_, dt);  // mana regeneration, ability cooldowns
        systems::income_system(ecs_world_, *game_data_, ticks_simulated_ + 1, dt);  // passive gold (paid on the tick that completes each interval)

        // Obstacles that appeared/disappeared (commands above, deaths last tick): update the working
        // grids, then repair the routes that the change broke, before new orders are planned.
        if (planner_) {
            const nav::ObstacleSyncResult change = planner_->nav_world().sync(ecs_world_);
            (void)planner_->repair_routes(ecs_world_, change);
        }

        // Route every move order issued this tick (in command order: deterministic).
        if (planner_) {
            for (const Command& command : commands) {
                if (command.type != Command::Type::MoveTo) continue;
                if (ecs_world_.is_alive(command.entity) && ecs_world_.has<components::Destination>(command.entity)) {
                    if (ecs_world_.has<components::Path>(command.entity)) ecs_world_.remove<components::Path>(command.entity);
                    planner_->plan(ecs_world_, command.entity);
                }
            }
        }

        systems::chase_system(ecs_world_, planner_.get());
        systems::steering_system(ecs_world_, dt, planner_.get());
        systems::integration_system(ecs_world_, dt);
        spatial_index_.rebuild(ecs_world_);
        if (systems::crowd_system(ecs_world_, spatial_index_, nav_world(), dt)) {
            spatial_index_.rebuild(ecs_world_);
        }

        systems::combat_system(ecs_world_, spatial_index_, dt, &events_);
        systems::projectile_collision_system(ecs_world_, spatial_index_, dt, &events_);
        kills_.clear();
        systems::death_system(ecs_world_, &events_, &kills_);
        systems::bounty_system(ecs_world_, *game_data_, rng_, kills_, &events_);  // last-hit gold
        systems::experience_system(ecs_world_, *game_data_, kills_, &events_);    // shared XP, level-ups

        ++ticks_simulated_;
    }

    [[nodiscard]] core::ecs::World& world() noexcept { return ecs_world_; }
    [[nodiscard]] const core::ecs::World& world() const noexcept { return ecs_world_; }
    // Kills settled by the last tick (credited deaths, in death order). Rebuilt every tick; not state.
    [[nodiscard]] const std::vector<Kill>& last_tick_kills() const noexcept { return kills_; }
    [[nodiscard]] core::Rng& rng() noexcept { return rng_; }
    [[nodiscard]] const core::Rng& rng() const noexcept { return rng_; }
    [[nodiscard]] std::uint64_t ticks_simulated() const noexcept { return ticks_simulated_; }
    [[nodiscard]] const SpatialIndex& spatial_index() const noexcept { return spatial_index_; }

    // --- Presentation events (see thalassa/sim/events.hpp) -----------------
    // Off by default. A presentation host enables collection and drains it
    // each frame; the simulation never reads events back.
    void set_events_enabled(bool enabled) noexcept { events_.set_enabled(enabled); }
    [[nodiscard]] std::vector<SimEvent> drain_events() { return events_.drain(); }
    void clear_events() noexcept { events_.clear(); }

    // --- Snapshot-restore support (see thalassa/sim/replay.hpp) -----------
    //
    // Not intended for general gameplay use — these exist so
    // load_world() can restore tick-counter/spatial-index state that
    // tick() would otherwise be the only way to advance. Kept as narrow,
    // clearly-named setters rather than making the underlying fields
    // public, so it's obvious at every call site that this is a
    // load-path-only operation.
    void set_ticks_simulated(std::uint64_t ticks) noexcept { ticks_simulated_ = ticks; }
    void rebuild_spatial_index() { spatial_index_.rebuild(ecs_world_); }

    // Fixed per-tick simulated time. Must match whatever FixedTimestep the
    // caller (HeadlessApp) is driven by — see set_tick_duration_seconds().
    // Defaults to 1/60s so SimWorld is usable standalone (tests, sandbox)
    // without a HeadlessApp wiring it up.
    void set_tick_duration_seconds(core::Scalar seconds) noexcept { tick_duration_seconds_ = seconds; }
    [[nodiscard]] core::Scalar tick_duration_seconds() const noexcept { return tick_duration_seconds_; }

private:
    core::ecs::World ecs_world_;
    std::shared_ptr<const nav::NavMap> nav_map_;
    std::unique_ptr<nav::PathPlanner> planner_;
    core::Rng rng_;
    SpatialIndex spatial_index_;
    EventBuffer events_;
    std::vector<Kill> kills_;
    PlacementRules placement_rules_{};
    std::shared_ptr<const GameData> game_data_ = GameData::builtin();
    std::uint64_t ticks_simulated_ = 0;
    core::Scalar tick_duration_seconds_ = 1.0 / 60.0;
};

}  // namespace thalassa::sim
