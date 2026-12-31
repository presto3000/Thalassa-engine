#include "thalassa/sim/nav/nav_map.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "thalassa/core/assert.hpp"

namespace thalassa::sim::nav {

namespace {
constexpr std::uint32_t kMapMagic = 0x4D4E4854;  // "THNM"
// v2: terrain levels (a u64 count, 0 or one byte per base cell, before the grid). v1 (no levels) is still read.
constexpr std::uint32_t kMapVersion = 2;
constexpr std::uint32_t kFlatMapVersion = 1;

void fnv_byte(std::uint64_t& h, std::uint64_t byte) noexcept {
    h ^= byte & 0xFFu;
    h *= 1099511628211ULL;
}
}  // namespace

std::shared_ptr<const NavMap> NavMap::create(NavGrid base, std::vector<core::Scalar> class_radii,
                                             std::vector<std::uint8_t> levels) {
    THALASSA_ASSERT_MSG(levels.empty() || levels.size() == base.cell_count(),
                        "NavMap::create: one terrain level per base cell, or none");
    if (std::all_of(levels.begin(), levels.end(), [](std::uint8_t l) { return l == 0; })) levels.clear();
    class_radii.erase(std::remove_if(class_radii.begin(), class_radii.end(),
                                     [](core::Scalar r) { return !std::isfinite(r) || !(r > 0.0); }),
                      class_radii.end());
    std::sort(class_radii.begin(), class_radii.end());
    class_radii.erase(std::unique(class_radii.begin(), class_radii.end()), class_radii.end());
    if (class_radii.size() > kMaxClasses - 1) class_radii.resize(kMaxClasses - 1);

    std::shared_ptr<NavMap> map(new NavMap());
    map->radii_.push_back(0.0);
    map->grids_.push_back(std::move(base));
    map->levels_ = std::move(levels);
    for (const core::Scalar r : class_radii) {
        map->radii_.push_back(r);
        map->grids_.push_back(map->grids_[0].inflated(r));
    }

    std::uint64_t h = map->grids_[0].hash();
    for (const core::Scalar r : map->radii_) {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &r, sizeof(bits));
        for (int i = 0; i < 8; ++i) fnv_byte(h, bits >> (8 * i));
    }
    if (!map->levels_.empty()) {  // a flat map keeps the hash it had before terrain levels existed
        fnv_byte(h, 'L');
        for (const std::uint8_t l : map->levels_) fnv_byte(h, l);
    }
    map->hash_ = h;
    return map;
}

std::size_t NavMap::class_for_radius(core::Scalar radius) const noexcept {
    if (!(radius > 0.0)) return 0;  // also catches NaN
    for (std::size_t i = 1; i < radii_.size(); ++i) {
        if (radii_[i] >= radius) return i;
    }
    return radii_.size() - 1;
}

std::uint8_t NavMap::level_at(const core::math::Vec3& p) const noexcept {
    if (levels_.empty()) return 0;
    const std::optional<Cell> c = base().to_cell(p);
    return c ? levels_[base().index_of(*c)] : std::uint8_t{0};
}

std::vector<std::byte> NavMap::serialize() const {
    std::vector<std::byte> out;
    auto put = [&out](const void* data, std::size_t n) {
        const auto* p = static_cast<const std::byte*>(data);
        out.insert(out.end(), p, p + n);
    };
    const std::uint32_t magic = kMapMagic, version = kMapVersion;
    const auto extra = static_cast<std::uint32_t>(radii_.size() - 1);
    put(&magic, 4);
    put(&version, 4);
    put(&extra, 4);
    for (std::size_t i = 1; i < radii_.size(); ++i) put(&radii_[i], sizeof(core::Scalar));
    const auto level_count = static_cast<std::uint64_t>(levels_.size());
    put(&level_count, 8);
    if (!levels_.empty()) put(levels_.data(), levels_.size());
    const auto grid = grids_[0].serialize();
    out.insert(out.end(), grid.begin(), grid.end());
    return out;
}

std::shared_ptr<const NavMap> NavMap::deserialize(std::span<const std::byte> bytes) {
    std::uint32_t magic = 0, version = 0, extra = 0;
    if (bytes.size() < 12) return nullptr;
    std::memcpy(&magic, bytes.data(), 4);
    std::memcpy(&version, bytes.data() + 4, 4);
    std::memcpy(&extra, bytes.data() + 8, 4);
    bytes = bytes.subspan(12);
    if (magic != kMapMagic || (version != kMapVersion && version != kFlatMapVersion) || extra > kMaxClasses - 1) {
        return nullptr;
    }
    if (bytes.size() < extra * sizeof(core::Scalar)) return nullptr;

    std::vector<core::Scalar> radii(extra);
    for (std::uint32_t i = 0; i < extra; ++i) {
        std::memcpy(&radii[i], bytes.data() + i * sizeof(core::Scalar), sizeof(core::Scalar));
        if (!std::isfinite(radii[i]) || !(radii[i] > 0.0)) return nullptr;
        if (i > 0 && !(radii[i] > radii[i - 1])) return nullptr;  // must be strictly ascending
    }
    bytes = bytes.subspan(extra * sizeof(core::Scalar));

    std::vector<std::uint8_t> levels;
    if (version == kMapVersion) {
        std::uint64_t level_count = 0;
        if (bytes.size() < 8) return nullptr;
        std::memcpy(&level_count, bytes.data(), 8);
        bytes = bytes.subspan(8);
        if (level_count > bytes.size()) return nullptr;
        const auto count = static_cast<std::size_t>(level_count);
        levels.resize(count);
        if (count != 0) std::memcpy(levels.data(), bytes.data(), count);
        bytes = bytes.subspan(count);
    }

    auto grid = NavGrid::deserialize(bytes);
    if (!grid) return nullptr;
    if (!levels.empty() && levels.size() != grid->cell_count()) return nullptr;
    return create(std::move(*grid), std::move(radii), std::move(levels));
}

}  // namespace thalassa::sim::nav
