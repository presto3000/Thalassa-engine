#pragma once

#include <cstdint>
#include <vector>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/types.hpp"

namespace thalassa::sim {
class GameData;
struct CommandContext;
}

// Lane creep waves (docs/lane_creeps.md; Dota 2 rules). A lane is an entity with components::LaneSpawner, built by
// Command::AddLanePoint (map setup): its waypoints from the team's base to the enemy's and the WaveDef it sends. The
// numbers are GameData: the WaveDef rows and EconomyRules::lane_first_wave_seconds / lane_wave_interval_seconds /
// lane_waypoint_reach. What the creeps fight on the way is lane_creeps.hpp's business (and attack_move.hpp's).
//
// lane_wave_system, every tick:
//   1. Waves: on the ticks lane_first_wave_seconds + k x lane_wave_interval_seconds of match time (Dota: 0:00, then
//      every 30 s; one schedule for every lane, so all waves leave together) each lane (pool order) spawns its WaveDef
//      as SpawnUnit commands (the usual spawn path): melee units abreast across the lane at its first point, ranged
//      ones in a row behind, each row in entry order, owned by no player, on the lane's team. Every unit gets a
//      components::LaneWalk and an attack-move to the lane's second point. No more waves once the match is decided
//      (components::MatchResult).
//   2. Walking, every kLaneSteerTicks ticks: a creep within lane_waypoint_reach of its waypoint (2D) attack-moves on to
//      the next one; one whose attack-move ended short of its waypoint (the crowd gave up on it) and that is not
//      fighting walks to its waypoint again; one whose lane is gone loses its LaneWalk. At the last waypoint (the front
//      of the enemy's ancient) it stays and fights whatever comes.
// The attack-move orders it gives are routed at step 2a of the same tick: their entities are appended to
// `route_requests` (SimWorld's list).
//
// Order in SimWorld::tick: right after neutral_camp_system (start of the tick, before the MoveTo routing).

namespace thalassa::sim::systems {

inline constexpr std::uint64_t kLaneSteerTicks = 10;  // how often lane creeps check their waypoint (6 times a second)

void lane_wave_system(core::ecs::World& world, const GameData& data, const CommandContext& context, std::uint64_t tick,
                      std::vector<core::ecs::Entity>& route_requests);

}  // namespace thalassa::sim::systems

namespace thalassa::sim {

// Command::AddLanePoint: appends `point` to team `team`'s lane `lane`, or makes that lane with WaveDef `wave` at its
// first point. Returns the lane entity; an invalid entity if refused (a new lane with an unknown WaveDef, a full
// lane: kMaxLanePoints) - a refused point changes nothing.
core::ecs::Entity add_lane_point(core::ecs::World& world, const GameData& data, std::int32_t team, std::uint32_t lane,
                                 std::uint32_t wave, const core::math::Vec3& point);

// Team `team`'s lane `lane` (the LaneSpawner entity); an invalid entity if there is none.
[[nodiscard]] core::ecs::Entity find_lane(const core::ecs::World& world, std::int32_t team, std::uint32_t lane);

}  // namespace thalassa::sim
