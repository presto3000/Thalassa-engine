#pragma once

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/types.hpp"

namespace thalassa::sim::nav {
class PathPlanner;
}
namespace thalassa::sim {
class GameData;
class SpatialIndex;
class Vision;
}

// Attack-move orders (Dota's A + click; Command::attack_move_to; docs/chase_and_group_moves.md): walk to a point and
// fight what comes near on the way, standing, like Dota. components::AttackMove holds the order; its current leg is
// either a Destination toward the goal (kWalking) or a Chase on an acquired enemy (kFighting):
//   - walking, and an enemy is within the unit's acquisition range (UnitDef::acquisition_range, at least its attack
//     range; units without a def use their attack range) -> the walk stops and a Chase on the nearest one starts
//     (nearest by attack distance, ties -> lowest entity index; only enemies the unit's team sees, alive; lane creeps
//     pick by their target priority first and also give up chases and follow hero aggro: systems/lane_creeps.hpp);
//     chase_system then walks into range and combat_system fights it standing (a walking unit never swings, see
//     combat_system);
//   - fighting, and the Chase ended (target dead, or lost in the fog: the chase's walk to the last seen point is
//     dropped) -> the next enemy in acquisition range, else walk on to the goal (routed with the planner);
//   - walking, and the Destination is gone (arrived, or the crowd gave up) -> the order is over: the unit is idle and
//     auto-attacks what comes into attack range, like any idle unit.
// A unit that can not fight (no Position / Team / CombatStats) just walks: its AttackMove is dropped.
// A MoveTo, an AttackTarget or a new attack-move replaces the order (apply_commands).
//
// Runs after the MoveTo routing step and before chase_system (so a new Chase is planned in the same tick). Uses the
// spatial index of the end of the last tick. `planner` and `vision` may be null (straight lines / all visible).

namespace thalassa::sim::systems {

void attack_move_system(core::ecs::World& world, const SpatialIndex& spatial_index, const GameData& data,
                        nav::PathPlanner* planner, const Vision* vision = nullptr);

// How far `entity` looks for enemies while attack-moving (meters): max(UnitDef::acquisition_range, attack range).
[[nodiscard]] core::Scalar acquisition_range(const core::ecs::World& world, const GameData& data, core::ecs::Entity entity);

}  // namespace thalassa::sim::systems
