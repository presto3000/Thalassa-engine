#pragma once

#include <concepts>
#include <cstdint>
#include <vector>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/random.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/kills.hpp"
#include "thalassa/sim/rules/rule_set.hpp"
#include "thalassa/sim/systems/combat.hpp"

namespace thalassa::sim {
class GameData;
class SpatialIndex;
class Vision;
namespace nav {
class PathPlanner;
class NavWorld;
}  // namespace nav
}  // namespace thalassa::sim

// The rule-set interface (docs/rule_sets.md): SimWorld::tick runs the core systems in a fixed order and, at six named
// phases, the systems of the match's rule set (GameData::rule_set). A rule set is a struct of static functions
// (RuleSetRules below; MobaRules in moba_rules.hpp, RtsRules in rts_rules.hpp), picked by one switch per phase: no
// virtual calls, nothing per entity. The phases, in tick order (sim_world.hpp has the whole order):
//   before_stats     after the commands, cast points and status effects; before the derived Stats are refreshed
//                    (what changes stats goes here: Moba items)
//   economy          after stats and ability cooldowns; before the nav sync and the routing of move orders, so the walks
//                    it starts are routed this tick (Moba income, camps, lane waves, courier; Rts construction,
//                    production)
//   before_movement  after the routing; before attack-move and chase (Moba neutral and lane creep AI)
//   after_orders     after attack-move and chase; before steering (Moba item orders; Rts harvesting, build orders)
//   after_combat     after combat_system, with the attacks it started; before projectiles (Moba lane creep aggro)
//   after_death      after death_system, with the kills it settled (Moba respawn, match, streaks, bounty, experience;
//                    Rts victory)
// Every phase function must be a pure function of the world and the context (determinism rules apply), and a rule
// set's commands are applied by apply_commands only when the rule set accepts them (accepts()).
namespace thalassa::sim::rules {

// Everything a phase may use. Built once per tick by SimWorld; the vectors are SimWorld's scratch, filled by the core
// step before the phase that reads them (kills / fallen_ancients before after_death, attack_starts before
// after_combat). Not state.
struct TickContext {
    core::ecs::World& world;
    const GameData& data;
    const CommandContext& commands;  // to apply commands from a system (spawns, orders), like apply_commands does
    const SpatialIndex& spatial;     // as of the last rebuild (end of the last tick before the movement step)
    nav::PathPlanner* planner;       // null without a nav map
    const Vision* vision;            // fog of war (as of the end of the last tick)
    EventBuffer* events;
    core::Rng& rng;
    core::Scalar dt;                 // seconds per tick
    std::uint64_t tick;              // SimWorld::ticks_simulated() before this tick
    // Entities whose Destination a system set before the routing step (economy): routed at step 2a of this tick.
    std::vector<core::ecs::Entity>& route_requests;
    const std::vector<Kill>& kills;                    // settled by death_system this tick
    const std::vector<std::int32_t>& fallen_ancients;  // teams whose ancient fell this tick (death_system)
    const std::vector<systems::AttackStart>& attack_starts;  // attacks combat_system started this tick
};

// The interface every rule set implements.
template <typename R>
concept RuleSetRules = requires(const TickContext& context, Command::Type type) {
    { R::kId } -> std::convertible_to<RuleSet>;
    { R::accepts(type) } -> std::same_as<bool>;
    R::before_stats(context);
    R::economy(context);
    R::before_movement(context);
    R::after_orders(context);
    R::after_combat(context);
    R::after_death(context);
};

// Commands every rule set accepts (the core: spawning, moving, attacking, obstacles and buildings, status effects,
// abilities, cheats, trees).
[[nodiscard]] bool is_core_command(Command::Type type) noexcept;
// Whether `rule_set` accepts `type` (apply_commands skips the others, the server refuses them).
[[nodiscard]] bool accepts(RuleSet rule_set, Command::Type type) noexcept;

// The phase dispatchers: run the phase of context.data's rule set.
void before_stats(const TickContext& context);
void economy(const TickContext& context);
void before_movement(const TickContext& context);
void after_orders(const TickContext& context);
void after_combat(const TickContext& context);
void after_death(const TickContext& context);

}  // namespace thalassa::sim::rules
