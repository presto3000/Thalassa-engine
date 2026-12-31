#include "thalassa/sim/systems/movement.hpp"

#include "thalassa/core/math/vector.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/nav/path_planner.hpp"
#include "thalassa/sim/stats.hpp"
#include "thalassa/sim/systems/combat.hpp"

namespace thalassa::sim::systems {

using core::math::Vec3;
using core::ecs::Entity;
using core::ecs::World;
using components::Destination;
using components::Path;
using components::Position;
using components::Velocity;

namespace {

// One entity's movement along its Path for one tick. See steering_system's header comment.
void follow_path(World& world, Entity e, Position& pos, Destination& dest, core::Scalar dt_seconds,
                 nav::PathPlanner* planner) {
    Path path = world.get<Path>(e);  // local copy: the pool may change below (replanning)
    const core::Scalar speed = dest.speed * speed_scale(world, e);  // slows / hastes (Stats)
    const core::Scalar step = speed * dt_seconds;
    const Vec3 zero{0.0, 0.0, 0.0};
    if (!(step > 0.0)) {
        world.emplace<Velocity>(e, Velocity{zero});
        return;
    }

    core::Scalar budget = step;  // distance we may still travel this tick
    Vec3 at = pos.value;
    while (path.next < path.count) {
        const Vec3 delta = path.points[path.next] - at;
        const core::Scalar dist = delta.length();
        if (dist > budget) break;
        at = path.points[path.next];  // reached: land exactly on the waypoint
        budget -= dist;
        ++path.next;
        if (!(budget > 0.0)) break;
    }
    pos.value = at;

    if (path.next < path.count) {
        // Still walking: aim at the next waypoint, scaled so integration moves exactly the
        // remaining budget (the full speed unless a waypoint was consumed this tick).
        const Vec3 delta = path.points[path.next] - at;
        const core::Scalar dist = delta.length();
        if (!(dist > 0.0)) {  // budget ran out exactly on a waypoint: wait for next tick
            world.emplace<Velocity>(e, Velocity{zero});
            world.get<Path>(e) = path;
            return;
        }
        const Vec3 direction{delta.x / dist, delta.y / dist, delta.z / dist};
        const core::Scalar fraction = budget / step;  // exactly 1.0 when nothing was consumed
        world.emplace<Velocity>(e, Velocity{direction * (speed * fraction)});
        world.get<Path>(e) = path;
        return;
    }

    // Route finished.
    world.emplace<Velocity>(e, Velocity{zero});
    if ((path.flags & Path::kTruncated) != 0 && planner != nullptr) {
        // More route exists beyond what fit in the Path: plan the next stretch from here.
        world.remove<Path>(e);
        planner->plan(world, e);
        return;
    }
    world.remove<Path>(e);
    world.remove<Destination>(e);
}

}  // namespace

void stop_walking(World& world, Entity e) {
    if (world.has<Path>(e)) world.remove<Path>(e);
    if (world.has<Destination>(e)) world.remove<Destination>(e);
    if (world.has<Velocity>(e)) world.get<Velocity>(e) = Velocity{Vec3{0.0, 0.0, 0.0}};
}

void steering_system(World& world, core::Scalar dt_seconds) { steering_system(world, dt_seconds, nullptr); }

void steering_system(World& world, core::Scalar dt_seconds, nav::PathPlanner* planner) {
    world.each<Position, Destination>([&world, dt_seconds, planner](Entity e, Position& pos, Destination& dest) {
        if (world.has<components::Leap>(e)) return;  // in the air: leap_system moves it; the order waits for the landing
        if (attack_backswing_holds(world, e)) {  // finishing an attack: the walk waits for the end of the backswing
            world.emplace<Velocity>(e, Velocity{Vec3{0.0, 0.0, 0.0}});
            return;
        }
        if (world.has<Path>(e)) {
            follow_path(world, e, pos, dest, dt_seconds, planner);
            return;
        }

        const Vec3 delta = dest.target - pos.value;
        const core::Scalar dist = delta.length();
        const core::Scalar speed = dest.speed * speed_scale(world, e);
        const core::Scalar step = speed * dt_seconds;

        // This tick's travel reaches the target: land exactly on it rather
        // than overshooting (the final step is never longer than a normal
        // one). See the header comment for why this is required for
        // correctness, not just tidiness — without it the entity would
        // oscillate around the target and never arrive. Close enough
        // (within arrival_radius) but not reached: stop where it stands.
        // Never moved further than this tick's step: no teleport.
        //
        // Unconditional emplace (not has-then-get): an entity can arrive on
        // its very first tick, before ever having had a Velocity component
        // created for it by the "still moving" branch below. Any entity that
        // was ever steered should end up with a well-defined (zero) Velocity
        // once stopped — presentation code may reasonably assume "had a
        // Destination implies has Velocity", and emplace() overwrites anyway.
        const bool reached = dist <= step;
        if (reached || dist <= dest.arrival_radius) {
            if (reached) pos.value = dest.target;
            world.emplace<Velocity>(e, Velocity{Vec3{0.0, 0.0, 0.0}});
            world.remove<Destination>(e);
            return;
        }

        // Manual unit-direction (delta / dist) instead of delta.normalized()
        // to avoid computing length() twice (normalized() would take
        // another sqrt internally).
        const Vec3 direction{delta.x / dist, delta.y / dist, delta.z / dist};
        const Vec3 desired_velocity = direction * speed;
        world.emplace<Velocity>(e, Velocity{desired_velocity});
    });
}

void integration_system(World& world, core::Scalar dt_seconds) {
    world.each<Position, Velocity>([dt_seconds](Entity /*e*/, Position& pos, Velocity& vel) {
        pos.value += vel.value * dt_seconds;
    });
}

}  // namespace thalassa::sim::systems
