#pragma once

#include <memory>
#include <vector>

#include "thalassa/core/assert.hpp"
#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/random.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/courier.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/kill_streaks.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/events.hpp"
#include "thalassa/sim/nav/nav_map.hpp"
#include "thalassa/sim/nav/path_planner.hpp"
#include "thalassa/sim/spatial_index.hpp"
#include "thalassa/sim/systems/attack_move.hpp"
#include "thalassa/sim/systems/chase.hpp"
#include "thalassa/sim/systems/combat.hpp"
#include "thalassa/sim/systems/crowd.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/stats.hpp"
#include "thalassa/sim/systems/movement.hpp"
#include "thalassa/sim/item_orders.hpp"
#include "thalassa/sim/respawn.hpp"
#include "thalassa/sim/systems/lane_creeps.hpp"
#include "thalassa/sim/systems/lane_waves.hpp"
#include "thalassa/sim/systems/neutrals.hpp"
#include "thalassa/sim/trees.hpp"
#include "thalassa/sim/vision.hpp"

// SimWorld: the deterministic simulation state for one match/instance.
// Wraps thalassa_core's ECS World with the pieces every simulation needs
// regardless of gameplay content (a seeded Rng, the current tick counter,
// a spatial index) so thalassa_server can host N independent SimWorld
// instances per process (Milestone 3's "multiple concurrent game
// instances" requirement) without any shared mutable state between them.
//
// tick() runs the simulation core in this fixed order every tick, and at the six named phases (rules/rules.hpp) the
// systems of the match's rule set (GameData::rule_set; rules/moba_rules.hpp: Dota 2, rules/rts_rules.hpp: StarCraft 2
// style; docs/rule_sets.md):
//   1.  apply_commands        - Command buffer -> World mutations (spawns, orders, casts, learns, modifiers, and the
//                               rule set's commands: items for Moba, harvest / train / build for Rts); commands the rule
//                               set does not accept are skipped
//   1a. casting_system        - cast points count down, stunned / silenced casters are interrupted, finished casts
//                               happen (abilities.hpp): right after the commands, so a cast after its cast point acts
//                               like an instant one cast this tick
//       modifier_system       - status effects tick (periodic damage, expiry)
//       [before_stats]        - Moba: item_system (item cooldowns / backpack delays, item max health / mana, regen)
//   1c. stats_system          - derived Stats (base + modifiers + items) refreshed once, before anything reads them
//   1d. ability_system        - mana regeneration, ability cooldowns count down
//   1f. tree_system           - cut trees count down and grow back where no unit stands (trees.hpp)
//       [economy]             - Moba: income (passive gold), neutral camps spawn, lane waves spawn and walk on, the
//                               courier's deliveries; Rts: construction, production (new units walk to the rally point).
//                               Walks they start are routed at 2a of this tick
//   2.  obstacle sync         - new/removed Obstacles update the nav working grids; broken routes are replanned
//   2a. route MoveTo orders   - (with a nav map) each MoveTo issued since the last tick is planned, in order:
//                               first those submit()ted between ticks, then this tick's commands, then the economy
//                               phase's walks; flying units (components::Flying) fly straight and are not routed
//       [before_movement]     - Moba: neutral creep AI (aggro, leash, the walk home), lane creep AI (hero aggro, giving
//                               up a chase)
//   2b. attack_move_system    - attack-move orders: stop the walk to fight an enemy in acquisition range (a Chase;
//                               lane creeps by their target priority), walk on when the fight is over, end at the goal
//   3.  chase_system          - attack orders: walk toward / stop at range of the target
//       [after_orders]        - Moba: item orders (walk within reach, drop / give / pick up); Rts: harvesting (walk,
//                               gather, carry, deliver), build orders (a worker at its site starts the building)
//   4.  steering_system       - Destination (+ Path) -> desired Velocity (a unit in an attack's backswing waits)
//   5.  integration_system    - Velocity -> Position (moves units AND projectiles); leap_system: leaping units fly,
//                               land and hit around the landing
//   6.  spatial index rebuild, then crowd_system (separation; rebuild again if anyone moved)
//   7.  combat_system         - cooldowns, windups, in-range attacks (may spawn projectiles), backswings
//       [after_combat]        - Moba: a hero starting an attack on an enemy hero draws the aggro of that hero's lane
//                               creeps nearby
//   8.  projectile_system     - attack projectiles home on their target and hit only it, or fizzle / expire
//   9.  death_system          - remove anything at 0 Health; credited kills collected in last_tick_kills()
//       [after_death]         - Moba: respawn (dead heroes leave the map / come back), the match (a fallen ancient),
//                               kill streaks, bounties (last-hit gold, scoreboard), experience (shared XP, level-ups);
//                               Rts: victory (a team without buildings loses)
//   12. vision rebuild        - every team's fog-of-war grid from the end-of-tick state (vision.hpp; derived, not
//                               saved): what the NEXT tick's commands, chase and combat (and anything submitted
//                               before it) see
// Every later milestone's systems insert into this same fixed sequence (the core, or a rule set's phase), never run in
// parallel with it — see determinism rule 4 in docs/floating_point_policy.md.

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
        refresh_vision();  // a fresh world sees like a loaded snapshot of it would
    }
    // The match's content: unit definitions and status-effect definitions (game_data.hpp). Match setup like the
    // nav map: set before the first tick, identical on every peer (the hash goes into snapshots and the
    // handshake). Defaults to GameData::builtin().
    void set_game_data(std::shared_ptr<const GameData> data) {
        game_data_ = data ? std::move(data) : GameData::builtin();
        refresh_vision();
    }
    [[nodiscard]] const std::shared_ptr<const GameData>& game_data() const noexcept { return game_data_; }
    [[nodiscard]] std::uint64_t data_hash() const noexcept { return game_data_->hash(); }

    // Everything apply_commands needs besides the world (map, rules, events, game data). To apply a command
    // between ticks use submit(), which also routes MoveTo orders; passing this context to apply_commands by hand
    // is for tests that want exactly that and nothing more.
    [[nodiscard]] CommandContext command_context() {
        CommandContext context;
        context.map = nav_map_.get();
        context.rules = placement_rules_;
        context.events = &events_;
        context.data = game_data_.get();
        context.tick_duration_seconds = tick_duration_seconds_;
        context.vision = &vision_;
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

    // Applies `command` NOW, between ticks (an engine integration needs spawned entity handles right away), with
    // the same result as passing it to the next tick(): commands are applied first thing in a tick and nothing runs
    // between ticks, and a MoveTo is routed by that tick at step 2a, after the submitted orders before it and
    // before the tick's own commands. This keeps a match driven by submit() identical to its replay (ReplayRecorder
    // logs submitted commands for the next tick). Returns spawned entities (see apply_commands).
    std::vector<core::ecs::Entity> submit(const Command& command) {
        const CommandContext context = command_context();
        std::vector<core::ecs::Entity> spawned = apply_commands(ecs_world_, {command}, &context);
        request_route(command);
        return spawned;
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
    void tick(core::SimTick current_tick, const std::vector<Command>& commands);

    [[nodiscard]] core::ecs::World& world() noexcept { return ecs_world_; }
    [[nodiscard]] const core::ecs::World& world() const noexcept { return ecs_world_; }
    // Kills settled by the last tick (credited deaths, in death order). Rebuilt every tick; not state.
    [[nodiscard]] const std::vector<Kill>& last_tick_kills() const noexcept { return kills_; }
    [[nodiscard]] core::Rng& rng() noexcept { return rng_; }
    [[nodiscard]] const core::Rng& rng() const noexcept { return rng_; }
    [[nodiscard]] std::uint64_t ticks_simulated() const noexcept { return ticks_simulated_; }
    [[nodiscard]] const SpatialIndex& spatial_index() const noexcept { return spatial_index_; }
    // Fog of war: what every team sees, as of the end of the last tick (or the last load_world). Inactive without a
    // nav map or with VisionRules::enabled false (vision.hpp).
    [[nodiscard]] const Vision& vision() const noexcept { return vision_; }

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
    // Recomputes vision from the current state (end of tick() and load_world(); tests that edit components by hand
    // may call it too).
    void refresh_vision() {
        vision_.rebuild(ecs_world_, *game_data_, nav_map_.get(), ticks_simulated_, tick_duration_seconds_);
    }

    // Fixed per-tick simulated time. Must match whatever FixedTimestep the
    // caller (HeadlessApp) is driven by — see set_tick_duration_seconds().
    // Defaults to 1/60s so SimWorld is usable standalone (tests, sandbox)
    // without a HeadlessApp wiring it up.
    void set_tick_duration_seconds(core::Scalar seconds) noexcept { tick_duration_seconds_ = seconds; }
    [[nodiscard]] core::Scalar tick_duration_seconds() const noexcept { return tick_duration_seconds_; }

private:
    void request_route(const Command& command) {
        // Move orders, and orders that start with a walk (the applier left them a Destination): item orders, harvest
        // and build orders.
        switch (command.type) {
            case Command::Type::MoveTo:
            case Command::Type::DropItem:
            case Command::Type::GiveItem:
            case Command::Type::PickUpItem:
            case Command::Type::Harvest:
            case Command::Type::Build:
                route_requests_.push_back(command.entity);
                break;
            default:
                break;
        }
    }

    core::ecs::World ecs_world_;
    std::shared_ptr<const nav::NavMap> nav_map_;
    std::unique_ptr<nav::PathPlanner> planner_;
    core::Rng rng_;
    SpatialIndex spatial_index_;
    Vision vision_;  // derived (see vision()), rebuilt at the end of every tick
    EventBuffer events_;
    std::vector<Kill> kills_;
    std::vector<std::int32_t> fallen_ancients_;  // scratch: teams whose ancient fell this tick (not state)
    std::vector<systems::AttackStart> attack_starts_;  // scratch: attacks combat_system started this tick (not state)
    PlacementRules placement_rules_{};
    std::shared_ptr<const GameData> game_data_ = GameData::builtin();
    std::uint64_t ticks_simulated_ = 0;
    core::Scalar tick_duration_seconds_ = 1.0 / 60.0;
    // MoveTo orders waiting for step 2a of the next tick (submit() between ticks, then the tick's own commands and the
    // economy phase's walks: lane waves, units leaving production).
    // Empty at every tick boundary unless submit() was called since; not state, not serialized: snapshots are taken
    // at tick boundaries before anything is submitted (as the server and replays do).
    std::vector<core::ecs::Entity> route_requests_;
};

}  // namespace thalassa::sim
