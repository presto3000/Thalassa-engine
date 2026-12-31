#pragma once

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/types.hpp"

namespace thalassa::sim::nav {
class PathPlanner;
}

// Movement systems for Milestone 1: straight-line "deterministic path
// following" (per the milestone spec — no obstacle avoidance or full
// pathfinding yet, that's a later milestone). Two systems, run in this
// fixed order every tick (see thalassa::sim::SimWorld::tick):
//
//   1. steering_system: for every entity with (Position, Destination),
//      sets Velocity to point toward the destination at the entity's
//      configured speed, or — if this tick's travel distance
//      (speed * dt) would reach or pass the destination — puts Position
//      exactly on the target, zeroes Velocity, and removes Destination.
//      That landing on the final step is not an optimization, it's a
//      correctness requirement: without it, an entity whose per-tick step
//      is larger than arrival_radius would overshoot the target every
//      tick, flip direction, overshoot back, and oscillate around the
//      destination forever. An entity within arrival_radius whose step
//      does not reach the target stops where it stands (arrived, no
//      teleport): no entity ever moves further than one step per tick.
//      Player move orders use radius 0 (they end exactly on the target,
//      like a nav-map route); chase uses a stop distance. A leaping unit
//      and one finishing an attack (its backswing, systems/combat.hpp)
//      keep their Destination but do not walk yet.
//   2. integration_system: for every entity with (Position, Velocity),
//      applies `position += velocity * dt`. Runs over ALL entities with
//      Velocity, not just ones with an active Destination, so future
//      systems (knockback, projectile motion) can reuse plain
//      Position+Velocity integration without going through Destination at
//      all.
//
// Splitting steering from integration (rather than one combined system)
// keeps each function's determinism argument simple to state in isolation
// and means integration_system alone is reusable for any future
// Velocity-driven motion.

namespace thalassa::sim::systems {

void steering_system(core::ecs::World& world, core::Scalar dt_seconds);

// Same, but entities carrying a components::Path follow its waypoints instead of heading
// straight for the destination: each tick the unit spends its movement budget (speed * dt)
// along the polyline, snapping onto each waypoint it reaches and carrying the leftover
// distance into the next leg, so speed stays constant around corners. A route that ends
// (all waypoints consumed) is an arrival, even for a partial route that stops short of the
// destination, EXCEPT a truncated route, which asks `planner` for the next stretch.
// `planner` may be null (then truncated routes simply end).
void steering_system(core::ecs::World& world, core::Scalar dt_seconds, nav::PathPlanner* planner);
void integration_system(core::ecs::World& world, core::Scalar dt_seconds);

// Ends a unit's walk: its Destination and Path go and it stands still at once (zero Velocity). Every place that takes
// a walk away (an attack order, a cast, a chase in reach, an attack-move or a creep AI switching to a fight) uses this:
// removing only the Destination left the last step's Velocity, and integration_system slid the unit on while it
// attacked or cast.
void stop_walking(core::ecs::World& world, core::ecs::Entity e);

}  // namespace thalassa::sim::systems
