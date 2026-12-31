// Map content and map files (docs/map_file.md): sim::MapDef, its bytes and hash, validation, spawn_map, the server's
// tick-0 setup commands, and the .tmap file that carries a map (with its nav map) to the dedicated server.
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/map_def.hpp"
#include "thalassa/sim/map_file.hpp"
#include "thalassa/sim/nav/nav_map.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/systems/lane_waves.hpp"

using namespace thalassa;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::MapDef;
using sim::SimWorld;
namespace comp = sim::components;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

// Two teams: a tier-1 / tier-2 tower and an ancient behind both (Radiant), one tower (Dire), a shop, a camp, a lane
// each and the hero starts. Lanes run north of the buildings so the waves spawn clear of their footprints.
MapDef small_map() {
    MapDef m;
    m.tree_radius = 0.6;
    m.trees = {at(5, -12), at(6.5, -12), at(-5, -14)};
    m.units = {
        {sim::kUnitTowerTier1, at(-10, 0), 0, {}, false},
        {sim::kUnitTowerTier2, at(-16, 0), 0, {0}, false},
        {sim::kUnitAncient, at(-23, 0), 0, {0, 1}, true},
        {sim::kUnitTowerTier1, at(10, 0), 1, {}, false},
    };
    m.shops = {{at(-26, 6), sim::kShopBase, 7.0, 0}};
    m.camps = {{sim::kCampWasps, at(0, -25), 3.0}};
    m.lanes = {{0, sim::kWaveLane, {at(-20, 10), at(0, 12), at(20, 10)}},
               {1, sim::kWaveLane, {at(20, 10), at(0, 12), at(-20, 10)}}};
    m.hero_starts = {{0, at(-28, 0)}, {1, at(28, 0)}};
    m.rune_spots = {{at(0, 3), sim::kRuneSpotRiver}, {at(5, 3), sim::kRuneSpotBounty}};
    return m;
}

std::shared_ptr<const sim::nav::NavMap> open_nav() {
    return sim::nav::NavMap::create(sim::nav::NavGrid(0.5, -40.0, -40.0, 160, 160), {0.5});
}

sim::MapSpawnResult spawn(SimWorld& world, const MapDef& map) {
    return sim::spawn_map(map, world, [&world](const Command& c) { return world.submit(c); });
}

// A copy of e's component (default if it has none, after a failed check).
template <typename T>
T component(const SimWorld& world, Entity e) {
    const bool has = world.world().is_alive(e) && world.world().has<T>(e);
    REQUIRE(has);
    return has ? world.world().get<T>(e) : T{};
}

comp::Building building(const SimWorld& world, Entity e) { return component<comp::Building>(world, e); }

}  // namespace

TEST_CASE("map: bytes round-trip and the hash identifies the content", "[map]") {
    const MapDef map = small_map();
    const std::vector<std::byte> bytes = sim::serialize_map(map);
    const auto copy = sim::deserialize_map(bytes);
    REQUIRE(copy.has_value());
    CHECK(sim::serialize_map(*copy) == bytes);
    CHECK(sim::map_hash(*copy) == sim::map_hash(map));
    CHECK(copy->units.size() == 4);
    CHECK(copy->units[2].protected_by == std::vector<std::uint32_t>{0, 1});
    CHECK(copy->units[2].protected_while_all_stand);
    CHECK(copy->lanes[1].points.size() == 3);
    REQUIRE(copy->rune_spots.size() == 2);
    CHECK(copy->rune_spots[1].kind == sim::kRuneSpotBounty);

    MapDef moved = map;
    moved.trees[1].x += 0.01;
    CHECK(sim::map_hash(moved) != sim::map_hash(map));
    MapDef rewaved = map;
    rewaved.lanes[0].wave_def = 502;
    CHECK(sim::map_hash(rewaved) != sim::map_hash(map));
    CHECK(sim::map_hash(MapDef{}) != sim::map_hash(map));

    const Vec3* dire = sim::hero_start(map, 1);
    REQUIRE(dire != nullptr);
    CHECK(dire->x == 28.0);
    CHECK(sim::hero_start(map, 2) == nullptr);
}

TEST_CASE("map: deserialize refuses bad bytes without reading past them", "[map]") {
    const std::vector<std::byte> bytes = sim::serialize_map(small_map());
    CHECK_FALSE(sim::deserialize_map({}).has_value());
    for (std::size_t n = 0; n < bytes.size(); ++n) {  // every truncation
        CHECK_FALSE(sim::deserialize_map(std::span<const std::byte>(bytes.data(), n)).has_value());
    }
    std::vector<std::byte> trailing = bytes;
    trailing.push_back(std::byte{0});
    CHECK_FALSE(sim::deserialize_map(trailing).has_value());
    std::vector<std::byte> magic = bytes;
    magic[0] = std::byte{0x00};
    CHECK_FALSE(sim::deserialize_map(magic).has_value());
    std::vector<std::byte> version = bytes;
    version[4] = std::byte{0x7F};
    CHECK_FALSE(sim::deserialize_map(version).has_value());

    // A tree count of 2^40 in a tiny buffer must be refused before anything is allocated for it.
    core::serialization::ByteWriter w;
    w.write_bytes(bytes.data(), 8);  // magic + version
    w.write_pod(0.6);
    w.write_u64(std::uint64_t{1} << 40);
    CHECK_FALSE(sim::deserialize_map(w.bytes()).has_value());
}

TEST_CASE("map: validate_map accepts the map and names the first bad entry", "[map]") {
    const auto data = sim::GameData::builtin();
    std::string error;
    CHECK(sim::validate_map(small_map(), *data, &error));
    CHECK(sim::validate_map(MapDef{}, *data));

    const auto refused = [&](auto edit, const std::string& expected) {
        MapDef m = small_map();
        edit(m);
        std::string why;
        CHECK_FALSE(sim::validate_map(m, *data, &why));
        CHECK(why.find(expected) != std::string::npos);
    };
    refused([](MapDef& m) { m.tree_radius = 0.0; }, "tree radius");
    refused([](MapDef& m) { m.trees[2].y = std::numeric_limits<double>::quiet_NaN(); }, "tree 2");
    refused([](MapDef& m) { m.units[3].unit_def = 9999; }, "unit 3: unknown UnitDef 9999");
    refused([](MapDef& m) { m.units[1].protected_by = {1}; }, "unit 1: protected by unit 1");
    refused([](MapDef& m) { m.units[1].protected_by = {7}; }, "unit 1: protected by unit 7");
    refused([](MapDef& m) { m.shops[0].kinds = 1u << 7; }, "shop 0: unknown shop kinds");
    refused([](MapDef& m) { m.shops[0].radius = -1.0; }, "shop 0: radius");
    refused([](MapDef& m) { m.camps[0].camp_def = 9999; }, "camp 0: unknown CampDef");
    refused([](MapDef& m) { m.camps[0].radius = 60.0; }, "camp 0: radius");
    refused([](MapDef& m) { m.lanes[1].points.resize(1); }, "lane 1: needs 2..");
    refused([](MapDef& m) { m.lanes[1].points.resize(comp::kMaxLanePoints + 1, at(0, 0)); }, "lane 1: needs 2..");
    refused([](MapDef& m) { m.lanes[0].wave_def = 9999; }, "lane 0: unknown WaveDef");
    refused([](MapDef& m) { m.lanes[0].team = -1; }, "lane 0: negative team");
    refused([](MapDef& m) { m.hero_starts[0].team = -1; }, "hero start 0");
    refused([](MapDef& m) { m.rune_spots[1].kind = 0; }, "rune spot 1: unknown kind");
    refused([](MapDef& m) { m.rune_spots[0].position.x = std::numeric_limits<double>::infinity(); }, "rune spot 0");
}

TEST_CASE("map: spawn_map puts the content on the ground with the tower protections and lanes", "[map]") {
    SimWorld world(1);
    const MapDef map = small_map();
    const sim::MapSpawnResult made = spawn(world, map);
    CHECK(made.trees == 3);
    REQUIRE(made.units.size() == 4);
    for (const Entity e : made.units) CHECK(e.is_valid());
    CHECK(made.protections == 3);
    REQUIRE(made.shops.size() == 1);
    CHECK(made.shops[0].is_valid());
    REQUIRE(made.camps.size() == 1);
    CHECK(made.camps[0].is_valid());
    REQUIRE(made.lanes.size() == 2);
    CHECK(made.created() == 3 + 4 + 1 + 1 + 2 + 2);

    // Tier 2 behind the tier 1 while it stands; the ancient behind both, while ALL of them stand.
    const comp::Building tier2 = building(world, made.units[1]);
    CHECK(tier2.protector_count == 1);
    CHECK(tier2.protectors[0] == made.units[0]);
    CHECK(tier2.protection_rule == comp::Building::kWhileAnyAlive);
    const comp::Building ancient = building(world, made.units[2]);
    CHECK(ancient.protector_count == 2);
    CHECK(ancient.protection_rule == comp::Building::kWhileAllAlive);
    CHECK(component<comp::Team>(world, made.units[3]).id == 1);

    // Lanes are numbered per team in map order and hold every point.
    CHECK(made.lanes[0] == sim::find_lane(world.world(), 0, 0));
    CHECK(made.lanes[1] == sim::find_lane(world.world(), 1, 0));
    const comp::LaneSpawner lane = component<comp::LaneSpawner>(world, made.lanes[1]);
    CHECK(lane.point_count == 3);
    CHECK(lane.wave == sim::kWaveLane);
}

TEST_CASE("map: spawn_map skips what the match cannot make and keeps going", "[map]") {
    SimWorld world(1);
    MapDef map = small_map();
    map.units[0].unit_def = 9999;  // unknown: no legacy explicit-stats unit instead
    map.lanes[0].team = -1;
    const sim::MapSpawnResult made = spawn(world, map);
    CHECK_FALSE(made.units[0].is_valid());
    CHECK(made.units[1].is_valid());
    CHECK(made.protections == 1);  // only the ancient's protection by the tier 2 (its tier 1 is missing)
    CHECK(building(world, made.units[1]).protector_count == 0);
    CHECK_FALSE(made.lanes[0].is_valid());
    CHECK(made.lanes[1] == sim::find_lane(world.world(), 1, 0));  // still lane 0 of its team
}

TEST_CASE("map: setup commands on tick 0 make the same match as spawn_map between ticks", "[map][replay]") {
    const MapDef map = small_map();
    for (const bool with_nav : {false, true}) {
        const auto nav = with_nav ? open_nav() : nullptr;
        // Local play: spawn_map through submit() before the first tick.
        SimWorld local(7);
        if (nav) local.set_nav_map(nav);
        (void)spawn(local, map);
        local.tick(SimTick{0});
        // Server: the predicted commands, scheduled for tick 0 of a fresh match.
        SimWorld server(7);
        if (nav) server.set_nav_map(nav);
        const std::vector<Command> setup = sim::map_setup_commands(map, nullptr, nav);
        CHECK(setup.size() == 3 + 4 + 3 + 1 + 1 + 6 + 2);  // trees, units, protections, shop, camp, lane points, rune spots
        server.tick(SimTick{0}, setup);
        CHECK(sim::world_checksum(server) == sim::world_checksum(local));
        for (std::uint64_t t = 1; t < 40 * 60; ++t) {  // past the second wave, the first camp spawn
            local.tick(SimTick{t});
            server.tick(SimTick{t});
        }
        CHECK(sim::world_checksum(server) == sim::world_checksum(local));
        std::size_t walkers = 0;
        server.world().each<comp::LaneWalk>([&](Entity, const comp::LaneWalk&) { ++walkers; });
        CHECK(walkers > 0);
    }
}

TEST_CASE("map file: content and nav map round-trip through a file; bad files are refused", "[map]") {
    const MapDef map = small_map();
    const auto nav = open_nav();
    const auto path = std::filesystem::temp_directory_path() / "thalassa_test_map.tmap";
    REQUIRE(sim::save_map_file(path, sim::MapFile{map, nav}));
    const auto loaded = sim::load_map_file(path);
    REQUIRE(loaded.has_value());
    CHECK(sim::map_hash(loaded->content) == sim::map_hash(map));
    REQUIRE(loaded->nav_map != nullptr);
    CHECK(loaded->nav_map->hash() == nav->hash());

    const std::vector<std::byte> bare = sim::serialize_map_file(sim::MapFile{map, nullptr});
    const auto without_nav = sim::deserialize_map_file(bare);
    REQUIRE(without_nav.has_value());
    CHECK(without_nav->nav_map == nullptr);
    CHECK(sim::map_hash(without_nav->content) == sim::map_hash(map));

    const std::vector<std::byte> full = sim::serialize_map_file(sim::MapFile{map, nav});
    for (const std::size_t n : {std::size_t{0}, std::size_t{7}, std::size_t{20}, full.size() / 2, full.size() - 1}) {
        CHECK_FALSE(sim::deserialize_map_file(std::span<const std::byte>(full.data(), n)).has_value());
    }
    std::vector<std::byte> bad_nav = full;
    bad_nav[full.size() - nav->serialize().size()] = std::byte{0};  // the nav part's magic
    CHECK_FALSE(sim::deserialize_map_file(bad_nav).has_value());
    const std::vector<std::byte> map_bytes = sim::serialize_map(map);
    CHECK_FALSE(sim::deserialize_map_file(map_bytes).has_value());  // content bytes alone are not a map file

    std::filesystem::remove(path);
    CHECK_FALSE(sim::load_map_file(path).has_value());
}
