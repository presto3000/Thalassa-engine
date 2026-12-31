// Dota 2 map mechanics (docs/dota_map.md): buildings from UnitDefs (towers, the ancient), tower protection, the match
// result, trees (cut by items / area abilities, regrowth) and the costs a map with thousands of trees must not pay.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/random.hpp"
#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/nav/nav_map.hpp"
#include "thalassa/sim/nav/nav_world.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/trees.hpp"
#include "test_game_data.hpp"

using namespace thalassa;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::SimEvent;
using sim::SimWorld;
namespace comp = sim::components;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

// A copy of a GameData row (guarded: GCC's null analysis flags a plain *pointer in release builds).
template <typename T>
T copy_of(const T* row) {
    REQUIRE(row != nullptr);
    return row != nullptr ? *row : T{};
}

std::shared_ptr<const sim::nav::NavMap> open_map() {
    return sim::nav::NavMap::create(sim::nav::NavGrid(0.5, 0.0, 0.0, 160, 160), {0.5});
}

// The built-in content without fog (these tests are about buildings and trees, not vision), optionally with another
// tree regrowth time.
std::shared_ptr<const sim::GameData> map_data(double regrow_seconds = 300.0) {
    sim::GameDataTables tables = sim::test::builtin_without_fog()->tables();
    tables.economy.tree_regrow_seconds = regrow_seconds;
    return sim::GameData::create(std::move(tables));
}

struct Map {
    explicit Map(std::shared_ptr<const sim::GameData> data = map_data()) {
        world.set_game_data(std::move(data));
        world.set_nav_map(open_map());
        world.set_events_enabled(true);
    }
    static core::PlayerId player(int team) { return core::PlayerId{static_cast<std::uint32_t>(team + 1)}; }
    Entity unit(std::uint32_t def, Vec3 p, int team) {
        return world.submit(Command::spawn_from_def(def, p, player(team), team)).at(0);
    }
    // Map buildings belong to a team, not to a player.
    Entity building(std::uint32_t def, Vec3 p, int team) {
        return world.submit(Command::spawn_from_def(def, p, core::PlayerId{}, team)).at(0);
    }
    Entity tree(Vec3 p, double radius = 0.6) { return world.submit(Command::spawn_tree(p, radius)).at(0); }
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    void run(int n) { for (int i = 0; i < n; ++i) tick(); }
    comp::Health& health(Entity e) { return world.world().get<comp::Health>(e); }
    bool blocked(Vec3 p) const {
        const sim::nav::NavGrid& grid = world.nav_world()->grid(0);
        const auto cell = grid.to_cell(p);
        return cell && grid.blocked(*cell);
    }
    std::vector<SimEvent> events_of(SimEvent::Type type) {
        std::vector<SimEvent> out;
        for (const SimEvent& ev : world.drain_events()) {
            if (ev.type == type) out.push_back(ev);
        }
        return out;
    }
    // A hero of `team` holding item `item` in slot 0 (bought at a shop next to it).
    Entity hero_with_item(std::uint32_t def, Vec3 p, int team, std::uint32_t item) {
        const Entity hero = unit(def, p, team);
        (void)world.submit(Command::spawn_shop(p, sim::kShopAll, 7.0, team));
        sim::grant_gold(world.world(), player(team), 5000);
        tick({Command::buy_item(hero, item)});
        REQUIRE(world.world().get<comp::Inventory>(hero).slots[0].item == item);
        return hero;
    }
    SimWorld world{21};
};

}  // namespace

TEST_CASE("dota map: a tower made from its UnitDef is a building that never moves and shoots enemies in range",
          "[dota_map][buildings]") {
    Map m;
    const Entity tower = m.building(sim::kUnitTowerTier1, at(20, 20), 0);
    const auto& w = m.world.world();
    REQUIRE(w.has<comp::Obstacle>(tower));
    REQUIRE(w.has<comp::Building>(tower));
    CHECK(w.get<comp::Obstacle>(tower).shape == comp::Obstacle::kCircle);
    CHECK(w.get<comp::Obstacle>(tower).half_x == 1.2);
    CHECK_FALSE(w.has<comp::Radius>(tower));
    CHECK(w.get<comp::UnitInfo>(tower).kind == static_cast<std::uint32_t>(comp::UnitKind::Building));
    CHECK(sim::is_building(w, tower));

    const Entity near = m.unit(sim::kUnitMeleeCreep, at(26, 20), 1);  // 6 m: inside the 7 m range
    const Entity far = m.unit(sim::kUnitMeleeCreep, at(20, 30), 1);   // 10 m
    m.tick({Command::move_to(tower, at(40, 40), 5.0)});               // buildings ignore move orders
    CHECK(m.blocked(at(20, 20)));
    CHECK_FALSE(w.has<comp::Destination>(tower));
    m.run(180);
    CHECK(w.get<comp::Position>(tower).value.x == 20.0);
    CHECK(m.health(near).current < m.health(near).max);
    CHECK(m.health(far).current == m.health(far).max);
}

TEST_CASE("dota map: the ancient is a box with no attack; footprints are bounded", "[dota_map][buildings]") {
    Map m;
    const Entity ancient = m.building(sim::kUnitAncient, at(20, 20), 0);
    const auto& w = m.world.world();
    CHECK_FALSE(w.has<comp::CombatStats>(ancient));
    CHECK(w.get<comp::Obstacle>(ancient).shape == comp::Obstacle::kBox);
    CHECK((w.get<comp::Building>(ancient).flags & sim::kUnitFlagAncient) != 0);
    m.tick();
    CHECK(m.blocked(at(22, 22)));
    CHECK_FALSE(m.blocked(at(24, 24)));
}

TEST_CASE("dota map: an idle unit next to a wide building attacks its outline", "[dota_map][buildings]") {
    Map m;
    const Entity ancient = m.building(sim::kUnitAncient, at(20, 20), 1);
    // 1 m from the box's edge, 3.5 m from its center: within the footman's 2.5 m range only by the outline.
    const Entity hero = m.unit(sim::kUnitFootman, at(20, 23.5), 0);
    m.run(90);
    CHECK(m.health(ancient).current < m.health(ancient).max);
    (void)hero;
}

TEST_CASE("dota map: a protected tower takes no damage and is no target until its protector falls",
          "[dota_map][buildings]") {
    Map m;
    const Entity t1 = m.building(sim::kUnitTowerTier1, at(10, 10), 1);
    const Entity t2 = m.building(sim::kUnitTowerTier2, at(30, 10), 1);
    (void)m.world.submit(Command::protect_building(t2, t1));
    auto& w = m.world.world();
    CHECK(sim::is_invulnerable(w, t2));
    CHECK_FALSE(sim::is_invulnerable(w, t1));
    CHECK(sim::apply_damage(w, sim::make_damage(w, Entity{}, t2, 500.0, comp::DamageType::Pure)) == 0.0);

    const Entity hero = m.unit(sim::kUnitFootman, at(30, 13), 0);  // 1.8 m from t2's outline
    m.tick({Command::set_cheats(hero, comp::kCheatGodMode), Command::attack_target(hero, t2, 6.0)});
    CHECK_FALSE(w.has<comp::Chase>(hero));  // the order on an invulnerable building is refused
    m.run(120);
    CHECK(m.health(t2).current == m.health(t2).max);  // and the idle hero does not swing at it

    m.health(t1).current = 0.0;
    m.tick();
    REQUIRE_FALSE(w.is_alive(t1));
    CHECK_FALSE(sim::is_invulnerable(w, t2));
    m.run(120);
    CHECK(m.health(t2).current < m.health(t2).max);
}

TEST_CASE("dota map: tier-4 towers fall open when any tier-3 tower falls; protection commands are checked",
          "[dota_map][buildings]") {
    Map m;
    const Entity t3a = m.building(sim::kUnitTowerTier3, at(10, 10), 1);
    const Entity t3b = m.building(sim::kUnitTowerTier3, at(10, 30), 1);
    const Entity t4 = m.building(sim::kUnitTowerTier4, at(30, 20), 1);
    const Entity hero = m.unit(sim::kUnitFootman, at(50, 50), 0);
    const std::uint32_t all = comp::Building::kWhileAllAlive;
    m.tick({Command::protect_building(t4, t3a, all), Command::protect_building(t4, t3b, all),
            Command::protect_building(t4, t3a, all),   // already listed: no second slot
            Command::protect_building(t4, t4, all),    // itself
            Command::protect_building(hero, t3a, all), // not a building
            Command::protect_building(t4, t3a, 7)});   // unknown rule
    auto& w = m.world.world();
    CHECK(w.get<comp::Building>(t4).protector_count == 2);
    CHECK(w.get<comp::Building>(t4).protection_rule == all);
    CHECK(sim::is_invulnerable(w, t4));
    m.health(t3b).current = 0.0;
    m.tick();
    CHECK_FALSE(sim::is_invulnerable(w, t4));  // t3a still stands, but one tier-3 is enough
}

TEST_CASE("dota map: abilities never hit buildings", "[dota_map][buildings][abilities]") {
    Map m;
    const Entity tower = m.building(sim::kUnitTowerTier1, at(20, 20), 1);
    const Entity creep = m.unit(sim::kUnitMeleeCreep, at(21.5, 21.5), 1);
    const Entity archer = m.unit(sim::kUnitArcher, at(10, 20), 0);
    m.tick({Command::set_cheats(archer, comp::kCheatAll), Command::grant_experience(archer, 240)});  // level 2: 2 points
    m.tick({Command::learn_ability(archer, 1), Command::learn_ability(archer, 0)});  // frost nova, fire bolt
    m.tick({Command::cast_ability(archer, 1, Entity{}, at(20, 20))});
    CHECK(m.health(tower).current == m.health(tower).max);
    CHECK(m.health(creep).current < m.health(creep).max);
    (void)m.world.drain_events();
    m.tick({Command::cast_ability(archer, 0, tower)});
    const auto failed = m.events_of(SimEvent::Type::AbilityFailed);
    REQUIRE(failed.size() == 1);
    CHECK(static_cast<sim::CastResult>(static_cast<int>(failed[0].value)) == sim::CastResult::BadTarget);
}

TEST_CASE("dota map: the fall of an ancient decides the match once", "[dota_map][buildings]") {
    Map m;
    const Entity radiant = m.building(sim::kUnitAncient, at(10, 10), 0);
    const Entity dire = m.building(sim::kUnitAncient, at(60, 60), 1);
    const Entity hero = m.unit(sim::kUnitFootman, at(10, 13.5), 1);  // next to the radiant ancient
    m.tick({Command::set_cheats(hero, comp::kCheatGodMode)});
    CHECK_FALSE(sim::match_result(m.world.world()));
    m.health(radiant).current = 5.0;
    (void)m.world.drain_events();
    m.run(90);
    REQUIRE_FALSE(m.world.world().is_alive(radiant));
    const auto result = sim::match_result(m.world.world());
    REQUIRE(result);
    CHECK(result->winner_team == 1);
    CHECK(result->loser_team == 0);
    const auto ended = m.events_of(SimEvent::Type::MatchEnded);
    REQUIRE(ended.size() == 1);
    CHECK(ended[0].value == 1.0);
    CHECK(ended[0].value2 == 0.0);

    m.health(dire).current = 0.0;  // decided already: nothing changes
    m.tick();
    CHECK(sim::match_result(m.world.world())->winner_team == 1);
    const auto* results = m.world.world().find_pool<comp::MatchResult>();
    CHECK((results != nullptr && results->size() == 1));
}

TEST_CASE("dota map: trees block paths, cannot be attacked, and a Quelling Blade cuts one in reach",
          "[dota_map][trees][items]") {
    Map m;
    const Entity tree = m.tree(at(20, 20));
    const Entity far_tree = m.tree(at(40, 20));
    const Entity hero = m.hero_with_item(sim::kUnitFootman, at(22, 20), 0, sim::kItemQuellingBlade);
    auto& w = m.world.world();
    CHECK(m.blocked(at(20, 20)));
    CHECK(sim::is_standing_tree(w, tree));

    m.tick({Command::attack_target(hero, tree, 6.0)});
    CHECK_FALSE(w.has<comp::Chase>(hero));  // no health: not attackable

    (void)m.world.drain_events();
    m.tick({Command::use_item(hero, 0, tree)});
    CHECK_FALSE(sim::is_standing_tree(w, tree));
    CHECK(w.get<comp::Tree>(tree).regrow_ticks == 300u * 60u - 1u);  // counted down once already, in the cut's tick
    const auto cut = m.events_of(SimEvent::Type::TreeCut);
    REQUIRE(cut.size() == 1);
    CHECK(cut[0].target == tree);
    m.tick();
    CHECK_FALSE(m.blocked(at(20, 20)));  // the space opened on the next obstacle sync

    m.run(241);  // the 4 s cooldown is over
    m.tick({Command::use_item(hero, 0, far_tree)});  // 18 m away
    CHECK(sim::is_standing_tree(w, far_tree));
    m.tick({Command::use_item(hero, 0, hero)});  // not a tree
    CHECK(w.get<comp::Inventory>(hero).slots[0].cooldown_ticks == 0);
}

TEST_CASE("dota map: a cut tree grows back after the regrowth time, once nobody stands in it", "[dota_map][trees]") {
    Map m(map_data(1.0));
    const Entity tree = m.tree(at(20, 20));
    const Entity hero = m.hero_with_item(sim::kUnitFootman, at(21.5, 20), 0, sim::kItemQuellingBlade);
    m.tick({Command::use_item(hero, 0, tree)});
    REQUIRE_FALSE(sim::is_standing_tree(m.world.world(), tree));
    m.tick({Command::move_to(hero, at(20, 20), 6.0)});  // onto the stump
    m.run(120);
    CHECK_FALSE(sim::is_standing_tree(m.world.world(), tree));  // due, but occupied
    (void)m.world.drain_events();
    m.tick({Command::move_to(hero, at(26, 20), 6.0)});
    m.run(90);
    CHECK(sim::is_standing_tree(m.world.world(), tree));
    CHECK(m.events_of(SimEvent::Type::TreeRegrown).size() == 1);
    m.tick();
    CHECK(m.blocked(at(20, 20)));
}

TEST_CASE("dota map: a tree-clearing area ability cuts every tree in its radius", "[dota_map][trees][abilities]") {
    Map m;
    std::vector<Entity> inside;
    for (int i = 0; i < 6; ++i) inside.push_back(m.tree(at(30.0 + i, 30.0 + (i % 2))));
    const Entity outside = m.tree(at(30, 39.5));  // 9.5 m from the aim point: meteor's radius is 8 m
    const Entity archer = m.unit(sim::kUnitArcher, at(30, 20), 0);
    m.tick({Command::set_cheats(archer, comp::kCheatAll), Command::grant_experience(archer, 2440)});  // level 6
    m.tick({Command::learn_ability(archer, 3)});
    m.tick({Command::cast_ability(archer, 3, Entity{}, at(32, 30))});
    for (const Entity t : inside) CHECK_FALSE(sim::is_standing_tree(m.world.world(), t));
    CHECK(sim::is_standing_tree(m.world.world(), outside));
}

TEST_CASE("dota map: trees stay out of the spatial index and an unchanged obstacle set costs no nav sync",
          "[dota_map][trees][nav]") {
    Map m;
    for (int i = 0; i < 400; ++i) (void)m.tree(at(5.0 + (i % 20) * 3.0, 5.0 + (i / 20) * 3.0));
    const Entity hero = m.unit(sim::kUnitFootman, at(1, 1), 0);
    m.tick();
    CHECK(m.world.spatial_index().size() == 2);  // the hero and its courier only
    const std::uint64_t revision = m.world.nav_world()->revision();
    CHECK(m.world.nav_world()->obstacle_count() == 400);
    m.run(30);
    CHECK(m.world.nav_world()->revision() == revision);
    REQUIRE(sim::cut_tree(m.world.world(), Entity(m.world.world().find_pool<comp::Tree>()->entities()[0]), 600, nullptr));
    m.tick();
    CHECK(m.world.nav_world()->revision() == revision + 1);
    CHECK(m.world.nav_world()->obstacle_count() == 399);
    (void)hero;
}

TEST_CASE("dota map: trees, buildings, protection and the match result survive snapshots and replays",
          "[dota_map][replay]") {
    sim::ReplayRecorder rec(5, 1.0 / 60.0, 30);
    rec.set_game_data(map_data(2.0));
    rec.set_nav_map(open_map());
    for (int i = 0; i < 20; ++i) (void)rec.submit(Command::spawn_tree(at(10.0 + i * 2.0, 40.0), 0.6));
    const Entity t1 = rec.submit(Command::spawn_from_def(sim::kUnitTowerTier1, at(30, 20), core::PlayerId{}, 1)).at(0);
    const Entity t2 = rec.submit(Command::spawn_from_def(sim::kUnitTowerTier2, at(50, 20), core::PlayerId{}, 1)).at(0);
    (void)rec.submit(Command::protect_building(t2, t1));
    (void)rec.submit(Command::spawn_from_def(sim::kUnitAncient, at(70, 70), core::PlayerId{}, 1));
    const Entity archer = rec.submit(Command::spawn_from_def(sim::kUnitArcher, at(20, 30), core::PlayerId{1}, 0)).at(0);
    rec.step({Command::set_cheats(archer, comp::kCheatAll), Command::grant_experience(archer, 2440)});
    rec.step({Command::learn_ability(archer, 3)});
    rec.step({Command::cast_ability(archer, 3, Entity{}, at(20, 38))});  // meteor: clears trees
    for (int i = 0; i < 6; ++i) {
        (void)rec.submit(Command::spawn_from_def(sim::kUnitMeleeCreep, at(20.0 + i, 22.0), core::PlayerId{1}, 0));
    }
    (void)rec.submit(Command::attack_move_to(archer, at(45, 22), 6.0));
    for (int i = 0; i < 300; ++i) rec.step();
    const sim::ReplayRecording recording = rec.finish();
    sim::ReplayPlayer player(recording);
    while (player.step_tick()) {}
    CHECK(player.final_checksum_matches());

    // Snapshot of a world with cut trees (some regrown), buildings, protection and a decided match.
    SimWorld& a = rec.sim();
    a.world().get<comp::Health>(rec.sim().world().find_pool<comp::Building>()->entities().back()).current = 0.0;
    a.tick(SimTick{a.ticks_simulated()}, {});
    REQUIRE(sim::match_result(a.world()));
    core::serialization::ByteWriter writer;
    sim::save_world(a, writer);
    SimWorld b(99);
    b.set_game_data(a.game_data());
    b.set_nav_map(a.nav_map());
    core::serialization::ByteReader reader(writer.bytes());
    sim::load_world(b, reader);
    REQUIRE(sim::world_checksum(b) == sim::world_checksum(a));
    CHECK(sim::match_result(b.world())->loser_team == 1);
    for (int i = 0; i < 200; ++i) {
        a.tick(SimTick{a.ticks_simulated()}, {});
        b.tick(SimTick{b.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(b) == sim::world_checksum(a));
    CHECK(b.nav_world()->obstacle_count() == a.nav_world()->obstacle_count());  // derived: synced at each tick's start
}

TEST_CASE("dota map: GameData checks buildings, tree abilities and keeps the new fields", "[dota_map][game_data]") {
    const sim::GameData& base = *sim::GameData::builtin();
    const auto copy = sim::GameData::deserialize(base.serialize());
    REQUIRE(copy);
    CHECK(copy->hash() == base.hash());
    CHECK(copy_of(copy->unit(sim::kUnitAncient)).flags == sim::kUnitFlagAncient);
    CHECK(copy_of(copy->unit(sim::kUnitAncient)).footprint_half_y == 2.5);
    CHECK(copy_of(copy->ability(sim::kAbilityMeteor)).flags == sim::kAbilityDestroysTrees);
    CHECK(copy_of(copy->ability(sim::kAbilityChopTree)).target == static_cast<std::uint32_t>(sim::AbilityTarget::Tree));
    CHECK(copy->economy().tree_regrow_seconds == 300.0);

    const auto with_unit = [&](sim::UnitDef changed) {
        std::vector<sim::UnitDef> units{std::move(changed)};
        return sim::GameData::create(std::move(units), base.modifiers());
    };
    sim::UnitDef tower = copy_of(base.unit(sim::kUnitTowerTier1));
    CHECK(with_unit(tower) != nullptr);
    sim::UnitDef walking = tower;
    walking.move_speed = 3.0;  // a building never moves
    CHECK(with_unit(walking) == nullptr);
    sim::UnitDef hero_with_footprint = copy_of(base.unit(sim::kUnitFootman));
    hero_with_footprint.footprint_half_x = 1.0;  // not a Building
    hero_with_footprint.radius = 0.0;
    hero_with_footprint.move_speed = 0.0;
    hero_with_footprint.abilities[0] = hero_with_footprint.abilities[1] = 0;
    hero_with_footprint.abilities[2] = hero_with_footprint.abilities[3] = 0;
    CHECK(with_unit(hero_with_footprint) == nullptr);
    sim::UnitDef huge = tower;
    huge.footprint_half_x = 6.0;  // beyond kMaxFootprintHalf
    CHECK(with_unit(huge) == nullptr);
    sim::UnitDef ancient_creep = copy_of(base.unit(sim::kUnitMeleeCreep));
    ancient_creep.flags = sim::kUnitFlagAncient;  // only a building can be an ancient
    CHECK(with_unit(ancient_creep) == nullptr);

    const auto with_ability = [&](sim::AbilityDef changed) {
        std::vector<sim::AbilityDef> abilities{std::move(changed)};
        return sim::GameData::create({}, base.modifiers(), std::move(abilities));
    };
    sim::AbilityDef chop = copy_of(base.ability(sim::kAbilityChopTree));
    CHECK(with_ability(chop) != nullptr);
    sim::AbilityDef area_chop = chop;
    area_chop.radius = 2.0;  // a tree target cuts one tree
    CHECK(with_ability(area_chop) == nullptr);
    sim::AbilityDef clearing_bolt = copy_of(base.ability(sim::kAbilityFireBolt));
    clearing_bolt.flags = sim::kAbilityDestroysTrees;  // needs an area
    CHECK(with_ability(clearing_bolt) == nullptr);
}

// Hidden (not part of the normal run: wall-clock numbers depend on the machine). Run it by hand to measure what a Dota
// map costs the simulation: thalassa_sim_tests "[.benchmark]" (docs/dota_map.md, "Performance").
TEST_CASE("dota map benchmark: tick cost of a 150 m map with 1600 trees, 24 buildings and 120 creeps",
          "[.benchmark][dota_map]") {
    SimWorld world(77);
    world.set_nav_map(sim::nav::NavMap::create(sim::nav::NavGrid(0.5, -80.0, -80.0, 320, 320), {0.5}));
    world.set_game_data(sim::GameData::builtin());  // with fog of war, like a match
    core::Rng layout(5);
    std::vector<Command> setup;
    int trees = 0;
    while (trees < 1600) {
        const double x = -74.0 + 148.0 * static_cast<double>(layout.next_u32() % 10000u) / 10000.0;
        const double y = -74.0 + 148.0 * static_cast<double>(layout.next_u32() % 10000u) / 10000.0;
        if (std::abs(x - y) < 8.0 || std::abs(x + y) < 8.0) continue;  // keep two diagonal lanes free
        setup.push_back(Command::spawn_tree(at(x, y), 0.6));
        ++trees;
    }
    for (int i = 0; i < 12; ++i) {
        const double d = -60.0 + 10.0 * i;
        setup.push_back(Command::spawn_from_def(sim::kUnitTowerTier1, at(d + 3.0, d), core::PlayerId{0}, i < 6 ? 0 : 1));
        setup.push_back(Command::spawn_from_def(sim::kUnitTowerTier2, at(d - 3.0, -d), core::PlayerId{0}, i < 6 ? 0 : 1));
    }
    world.tick(SimTick{0}, setup);
    std::vector<Command> creeps;
    for (int i = 0; i < 60; ++i) {
        creeps.push_back(Command::spawn_from_def(sim::kUnitMeleeCreep, at(-70.0 + (i % 6), -70.0 + (i / 6)), core::PlayerId{0}, 0));
        creeps.push_back(Command::spawn_from_def(sim::kUnitMeleeCreep, at(70.0 - (i % 6), 70.0 - (i / 6)), core::PlayerId{0}, 1));
    }
    for (const Command& c : creeps) (void)world.submit(c);
    std::vector<Command> orders;  // both waves walk the lanes to the other corner, fighting on the way
    world.world().each<comp::UnitInfo>([&](Entity e, const comp::UnitInfo& info) {
        if (info.def_id != sim::kUnitMeleeCreep) return;
        const bool radiant = world.world().get<comp::Team>(e).id == 0;
        orders.push_back(Command::attack_move_to(e, radiant ? at(70, 70) : at(-70, -70), 5.5));
    });
    world.tick(SimTick{world.ticks_simulated()}, orders);

    constexpr int kTicks = 1200;
    double total = 0.0;
    double worst = 0.0;
    for (int i = 0; i < kTicks; ++i) {
        const auto start = std::chrono::steady_clock::now();
        world.tick(SimTick{world.ticks_simulated()}, {});
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        total += ms;
        worst = std::max(worst, ms);
    }
    WARN("tick mean " << total / kTicks << " ms, worst " << worst << " ms over " << kTicks << " ticks; "
                      << world.nav_world()->obstacle_count() << " obstacles, spatial index " << world.spatial_index().size());
    CHECK(world.nav_world()->obstacle_count() >= 1600);
}
