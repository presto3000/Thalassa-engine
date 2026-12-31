#include "thalassa/sim/systems/attack_move.hpp"

#include <limits>
#include <vector>

#include "thalassa/core/math/vector.hpp"
#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/footprint.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/spatial_index.hpp"
#include "thalassa/sim/stats.hpp"
#include "thalassa/sim/systems/lane_creeps.hpp"
#include "thalassa/sim/systems/neutrals.hpp"
#include "thalassa/sim/vision.hpp"
#include "thalassa/sim/nav/path_planner.hpp"
#include "thalassa/sim/systems/movement.hpp"

namespace thalassa::sim::systems {

using core::ecs::Entity;
using core::math::Vec3;
using components::AttackMove;
using components::Chase;
using components::CombatStats;
using components::Destination;
using components::Health;
using components::Path;
using components::Position;
using components::Team;

namespace {

// The enemy `self` fights next within `range`: alive, seen by its team; the best target class first (lane creeps
// prefer creeps to heroes to buildings, systems/lane_creeps.hpp; every other unit has one class), then the nearest by
// attack distance (a building's footprint counts: `footprints` = footprint_targets), ties -> lowest entity index.
// Invalid if none.
Entity acquire(const core::ecs::World& world, const GameData& data, const SpatialIndex& spatial_index,
               const Vision* vision, Entity self, const Vec3& at, std::int32_t team, core::Scalar range,
               const std::vector<FootprintTarget>& footprints) {
    std::vector<Entity> candidates;
    spatial_index.query_radius(at, range, candidates);
    add_footprints_in_reach(footprints, at, range, candidates);  // checked by their outline below
    Entity best{};
    int best_class = 0;
    core::Scalar best_distance = std::numeric_limits<core::Scalar>::max();
    for (const Entity candidate : candidates) {
        if (candidate == self || !world.is_alive(candidate) || !world.has<Team>(candidate) ||
            !world.has<Health>(candidate) || !world.has<Position>(candidate)) {
            continue;  // not something to fight (projectiles, scenery)
        }
        if (world.get<Team>(candidate).id == team || world.get<Health>(candidate).current <= 0.0) {
            continue;
        }
        if (!can_see(world, vision, self, candidate)) {
            continue;  // in the fog
        }
        if (is_invulnerable(world, candidate)) {
            continue;  // a protected tower (buildings.hpp): walk on
        }
        if (is_passive_neutral(world, candidate)) {
            continue;  // a calm neutral creep is nobody's business until it fights (systems/neutrals.hpp)
        }
        const core::Scalar distance = attack_distance(world, candidate, at);
        if (distance > range) {
            continue;
        }
        const int target_class = lane_creep_target_class(world, data, self, candidate);
        if (target_class == kNotAcquirable) {
            continue;  // a lane creep's given-up target out of its reach, or past its leash
        }
        if (!best.is_valid() || target_class < best_class ||
            (target_class == best_class &&
             (distance < best_distance || (distance == best_distance && candidate.index() < best.index())))) {
            best_class = target_class;
            best_distance = distance;
            best = candidate;
        }
    }
    return best;
}

}  // namespace

core::Scalar acquisition_range(const core::ecs::World& world, const GameData& data, Entity entity) {
    const core::Scalar attack_range = get_stats(world, entity).attack_range;
    if (world.has<components::UnitInfo>(entity)) {
        if (const UnitDef* def = data.unit(world.get<components::UnitInfo>(entity).def_id)) {
            return def->acquisition_range > attack_range ? def->acquisition_range : attack_range;
        }
    }
    return attack_range;
}

void attack_move_system(core::ecs::World& world, const SpatialIndex& spatial_index, const GameData& data,
                        nav::PathPlanner* planner, const Vision* vision) {
    std::vector<Entity> movers;
    world.each<AttackMove>([&movers](Entity e, AttackMove&) { movers.push_back(e); });
    const std::vector<FootprintTarget> footprints = movers.empty() ? std::vector<FootprintTarget>{} : footprint_targets(world);

    for (const Entity e : movers) {
        AttackMove order = world.get<AttackMove>(e);
        if (!world.has<Position>(e) || !world.has<Team>(e) || !world.has<CombatStats>(e)) {
            world.remove<AttackMove>(e);  // can not fight: the walk goes on as a plain move
            continue;
        }
        if (order.phase == AttackMove::kFighting) {
            if (world.has<Chase>(e)) {
                continue;  // still on its target
            }
            // The fight is over (target dead or lost in the fog): drop the chase's walk to the last seen point.
            stop_walking(world, e);
        } else if (!world.has<Destination>(e)) {
            world.remove<AttackMove>(e);  // arrived (or the crowd gave up): the order is over
            continue;
        }

        const Vec3 at = world.get<Position>(e).value;
        const Entity target =
            acquire(world, data, spatial_index, vision, e, at, world.get<Team>(e).id, acquisition_range(world, data, e), footprints);
        if (target.is_valid()) {
            stop_walking(world, e);
            Chase chase;
            chase.target = target;
            chase.speed = order.speed;
            chase.last_seen = world.get<Position>(target).value;
            world.emplace<Chase>(e, chase);
            order.phase = AttackMove::kFighting;
        } else if (order.phase == AttackMove::kFighting) {
            world.emplace<Destination>(e, Destination{order.goal, order.speed, 0.0});
            if (planner != nullptr) planner->plan(world, e);
            order.phase = AttackMove::kWalking;
        }
        world.get<AttackMove>(e) = order;
    }
}

}  // namespace thalassa::sim::systems
