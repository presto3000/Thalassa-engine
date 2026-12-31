#include "thalassa/sim/map_def.hpp"

#include <cmath>
#include <map>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/footprint.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/nav/nav_map.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/systems/lane_waves.hpp"

namespace thalassa::sim {

using core::Scalar;
using core::ecs::Entity;
using core::math::Vec3;

namespace {

constexpr std::uint32_t kMapMagic = 0x434D4854u;  // "THMC"
constexpr std::uint32_t kMapFormat = 3;  // v2: resource fields (the Rts rule set); v3: rune spots
constexpr std::uint64_t kMaxEntries = 1u << 20;  // per table; the Dota map has ~1500 trees
constexpr Scalar kMaxTreeRadius = 10.0;          // Command::SpawnTree's limit
constexpr Scalar kMaxCampRadius = 50.0;          // Command::SpawnCamp's limit

void write_vec(core::serialization::ByteWriter& w, const Vec3& v) {
    w.write_pod(v.x);
    w.write_pod(v.y);
    w.write_pod(v.z);
}

Vec3 read_vec(core::serialization::SafeByteReader& r) {
    const auto x = r.read_pod<Scalar>();
    const auto y = r.read_pod<Scalar>();
    const auto z = r.read_pod<Scalar>();
    return Vec3{x, y, z};
}

bool finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

bool fail(std::string* error, std::string message) {
    if (error != nullptr) *error = std::move(message);
    return false;
}

// Reads a table's count and checks that many entries of at least `min_bytes` can be there.
bool read_count(core::serialization::SafeByteReader& r, std::size_t min_bytes, std::uint64_t& count) {
    count = r.read_pod<std::uint64_t>();
    return count <= kMaxEntries && r.fits(count, min_bytes);
}

}  // namespace

const Vec3* hero_start(const MapDef& map, std::int32_t team) {
    for (const MapHeroStart& start : map.hero_starts) {
        if (start.team == team) return &start.position;
    }
    return nullptr;
}

std::vector<std::byte> serialize_map(const MapDef& map) {
    core::serialization::ByteWriter w;
    w.write_u32(kMapMagic);
    w.write_u32(kMapFormat);
    w.write_pod(map.tree_radius);
    w.write_u64(map.trees.size());
    for (const Vec3& tree : map.trees) write_vec(w, tree);
    w.write_u64(map.units.size());
    for (const MapUnit& unit : map.units) {
        w.write_u32(unit.unit_def);
        w.write_pod(unit.team);
        write_vec(w, unit.position);
        w.write_u32(unit.protected_while_all_stand ? 1u : 0u);
        w.write_u64(unit.protected_by.size());
        for (const std::uint32_t index : unit.protected_by) w.write_u32(index);
    }
    w.write_u64(map.shops.size());
    for (const MapShop& shop : map.shops) {
        write_vec(w, shop.position);
        w.write_u32(shop.kinds);
        w.write_pod(shop.team);
        w.write_pod(shop.radius);
    }
    w.write_u64(map.camps.size());
    for (const MapCamp& camp : map.camps) {
        w.write_u32(camp.camp_def);
        write_vec(w, camp.position);
        w.write_pod(camp.radius);
    }
    w.write_u64(map.lanes.size());
    for (const MapLane& lane : map.lanes) {
        w.write_pod(lane.team);
        w.write_u32(lane.wave_def);
        w.write_u64(lane.points.size());
        for (const Vec3& point : lane.points) write_vec(w, point);
    }
    w.write_u64(map.hero_starts.size());
    for (const MapHeroStart& start : map.hero_starts) {
        w.write_pod(start.team);
        write_vec(w, start.position);
    }
    w.write_u64(map.resources.size());
    for (const MapResource& field : map.resources) {
        write_vec(w, field.position);
        w.write_u32(field.kind);
        w.write_u32(field.amount);
        w.write_pod(field.half_x);
        w.write_pod(field.half_y);
    }
    w.write_u64(map.rune_spots.size());
    for (const MapRuneSpot& spot : map.rune_spots) {
        write_vec(w, spot.position);
        w.write_u32(spot.kind);
    }
    return w.bytes();
}

std::optional<MapDef> deserialize_map(std::span<const std::byte> bytes) {
    core::serialization::SafeByteReader r(bytes);
    if (r.read_pod<std::uint32_t>() != kMapMagic || r.read_pod<std::uint32_t>() != kMapFormat) return std::nullopt;
    constexpr std::size_t kVec = 3 * sizeof(Scalar);
    MapDef map;
    map.tree_radius = r.read_pod<Scalar>();
    std::uint64_t count = 0;

    if (!read_count(r, kVec, count)) return std::nullopt;
    map.trees.reserve(count);
    for (std::uint64_t i = 0; i < count; ++i) map.trees.push_back(read_vec(r));

    if (!read_count(r, 4 + 4 + kVec + 4 + 8, count)) return std::nullopt;
    map.units.resize(count);
    for (MapUnit& unit : map.units) {
        unit.unit_def = r.read_pod<std::uint32_t>();
        unit.team = r.read_pod<std::int32_t>();
        unit.position = read_vec(r);
        const auto rule = r.read_pod<std::uint32_t>();
        if (rule > 1) return std::nullopt;
        unit.protected_while_all_stand = rule == 1;
        std::uint64_t protectors = 0;
        if (!read_count(r, 4, protectors)) return std::nullopt;
        unit.protected_by.resize(protectors);
        for (std::uint32_t& index : unit.protected_by) index = r.read_pod<std::uint32_t>();
    }

    if (!read_count(r, kVec + 4 + 4 + sizeof(Scalar), count)) return std::nullopt;
    map.shops.resize(count);
    for (MapShop& shop : map.shops) {
        shop.position = read_vec(r);
        shop.kinds = r.read_pod<std::uint32_t>();
        shop.team = r.read_pod<std::int32_t>();
        shop.radius = r.read_pod<Scalar>();
    }

    if (!read_count(r, 4 + kVec + sizeof(Scalar), count)) return std::nullopt;
    map.camps.resize(count);
    for (MapCamp& camp : map.camps) {
        camp.camp_def = r.read_pod<std::uint32_t>();
        camp.position = read_vec(r);
        camp.radius = r.read_pod<Scalar>();
    }

    if (!read_count(r, 4 + 4 + 8, count)) return std::nullopt;
    map.lanes.resize(count);
    for (MapLane& lane : map.lanes) {
        lane.team = r.read_pod<std::int32_t>();
        lane.wave_def = r.read_pod<std::uint32_t>();
        std::uint64_t points = 0;
        if (!read_count(r, kVec, points)) return std::nullopt;
        lane.points.reserve(points);
        for (std::uint64_t i = 0; i < points; ++i) lane.points.push_back(read_vec(r));
    }

    if (!read_count(r, 4 + kVec, count)) return std::nullopt;
    map.hero_starts.resize(count);
    for (MapHeroStart& start : map.hero_starts) {
        start.team = r.read_pod<std::int32_t>();
        start.position = read_vec(r);
    }

    if (!read_count(r, kVec + 4 + 4 + 2 * sizeof(Scalar), count)) return std::nullopt;
    map.resources.resize(count);
    for (MapResource& field : map.resources) {
        field.position = read_vec(r);
        field.kind = r.read_pod<std::uint32_t>();
        field.amount = r.read_pod<std::uint32_t>();
        field.half_x = r.read_pod<Scalar>();
        field.half_y = r.read_pod<Scalar>();
    }

    if (!read_count(r, kVec + 4, count)) return std::nullopt;
    map.rune_spots.resize(count);
    for (MapRuneSpot& spot : map.rune_spots) {
        spot.position = read_vec(r);
        spot.kind = r.read_pod<std::uint32_t>();
    }
    if (!r.good() || !r.at_end()) return std::nullopt;  // short, or trailing garbage
    return map;
}

std::uint64_t map_hash(const MapDef& map) { return core::serialization::fnv1a(serialize_map(map)); }

bool validate_map(const MapDef& map, const GameData& data, std::string* error) {
    if (!std::isfinite(map.tree_radius) || !(map.tree_radius > 0.0) || map.tree_radius > kMaxTreeRadius) {
        return fail(error, "tree radius out of (0, 10] m");
    }
    for (std::size_t i = 0; i < map.trees.size(); ++i) {
        if (!finite(map.trees[i])) return fail(error, "tree " + std::to_string(i) + ": position not finite");
    }
    for (std::size_t i = 0; i < map.units.size(); ++i) {
        const MapUnit& unit = map.units[i];
        const std::string name = "unit " + std::to_string(i);
        if (!finite(unit.position)) return fail(error, name + ": position not finite");
        if (data.unit(unit.unit_def) == nullptr) return fail(error, name + ": unknown UnitDef " + std::to_string(unit.unit_def));
        for (const std::uint32_t protector : unit.protected_by) {
            if (protector >= map.units.size() || protector == i) {
                return fail(error, name + ": protected by unit " + std::to_string(protector) + ", not another unit of the map");
            }
        }
    }
    for (std::size_t i = 0; i < map.shops.size(); ++i) {
        const MapShop& shop = map.shops[i];
        const std::string name = "shop " + std::to_string(i);
        if (!finite(shop.position)) return fail(error, name + ": position not finite");
        if (shop.kinds == 0 || (shop.kinds & ~kShopAll) != 0) return fail(error, name + ": unknown shop kinds");
        if (!std::isfinite(shop.radius) || !(shop.radius > 0.0)) return fail(error, name + ": radius not positive");
        if (shop.team < -1) return fail(error, name + ": team below -1");
    }
    for (std::size_t i = 0; i < map.camps.size(); ++i) {
        const MapCamp& camp = map.camps[i];
        const std::string name = "camp " + std::to_string(i);
        if (!finite(camp.position)) return fail(error, name + ": position not finite");
        if (data.camp(camp.camp_def) == nullptr) return fail(error, name + ": unknown CampDef " + std::to_string(camp.camp_def));
        if (!std::isfinite(camp.radius) || !(camp.radius > 0.0) || camp.radius > kMaxCampRadius) {
            return fail(error, name + ": radius out of (0, 50] m");
        }
    }
    for (std::size_t i = 0; i < map.lanes.size(); ++i) {
        const MapLane& lane = map.lanes[i];
        const std::string name = "lane " + std::to_string(i);
        if (lane.team < 0) return fail(error, name + ": negative team");
        if (data.wave(lane.wave_def) == nullptr) return fail(error, name + ": unknown WaveDef " + std::to_string(lane.wave_def));
        if (lane.points.size() < 2 || lane.points.size() > components::kMaxLanePoints) {
            return fail(error, name + ": needs 2.." + std::to_string(components::kMaxLanePoints) + " points");
        }
        for (const Vec3& point : lane.points) {
            if (!finite(point)) return fail(error, name + ": point not finite");
        }
    }
    for (std::size_t i = 0; i < map.hero_starts.size(); ++i) {
        const MapHeroStart& start = map.hero_starts[i];
        if (start.team < 0 || !finite(start.position)) {
            return fail(error, "hero start " + std::to_string(i) + ": negative team or position not finite");
        }
    }
    for (std::size_t i = 0; i < map.resources.size(); ++i) {
        const MapResource& field = map.resources[i];
        const std::string name = "resource field " + std::to_string(i);
        if (!finite(field.position)) return fail(error, name + ": position not finite");
        if (field.kind >= components::kResourceKinds) return fail(error, name + ": unknown resource kind");
        if (field.amount == 0 || field.amount >= Command::kMaxResourceAmount) return fail(error, name + ": amount out of range");
        if (!std::isfinite(field.half_x) || !std::isfinite(field.half_y) || !(field.half_x > 0.0) || field.half_y < 0.0 ||
            field.half_x > kMaxFootprintHalf || field.half_y > kMaxFootprintHalf) {
            return fail(error, name + ": footprint out of (0, " + std::to_string(kMaxFootprintHalf) + "] m");
        }
    }
    for (std::size_t i = 0; i < map.rune_spots.size(); ++i) {
        const MapRuneSpot& spot = map.rune_spots[i];
        const std::string name = "rune spot " + std::to_string(i);
        if (!finite(spot.position)) return fail(error, name + ": position not finite");
        if (spot.kind == 0 || spot.kind > kRuneSpotKinds) return fail(error, name + ": unknown kind");
    }
    return true;
}

std::uint32_t MapSpawnResult::created() const noexcept {
    std::uint32_t n = trees;
    for (const auto* list : {&units, &shops, &camps, &lanes, &resources, &rune_spots}) {
        for (const Entity e : *list) n += e.is_valid() ? 1u : 0u;
    }
    return n;
}

MapSpawnResult spawn_map(const MapDef& map, const SimWorld& world, const MapSubmit& submit) {
    const auto first = [&submit](const Command& command) {
        const std::vector<Entity> made = submit(command);
        return made.empty() ? Entity{} : made.front();
    };
    MapSpawnResult result;
    for (const Vec3& tree : map.trees) {
        result.trees += first(Command::spawn_tree(tree, map.tree_radius)).is_valid() ? 1u : 0u;
    }
    const GameData& data = *world.game_data();
    result.units.reserve(map.units.size());
    for (const MapUnit& unit : map.units) {
        // An unknown def would fall back to a legacy explicit-stats spawn (Command::SpawnUnit): skip it instead.
        // Map units belong to a team, not to a player: player 0, like lane creeps.
        result.units.push_back(data.unit(unit.unit_def) == nullptr
                                   ? Entity{}
                                   : first(Command::spawn_from_def(unit.unit_def, unit.position, core::PlayerId{}, unit.team)));
    }
    for (std::size_t i = 0; i < map.units.size(); ++i) {
        const MapUnit& unit = map.units[i];
        for (const std::uint32_t protector : unit.protected_by) {
            if (!result.units[i].is_valid() || protector >= result.units.size() || !result.units[protector].is_valid()) continue;
            (void)submit(Command::protect_building(result.units[i], result.units[protector],
                                                   unit.protected_while_all_stand ? components::Building::kWhileAllAlive
                                                                                  : components::Building::kWhileAnyAlive));
            ++result.protections;
        }
    }
    result.shops.reserve(map.shops.size());
    for (const MapShop& shop : map.shops) {
        result.shops.push_back(first(Command::spawn_shop(shop.position, shop.kinds, shop.radius, shop.team)));
    }
    result.camps.reserve(map.camps.size());
    for (const MapCamp& camp : map.camps) {
        result.camps.push_back(first(Command::spawn_camp(camp.camp_def, camp.position, camp.radius)));
    }
    result.lanes.reserve(map.lanes.size());
    std::map<std::int32_t, std::uint32_t> lanes_of_team;
    for (const MapLane& lane : map.lanes) {
        if (lane.team < 0 || lane.points.empty()) {
            result.lanes.emplace_back();
            continue;
        }
        const std::uint32_t number = lanes_of_team[lane.team]++;
        for (const Vec3& point : lane.points) (void)submit(Command::add_lane_point(lane.team, number, lane.wave_def, point));
        result.lanes.push_back(find_lane(world.world(), lane.team, number));
    }
    result.resources.reserve(map.resources.size());
    for (const MapResource& field : map.resources) {
        result.resources.push_back(
            first(Command::spawn_resource(field.position, field.half_x, field.half_y, field.kind, field.amount)));
    }
    result.rune_spots.reserve(map.rune_spots.size());
    for (const MapRuneSpot& spot : map.rune_spots) {
        result.rune_spots.push_back(first(Command::spawn_rune_spot(spot.kind, spot.position)));
    }
    return result;
}

std::vector<Command> map_setup_commands(const MapDef& map, std::shared_ptr<const GameData> data,
                                        std::shared_ptr<const nav::NavMap> nav_map) {
    SimWorld scratch(0);
    scratch.set_game_data(std::move(data));
    if (nav_map != nullptr) scratch.set_nav_map(std::move(nav_map));
    std::vector<Command> commands;
    (void)spawn_map(map, scratch, [&scratch, &commands](const Command& command) {
        commands.push_back(command);
        return scratch.submit(command);
    });
    return commands;
}

}  // namespace thalassa::sim
