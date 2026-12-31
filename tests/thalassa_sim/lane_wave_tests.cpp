// Lane creep waves in the simulation (docs/lane_creeps.md; systems/lane_waves.hpp): lanes built from AddLanePoint
// commands, Dota's schedule (0:00, every 30 s) and formation, creeps walking their lane waypoint by waypoint, two
// lanes' waves meeting, no waves after the match is decided, the wave table in GameData, and determinism (two worlds,
// a snapshot in the middle of a walk).

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"

using namespace thalassa;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::SimWorld;
namespace comp = sim::components;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

constexpr int kRadiant = 0;
constexpr int kDire = 1;
constexpr std::uint64_t kWaveTicks = 30 * 60;  // Dota's 30 s between waves at 60 Hz

std::shared_ptr<const sim::GameData> data_with_waves(std::vector<sim::WaveDef> waves,
                                                     const sim::EconomyRules& rules = sim::GameData::builtin()->economy()) {
    sim::GameDataTables tables = sim::GameData::builtin()->tables();
    tables.economy = rules;
    tables.waves = std::move(waves);
    return sim::GameData::create(std::move(tables));
}

struct Match {
    Match() : world(1) {}
    SimWorld world;
    void command(const Command& c) { (void)world.submit(c); }
    void lane(int team, std::uint32_t number, const std::vector<Vec3>& points, std::uint32_t wave = sim::kWaveLane) {
        for (const Vec3& p : points) command(Command::add_lane_point(team, number, wave, p));
    }
    void tick() { world.tick(SimTick{world.ticks_simulated()}, {}); }
    void run(std::uint64_t ticks) {
        for (std::uint64_t i = 0; i < ticks; ++i) tick();
    }
    std::vector<Entity> walkers() const {
        std::vector<Entity> out;
        world.world().each<comp::LaneWalk>([&](Entity e, const comp::LaneWalk&) { out.push_back(e); });
        return out;
    }
    std::vector<Entity> lanes() const {
        std::vector<Entity> out;
        world.world().each<comp::LaneSpawner>([&](Entity e, const comp::LaneSpawner&) { out.push_back(e); });
        return out;
    }
    Vec3 position(Entity e) const { return world.world().get<comp::Position>(e).value; }
};

double distance_2d(Vec3 a, Vec3 b) {
    const Vec3 d = a - b;
    return Vec3{d.x, d.y, 0.0}.length();
}

}  // namespace

TEST_CASE("lane waves: lanes are built from AddLanePoint commands, one per team and lane number", "[lanewave]") {
    Match m;
    m.lane(kRadiant, 0, {at(0, 0), at(10, 0), at(20, 5)});
    m.lane(kRadiant, 1, {at(0, 10)});
    m.lane(kDire, 0, {at(50, 0), at(40, 0)});
    const auto& w = m.world.world();
    REQUIRE(m.lanes().size() == 3);
    const comp::LaneSpawner& first = w.get<comp::LaneSpawner>(m.lanes()[0]);
    CHECK(first.team == kRadiant);
    CHECK(first.lane == 0);
    CHECK(first.wave == sim::kWaveLane);
    REQUIRE(first.point_count == 3);
    CHECK(first.points[2] == at(20, 5));
    CHECK(w.get<comp::LaneSpawner>(m.lanes()[1]).point_count == 1);
    CHECK(w.get<comp::LaneSpawner>(m.lanes()[2]).team == kDire);

    // The packing of the command: wave and lane number survive.
    const Command c = Command::add_lane_point(kDire, 7, sim::kWaveLane, at(1, 2));
    CHECK(c.lane_point_wave() == sim::kWaveLane);
    CHECK(c.lane_point_lane() == 7);

    // Refused, changing nothing: a new lane with an unknown wave, a team below 0, a point past a full lane.
    m.lane(kDire, 3, {at(0, 0)}, 999);
    m.lane(-1, 0, {at(0, 0)});
    std::vector<Vec3> many;
    for (std::uint32_t i = 0; i < comp::kMaxLanePoints; ++i) many.push_back(at(static_cast<double>(i), 30.0));
    m.lane(kDire, 2, many);
    REQUIRE(m.lanes().size() == 4);
    const comp::LaneSpawner full = w.get<comp::LaneSpawner>(m.lanes()[3]);
    m.lane(kDire, 2, {at(99, 99)});
    CHECK(w.get<comp::LaneSpawner>(m.lanes()[3]).point_count == comp::kMaxLanePoints);
    CHECK(w.get<comp::LaneSpawner>(m.lanes()[3]).points[comp::kMaxLanePoints - 1] == full.points[comp::kMaxLanePoints - 1]);
    CHECK(m.lanes().size() == 4);
}

TEST_CASE("lane waves: a wave leaves at 0:00 and every 30 s, three melee abreast and the ranged creep behind", "[lanewave]") {
    Match m;
    m.lane(kRadiant, 0, {at(0, 0), at(30, 0)});
    m.tick();  // tick 0: the first wave
    const auto& w = m.world.world();
    std::vector<Entity> creeps = m.walkers();
    REQUIRE(creeps.size() == 4);
    int melee = 0;
    int ranged = 0;
    for (const Entity e : creeps) {
        CHECK(w.get<comp::Team>(e).id == kRadiant);
        CHECK(w.get<comp::Owner>(e).player == core::PlayerId{});  // no player's
        CHECK(w.has<comp::LaneCreepAI>(e));
        CHECK(w.get<comp::LaneWalk>(e).waypoint == 1);
        CHECK(w.has<comp::AttackMove>(e));
        const std::uint32_t def = w.get<comp::UnitInfo>(e).def_id;
        const Vec3 p = m.position(e);
        if (def == sim::kUnitRangedCreep) {
            ++ranged;
            CHECK(p.x < -2.0);  // behind the melee row (spawned 2.5 m back, one tick of walking since)
            CHECK(p.y == 0.0);  // alone in its row: centered
        } else {
            ++melee;
            CHECK(p.x > -0.5);
        }
    }
    CHECK(melee == 3);
    CHECK(ranged == 1);
    CHECK(w.get<comp::LaneSpawner>(m.lanes()[0]).waves_sent == 1);

    m.run(kWaveTicks - 1);  // up to tick 1799
    CHECK(m.walkers().size() == 4);
    m.tick();  // tick 1800: the second wave
    CHECK(m.walkers().size() == 8);
    CHECK(w.get<comp::LaneSpawner>(m.lanes()[0]).waves_sent == 2);
}

TEST_CASE("lane waves: creeps walk their lane waypoint by waypoint and stay at its end", "[lanewave]") {
    Match m;
    const std::vector<Vec3> route{at(0, 0), at(20, 0), at(20, 20), at(5, 20)};
    m.lane(kRadiant, 0, route);
    m.tick();
    const std::vector<Entity> creeps = m.walkers();
    REQUIRE(creeps.size() == 4);
    const auto& w = m.world.world();
    m.run(2 * 60);  // 2 s at 5.5 m/s: 11 m along the 20 m first leg, not yet within the 5 m reach of its end
    for (const Entity e : creeps) CHECK(w.get<comp::LaneWalk>(e).waypoint == 1);
    m.run(5 * 60);  // 7 s: around the first corner
    for (const Entity e : creeps) CHECK(w.get<comp::LaneWalk>(e).waypoint >= 2);
    m.run(17 * 60);  // 24 s in all: the whole 55 m lane walked (before the 30 s wave)
    REQUIRE(m.walkers().size() == 4);
    for (const Entity e : creeps) {
        CHECK(w.get<comp::LaneWalk>(e).waypoint == 3);
        CHECK(distance_2d(m.position(e), route[3]) < 3.0);  // gathered at the end of the lane
        CHECK_FALSE(w.has<comp::AttackMove>(e));             // arrived: no walk left
    }
}

TEST_CASE("lane waves: a creep whose walk ended short of its waypoint walks there again", "[lanewave]") {
    Match m;
    m.lane(kRadiant, 0, {at(0, 0), at(40, 0)});
    m.tick();
    const Entity creep = m.walkers().at(0);
    auto& w = m.world.world();
    m.run(60);
    // As if the crowd gave up on it (crowd_system ends stalled orders): no walk, far from its waypoint.
    w.remove<comp::AttackMove>(creep);
    if (w.has<comp::Destination>(creep)) w.remove<comp::Destination>(creep);
    m.run(sim::systems::kLaneSteerTicks + 1);
    CHECK(w.has<comp::AttackMove>(creep));
    CHECK(w.get<comp::AttackMove>(creep).goal == at(40, 0));
}

TEST_CASE("lane waves: two lanes' waves meet and fight", "[lanewave]") {
    Match m;
    m.lane(kRadiant, 0, {at(-20, 0), at(20, 0)});
    m.lane(kDire, 0, {at(20, 0), at(-20, 0)});
    m.world.set_events_enabled(true);
    int attacks = 0;
    for (int i = 0; i < 10 * 60; ++i) {
        m.tick();
        for (const sim::SimEvent& e : m.world.drain_events()) attacks += e.type == sim::SimEvent::Type::AttackStarted ? 1 : 0;
    }
    CHECK(attacks > 10);
}

TEST_CASE("lane waves: no wave leaves once the match is decided", "[lanewave]") {
    Match m;
    m.lane(kRadiant, 0, {at(0, 0), at(30, 0)});
    m.tick();
    REQUIRE(m.walkers().size() == 4);
    auto& w = m.world.world();
    const Entity decided = w.create_entity();
    w.emplace<comp::MatchResult>(decided, comp::MatchResult{kRadiant, kDire, 10});
    m.run(kWaveTicks);
    CHECK(m.walkers().size() == 4);
    CHECK(w.get<comp::LaneSpawner>(m.lanes()[0]).waves_sent == 1);
}

TEST_CASE("lane waves: the schedule, the reach and the waves are GameData", "[lanewave][gamedata]") {
    const sim::GameData& base = *sim::GameData::builtin();
    const sim::WaveDef* wave = base.wave(sim::kWaveLane);
    REQUIRE(wave != nullptr);
    CHECK(wave->units[0] == sim::kUnitMeleeCreep);
    CHECK(wave->units[3] == sim::kUnitRangedCreep);
    CHECK(base.economy().lane_first_wave_seconds == 0.0);
    CHECK(base.economy().lane_wave_interval_seconds == 30.0);

    // A custom wave and schedule: two ranged creeps, first at 2 s, then every 5 s.
    sim::WaveDef pair;
    pair.id = 777;
    pair.name = "pair";
    pair.units[0] = pair.units[1] = sim::kUnitRangedCreep;
    sim::EconomyRules rules = base.economy();
    rules.lane_first_wave_seconds = 2.0;
    rules.lane_wave_interval_seconds = 5.0;
    const auto data = data_with_waves({pair}, rules);
    REQUIRE(data != nullptr);
    const auto copy = sim::GameData::deserialize(data->serialize());
    REQUIRE(copy != nullptr);
    CHECK(copy->hash() == data->hash());
    REQUIRE(copy->wave(777) != nullptr);
    CHECK(copy->wave(777)->units[1] == sim::kUnitRangedCreep);
    CHECK(copy->economy().lane_wave_interval_seconds == 5.0);

    Match m;
    m.world.set_game_data(data);
    m.lane(kRadiant, 0, {at(0, 0), at(30, 0)}, 777);
    m.run(2 * 60);
    CHECK(m.walkers().empty());
    m.tick();  // tick 120: 2 s
    CHECK(m.walkers().size() == 2);
    m.run(5 * 60);  // tick 420: 7 s
    CHECK(m.walkers().size() == 4);

    // Refused: an unknown unit, a unit that is not a lane creep, an empty wave, a repeated id, a bad schedule.
    sim::WaveDef unknown = pair;
    unknown.units[2] = 12345;
    CHECK(data_with_waves({unknown}) == nullptr);
    sim::WaveDef hero = pair;
    hero.units[2] = sim::kUnitFootman;
    CHECK(data_with_waves({hero}) == nullptr);
    sim::WaveDef empty;
    empty.id = 778;
    CHECK(data_with_waves({empty}) == nullptr);
    CHECK(data_with_waves({pair, pair}) == nullptr);
    sim::EconomyRules too_often = base.economy();
    too_often.lane_wave_interval_seconds = 0.5;
    CHECK(data_with_waves({pair}, too_often) == nullptr);
    sim::EconomyRules negative = base.economy();
    negative.lane_waypoint_reach = -1.0;
    CHECK(data_with_waves({pair}, negative) == nullptr);
}

TEST_CASE("lane waves: deterministic, and a snapshot in the middle of a walk continues identically", "[lanewave][replay]") {
    const auto setup = [](Match& m) {
        m.lane(kRadiant, 0, {at(-20, 0), at(0, 5), at(20, 0)});
        m.lane(kDire, 0, {at(20, 0), at(0, -5), at(-20, 0)});
    };
    Match a;
    Match b;
    setup(a);
    setup(b);
    a.run(15 * 60);
    b.run(15 * 60);
    CHECK(sim::world_checksum(a.world) == sim::world_checksum(b.world));

    core::serialization::ByteWriter writer;
    sim::save_world(a.world, writer);
    SimWorld c(1);
    core::serialization::ByteReader reader(writer.bytes());
    sim::load_world(c, reader);
    CHECK(sim::world_checksum(c) == sim::world_checksum(a.world));
    for (int i = 0; i < 20 * 60; ++i) {  // past the second wave (30 s)
        a.tick();
        c.tick(SimTick{c.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(c) == sim::world_checksum(a.world));
    std::size_t walkers = 0;
    c.world().each<comp::LaneWalk>([&](Entity, const comp::LaneWalk&) { ++walkers; });
    CHECK(walkers > 0);
}
