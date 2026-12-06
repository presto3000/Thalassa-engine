#pragma once

#include <algorithm>
#include <cmath>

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

}  // namespace thalassa::sim
