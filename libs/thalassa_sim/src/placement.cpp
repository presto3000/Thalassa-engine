#include "thalassa/sim/placement.hpp"

#include <algorithm>
#include <cmath>

#include "thalassa/sim/footprint.hpp"

namespace thalassa::sim {

using components::Obstacle;
using core::Scalar;
using core::math::Vec3;

const char* to_string(PlacementResult result) noexcept {
    switch (result) {
        case PlacementResult::Ok: return "ok";
        case PlacementResult::InvalidFootprint: return "invalid footprint";
        case PlacementResult::OutOfBounds: return "out of bounds";
        case PlacementResult::BlockedTerrain: return "blocked terrain";
        case PlacementResult::OverlapsObstacle: return "overlaps an obstacle";
        case PlacementResult::UnitsInTheWay: return "units in the way";
    }
    return "?";
}

namespace {

bool finite_positive(Scalar v) { return std::isfinite(v) && v > 0.0; }

// Half extents of the axis-aligned box that bounds an obstacle.
void extents(const Obstacle& o, Scalar& hx, Scalar& hy) {
    hx = o.half_x;
    hy = o.shape == Obstacle::kBox ? o.half_y : o.half_x;
}

// Do two footprints come closer than `gap`? (touching counts as overlapping when gap == 0.)
bool too_close(const Vec3& ca, const Obstacle& a, const Vec3& cb, const Obstacle& b, Scalar gap) {
    const bool a_box = a.shape == Obstacle::kBox;
    const bool b_box = b.shape == Obstacle::kBox;
    if (!a_box && !b_box) {
        const Scalar dx = ca.x - cb.x;
        const Scalar dy = ca.y - cb.y;
        const Scalar reach = a.half_x + b.half_x + gap;
        return dx * dx + dy * dy < reach * reach;
    }
    if (a_box && b_box) {
        return std::fabs(ca.x - cb.x) < a.half_x + b.half_x + gap && std::fabs(ca.y - cb.y) < a.half_y + b.half_y + gap;
    }
    // circle vs box: distance from the circle center to the box outline against the radius.
    const Obstacle& box = a_box ? a : b;
    const Obstacle& circle = a_box ? b : a;
    const Vec3& box_center = a_box ? ca : cb;
    const Vec3& circle_center = a_box ? cb : ca;
    return distance_to_footprint(box_center, box, circle_center) < circle.half_x + gap;
}

}  // namespace

PlacementResult check_placement(const core::ecs::World& world, const nav::NavMap* map, const Vec3& center,
                                const Obstacle& footprint, const PlacementRules& rules) {
    if (!finite_positive(footprint.half_x) || (footprint.shape == Obstacle::kBox && !finite_positive(footprint.half_y)) ||
        !std::isfinite(center.x) || !std::isfinite(center.y)) {
        return PlacementResult::InvalidFootprint;
    }

    if (map != nullptr) {
        const nav::NavGrid& g = map->base();
        Scalar hx = 0.0;
        Scalar hy = 0.0;
        extents(footprint, hx, hy);
        const Scalar max_x = g.origin_x() + g.cell_size() * static_cast<Scalar>(g.width());
        const Scalar max_y = g.origin_y() + g.cell_size() * static_cast<Scalar>(g.height());
        if (center.x - hx < g.origin_x() || center.y - hy < g.origin_y() || center.x + hx > max_x || center.y + hy > max_y) {
            return PlacementResult::OutOfBounds;
        }
        const auto cell_lo = [&](Scalar v, Scalar origin) {
            return static_cast<std::int32_t>(std::floor((v - origin) / g.cell_size()));
        };
        const std::int32_t x0 = std::max(0, cell_lo(center.x - hx, g.origin_x()));
        const std::int32_t x1 = std::min(g.width() - 1, cell_lo(center.x + hx, g.origin_x()));
        const std::int32_t y0 = std::max(0, cell_lo(center.y - hy, g.origin_y()));
        const std::int32_t y1 = std::min(g.height() - 1, cell_lo(center.y + hy, g.origin_y()));
        for (std::int32_t y = y0; y <= y1; ++y) {
            for (std::int32_t x = x0; x <= x1; ++x) {
                const nav::Cell cell{x, y};
                if (!g.blocked(cell)) continue;
                if (distance_to_footprint(center, footprint, g.cell_center(cell)) <= 0.0) {
                    return PlacementResult::BlockedTerrain;
                }
            }
        }
    }

    bool overlaps = false;
    world.each<components::Obstacle, components::Position>(
        [&](core::ecs::Entity, const components::Obstacle& other, const components::Position& at) {
            if (!overlaps && too_close(center, footprint, at.value, other, rules.min_gap)) overlaps = true;
        });
    if (overlaps) return PlacementResult::OverlapsObstacle;

    bool unit_inside = false;
    world.each<components::Position, components::Health>(
        [&](core::ecs::Entity e, const components::Position& at, const components::Health&) {
            if (unit_inside || world.has<components::Obstacle>(e)) return;
            const Scalar radius = world.has<components::Radius>(e) ? world.get<components::Radius>(e).value : 0.0;
            if (distance_to_footprint(center, footprint, at.value) <= radius) unit_inside = true;
        });
    if (unit_inside) return PlacementResult::UnitsInTheWay;

    return PlacementResult::Ok;
}

}  // namespace thalassa::sim
