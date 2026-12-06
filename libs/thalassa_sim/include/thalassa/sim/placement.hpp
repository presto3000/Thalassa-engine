#pragma once

#include <cstdint>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/nav/nav_map.hpp"

// Building placement rules (pathfinding step 5b).
//
// check_placement() is a PURE function of the world (and the static NavMap): the simulation runs it
// when a PlaceBuilding command is executed, so every peer, a replay and a late joiner reach the same
// verdict; a server may run it earlier to refuse a request cheaply, and a client may run it on its
// own copy of the world to color a placement preview (it can only be slightly out of date, never
// authoritative). A footprint is placeable when
//   - it lies inside the map (when a map is set),
//   - no cell whose center is inside it is blocked terrain,
//   - it does not overlap (or come within `min_gap` of) another obstacle: building, tower or tree,
//   - no unit stands in it (a unit blocks when its ground radius reaches the footprint).
// Not (yet) checked: that the new building leaves every spawn reachable (a "wall-in" rule).

namespace thalassa::sim {

enum class PlacementResult : std::uint8_t {
    Ok = 0,
    InvalidFootprint,  // zero / negative / non-finite size
    OutOfBounds,       // sticks out of the map
    BlockedTerrain,    // covers cliffs / water / whatever the NavMap blocks
    OverlapsObstacle,  // another building / tree is in the way
    UnitsInTheWay,     // a unit stands in the footprint
};

[[nodiscard]] const char* to_string(PlacementResult result) noexcept;

struct PlacementRules {
    core::Scalar min_gap = 0.0;  // required clear space to other obstacles, meters
};

[[nodiscard]] PlacementResult check_placement(const core::ecs::World& world, const nav::NavMap* map,
                                              const core::math::Vec3& center, const components::Obstacle& footprint,
                                              const PlacementRules& rules = {});

}  // namespace thalassa::sim
