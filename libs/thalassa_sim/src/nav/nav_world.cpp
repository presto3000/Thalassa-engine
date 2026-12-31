#include "thalassa/sim/nav/nav_world.hpp"

#include <algorithm>
#include <cmath>

#include "thalassa/sim/components.hpp"

namespace thalassa::sim::nav {

using components::Obstacle;
using components::Position;

NavWorld::NavWorld(std::shared_ptr<const NavMap> map) : map_(std::move(map)) {
    working_.reserve(map_->class_count());
    counts_.resize(map_->class_count());
    for (std::size_t cls = 0; cls < map_->class_count(); ++cls) {
        working_.push_back(map_->grid(cls));  // copy: the shared map stays untouched
        counts_[cls].assign(working_[cls].cell_count(), 0);
    }
}

void NavWorld::stamp(const Registered& o, bool add) {
    for (std::size_t cls = 0; cls < working_.size(); ++cls) {
        NavGrid& grid = working_[cls];
        const NavGrid& terrain = map_->grid(cls);
        const core::Scalar cr = map_->class_radius(cls);
        const bool is_box = o.shape == Obstacle::kBox;
        const core::Scalar reach_x = o.half_x + cr;
        const core::Scalar reach_y = (is_box ? o.half_y : o.half_x) + cr;

        // Candidate cells: the bounding box of the grown footprint, one cell of slack.
        const Cell lo = grid.to_cell_unclamped(core::math::Vec3{o.position.x - reach_x, o.position.y - reach_y, 0.0});
        const Cell hi = grid.to_cell_unclamped(core::math::Vec3{o.position.x + reach_x, o.position.y + reach_y, 0.0});
        const std::int32_t x0 = std::max<std::int32_t>(lo.x - 1, 0);
        const std::int32_t y0 = std::max<std::int32_t>(lo.y - 1, 0);
        const std::int32_t x1 = std::min<std::int32_t>(hi.x + 1, grid.width() - 1);
        const std::int32_t y1 = std::min<std::int32_t>(hi.y + 1, grid.height() - 1);
        for (std::int32_t y = y0; y <= y1; ++y) {
            for (std::int32_t x = x0; x <= x1; ++x) {
                const core::math::Vec3 c = grid.cell_center(Cell{x, y});
                const core::Scalar dx = c.x - o.position.x;
                const core::Scalar dy = c.y - o.position.y;
                const bool inside = is_box ? (std::abs(dx) <= reach_x && std::abs(dy) <= reach_y)
                                           : (dx * dx + dy * dy <= reach_x * reach_x);
                if (!inside) continue;
                std::uint16_t& count = counts_[cls][grid.index_of(Cell{x, y})];
                if (add) {
                    if (count != 0xFFFF) ++count;
                    grid.set_blocked(Cell{x, y}, true);
                } else {
                    if (count != 0 && count != 0xFFFF) --count;  // a saturated cell stays blocked (never happens in practice)
                    if (count == 0) grid.set_blocked(Cell{x, y}, terrain.blocked(Cell{x, y}));
                }
            }
        }
    }
}

bool NavWorld::unchanged(const core::ecs::World& world) const {
    // Same count, and every obstacle registered with the same footprint: nothing to do. No allocation, one ordered
    // lookup per obstacle (the common case: most ticks add or remove nothing).
    const auto* obstacles = world.find_pool<Obstacle>();
    const auto* positions = world.find_pool<Position>();
    const std::size_t count = obstacles != nullptr ? obstacles->size() : 0;
    if (count != registered_.size()) return false;
    if (count == 0) return true;
    if (positions == nullptr) return false;
    const auto& entities = obstacles->entities();
    const auto& values = obstacles->values();
    for (std::size_t i = 0; i < count; ++i) {
        if (!positions->has(entities[i])) return false;
        const auto it = registered_.find(key_of(entities[i]));
        if (it == registered_.end()) return false;
        const Obstacle& ob = values[i];
        if (!same(it->second, Registered{positions->get(entities[i]).value, ob.half_x, ob.half_y, ob.shape})) return false;
    }
    return true;
}

ObstacleSyncResult NavWorld::sync(const core::ecs::World& world) {
    if (unchanged(world)) return {};
    // What the world has now, ordered by entity key.
    std::map<std::uint64_t, Registered> current;
    world.each<Obstacle, Position>([&](core::ecs::Entity e, const Obstacle& ob, const Position& pos) {
        current.emplace(key_of(e), Registered{pos.value, ob.half_x, ob.half_y, ob.shape});
    });

    ObstacleSyncResult result;
    // Removals first (gone or changed), so a changed obstacle is re-stamped cleanly.
    for (auto it = registered_.begin(); it != registered_.end();) {
        const auto now = current.find(it->first);
        if (now == current.end() || !same(now->second, it->second)) {
            stamp(it->second, false);
            it = registered_.erase(it);
            ++result.removed;
        } else {
            ++it;
        }
    }
    for (const auto& [key, reg] : current) {
        if (registered_.find(key) == registered_.end()) {
            stamp(reg, true);
            registered_.emplace(key, reg);
            ++result.added;
        }
    }
    if (result.changed()) ++revision_;
    return result;
}

}  // namespace thalassa::sim::nav
