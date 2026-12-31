#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/sim/nav/nav_map.hpp"

// NavWorld (pathfinding step 5a): the NavMap plus everything that changes while a match runs.
//
// The NavMap stays immutable and shared (terrain). NavWorld keeps one WORKING grid per unit-size
// class: the map's static grid with every components::Obstacle stamped on top, so buildings,
// towers and trees block routes, and removing one reopens the space. Planning always searches
// the working grids.
//
// An obstacle blocks, for the class of radius cr, every cell whose center lies inside its
// footprint grown by cr (circle: radius + cr; box: half extents + cr, i.e. the box is slightly
// over-blocked at corners, never under-blocked). Overlapping obstacles are reference counted per
// cell, so removing one never frees a cell another still covers, and a cell that terrain
// already blocks stays blocked.
//
// State is DERIVED: sync(world) diffs the world's Obstacle components against what is stamped
// and applies the difference (removals first, then additions, both in entity order), so a world
// loaded from a snapshot reaches exactly the same grids as one that ran the match. Obstacles
// that changed (position/size) are removed and re-added. revision() increments on every sync
// that changed anything, so callers can cache what they draw or repair.
//
// Cost: one pass over the Obstacle pool per sync without allocating when nothing changed (the common case; a Dota
// map has a few thousand trees); a change rebuilds the ordered diff once. The work per added/removed obstacle is its
// footprint cells x classes.

namespace thalassa::sim::nav {

struct ObstacleSyncResult {
    std::size_t added = 0;
    std::size_t removed = 0;
    [[nodiscard]] bool changed() const noexcept { return added != 0 || removed != 0; }
};

class NavWorld {
public:
    explicit NavWorld(std::shared_ptr<const NavMap> map);

    [[nodiscard]] const NavMap& map() const noexcept { return *map_; }
    [[nodiscard]] const std::shared_ptr<const NavMap>& map_ptr() const noexcept { return map_; }
    [[nodiscard]] std::size_t class_count() const noexcept { return working_.size(); }
    // Static terrain + obstacles, for unit-size class `cls`.
    [[nodiscard]] const NavGrid& grid(std::size_t cls) const noexcept { return working_[cls]; }

    // Brings the working grids in line with the Obstacle components in `world`.
    ObstacleSyncResult sync(const core::ecs::World& world);

    [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }
    [[nodiscard]] std::size_t obstacle_count() const noexcept { return registered_.size(); }

private:
    struct Registered {
        core::math::Vec3 position;
        core::Scalar half_x = 0.0;
        core::Scalar half_y = 0.0;
        std::uint32_t shape = 0;
    };
    static std::uint64_t key_of(core::ecs::Entity e) noexcept {
        return (static_cast<std::uint64_t>(e.index()) << 32) | e.generation();
    }
    static bool same(const Registered& a, const Registered& b) noexcept {
        return a.position.x == b.position.x && a.position.y == b.position.y && a.half_x == b.half_x &&
               a.half_y == b.half_y && a.shape == b.shape;
    }
    void stamp(const Registered& o, bool add);
    [[nodiscard]] bool unchanged(const core::ecs::World& world) const;  // the world's obstacles == registered_

    std::shared_ptr<const NavMap> map_;
    std::vector<NavGrid> working_;                    // one per class
    std::vector<std::vector<std::uint16_t>> counts_;  // per class, per cell: obstacles covering it
    std::map<std::uint64_t, Registered> registered_;  // ordered by entity key: deterministic
    std::uint64_t revision_ = 0;
};

}  // namespace thalassa::sim::nav
