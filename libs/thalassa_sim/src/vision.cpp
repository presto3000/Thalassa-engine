#include "thalassa/sim/vision.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "thalassa/core/assert.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/nav/nav_map.hpp"

namespace thalassa::sim {

using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;

bool is_night(const VisionRules& rules, std::uint64_t tick, Scalar dt) noexcept {
    const auto day = static_cast<std::uint64_t>(std::llround(rules.day_seconds / dt));
    const auto night = static_cast<std::uint64_t>(std::llround(rules.night_seconds / dt));
    if (night == 0) return false;
    return tick % (day + night) >= day;
}

Scalar vision_range(const World& world, const GameData& data, Entity entity, bool night) noexcept {
    const VisionRules& rules = data.vision();
    if (world.has<components::UnitInfo>(entity)) {
        if (const UnitDef* def = data.unit(world.get<components::UnitInfo>(entity).def_id)) {
            return night ? def->vision_night : def->vision_day;
        }
    }
    return night ? rules.default_night_range : rules.default_day_range;
}

bool can_see(const World& world, const Vision* vision, Entity viewer, Entity target) {
    if (!world.is_alive(target)) return false;
    if (vision == nullptr || !vision->active()) return true;
    if (!world.has<components::Team>(viewer)) return false;
    return vision->entity_visible(world, world.get<components::Team>(viewer).id, target);
}

void Vision::rebuild(const World& world, const GameData& data, const nav::NavMap* map, std::uint64_t tick, Scalar dt) {
    const VisionRules& rules = data.vision();
    night_ = is_night(rules, tick, dt);
    active_ = rules.enabled && map != nullptr;
    for (TeamGrid& g : grids_) g.used = false;
    if (!active_) {
        sights_.clear();
        return;
    }

    // The grid covers the nav map's base grid; resized only when the map or the cell size changes.
    const nav::NavGrid& base = map->base();
    const Scalar cell = rules.cell_size;
    const Scalar cells_x = std::ceil(static_cast<Scalar>(base.width()) * base.cell_size() / cell);
    const Scalar cells_y = std::ceil(static_cast<Scalar>(base.height()) * base.cell_size() / cell);
    THALASSA_ASSERT_MSG(cells_x >= 1.0 && cells_y >= 1.0 && cells_x <= static_cast<Scalar>(kMaxDimension) &&
                            cells_y <= static_cast<Scalar>(kMaxDimension),
                        "Vision: VisionRules::cell_size is too small for this nav map");
    const auto width = static_cast<std::int32_t>(cells_x);
    const auto height = static_cast<std::int32_t>(cells_y);
    if (width != width_ || height != height_ || cell != cell_size_ || base.origin_x() != origin_x_ ||
        base.origin_y() != origin_y_) {
        width_ = width;
        height_ = height;
        cell_size_ = cell;
        origin_x_ = base.origin_x();
        origin_y_ = base.origin_y();
        grids_.clear();
        discs_.clear();  // keyed by range in cells: depends on cell_size
        sights_.clear();
        const auto cells = static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_);
        blocked_.assign(cells, std::uint8_t{0});
        previous_blocked_.assign(cells, std::uint8_t{0});
        tiles_x_ = ((width_ - 1) >> kTileShift) + 1;
        tiles_y_ = ((height_ - 1) >> kTileShift) + 1;
        const auto tiles = static_cast<std::size_t>(tiles_x_) * static_cast<std::size_t>(tiles_y_);
        tile_blocked_.assign(tiles, 0u);
        tile_changed_.assign(tiles, 0u);
        blocked_count_ = 0;
        blocked_valid_ = false;
        levels_valid_ = false;
    }
    update_levels(*map, rules.high_ground_blocks_sight);
    update_blocked(world, rules.trees_block_sight);
    const bool anything_blocks = blocked_count_ != 0 || !levels_.empty();

    // Lighting is an OR over the sources, so the iteration order does not change the result.
    ++rebuilds_;
    world.each<components::Position, components::Team>(
        [&](Entity e, const components::Position& position, const components::Team& team) {
            TeamGrid& grid = find_or_add(team.id);
            if (!grid.used) {
                grid.used = true;
                std::fill(grid.cells.begin(), grid.cells.end(), std::uint8_t{0});
            }
            const bool line_of_sight = anything_blocks && !world.has<components::Flying>(e);
            stamp(grid, position.value, vision_range(world, data, e, night_), line_of_sight);
        });
    // Sights no source stands in any more.
    for (auto it = sights_.begin(); it != sights_.end();) {
        it = it->second.used == rebuilds_ ? std::next(it) : sights_.erase(it);
    }
}

bool Vision::point_visible(std::int32_t team, const core::math::Vec3& p) const noexcept {
    if (!active_) return true;
    const TeamGrid* grid = find(team);
    if (grid == nullptr) return false;
    const Scalar fx = std::floor((p.x - origin_x_) / cell_size_);
    const Scalar fy = std::floor((p.y - origin_y_) / cell_size_);
    if (!(fx >= 0.0 && fy >= 0.0 && fx < static_cast<Scalar>(width_) && fy < static_cast<Scalar>(height_))) return false;
    const auto index = static_cast<std::size_t>(fy) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(fx);
    return grid->cells[index] != 0;
}

bool Vision::entity_visible(const World& world, std::int32_t team, Entity entity) const {
    if (!world.is_alive(entity)) return false;
    if (!active_) return true;
    if (world.has<components::Team>(entity) && world.get<components::Team>(entity).id == team) return true;
    if (!world.has<components::Position>(entity)) return false;
    return point_visible(team, world.get<components::Position>(entity).value);
}

std::optional<VisionGridView> Vision::grid(std::int32_t team) const noexcept {
    if (!active_) return std::nullopt;
    const TeamGrid* g = find(team);
    if (g == nullptr) return std::nullopt;
    return VisionGridView{origin_x_, origin_y_, cell_size_, width_, height_, std::span<const std::uint8_t>(g->cells)};
}

std::vector<std::int32_t> Vision::teams() const {
    std::vector<std::int32_t> out;
    if (!active_) return out;
    for (const TeamGrid& g : grids_) {
        if (g.used) out.push_back(g.team);
    }
    return out;
}

const Vision::TeamGrid* Vision::find(std::int32_t team) const noexcept {
    const auto it = std::lower_bound(grids_.begin(), grids_.end(), team,
                                     [](const TeamGrid& g, std::int32_t t) { return g.team < t; });
    return (it != grids_.end() && it->team == team && it->used) ? &*it : nullptr;
}

Vision::TeamGrid& Vision::find_or_add(std::int32_t team) {
    auto it = std::lower_bound(grids_.begin(), grids_.end(), team,
                               [](const TeamGrid& g, std::int32_t t) { return g.team < t; });
    if (it == grids_.end() || it->team != team) {
        TeamGrid grid;
        grid.team = team;
        grid.cells.assign(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_), std::uint8_t{0});
        it = grids_.insert(it, std::move(grid));
    }
    return *it;
}

// Half widths of a disc of `r` cells, per row offset 0..floor(r): row k lights the cells -m..m around the source's
// column, m the largest integer with m^2 + k^2 <= r^2 (cell centers within the range of the source cell's center).
// Built once per distinct range; integer squares compared in double are exact.
const std::vector<std::int32_t>& Vision::disc(Scalar r) {
    const auto it = discs_.find(r);
    if (it != discs_.end()) return it->second;
    const Scalar r2 = r * r;
    const auto rows = static_cast<std::int32_t>(std::floor(r));
    std::vector<std::int32_t> half(static_cast<std::size_t>(rows) + 1u, 0);
    std::int32_t m = rows;
    for (std::int32_t k = 0; k <= rows; ++k) {
        const auto k2 = static_cast<Scalar>(k) * static_cast<Scalar>(k);
        while (m > 0 && static_cast<Scalar>(m) * static_cast<Scalar>(m) + k2 > r2) --m;
        half[static_cast<std::size_t>(k)] = m;
    }
    return discs_.emplace(r, std::move(half)).first->second;
}

// Lights a disc of `range` meters around the CENTER of the cell that contains `center` (the source is quantized to
// its cell: at most half a cell of error, in exchange for one memset per row). With `line_of_sight`, blocked cells
// and higher terrain in the disc shadow what lies behind them.
void Vision::stamp(TeamGrid& grid, const core::math::Vec3& center, Scalar range, bool line_of_sight) {
    if (!(range > 0.0)) return;
    const Scalar r = range / cell_size_;
    const Scalar fx = std::floor((center.x - origin_x_) / cell_size_);
    const Scalar fy = std::floor((center.y - origin_y_) / cell_size_);
    // Sources whose disc misses the grid entirely (this also keeps the integer conversions below in range).
    if (!(fx + r >= 0.0 && fy + r >= 0.0 && fx - r < static_cast<Scalar>(width_) &&
          fy - r < static_cast<Scalar>(height_))) {
        return;
    }
    const std::vector<std::int32_t>& half = disc(r);
    const auto cx = static_cast<std::int32_t>(fx);
    const auto cy = static_cast<std::int32_t>(fy);
    const std::int32_t rows = static_cast<std::int32_t>(half.size()) - 1;
    const std::int32_t x0 = std::max(cx - rows, 0);
    const std::int32_t y0 = std::max(cy - rows, 0);
    const std::int32_t x1 = std::min(cx + rows, width_ - 1);
    const std::int32_t y1 = std::min(cy + rows, height_ - 1);
    const bool blocked_in_reach = line_of_sight && (any_tile(tile_blocked_, x0, y0, x1, y1) ||
                                                    higher_in(x0, y0, x1, y1, cell_level(cx, cy)));
    if (!blocked_in_reach) {
        fill_disc(grid, cx, cy, half);
        return;
    }
    const Sight& s = sight(cx, cy, r, half);
    const auto box_w = static_cast<std::size_t>(s.x1 - s.x0 + 1);
    const std::uint8_t* lit = s.lit.data();
    for (std::int32_t y = s.y0; y <= s.y1; ++y, lit += box_w) {
        std::uint8_t* row = grid.cells.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
                            static_cast<std::size_t>(s.x0);
        for (std::size_t i = 0; i < box_w; ++i) row[i] |= lit[i];
    }
}

void Vision::fill_disc(TeamGrid& grid, std::int32_t cx, std::int32_t cy, const std::vector<std::int32_t>& half) const {
    const auto rows = static_cast<std::int32_t>(half.size()) - 1;
    const std::int32_t y0 = std::max(cy - rows, 0);
    const std::int32_t y1 = std::min(cy + rows, height_ - 1);
    for (std::int32_t y = y0; y <= y1; ++y) {
        const std::int32_t m = half[static_cast<std::size_t>(y > cy ? y - cy : cy - y)];
        const std::int32_t x0 = std::max(cx - m, 0);
        const std::int32_t x1 = std::min(cx + m, width_ - 1);
        if (x0 > x1) continue;
        std::uint8_t* row = grid.cells.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width_);
        std::fill(row + x0, row + x1 + 1, std::uint8_t{1});
    }
}

// The cached sight of a source at (cx, cy), cast now if it is missing (or was dropped because a blocked cell in its
// box changed).
const Vision::Sight& Vision::sight(std::int32_t cx, std::int32_t cy, Scalar range_cells,
                                   const std::vector<std::int32_t>& half) {
    const auto [it, added] = sights_.try_emplace(SightKey{cx, cy, range_cells});
    Sight& entry = it->second;
    if (added) shadowcast(entry, cx, cy, half);
    entry.used = rebuilds_;
    return entry;
}

namespace {

// Floor / ceiling of a / b for b > 0 (C++ division truncates toward zero).
std::int64_t floor_div(std::int64_t a, std::int64_t b) noexcept {
    const std::int64_t q = a / b;
    return (a % b != 0 && a < 0) ? q - 1 : q;
}
std::int64_t ceil_div(std::int64_t a, std::int64_t b) noexcept {
    const std::int64_t q = a / b;
    return (a % b != 0 && a > 0) ? q + 1 : q;
}

// Grid steps of one quadrant: a column step (across the quadrant's axis) and a depth step (along it).
struct Quadrant {
    std::int64_t col_x, col_y, depth_x, depth_y;
};
constexpr Quadrant kQuadrants[4] = {{1, 0, 0, 1}, {0, 1, 1, 0}, {1, 0, 0, -1}, {0, 1, -1, 0}};

}  // namespace

// Symmetric shadowcasting (Albert Ford, "Symmetric Shadowcasting", 2021) over the four quadrants around the source
// cell, limited to the disc. Quadrant coordinates: `depth` rows away from the source along the quadrant's axis, `col`
// across it. A row is scanned between a start and an end slope; a blocked cell is lit when the row reaches it, an
// open cell only when its center lies within the slopes (this makes sight symmetric among cells of one level). A cell
// above the source's terrain level blocks like a tree but is never lit. An open -> blocked step ends
// the visible span (the next row continues it up to that cell's edge), a blocked -> open step starts a new one. All
// arithmetic is on integers, so every machine casts the same shadows. Cells outside the grid count as open and are
// not lit (the grid is a rectangle, so they never shadow cells inside it for a source inside it). The lit cells go
// into the bitmap of the source's box (clipped to the grid).
void Vision::shadowcast(Sight& out, std::int32_t cx, std::int32_t cy, const std::vector<std::int32_t>& half) {
    const auto rows = static_cast<std::int32_t>(half.size()) - 1;
    out.x0 = std::max(cx - rows, 0);
    out.y0 = std::max(cy - rows, 0);
    out.x1 = std::min(cx + rows, width_ - 1);
    out.y1 = std::min(cy + rows, height_ - 1);
    const std::int64_t box_x0 = out.x0;
    const std::int64_t box_y0 = out.y0;
    const std::int64_t box_x1 = out.x1;
    const std::int64_t box_y1 = out.y1;
    const std::int64_t box_w = box_x1 - box_x0 + 1;
    std::vector<std::uint8_t>& lit = out.lit;
    lit.assign(static_cast<std::size_t>(box_w * (box_y1 - box_y0 + 1)), std::uint8_t{0});
    const auto width = static_cast<std::int64_t>(width_);
    const auto in_box = [&](std::int64_t x, std::int64_t y) {
        return x >= box_x0 && y >= box_y0 && x <= box_x1 && y <= box_y1;
    };
    const auto lit_index = [&](std::int64_t x, std::int64_t y) {
        return static_cast<std::size_t>((y - box_y0) * box_w + (x - box_x0));
    };
    if (in_box(cx, cy)) lit[lit_index(cx, cy)] = 1;
    const std::uint8_t* levels = levels_.empty() ? nullptr : levels_.data();
    const std::uint8_t level = cell_level(cx, cy);

    enum class Prev : std::uint8_t { kNone, kOpen, kBlocked };
    for (const Quadrant& q : kQuadrants) {
        scan_.clear();
        scan_.push_back(ScanRow{1, Slope{-1, 1}, Slope{1, 1}});
        while (!scan_.empty()) {
            ScanRow row = scan_.back();
            scan_.pop_back();
            const std::int64_t depth = row.depth;
            if (depth > rows) continue;
            // Columns whose cells the slopes touch (Ford's rounding of ties), clipped to the disc.
            const std::int64_t reach = half[static_cast<std::size_t>(depth)];
            const std::int64_t first =
                std::max(floor_div(2 * depth * row.start.num + row.start.den, 2 * row.start.den), -reach);
            const std::int64_t last =
                std::min(ceil_div(2 * depth * row.end.num - row.end.den, 2 * row.end.den), reach);
            // An open cell is lit when its center lies within the slopes: start <= col / depth <= end.
            std::int64_t center_first = ceil_div(depth * row.start.num, row.start.den);
            const std::int64_t center_last = floor_div(depth * row.end.num, row.end.den);
            std::int64_t x = cx + first * q.col_x + depth * q.depth_x;
            std::int64_t y = cy + first * q.col_y + depth * q.depth_y;
            Prev prev = Prev::kNone;
            for (std::int64_t col = first; col <= last; ++col, x += q.col_x, y += q.col_y) {
                const bool inside = in_box(x, y);  // the box holds the whole disc's part of the grid
                const auto index = static_cast<std::size_t>(y * width + x);
                const bool high = inside && levels != nullptr && levels[index] > level;
                const bool blocked = inside && (high || blocked_[index] != 0);
                const bool symmetric = col >= center_first && col <= center_last;
                if (inside && !high && (blocked || symmetric)) lit[lit_index(x, y)] = 1;
                const Slope edge{2 * col - 1, 2 * depth};  // the cell's near edge, seen from the source
                if (prev == Prev::kBlocked && !blocked) {
                    row.start = edge;
                    center_first = ceil_div(depth * edge.num, edge.den);
                }
                if (prev == Prev::kOpen && blocked) scan_.push_back(ScanRow{depth + 1, row.start, edge});
                prev = blocked ? Prev::kBlocked : Prev::kOpen;
            }
            if (prev == Prev::kOpen) scan_.push_back(ScanRow{depth + 1, row.start, row.end});
        }
    }
}

// Rebuilds the blocked cells when the standing trees changed, and drops the cached sights whose box holds a cell that
// changed.
void Vision::update_blocked(const World& world, bool trees_block_sight) {
    scanned_trees_.clear();
    if (trees_block_sight) {
        world.each<components::Position, components::Tree, components::Obstacle>(
            [&](Entity e, const components::Position& position, const components::Tree& tree,
                const components::Obstacle&) {
                scanned_trees_.push_back(TreeStamp{e, position.value.x, position.value.y, tree.radius});
            });
    }
    if (blocked_valid_ && scanned_trees_ == trees_) return;  // nothing that blocks sight changed
    trees_.swap(scanned_trees_);
    blocked_.swap(previous_blocked_);
    std::fill(blocked_.begin(), blocked_.end(), std::uint8_t{0});
    std::fill(tile_blocked_.begin(), tile_blocked_.end(), 0u);
    blocked_count_ = 0;
    rasterize_trees();
    const bool compare = blocked_valid_;  // previous_blocked_ belongs to this grid
    blocked_valid_ = true;
    if (!compare) {
        sights_.clear();
        return;
    }
    if (sights_.empty() || blocked_ == previous_blocked_) return;

    std::fill(tile_changed_.begin(), tile_changed_.end(), 0u);
    const auto w = static_cast<std::size_t>(width_);
    for (std::size_t i = 0; i < blocked_.size(); ++i) {
        if (blocked_[i] == previous_blocked_[i]) continue;
        const auto x = static_cast<std::int32_t>(i % w);
        const auto y = static_cast<std::int32_t>(i / w);
        tile_changed_[static_cast<std::size_t>(y >> kTileShift) * static_cast<std::size_t>(tiles_x_) +
                      static_cast<std::size_t>(x >> kTileShift)] = 1u;
    }
    for (auto it = sights_.begin(); it != sights_.end();) {
        const Sight& s = it->second;
        it = any_tile(tile_changed_, s.x0, s.y0, s.x1, s.y1) ? sights_.erase(it) : std::next(it);
    }
}

// Samples the nav map's terrain levels at the vision cells' centers when the map (or the grid) changed; every cached
// sight was cast for the old terrain, so they all go.
void Vision::update_levels(const nav::NavMap& map, bool high_ground_blocks_sight) {
    const bool use = high_ground_blocks_sight && map.has_levels();
    const std::uint64_t hash = use ? map.hash() : 0;
    if (levels_valid_ && use == !levels_.empty() && hash == levels_map_hash_) return;
    levels_valid_ = true;
    levels_map_hash_ = hash;
    sights_.clear();
    levels_.clear();
    tile_max_level_.clear();
    if (!use) return;
    levels_.assign(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_), std::uint8_t{0});
    tile_max_level_.assign(static_cast<std::size_t>(tiles_x_) * static_cast<std::size_t>(tiles_y_), std::uint8_t{0});
    std::size_t i = 0;
    for (std::int32_t y = 0; y < height_; ++y) {
        const Scalar py = origin_y_ + (static_cast<Scalar>(y) + 0.5) * cell_size_;
        std::uint8_t* tile_row =
            tile_max_level_.data() + static_cast<std::size_t>(y >> kTileShift) * static_cast<std::size_t>(tiles_x_);
        for (std::int32_t x = 0; x < width_; ++x, ++i) {
            const Scalar px = origin_x_ + (static_cast<Scalar>(x) + 0.5) * cell_size_;
            const std::uint8_t l = map.level_at(core::math::Vec3{px, py, 0.0});
            levels_[i] = l;
            std::uint8_t& tile = tile_row[x >> kTileShift];
            tile = std::max(tile, l);
        }
    }
}

// Terrain level of a vision cell; 0 outside the grid and while the terrain does not block.
std::uint8_t Vision::cell_level(std::int32_t x, std::int32_t y) const noexcept {
    if (levels_.empty() || x < 0 || y < 0 || x >= width_ || y >= height_) return 0;
    return levels_[static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x)];
}

// Whether a tile overlapping the grid box holds terrain above `level` (by whole tiles, like any_tile).
bool Vision::higher_in(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1,
                       std::uint8_t level) const noexcept {
    if (tile_max_level_.empty() || x0 > x1 || y0 > y1) return false;
    const auto tiles_x = static_cast<std::size_t>(tiles_x_);
    for (std::int32_t ty = y0 >> kTileShift; ty <= y1 >> kTileShift; ++ty) {
        for (std::int32_t tx = x0 >> kTileShift; tx <= x1 >> kTileShift; ++tx) {
            if (tile_max_level_[static_cast<std::size_t>(ty) * tiles_x + static_cast<std::size_t>(tx)] > level) return true;
        }
    }
    return false;
}

// Every standing tree blocks the cells whose centers lie within its radius, and always the cell of its center.
void Vision::rasterize_trees() {
    const Scalar max_x = static_cast<Scalar>(width_ - 1);
    const Scalar max_y = static_cast<Scalar>(height_ - 1);
    for (const TreeStamp& tree : trees_) {
        const Scalar fx = std::floor((tree.x - origin_x_) / cell_size_);
        const Scalar fy = std::floor((tree.y - origin_y_) / cell_size_);
        if (fx >= 0.0 && fy >= 0.0 && fx <= max_x && fy <= max_y) {
            block_cell(static_cast<std::int32_t>(fx), static_cast<std::int32_t>(fy));
        }
        const Scalar r = tree.radius;
        const Scalar x0 = std::max(std::floor((tree.x - r - origin_x_) / cell_size_), 0.0);
        const Scalar x1 = std::min(std::floor((tree.x + r - origin_x_) / cell_size_), max_x);
        const Scalar y0 = std::max(std::floor((tree.y - r - origin_y_) / cell_size_), 0.0);
        const Scalar y1 = std::min(std::floor((tree.y + r - origin_y_) / cell_size_), max_y);
        if (!(x0 <= x1 && y0 <= y1)) continue;
        const Scalar r2 = r * r;
        for (auto y = static_cast<std::int32_t>(y0); y <= static_cast<std::int32_t>(y1); ++y) {
            const Scalar dy = origin_y_ + (static_cast<Scalar>(y) + 0.5) * cell_size_ - tree.y;
            for (auto x = static_cast<std::int32_t>(x0); x <= static_cast<std::int32_t>(x1); ++x) {
                const Scalar dx = origin_x_ + (static_cast<Scalar>(x) + 0.5) * cell_size_ - tree.x;
                if (dx * dx + dy * dy <= r2) block_cell(x, y);
            }
        }
    }
}

void Vision::block_cell(std::int32_t x, std::int32_t y) {
    const auto w = static_cast<std::size_t>(width_);
    std::uint8_t& cell = blocked_[static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)];
    if (cell != 0) return;
    cell = 1;
    ++tile_blocked_[static_cast<std::size_t>(y >> kTileShift) * static_cast<std::size_t>(tiles_x_) +
                    static_cast<std::size_t>(x >> kTileShift)];
    ++blocked_count_;
}

// Whether a tile overlapping the grid box [x0, x1] x [y0, y1] (inclusive, inside the grid) is non-zero in `tiles`.
// Works by whole tiles: may answer true for a cell just outside the box, never false for one inside it.
bool Vision::any_tile(const std::vector<std::uint32_t>& tiles, std::int32_t x0, std::int32_t y0, std::int32_t x1,
                      std::int32_t y1) const noexcept {
    if (x0 > x1 || y0 > y1) return false;
    const auto tiles_x = static_cast<std::size_t>(tiles_x_);
    for (std::int32_t ty = y0 >> kTileShift; ty <= y1 >> kTileShift; ++ty) {
        for (std::int32_t tx = x0 >> kTileShift; tx <= x1 >> kTileShift; ++tx) {
            if (tiles[static_cast<std::size_t>(ty) * tiles_x + static_cast<std::size_t>(tx)] != 0) return true;
        }
    }
    return false;
}

}  // namespace thalassa::sim
