#include "thalassa/sim/systems/chase.hpp"

#include <vector>

#include "thalassa/core/math/vector.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/footprint.hpp"
#include "thalassa/sim/kills.hpp"
#include "thalassa/sim/stats.hpp"
#include "thalassa/sim/systems/movement.hpp"
#include "thalassa/sim/vision.hpp"
#include "thalassa/sim/nav/path_planner.hpp"

namespace thalassa::sim::systems {

using core::ecs::Entity;
using core::math::Vec3;
using components::Chase;
using components::CombatStats;
using components::Destination;
using components::Health;
using components::Path;
using components::Position;
using components::Velocity;

void chase_system(core::ecs::World& world, nav::PathPlanner* planner, const Vision* vision, core::Scalar range_buffer) {
    std::vector<Entity> chasers;
    world.each<Chase>([&](Entity e, Chase&) { chasers.push_back(e); });

    for (const Entity e : chasers) {
        if (!world.has<Chase>(e)) continue;
        Chase chase = world.get<Chase>(e);

        const bool attacker_ok = world.has<Position>(e) && world.has<CombatStats>(e);
        const Entity target = chase.target;
        const bool target_ok = world.is_alive(target) && world.has<Position>(target) &&
                               (!world.has<Health>(target) || world.get<Health>(target).current > 0.0);
        // Allies may only be chased to deny them (low health), see kills.hpp.
        const bool friendly = target_ok && attacker_ok && world.has<components::Team>(e) &&
                              world.has<components::Team>(target) &&
                              world.get<components::Team>(e).id == world.get<components::Team>(target).id;
        if (!attacker_ok || !target_ok || (friendly && !is_deniable(world, target))) {
            world.remove<Chase>(e);
            stop_walking(world, e);
            continue;
        }

        // Lost in the fog: walk to where the team last saw it, and stop there.
        if (!can_see(world, vision, e, target)) {
            world.remove<Chase>(e);
            if (world.has<Path>(e)) world.remove<Path>(e);
            world.emplace<Destination>(e, Destination{chase.last_seen, chase.speed, 0.5});
            if (planner != nullptr) planner->plan(world, e);
            continue;
        }

        const Vec3 me = world.get<Position>(e).value;
        const Vec3 them = world.get<Position>(target).value;
        chase.last_seen = them;
        const core::Scalar reach = get_stats(world, e).attack_range * kChaseReachFraction;
        const core::Scalar dist = attack_distance(world, target, me);

        // In reach, or already swinging at it while it is within attack range + the range buffer (a target stepping
        // away must not make the attacker walk, which would drop the swing: combat attacks standing only; Dota's
        // attack range buffer, systems/combat.hpp).
        const bool swinging_at_it = world.has<components::AttackState>(e) &&
                                    world.get<components::AttackState>(e).phase == components::AttackState::kWindup &&
                                    world.get<components::AttackState>(e).target == target &&
                                    dist <= get_stats(world, e).attack_range + range_buffer;
        if (dist <= reach || swinging_at_it) {
            stop_walking(world, e);
            chase.ticks_since_plan = Chase::kMinReplanTicks;  // re-engage promptly if it walks away
            world.get<Chase>(e) = chase;
            continue;
        }

        if (chase.ticks_since_plan < Chase::kMinReplanTicks) ++chase.ticks_since_plan;
        bool replan = false;
        if (chase.ticks_since_plan >= Chase::kMinReplanTicks) {
            if (!world.has<Destination>(e)) {
                replan = true;
            } else {
                const core::Scalar goal_error = (world.get<Destination>(e).target - them).length();
                replan = goal_error > kChaseReplanDistance;
            }
        }
        if (replan) {
            if (world.has<Path>(e)) world.remove<Path>(e);
            world.emplace<Destination>(e, Destination{them, chase.speed, 0.5});
            if (planner != nullptr) planner->plan(world, e);
            chase.ticks_since_plan = 0;
        }
        world.get<Chase>(e) = chase;
    }
}

}  // namespace thalassa::sim::systems
