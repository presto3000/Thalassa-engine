#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/sim/components.hpp"

// Distance from a point to an entity for ATTACK purposes (pathfinding step 5b).
//
// A unit cannot walk to the CENTER of a tree or a building, so "in range" must be measured to the
// edge of its footprint: for an entity with an Obstacle component that is the distance to the
// circle / box outline (0 when the point is inside), for everything else the plain distance to
// its position. Used by the chase system (when to stop walking) and the combat system (when a
// swing may start / continues), so a melee unit with range 2 can fight a 10 m wide building.
namespace thalassa::sim {

// The largest half extent of a building's footprint GameData accepts (UnitDef::footprint_half_*, meters): a sanity
// bound for content (a Dota ancient is 2.5).
inline constexpr core::Scalar kMaxFootprintHalf = 4.0;

// Distance from `from` to the outline of `ob` centered at `center` (0 inside).
[[nodiscard]] inline core::Scalar distance_to_footprint(const core::math::Vec3& center, const components::Obstacle& ob,
                                                        const core::math::Vec3& from) {
    const core::Scalar dx = from.x - center.x;
    const core::Scalar dy = from.y - center.y;
    if (ob.shape == components::Obstacle::kBox) {
        const core::Scalar ox = std::max(0.0, std::fabs(dx) - ob.half_x);
        const core::Scalar oy = std::max(0.0, std::fabs(dy) - ob.half_y);
        return std::sqrt(ox * ox + oy * oy);
    }
    return std::max(0.0, std::sqrt(dx * dx + dy * dy) - ob.half_x);
}

[[nodiscard]] inline core::Scalar attack_distance(const core::ecs::World& world, core::ecs::Entity target,
                                                  const core::math::Vec3& from) {
    const core::math::Vec3 c = world.get<components::Position>(target).value;
    if (!world.has<components::Obstacle>(target)) {
        return (from - c).length();
    }
    return distance_to_footprint(c, world.get<components::Obstacle>(target), from);
}

// Every entity with a footprint and health (buildings, obstacles spawned with health), in world order. Auto-acquisition
// (combat_system, attack_move_system) searches the spatial index for units within range of their center, which misses
// a wide building whose outline is in range but whose center is not; it checks these by their outline instead.
// Gathered once per system run: a map has a few dozen, so the per-unit check is cheap (a wider spatial search for every
// unit cost a quarter of a Dota map's tick; docs/dota_map.md, "Performance").
struct FootprintTarget {
    core::ecs::Entity entity{};
    core::math::Vec3 center{0.0, 0.0, 0.0};
    core::Scalar reach = 0.0;  // the farthest point of the outline from the center
};
[[nodiscard]] inline std::vector<FootprintTarget> footprint_targets(const core::ecs::World& world) {
    std::vector<FootprintTarget> out;
    world.each<components::Health, components::Obstacle>(
        [&](core::ecs::Entity e, const components::Health&, const components::Obstacle& ob) {
            if (!world.has<components::Position>(e)) return;
            const core::Scalar reach = ob.shape == components::Obstacle::kBox
                                           ? std::sqrt(ob.half_x * ob.half_x + ob.half_y * ob.half_y)
                                           : ob.half_x;
            out.push_back(FootprintTarget{e, world.get<components::Position>(e).value, reach});
        });
    return out;
}

// Adds the footprint targets that may be within `range` of `from` (center distance <= range + reach) to `out`: a cheap
// filter before the full attack-distance check.
inline void add_footprints_in_reach(const std::vector<FootprintTarget>& targets, const core::math::Vec3& from,
                                    core::Scalar range, std::vector<core::ecs::Entity>& out) {
    for (const FootprintTarget& t : targets) {
        const core::Scalar dx = t.center.x - from.x;
        const core::Scalar dy = t.center.y - from.y;
        const core::Scalar limit = range + t.reach;
        if (dx * dx + dy * dy <= limit * limit) out.push_back(t.entity);
    }
}

}  // namespace thalassa::sim
