#include <cmath>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/footprint.hpp"
#include "thalassa/sim/nav/nav_map.hpp"
#include "thalassa/sim/nav/nav_world.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "test_game_data.hpp"

using namespace thalassa;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::SimWorld;
using sim::components::Destination;
using sim::components::Obstacle;
using sim::components::Path;
using sim::components::Position;
using sim::nav::Cell;
using sim::nav::NavGrid;
using sim::nav::NavMap;
using sim::nav::NavWorld;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

std::shared_ptr<const NavMap> open_map(std::vector<double> radii = {0.5}) {
    return NavMap::create(NavGrid(1.0, 0.0, 0.0, 60, 60), std::move(radii));
}

// Without fog of war: attack orders on buildings across the map (fog rules: vision_tests.cpp).
struct Scene {
    explicit Scene(std::shared_ptr<const NavMap> map) : world(1) {
        world.set_game_data(sim::test::builtin_without_fog());
        world.set_nav_map(std::move(map));
    }
    Entity spawn(Vec3 p, double radius = 0.0, double speed_hp = 1.0e6) {
        Command c = Command::spawn_unit(p, core::PlayerId{1}, 0, speed_hp, 10.0, 3.0, 0.5).as_melee(0.1);
        c.radius = radius;
        return sim::apply_commands(world.world(), {c}).front();
    }
    Entity add_obstacle(const Command& c) { return sim::apply_commands(world.world(), {c}).front(); }
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    void run(int ticks) { for (int i = 0; i < ticks; ++i) tick(); }
    Vec3 pos(Entity e) const { return world.world().get<Position>(e).value; }
    const NavWorld& nav() const { return *world.nav_world(); }
    SimWorld world;
};

std::size_t blocked_count(const NavGrid& g) {
    std::size_t n = 0;
    for (std::int32_t y = 0; y < g.height(); ++y)
        for (std::int32_t x = 0; x < g.width(); ++x) { if (g.blocked(Cell{x, y})) ++n; }
    return n;
}

}  // namespace

TEST_CASE("obstacles: a circle blocks its cells and removing it frees them", "[obstacle]") {
    Scene s(open_map());
    CHECK(blocked_count(s.nav().grid(0)) == 0);
    const Entity tree = s.add_obstacle(Command::spawn_obstacle_circle(at(20.5, 20.5), 1.2));
    s.tick();
    const std::size_t with_tree = blocked_count(s.nav().grid(0));
    CHECK(with_tree >= 5);
    CHECK(with_tree <= 9);
    CHECK(s.nav().grid(0).blocked(Cell{20, 20}));
    CHECK(s.nav().obstacle_count() == 1);

    s.tick({Command::remove_obstacle(tree)});
    s.tick();
    CHECK(blocked_count(s.nav().grid(0)) == 0);
    CHECK(s.nav().obstacle_count() == 0);
}

TEST_CASE("obstacles: bigger unit classes are blocked further out", "[obstacle]") {
    Scene s(open_map({0.5, 1.6}));
    (void)s.add_obstacle(Command::spawn_obstacle_circle(at(30.5, 30.5), 1.0));
    s.tick();
    const auto a = blocked_count(s.nav().grid(0));
    const auto b = blocked_count(s.nav().grid(1));
    const auto c = blocked_count(s.nav().grid(2));
    CHECK(a < c);
    CHECK(b <= c);
    CHECK(s.nav().grid(2).blocked(Cell{30, 32}));      // 2 cells away: blocked for the fat class only
    CHECK_FALSE(s.nav().grid(0).blocked(Cell{30, 33}));
}

TEST_CASE("obstacles: a box blocks a rectangle", "[obstacle]") {
    Scene s(open_map());
    (void)s.add_obstacle(Command::spawn_obstacle_box(at(20.0, 20.0), 3.0, 1.0));  // 6 x 2 m
    s.tick();
    CHECK(blocked_count(s.nav().grid(0)) == 12);
    CHECK(s.nav().grid(0).blocked(Cell{17, 19}));
    CHECK(s.nav().grid(0).blocked(Cell{22, 20}));
    CHECK_FALSE(s.nav().grid(0).blocked(Cell{16, 19}));
    CHECK_FALSE(s.nav().grid(0).blocked(Cell{19, 21}));
}

TEST_CASE("obstacles: overlaps are reference counted and terrain stays blocked", "[obstacle]") {
    NavGrid g(1.0, 0.0, 0.0, 60, 60);
    (void)g.block_rect(10.0, 10.0, 12.0, 12.0);  // terrain
    Scene s(NavMap::create(std::move(g), {0.5}));
    const Entity a = s.add_obstacle(Command::spawn_obstacle_circle(at(25.5, 25.5), 1.5));
    const Entity b = s.add_obstacle(Command::spawn_obstacle_circle(at(26.5, 25.5), 1.5));
    (void)s.add_obstacle(Command::spawn_obstacle_circle(at(10.5, 10.5), 1.0));  // on top of terrain
    s.tick();
    const auto both = blocked_count(s.nav().grid(0));
    s.tick({Command::remove_obstacle(a)});
    s.tick();
    const auto only_b = blocked_count(s.nav().grid(0));
    CHECK(only_b < both);
    CHECK(s.nav().grid(0).blocked(Cell{27, 25}));       // still covered by b
    CHECK(s.nav().grid(0).blocked(Cell{26, 25}));       // covered by both: b keeps it
    s.tick({Command::remove_obstacle(b)});
    s.tick();
    CHECK_FALSE(s.nav().grid(0).blocked(Cell{26, 25}));
    CHECK(s.nav().grid(0).blocked(Cell{10, 10}));       // terrain untouched (it was also under the third obstacle)
}

TEST_CASE("obstacles: syncing twice changes nothing, and a moved obstacle is re-stamped", "[obstacle]") {
    Scene s(open_map());
    const Entity e = s.add_obstacle(Command::spawn_obstacle_circle(at(20.5, 20.5), 1.0));
    s.tick();
    const auto rev = s.nav().revision();
    s.tick();
    CHECK(s.nav().revision() == rev);  // nothing changed

    s.world.world().get<Position>(e).value = at(40.5, 40.5);  // (obstacles are not supposed to move; the diff still copes)
    s.tick();
    CHECK(s.nav().revision() > rev);
    CHECK_FALSE(s.nav().grid(0).blocked(Cell{20, 20}));
    CHECK(s.nav().grid(0).blocked(Cell{40, 40}));
}

TEST_CASE("obstacles: a building placed in front of a walking unit makes it go around", "[obstacle][repair]") {
    Scene s(open_map());
    const Entity unit = s.spawn(at(5.0, 30.0));
    s.tick({Command::move_to(unit, at(55.0, 30.0), 6.0)});
    s.run(60 * 2);  // about 12 m along: x ~ 17
    REQUIRE(s.pos(unit).x > 15.0);
    REQUIRE(s.pos(unit).x < 25.0);
    s.tick({Command::spawn_obstacle_box(at(30.0, 30.0), 2.0, 6.0)});  // x 28..32, y 24..36
    double max_dev = 0.0;
    for (int i = 0; i < 60 * 15; ++i) {
        s.tick();
        max_dev = std::max(max_dev, std::abs(s.pos(unit).y - 30.0));
        const Cell c = *s.nav().grid(0).to_cell(s.pos(unit));
        CHECK_FALSE(s.nav().grid(0).blocked(c));  // never walks through the building
    }
    CHECK(max_dev > 5.5);                         // went around it
    CHECK(s.pos(unit).x == 55.0);                 // and still arrived
    CHECK_FALSE(s.world.world().has<Destination>(unit));
}

TEST_CASE("obstacles: removing a tree opens a gap and a unit on a partial route is re-routed through it", "[obstacle][repair]") {
    // A wall with a gap at y 30..33, plugged by a tree.
    NavGrid g(1.0, 0.0, 0.0, 60, 60);
    (void)g.block_rect(30.0, 0.0, 31.0, 30.0);
    (void)g.block_rect(30.0, 33.0, 31.0, 60.0);
    Scene t(NavMap::create(std::move(g), {0.5}));
    const Entity plug = t.add_obstacle(Command::spawn_obstacle_box(at(30.5, 31.5), 0.5, 1.5, 1));

    // A unit that is sent across while the gap is plugged: its route stops at the wall (partial)...
    const Entity stranded = t.spawn(at(10.0, 31.5));
    t.tick({Command::move_to(stranded, at(50.0, 31.5), 6.0)});
    CHECK((t.world.world().get<Path>(stranded).flags & Path::kPartial) != 0);
    // ...and a unit that already finished such an order simply rests (orders do not resume by themselves).
    const Entity rested = t.spawn(at(10.0, 20.0));
    t.tick({Command::move_to(rested, at(50.0, 31.5), 9.0)});
    t.run(60 * 6);
    CHECK_FALSE(t.world.world().has<Destination>(rested));
    CHECK(t.pos(rested).x < 30.0);

    // The tree goes away while `stranded` is still walking: it gets a new route through the gap.
    const Entity walking = t.spawn(at(5.0, 31.5));
    t.tick({Command::move_to(walking, at(50.0, 31.5), 4.0)});
    t.run(60 * 2);  // still on this side
    REQUIRE(t.pos(walking).x < 30.0);
    REQUIRE(t.world.world().has<Destination>(walking));
    t.tick({Command::remove_obstacle(plug)});
    t.run(60 * 15);
    CHECK(t.pos(walking).x == 50.0);
}

TEST_CASE("obstacles: a tree with hit points can be cut down by an attack order", "[obstacle][chase]") {
    NavGrid g2(1.0, 0.0, 0.0, 60, 60);
    (void)g2.block_rect(30.0, 0.0, 31.0, 30.0);
    (void)g2.block_rect(30.0, 33.0, 31.0, 60.0);
    Scene s(NavMap::create(std::move(g2), {0.5}));
    const Entity tree = s.add_obstacle(
        Command::spawn_obstacle_box(at(30.5, 31.5), 0.5, 1.5, 1).with_health(50.0, core::PlayerId{}, 9));
    const Entity unit = s.spawn(at(20.0, 31.5));
    s.tick({Command::attack_target(unit, tree, 6.0)});
    s.run(60 * 8);
    CHECK_FALSE(s.world.world().is_alive(tree));            // cut down (10 dmg every 0.5 s)
    s.tick();
    CHECK_FALSE(s.nav().grid(0).blocked(Cell{30, 31}));    // the gap is open again
    s.tick({Command::move_to(unit, at(50.0, 31.5), 6.0)});
    s.run(60 * 8);
    CHECK(s.pos(unit).x == 50.0);
}

TEST_CASE("obstacles: crowd separation never pushes units into a building", "[obstacle][crowd]") {
    Scene s(open_map({0.5}));
    (void)s.add_obstacle(Command::spawn_obstacle_box(at(30.0, 30.0), 5.0, 5.0));  // x 25..35
    std::vector<Entity> es;
    for (int i = 0; i < 12; ++i) es.push_back(s.spawn(at(23.5 + 0.1 * (i % 3), 26.0 + 0.8 * i), 0.5));
    s.run(300);
    for (const Entity e : es) CHECK(s.pos(e).x < 25.0);
}

TEST_CASE("obstacles: many trees sync consistently", "[obstacle]") {
    Scene s(open_map());
    for (int i = 0; i < 400; ++i) {
        (void)s.add_obstacle(Command::spawn_obstacle_circle(at(2.0 + (i % 20) * 2.7, 2.0 + (i / 20) * 2.7), 0.6, 1));
    }
    s.tick();
    CHECK(s.nav().obstacle_count() == 400);
    const auto rev = s.nav().revision();
    s.run(5);
    CHECK(s.nav().revision() == rev);
}

TEST_CASE("obstacles: a snapshot restores the same working grids and the run continues identically", "[obstacle][replay]") {
    const auto map = open_map({0.5, 1.2});
    Scene a(map);
    const Entity unit = a.spawn(at(5.0, 30.0), 0.5);
    (void)a.add_obstacle(Command::spawn_obstacle_box(at(20.0, 30.0), 2.0, 5.0, 2));
    a.tick({Command::move_to(unit, at(55.0, 30.0), 6.0)});
    a.run(100);
    a.tick({Command::spawn_obstacle_circle(at(35.0, 30.0), 2.5, 1)});
    a.run(30);

    core::serialization::ByteWriter w;
    sim::save_world(a.world, w);
    SimWorld b(1);
    b.set_game_data(a.world.game_data());
    b.set_nav_map(map);
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(b, r);
    REQUIRE(sim::world_checksum(b) == sim::world_checksum(a.world));
    for (std::size_t cls = 0; cls < 3; ++cls) {
        CHECK(b.nav_world()->grid(cls).hash() == a.world.nav_world()->grid(cls).hash());
    }
    for (int i = 0; i < 600; ++i) {
        a.tick();
        b.tick(SimTick{b.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(b) == sim::world_checksum(a.world));
    CHECK(b.nav_world()->grid(0).hash() == a.world.nav_world()->grid(0).hash());
}

TEST_CASE("obstacles: replays with building and tree commands play back bit-exact", "[obstacle][replay]") {
    sim::ReplayRecorder rec(5, 1.0 / 60.0, 30);
    rec.set_game_data(sim::test::builtin_without_fog());  // the unit attacks a tree from across the map
    rec.set_nav_map(open_map({0.5}));
    const Entity unit = rec.submit(Command::spawn_unit(at(5.0, 30.0), core::PlayerId{1}, 0, 100.0, 10.0, 3.0, 0.5)
                                       .as_melee(0.1).with_radius(0.4)).front();
    const Entity tree = rec.submit(Command::spawn_obstacle_circle(at(25.0, 30.0), 1.5, 1)
                                       .with_health(30.0, core::PlayerId{}, 9)).front();
    rec.step({Command::move_to(unit, at(55.0, 30.0), 6.0)});
    for (int i = 0; i < 60; ++i) rec.step();
    rec.step({Command::spawn_obstacle_box(at(40.0, 30.0), 1.5, 6.0, 2)});
    for (int i = 0; i < 60; ++i) rec.step();
    rec.step({Command::attack_target(unit, tree, 6.0)});
    for (int i = 0; i < 60 * 20; ++i) rec.step();
    const sim::ReplayRecording recording = rec.finish();

    core::serialization::ByteWriter w;
    recording.serialize(w);
    sim::ReplayRecording loaded;
    core::serialization::ByteReader r(w.bytes());
    REQUIRE(loaded.deserialize(r));
    sim::ReplayPlayer player(loaded);
    while (player.step_tick()) {}
    CHECK_FALSE(player.desynced());
    CHECK(player.final_checksum_matches());
}

TEST_CASE("obstacles: indestructible unless given hit points", "[obstacle]") {
    Scene s(open_map());
    const Entity wall = s.add_obstacle(Command::spawn_obstacle_circle(at(20.0, 20.0), 1.0));
    const Entity tree = s.add_obstacle(Command::spawn_obstacle_circle(at(30.0, 20.0), 1.0).with_health(40.0, core::PlayerId{}, 9));
    CHECK_FALSE(s.world.world().has<sim::components::Health>(wall));
    CHECK(s.world.world().has<sim::components::Health>(tree));
    CHECK_FALSE(s.world.world().has<sim::components::CombatStats>(tree));  // not a tower
}

TEST_CASE("obstacles: a tower is an obstacle with health and an attack", "[obstacle][combat]") {
    Scene s(open_map());
    const Entity tower = s.add_obstacle(Command::spawn_obstacle_circle(at(30.0, 30.0), 1.5, 3)
                                            .with_health(800.0, core::PlayerId{2}, 1)
                                            .with_attack(25.0, 12.0, 1.0)
                                            .as_ranged(0.1, 40.0));
    CHECK(s.world.world().has<sim::components::CombatStats>(tower));
    CHECK(s.world.world().has<sim::components::AttackProfile>(tower));
    const Entity intruder = s.spawn(at(36.0, 30.0), 0.0, 1000.0);  // team 0, inside the tower's range
    s.run(60 * 6);
    CHECK(s.world.world().get<sim::components::Health>(intruder).current < 1000.0);
    CHECK(s.world.world().is_alive(tower));
    CHECK(s.nav().grid(0).blocked(Cell{30, 30}));  // and it still blocks the way
}

TEST_CASE("footprint: attack distance is measured to the outline, not the center", "[obstacle][combat]") {
    Scene s(open_map());
    const Entity circle = s.add_obstacle(Command::spawn_obstacle_circle(at(30.0, 30.0), 2.0));
    const Entity box = s.add_obstacle(Command::spawn_obstacle_box(at(10.0, 10.0), 3.0, 1.0));
    const auto& w = s.world.world();
    CHECK(sim::attack_distance(w, circle, at(36.0, 30.0)) == 4.0);
    CHECK(sim::attack_distance(w, circle, at(31.0, 30.0)) == 0.0);  // inside
    CHECK(sim::attack_distance(w, box, at(16.0, 10.0)) == 3.0);     // beside the long side
    CHECK(sim::attack_distance(w, box, at(10.0, 14.0)) == 3.0);     // beside the short side
    CHECK(sim::attack_distance(w, box, at(16.0, 15.0)) == 5.0);     // diagonal from the corner (3,4,5)
    const Entity unit = s.spawn(at(40.0, 40.0));
    CHECK(sim::attack_distance(w, unit, at(43.0, 44.0)) == 5.0);    // plain units: center distance
}

TEST_CASE("obstacles: a short-range unit can pull down a big building from its edge", "[obstacle][chase]") {
    Scene s(open_map({0.5}));
    // 10x10 building, range 3 << its half size 5: the center is unreachable and out of any swing's reach.
    const Entity house = s.add_obstacle(
        Command::spawn_obstacle_box(at(30.0, 30.0), 5.0, 5.0, 2).with_health(100.0, core::PlayerId{}, 9));
    const Entity unit = s.spawn(at(10.0, 30.0), 0.5);
    s.tick({Command::attack_target(unit, house, 6.0)});
    s.run(60 * 15);
    CHECK_FALSE(s.world.world().is_alive(house));
    const double x = s.pos(unit).x;
    CHECK(x < 25.0);  // it never entered the footprint
    CHECK(x > 15.0);  // and did walk up to it
    s.tick();
    CHECK_FALSE(s.nav().grid(0).blocked(Cell{30, 30}));
}

TEST_CASE("obstacles: attacking a building replays bit-exact", "[obstacle][replay]") {
    auto run = [](int) {
        Scene s(open_map({0.5}));
        const Entity house = s.add_obstacle(
            Command::spawn_obstacle_box(at(30.0, 30.0), 5.0, 5.0, 2).with_health(100.0, core::PlayerId{}, 9));
        const Entity a = s.spawn(at(10.0, 30.0), 0.5);
        const Entity b = s.spawn(at(10.0, 36.0), 0.5);
        s.tick({Command::attack_target(a, house, 6.0), Command::attack_target(b, house, 6.0)});
        s.run(60 * 10);
        return sim::world_checksum(s.world);
    };
    CHECK(run(0) == run(1));
}

namespace {
std::vector<sim::SimEvent> events_of(Scene& s, sim::SimEvent::Type t) {
    std::vector<sim::SimEvent> out;
    for (const auto& e : s.world.drain_events()) { if (e.type == t) out.push_back(e); }
    return out;
}
Obstacle box_footprint(double hx, double hy) {
    Obstacle o; o.half_x = hx; o.half_y = hy; o.shape = Obstacle::kBox; return o;
}
}  // namespace

TEST_CASE("placement: a free spot is accepted and creates the building", "[placement]") {
    Scene s(open_map());
    s.world.set_events_enabled(true);
    s.tick({Command::place_building_box(at(30.0, 30.0), 3.0, 3.0, core::PlayerId{1}, 0, 2).with_health(500.0, core::PlayerId{1}, 0)});
    CHECK(s.nav().obstacle_count() == 1);
    CHECK(s.nav().grid(0).blocked(Cell{30, 30}));
    const auto placed = events_of(s, sim::SimEvent::Type::BuildingPlaced);
    REQUIRE(placed.size() == 1);
    CHECK(s.world.world().has<sim::components::Health>(placed[0].target));
    CHECK(s.world.world().get<sim::components::Owner>(placed[0].target).player == core::PlayerId{1});
}

TEST_CASE("placement: every rule refuses with its own reason", "[placement]") {
    NavGrid g2(1.0, 0.0, 0.0, 60, 60);
    (void)g2.block_rect(10.0, 10.0, 14.0, 14.0);  // a cliff
    Scene s(NavMap::create(std::move(g2), {0.5}));
    (void)s.add_obstacle(Command::spawn_obstacle_circle(at(40.0, 40.0), 2.0, 1));  // a tree
    (void)s.spawn(at(20.0, 20.0), 1.0);                                              // a unit with radius 1
    const auto fp = box_footprint(2.0, 2.0);
    using R = sim::PlacementResult;
    CHECK(s.world.check_placement(at(30.0, 30.0), fp) == R::Ok);
    CHECK(s.world.check_placement(at(1.0, 30.0), fp) == R::OutOfBounds);
    CHECK(s.world.check_placement(at(30.0, 59.0), fp) == R::OutOfBounds);
    CHECK(s.world.check_placement(at(12.0, 12.0), fp) == R::BlockedTerrain);
    CHECK(s.world.check_placement(at(15.5, 12.0), fp) == R::BlockedTerrain);  // only its edge touches the cliff
    CHECK(s.world.check_placement(at(40.0, 43.5), fp) == R::OverlapsObstacle);
    CHECK(s.world.check_placement(at(40.0, 45.0), fp) == R::Ok);
    CHECK(s.world.check_placement(at(22.5, 20.0), fp) == R::UnitsInTheWay);  // unit radius 1 reaches x=21.5
    CHECK(s.world.check_placement(at(24.0, 20.0), fp) == R::Ok);
    CHECK(s.world.check_placement(at(30.0, 30.0), box_footprint(0.0, 1.0)) == R::InvalidFootprint);
}

TEST_CASE("placement: the minimum gap rule keeps buildings apart", "[placement]") {
    Scene s(open_map());
    (void)s.add_obstacle(Command::spawn_obstacle_box(at(30.0, 30.0), 3.0, 3.0));
    const auto fp = box_footprint(3.0, 3.0);
    CHECK(s.world.check_placement(at(36.5, 30.0), fp) == sim::PlacementResult::Ok);
    sim::PlacementRules rules;
    rules.min_gap = 2.0;
    s.world.set_placement_rules(rules);
    CHECK(s.world.check_placement(at(36.5, 30.0), fp) == sim::PlacementResult::OverlapsObstacle);
    CHECK(s.world.check_placement(at(38.5, 30.0), fp) == sim::PlacementResult::Ok);
}

TEST_CASE("placement: a refused PlaceBuilding creates nothing and says why", "[placement]") {
    Scene s(open_map());
    s.world.set_events_enabled(true);
    (void)s.spawn(at(30.0, 30.0), 0.5);
    s.tick({Command::place_building_box(at(30.0, 30.0), 3.0, 3.0, core::PlayerId{1}, 0)});
    CHECK(s.nav().obstacle_count() == 0);
    const auto rejected = events_of(s, sim::SimEvent::Type::BuildingRejected);
    REQUIRE(rejected.size() == 1);
    CHECK(rejected[0].value == static_cast<double>(sim::PlacementResult::UnitsInTheWay));
}

TEST_CASE("placement: two requests for the same spot in one tick - the first wins", "[placement]") {
    Scene s(open_map());
    s.world.set_events_enabled(true);
    s.tick({Command::place_building_box(at(30.0, 30.0), 3.0, 3.0, core::PlayerId{1}, 0),
            Command::place_building_box(at(32.0, 30.0), 3.0, 3.0, core::PlayerId{2}, 1)});
    CHECK(s.nav().obstacle_count() == 1);
    int placed = 0;
    int rejected = 0;
    for (const auto& e : s.world.drain_events()) {
        if (e.type == sim::SimEvent::Type::BuildingPlaced) ++placed;
        if (e.type == sim::SimEvent::Type::BuildingRejected) {
            ++rejected;
            CHECK(e.value == static_cast<double>(sim::PlacementResult::OverlapsObstacle));
        }
    }
    CHECK(placed == 1);
    CHECK(rejected == 1);
}

TEST_CASE("placement: a recording with accepted and refused buildings plays back bit-exact", "[placement][replay]") {
    sim::ReplayRecorder rec(5, 1.0 / 60.0, 30);
    rec.set_nav_map(open_map({0.5}));
    (void)rec.submit(Command::spawn_unit(at(10.0, 10.0), core::PlayerId{1}, 0, 100.0, 10.0, 3.0, 0.5));
    rec.step({Command::place_building_box(at(30.0, 30.0), 3.0, 3.0, core::PlayerId{1}, 0)
                  .with_health(300.0, core::PlayerId{1}, 0)});
    rec.step({Command::place_building_box(at(31.0, 30.0), 3.0, 3.0, core::PlayerId{1}, 0)});  // refused: overlaps
    for (int i = 0; i < 120; ++i) rec.step();
    const sim::ReplayRecording recording = rec.finish();
    sim::ReplayPlayer player(recording);
    while (player.step_tick()) {}
    CHECK_FALSE(player.desynced());
    CHECK(player.final_checksum_matches());
    CHECK(player.sim().nav_world()->obstacle_count() == 1);
}
