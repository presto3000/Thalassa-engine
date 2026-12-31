#pragma once

#include <cstdint>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/types.hpp"

namespace thalassa::sim::nav {
class PathPlanner;
}
namespace thalassa::sim {
class GameData;
class SpatialIndex;
struct CommandContext;
}

// Neutral creeps (docs/neutral_creeps.md; Dota 2 rules). Units made from a NeutralCreep UnitDef are on
// components::kNeutralTeam (an enemy of every team) and carry components::NeutralAI; camps are entities with
// components::NeutralCamp (Command::SpawnCamp). The numbers are EconomyRules (GameData).
//
// neutral_camp_system, every tick, for each camp (pool order): its countdown runs; when it is due, the camp spawns its
// CampDef's creeps (in entry order, at fixed offsets around the center, as SpawnUnit commands: the usual spawn path)
// if no living unit stands within its radius (the spatial index of the end of the last tick), then counts
// neutral_respawn_seconds again. A camp made on the schedule (Command::spawn_camp with a negative delay) first waits
// for the next moment neutral_first_spawn_seconds + k x neutral_respawn_seconds of match time (Dota: 1:00, 2:00 ...).
//
// neutral_ai_system, every tick, for each neutral (pool order):
//   1. Hurt: its health dropped since the last tick and its LastAttacker is a living enemy -> that attacker aggroes
//      it and every neutral whose home lies within neutral_camp_radius of its home (the camp, stacks included), unless
//      the mate is already after a living target. Aggro = a Chase on the attacker (chase_system walks, combat fights).
//   2. Aggro: the target died, is no longer chased (lost in the fog: chase_system dropped the Chase) or stands farther
//      than neutral_leash_radius from the neutral's home -> it walks home (a routed Destination; returning).
//   3. Returning: home (within kNeutralHomeRadius) -> idle; the walk ended elsewhere (the crowd gave up) -> walk again.
//      A returning neutral fights nobody (a walking unit never attacks) and can be aggroed again (1).
// An idle neutral attacks nobody, even an enemy standing next to it; an aggroed one fights only its target
// (combat_system: a NeutralAI never picks a target of its own). The other way round, as in Dota, nobody picks a calm
// neutral (idle or walking home: is_passive_neutral) on its own: auto-attacks and attack-moves skip it, only an
// explicit attack order hits it; an aggroed neutral is fair game for everyone (a pulled camp fights the lane creeps).
// Health regeneration on the way home is not modeled.
// "Health dropped" compares with NeutralAI::seen_health, so a heal and a hit in the same tick that leave the health
// where it was go unnoticed (rare; the next hit counts).
//
// Order in SimWorld::tick: neutral_camp_system after tree_system (start of the tick); neutral_ai_system after the
// MoveTo routing step and before attack_move_system / chase_system (a new Chase or walk home is planned this tick).

namespace thalassa::sim::systems {

inline constexpr core::Scalar kNeutralHomeRadius = 1.0;  // meters: a returning neutral this close to home is home

// A neutral creep that is not fighting (idle or walking home): auto-acquisition leaves it alone.
[[nodiscard]] bool is_passive_neutral(const core::ecs::World& world, core::ecs::Entity entity);

void neutral_camp_system(core::ecs::World& world, const GameData& data, const SpatialIndex& spatial_index,
                         const CommandContext& context, std::uint64_t tick);

void neutral_ai_system(core::ecs::World& world, const GameData& data, nav::PathPlanner* planner);

}  // namespace thalassa::sim::systems

namespace thalassa::sim {

// Creates a camp entity (Command::SpawnCamp; apply_commands checks the CampDef and the radius).
// `first_spawn_seconds` < 0: on the schedule; otherwise the first spawn that long after now.
core::ecs::Entity spawn_camp(core::ecs::World& world, std::uint32_t camp_def, const core::math::Vec3& center,
                             core::Scalar radius, core::Scalar first_spawn_seconds, core::Scalar tick_duration_seconds);

}  // namespace thalassa::sim
