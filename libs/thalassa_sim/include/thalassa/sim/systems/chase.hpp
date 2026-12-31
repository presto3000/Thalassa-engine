#pragma once

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/types.hpp"

namespace thalassa::sim::nav {
class PathPlanner;
}
namespace thalassa::sim {
class Vision;
}

// Combat uses paths (pathfinding step 4b): units with components::Chase (from
// Command::AttackTarget) go after their target, ranged and melee alike.
//
// Every tick, for each chaser (component-pool order):
//   - target gone (dead, destroyed) -> the order ends: Chase, Destination and Path are removed
//     and the unit stops.
//   - target no longer seen by the chaser's team (fog of war, `vision`) -> like Dota, the order
//     becomes a move to Chase::last_seen (routed with the planner); the unit stops there and does
//     not resume the attack if the target shows up again.
//   - target within reach (kReachFraction of the unit's attack_range, so it stops slightly
//     inside range and does not jitter on the edge), or still within attack range + range_buffer
//     while the unit is winding up an attack on it -> stop walking; combat_system fights (standing: it starts no
//     swing while the unit walks), and prefers this target over other enemies in range.
//   - otherwise walk toward it: set a Destination at the target's position and route it with
//     the planner (straight line without a nav map). The route is REPLANNED when the target has
//     moved more than kReplanDistance from where the route ends, at most every
//     Chase::kMinReplanTicks ticks, so chasing a moving enemy costs a bounded number of searches.
// A melee unit (small attack_range) therefore closes to touching distance, a ranged one stops at
// its range: "ranged repositioning" is the same rule with a bigger number.
// An order that stalls in a crowd (crowd_system gives up) is simply re-issued after the replan delay.
//
// Runs after commands are applied and before steering_system. `planner` and `vision` may be null
// (no vision = every target visible).

namespace thalassa::sim::systems {

inline constexpr core::Scalar kChaseReachFraction = 0.9;
inline constexpr core::Scalar kChaseReplanDistance = 1.0;  // meters

// `range_buffer`: how far past its attack range a target may step while the unit winds up an attack on it without
// making the unit walk (EconomyRules::attack_range_buffer; the same buffer combat_system cancels the swing beyond).
void chase_system(core::ecs::World& world, nav::PathPlanner* planner, const Vision* vision = nullptr,
                  core::Scalar range_buffer = 0.0);

}  // namespace thalassa::sim::systems
