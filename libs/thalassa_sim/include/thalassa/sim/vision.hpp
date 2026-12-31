#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/game_data.hpp"

// Vision / fog of war, steps F1a and F1c (see docs/fog_of_war.md).
//
// Every team sees what its units and buildings see: each entity with a Position and a Team lights the cells of a
// per-team grid within its vision range (UnitDef::vision_day / vision_night; VisionRules defaults for entities
// without a UnitDef), measured between cell centers: a source counts as standing at the center of its cell, so the
// edge is accurate to half a cell (0.25 m by default). Teammates share vision. Day and night alternate on a fixed
// cycle (VisionRules), counted in ticks from the start of the match.
//
// Line of sight (F1c, Dota rules): standing trees block the sight of ground units (VisionRules::trees_block_sight).
// A tree occupies the vision cells whose centers lie within its footprint radius (at least the cell of its center);
// those cells are seen themselves, the cells behind them are not. Flying units (components::Flying) see over trees.
// The shadows come from symmetric shadowcasting on exact integer slopes (A. Ford's algorithm): if one cell center
// sees another, the other sees it back, so two units on either side of a tree line either both see each other or
// neither does. A source whose disc holds no blocked cell skips the shadowcasting.
//
// High ground (F1c-2, Dota rules; VisionRules::high_ground_blocks_sight): the nav map's terrain levels, sampled at
// each vision cell's center. A ground unit stands on the level of its vision cell and does not see cells of a higher
// level: they are neither lit nor seen through, so a unit on the low ground sees nothing of the high ground (and
// nothing behind a plateau), while a unit on the high ground sees down. This is deliberately not symmetric. Trees
// block at every level; flying units ignore both trees and terrain.
//
// DERIVED, like components::Stats: the grids are a pure function of the saved state (positions, teams, unit defs,
// tick count), so they are never serialized or hashed. SimWorld rebuilds them at the end of every tick and
// load_world() rebuilds them after a snapshot is loaded, so the next tick's commands (and anything submitted between
// ticks) see the same vision on the server, every client and every replay.
//
// The grid covers the nav map's area (cells of VisionRules::cell_size, independent of the nav cell size). Vision is
// INACTIVE (everything visible to everyone, the behavior before F1a) when the match has no nav map or
// VisionRules::enabled is false.
//
// Rules that read it (F1b, all through can_see below, all seeing the end-of-previous-tick grids): AttackTarget and
// unit-target CastAbility are refused for targets the team does not see; auto-attack picks only visible enemies and
// a windup is cancelled when its target disappears; a chased target that disappears turns the order into a walk to
// where it was last seen (chase.hpp). Projectiles already in flight are not affected.
namespace thalassa::sim {

namespace nav {
class NavMap;
}

// Night at `tick` (ticks since the match start, `dt` seconds each)? Day comes first: [0, day) is day,
// [day, day + night) is night, then the cycle repeats. A cycle without night is always day.
[[nodiscard]] bool is_night(const VisionRules& rules, std::uint64_t tick, core::Scalar dt) noexcept;

// How far `entity` sees: its UnitDef's day / night range, or the VisionRules defaults (buildings from templates,
// units spawned with explicit stats).
[[nodiscard]] core::Scalar vision_range(const core::ecs::World& world, const GameData& data, core::ecs::Entity entity,
                                        bool night) noexcept;

// Read-only view of one team's grid (for presentation: minimap, fog overlay). cells[y * width + x] != 0 means cell
// (x, y) is visible; cell (x, y) covers world XY [origin + x * cell_size, origin + (x + 1) * cell_size).
struct VisionGridView {
    core::Scalar origin_x = 0.0;
    core::Scalar origin_y = 0.0;
    core::Scalar cell_size = 0.0;
    std::int32_t width = 0;
    std::int32_t height = 0;
    std::span<const std::uint8_t> cells;
};

class Vision;

// Does `viewer` see `target` (through the viewer's Team)? With no vision (null) or inactive vision: whenever the target
// is alive. Under an active fog a viewer without a Team sees nothing.
[[nodiscard]] bool can_see(const core::ecs::World& world, const Vision* vision, core::ecs::Entity viewer,
                           core::ecs::Entity target);

class Vision {
public:
    static constexpr std::int32_t kMaxDimension = 4096;  // cells per side

    // Recomputes every team's grid from `world` at match tick `tick`. `map` gives the covered area; null (or
    // VisionRules::enabled false) makes vision inactive.
    void rebuild(const core::ecs::World& world, const GameData& data, const nav::NavMap* map, std::uint64_t tick,
                 core::Scalar dt);

    // False: no fog of war in this match, every query below answers "visible".
    [[nodiscard]] bool active() const noexcept { return active_; }
    // Whether the last rebuild ran at night (meaningful even when inactive).
    [[nodiscard]] bool night() const noexcept { return night_; }

    // Is the world point `p` (Z ignored) visible to `team`? Points outside the grid and teams without any vision
    // source are not.
    [[nodiscard]] bool point_visible(std::int32_t team, const core::math::Vec3& p) const noexcept;
    // Does `team` see `entity`? Always for its own entities (same Team); otherwise when the entity's Position lies in
    // a visible cell. Dead entities and entities without a Position (player wallets) are not seen by other teams.
    [[nodiscard]] bool entity_visible(const core::ecs::World& world, std::int32_t team, core::ecs::Entity entity) const;

    // The team's grid; nullopt when vision is inactive or the team had no vision source at the last rebuild.
    [[nodiscard]] std::optional<VisionGridView> grid(std::int32_t team) const noexcept;
    // Teams that have a grid, ascending.
    [[nodiscard]] std::vector<std::int32_t> teams() const;

private:
    struct TeamGrid {
        std::int32_t team = 0;
        bool used = false;  // had a vision source at the last rebuild (otherwise it answers like a missing team)
        std::vector<std::uint8_t> cells;
    };
    [[nodiscard]] const TeamGrid* find(std::int32_t team) const noexcept;
    TeamGrid& find_or_add(std::int32_t team);
    // Line of sight (F1c). What a source sees past blocked cells, as a bitmap of its disc's box; cached per source
    // cell and range, because most sources stand in the same cell as at the last rebuild (towers, buildings, fighting
    // units; a walking unit changes cell every ~10 ticks). An entry depends only on the blocked cells in its box, so
    // it is dropped when a blocked cell in that box changes (a tree cut or grown back) and when a rebuild does not
    // use it. The source's terrain level is a function of its cell, and every entry is dropped when the terrain
    // changes, so the key needs no level. The cache never changes a result: a hit equals casting again.
    struct SightKey {
        std::int32_t cx = 0;
        std::int32_t cy = 0;
        core::Scalar range_cells = 0.0;
        friend bool operator<(const SightKey& a, const SightKey& b) noexcept {
            if (a.cx != b.cx) return a.cx < b.cx;
            if (a.cy != b.cy) return a.cy < b.cy;
            return a.range_cells < b.range_cells;
        }
    };
    struct Sight {
        std::int32_t x0 = 0;  // the disc's box clipped to the grid, inclusive
        std::int32_t y0 = 0;
        std::int32_t x1 = 0;
        std::int32_t y1 = 0;
        std::uint64_t used = 0;  // the rebuild that last used it
        std::vector<std::uint8_t> lit;  // (x1 - x0 + 1) x (y1 - y0 + 1) cells, row by row: 1 = seen
    };
    // Shadowcasting: a row of one quadrant at `depth` cells from the source between two slopes (col / depth),
    // kept as exact fractions (den > 0).
    struct Slope {
        std::int64_t num = 0;
        std::int64_t den = 1;
    };
    struct ScanRow {
        std::int64_t depth = 0;
        Slope start;
        Slope end;
    };
    // A standing tree as it was rasterized into the blocked cells.
    struct TreeStamp {
        core::ecs::Entity entity;
        core::Scalar x = 0.0;
        core::Scalar y = 0.0;
        core::Scalar radius = 0.0;
        bool operator==(const TreeStamp&) const = default;
    };
    static constexpr std::int32_t kTileShift = 4;  // blocked cells are counted per 16 x 16 cell tile

    [[nodiscard]] const std::vector<std::int32_t>& disc(core::Scalar range_cells);
    void stamp(TeamGrid& grid, const core::math::Vec3& center, core::Scalar range, bool line_of_sight);
    void fill_disc(TeamGrid& grid, std::int32_t cx, std::int32_t cy, const std::vector<std::int32_t>& half) const;
    [[nodiscard]] const Sight& sight(std::int32_t cx, std::int32_t cy, core::Scalar range_cells,
                                     const std::vector<std::int32_t>& half);
    void shadowcast(Sight& out, std::int32_t cx, std::int32_t cy, const std::vector<std::int32_t>& half);
    void update_blocked(const core::ecs::World& world, bool trees_block_sight);
    void update_levels(const nav::NavMap& map, bool high_ground_blocks_sight);
    [[nodiscard]] std::uint8_t cell_level(std::int32_t x, std::int32_t y) const noexcept;
    [[nodiscard]] bool higher_in(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1,
                                 std::uint8_t level) const noexcept;
    void rasterize_trees();
    void block_cell(std::int32_t x, std::int32_t y);
    [[nodiscard]] bool any_tile(const std::vector<std::uint32_t>& tiles, std::int32_t x0, std::int32_t y0,
                                std::int32_t x1, std::int32_t y1) const noexcept;

    bool active_ = false;
    bool night_ = false;
    core::Scalar origin_x_ = 0.0;
    core::Scalar origin_y_ = 0.0;
    core::Scalar cell_size_ = 1.0;
    std::int32_t width_ = 0;
    std::int32_t height_ = 0;
    // Sorted by team. Grids are kept across rebuilds so their memory is reused.
    std::vector<TeamGrid> grids_;
    // Disc shapes per range in cells (a handful: one per distinct vision range); cleared with the grids.
    std::map<core::Scalar, std::vector<std::int32_t>> discs_;
    // Cells that block ground sight (standing trees) and the ones before their last change; per-tile counts of
    // blocked cells let a source far from every tree skip the line of sight. All zero while nothing blocks. They are
    // rasterized again only when the list of standing trees changes (a cut or a regrowth), compared exactly.
    std::vector<TreeStamp> trees_;
    std::vector<TreeStamp> scanned_trees_;  // scratch: the standing trees of this rebuild
    bool blocked_valid_ = false;            // blocked_ was made from trees_ for the current grid
    std::vector<std::uint8_t> blocked_;
    std::vector<std::uint8_t> previous_blocked_;
    std::vector<std::uint32_t> tile_blocked_;
    std::vector<std::uint32_t> tile_changed_;  // scratch: tiles whose blocked cells changed since the last rebuild
    std::int32_t tiles_x_ = 0;
    std::int32_t tiles_y_ = 0;
    std::uint32_t blocked_count_ = 0;
    // Terrain level per vision cell and the highest level per tile; empty while the terrain does not block (a flat nav
    // map or VisionRules::high_ground_blocks_sight false). Sampled again only when the nav map (its hash) or the
    // grid changes.
    std::vector<std::uint8_t> levels_;
    std::vector<std::uint8_t> tile_max_level_;
    bool levels_valid_ = false;  // levels_ was made for the current grid from the map with levels_map_hash_
    std::uint64_t levels_map_hash_ = 0;
    std::map<SightKey, Sight> sights_;
    std::uint64_t rebuilds_ = 0;
    std::vector<ScanRow> scan_;  // shadowcasting work list, reused
};

}  // namespace thalassa::sim
