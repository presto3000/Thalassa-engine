// Lane creeps (docs/lane_creeps.md; systems/lane_creeps.hpp): Dota's target priority (creeps before heroes), hero
// aggro (an attack order or a swing at an enemy hero pulls that hero's creeps nearby for a while; an attack order on an
// ally drops it), giving up a chase the creep can not win (no following a hero forever), the rules in GameData, and
// snapshots of the creeps' state.

#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/sim_world.hpp"

using namespace thalassa;
using core::PlayerId;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::SimWorld;
namespace comp = sim::components;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

constexpr std::uint32_t kRadiantPlayer = 1;
constexpr std::uint32_t kDirePlayer = 2;
constexpr std::uint32_t kCreepPlayer = 0;  // lane creeps belong to no player
constexpr int kRadiant = 0;
constexpr int kDire = 1;
constexpr int kTicksPerSecond = 60;

std::shared_ptr<const sim::GameData> data_with(std::vector<sim::UnitDef> units, const sim::EconomyRules& rules) {
    sim::GameDataTables tables = sim::GameData::builtin()->tables();
    tables.units = std::move(units);
    tables.economy = rules;
    tables.waves.clear();
    return sim::GameData::create(std::move(tables));
}

// The built-in content without couriers: these tests are about creeps and heroes, and a hero's courier waiting where
// the hero spawned would be one more target (the courier's own place in the priority has its own test).
std::shared_ptr<const sim::GameData> no_courier_data() {
    const sim::GameData& base = *sim::GameData::builtin();
    sim::EconomyRules rules = base.economy();
    rules.courier_unit = 0;
    auto data = data_with(base.tables().units, rules);
    REQUIRE(data != nullptr);
    return data;
}

// The built-in content (no couriers) with the footman hero as fast as a lane creep: it can walk away from one, never
// outrun it. `leash`: EconomyRules::lane_creep_leash_radius (meters; the default keeps the built-in 8 m).
std::shared_ptr<const sim::GameData> even_speed_data(double leash = 8.0) {
    const sim::GameData& base = *sim::GameData::builtin();
    std::vector<sim::UnitDef> units = base.tables().units;
    for (sim::UnitDef& u : units) {
        if (u.id == sim::kUnitFootman) u.move_speed = 5.5;
    }
    sim::EconomyRules rules = base.economy();
    rules.courier_unit = 0;
    rules.lane_creep_leash_radius = leash;
    auto data = data_with(std::move(units), rules);
    REQUIRE(data != nullptr);
    return data;
}

struct Match {
    Match() : Match(no_courier_data()) {}
    explicit Match(std::shared_ptr<const sim::GameData> data) : world(1) { world.set_game_data(std::move(data)); }
    SimWorld world;
    void order(const Command& command) { (void)world.submit(command); }
    void tick() { world.tick(SimTick{world.ticks_simulated()}, {}); }
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) tick();
    }
    Entity spawn(std::uint32_t def, Vec3 p, int team, std::uint32_t player) {
        const sim::CommandContext ctx = world.command_context();
        return sim::apply_commands(world.world(), {Command::spawn_from_def(def, p, PlayerId{player}, team)}, &ctx).at(0);
    }
    Entity hero(Vec3 p, int team) { return spawn(sim::kUnitFootman, p, team, team == kRadiant ? kRadiantPlayer : kDirePlayer); }
    // A melee lane creep walking its lane toward `goal`.
    Entity creep(Vec3 p, int team, Vec3 goal) {
        const Entity e = spawn(sim::kUnitMeleeCreep, p, team, kCreepPlayer);
        order(Command::attack_move_to(e, goal, 5.5));
        return e;
    }
    // A melee lane creep standing still (no lane order): it only hits what comes into its attack range.
    Entity idle_creep(Vec3 p, int team) { return spawn(sim::kUnitMeleeCreep, p, team, kCreepPlayer); }
    Entity chase_target(Entity e) {
        const auto& w = world.world();
        return w.has<comp::Chase>(e) ? w.get<comp::Chase>(e).target : Entity{};
    }
    const comp::LaneCreepAI& ai(Entity e) { return world.world().get<comp::LaneCreepAI>(e); }
    Vec3 position(Entity e) { return world.world().get<comp::Position>(e).value; }
    void kill(Entity victim) {
        (void)sim::apply_damage(world.world(), sim::make_damage(world.world(), Entity{}, victim, 1.0e6, comp::DamageType::Pure));
    }
};

}  // namespace

TEST_CASE("lane creeps: made from a LaneCreep UnitDef they carry the lane creep rules, nobody else does", "[lanecreep]") {
    Match m;
    const auto& w = m.world.world();
    CHECK(w.has<comp::LaneCreepAI>(m.idle_creep(at(0, 0), kRadiant)));
    CHECK(w.has<comp::LaneCreepAI>(m.spawn(sim::kUnitRangedCreep, at(2, 0), kRadiant, kCreepPlayer)));
    CHECK_FALSE(w.has<comp::LaneCreepAI>(m.hero(at(4, 0), kRadiant)));
    CHECK_FALSE(w.has<comp::LaneCreepAI>(m.spawn(sim::kUnitWasp, at(6, 0), comp::kNeutralTeam, kCreepPlayer)));
}

TEST_CASE("lane creeps: an enemy creep is fought before a nearer enemy hero; the hero only when no creep is left", "[lanecreep][priority]") {
    Match m;
    const Entity creep = m.creep(at(0, 0), kRadiant, at(0, 30));
    const Entity hero = m.hero(at(0, 2), kDire);          // nearer, and it even hits the creep (no aggro: not a hero)
    const Entity enemy_creep = m.idle_creep(at(0, 4), kDire);
    m.run(2);  // the first tick's acquisition sees the spatial index of before the spawns (empty)
    CHECK(m.chase_target(creep) == enemy_creep);
    m.run(30);
    CHECK(m.chase_target(creep) == enemy_creep);  // keeps its target while the hero stands nearer
    m.kill(enemy_creep);
    m.run(2);
    CHECK(m.chase_target(creep) == hero);
}

TEST_CASE("lane creeps: an enemy courier comes after creeps and heroes", "[lanecreep][priority][courier]") {
    Match m(sim::GameData::builtin());  // with couriers
    const Entity creep = m.creep(at(0, 0), kRadiant, at(0, 30));
    const Entity hero = m.hero(at(0, 4), kDire);  // its courier waits where it spawned, as near as the hero
    const Entity courier = sim::courier_of(m.world.world(), PlayerId{kDirePlayer});
    REQUIRE(courier.is_valid());
    m.world.world().get<comp::Position>(courier).value = at(0, 3);  // nearer than the hero
    m.run(2);
    CHECK(m.chase_target(creep) == hero);
    m.kill(hero);
    m.run(3);
    CHECK(m.chase_target(creep) == courier);  // nothing better left
}

TEST_CASE("lane creeps: a creep chases a hero for 3 s at most and walks on along its lane", "[lanecreep][giveup]") {
    // The owner's report: a lane creep followed a hero forever. The hero is as fast as the creep and walks away, so it
    // stays within the creep's acquisition range; the leash is out of the way here (100 m) to show the time limit.
    Match m(even_speed_data(100.0));
    const Entity creep = m.creep(at(0, 0), kRadiant, at(-40, 0));
    const Entity hero = m.hero(at(3.5, 0), kDire);
    m.run(2);
    REQUIRE(m.chase_target(creep) == hero);
    m.order(Command::move_to(hero, at(100, 0), 5.5));

    const int give_up_ticks = 3 * kTicksPerSecond;  // EconomyRules::lane_creep_give_up_seconds
    m.run(give_up_ticks - 20);
    CHECK(m.chase_target(creep) == hero);  // still after it: it chases for a while
    m.run(30);
    CHECK_FALSE(m.chase_target(creep).is_valid());
    CHECK(m.ai(creep).given_up == hero);
    CHECK(m.world.world().get<comp::AttackMove>(creep).phase == comp::AttackMove::kWalking);

    const double gave_up_x = m.position(creep).x;
    m.run(2 * kTicksPerSecond);
    CHECK(m.position(creep).x < gave_up_x - 5.0);                          // back along its lane
    CHECK((m.position(hero) - m.position(creep)).length() > 10.0);        // the hero is free
    CHECK_FALSE(m.chase_target(creep).is_valid());
}

TEST_CASE("lane creeps: a creep does not follow a hero away from its lane (the leash)", "[lanecreep][giveup][leash]") {
    Match m(even_speed_data());  // leash 8 m around where the creep left its lane
    const Entity creep = m.creep(at(0, 0), kRadiant, at(0, 40));  // its lane runs along +y
    const Entity hero = m.hero(at(3, 0), kDire);
    m.run(2);
    REQUIRE(m.chase_target(creep) == hero);
    m.order(Command::move_to(hero, at(60, 0), 5.5));  // away from the lane, as fast as the creep

    m.run(60);  // the hero is past 8 m from where the creep left its lane within ~1 s
    CHECK_FALSE(m.chase_target(creep).is_valid());
    CHECK(m.ai(creep).given_up == hero);
    for (int i = 0; i < 5 * kTicksPerSecond; ++i) {  // past the given-up time too: the hero stays past the leash
        m.run(1);
        REQUIRE(m.chase_target(creep) != hero);
    }
    CHECK(m.position(creep).y > 20.0);          // on along its lane
    CHECK(std::abs(m.position(creep).x) < 4.0);  // it never strayed far from it
}

TEST_CASE("lane creeps: a creep caught by a hero's aggro walks back to its lane afterwards", "[lanecreep][leash][aggro]") {
    Match m;
    const Entity attacker = m.hero(at(0, 0), kRadiant);
    const Entity victim = m.hero(at(3, 0), kDire);
    const Entity creep = m.creep(at(0, 3), kDire, at(0, 40));
    m.run(2);
    m.order(Command::attack_target(attacker, victim, 6.0));
    m.order(Command::move_to(attacker, at(-30, 0), 6.0));  // pulls the creep west, away from its lane
    m.run(150);  // the 2.3 s aggro is over
    CHECK(m.chase_target(creep) != attacker);
    const double pulled_x = m.position(creep).x;
    CHECK(pulled_x < -5.0);
    m.run(3 * kTicksPerSecond);
    CHECK(m.chase_target(creep) != attacker);
    CHECK(m.position(creep).y > 10.0);  // on along its lane
}

TEST_CASE("lane creeps: a target farther than the acquisition range is given up at once", "[lanecreep][giveup]") {
    Match m;  // the footman (6 m/s) outruns a creep (5.5 m/s)
    const Entity creep = m.creep(at(0, 0), kRadiant, at(-40, 0));
    const Entity hero = m.hero(at(4.5, 0), kDire);
    m.run(2);
    REQUIRE(m.chase_target(creep) == hero);
    m.order(Command::move_to(hero, at(100, 0), 6.0));
    // 0.5 m/s faster: from 4.5 m it is past the 5 m acquisition range within ~1.2 s (the creep's 3 s give-up time).
    m.run(90);
    CHECK_FALSE(m.chase_target(creep).is_valid());
    CHECK(m.ai(creep).given_up == hero);
}

TEST_CASE("lane creeps: an attack order on an enemy hero pulls that hero's creeps nearby for 2.3 s (the aggro trick)", "[lanecreep][aggro]") {
    Match m;
    const Entity attacker = m.hero(at(0, 0), kRadiant);
    const Entity victim = m.hero(at(3, 0), kDire);
    const Entity creep = m.creep(at(0, 3), kDire, at(0, 30));     // within 5 m of the attacker
    const Entity far_creep = m.creep(at(-9, 0), kDire, at(-40, 0));  // 9 m away: not pulled
    const Entity bait = m.idle_creep(at(0, 5), kRadiant);
    m.run(5);
    REQUIRE(m.chase_target(creep) == bait);  // a creep before the hero

    // Dota's aggro trick: an attack order on the hero, then step back at once (no swing is ever made).
    m.order(Command::attack_target(attacker, victim, 6.0));
    m.order(Command::move_to(attacker, at(-2, 0), 6.0));
    CHECK(m.ai(creep).aggro_target == attacker);
    CHECK(m.ai(far_creep).aggro_ticks == 0);
    m.tick();
    CHECK(m.chase_target(creep) == attacker);  // drops the creep it was fighting
    CHECK_FALSE(m.chase_target(far_creep).is_valid());

    const int aggro_ticks = 138;  // 2.3 s at 60 Hz (EconomyRules::lane_creep_aggro_seconds)
    m.run(aggro_ticks - 10);
    CHECK(m.chase_target(creep) == attacker);  // follows it wherever it goes while the aggro lasts
    m.run(15);
    CHECK(m.chase_target(creep) == bait);  // then back to the creep: creeps come before heroes
    CHECK(m.ai(creep).aggro_ticks == 0);
}

TEST_CASE("lane creeps: a hero swinging at an enemy hero draws the aggro of that hero's creeps nearby", "[lanecreep][aggro]") {
    Match m;
    const Entity attacker = m.hero(at(0, 0), kRadiant);
    (void)m.hero(at(2, 0), kDire);  // within the footman's 2.5 m: they auto-attack each other
    const Entity creep = m.creep(at(0, 3.5), kDire, at(0, 30));
    (void)m.idle_creep(at(0, 5.5), kRadiant);  // what the creep would rather fight
    m.run(3);
    CHECK(m.chase_target(creep) == attacker);
    CHECK(m.ai(creep).aggro_target == attacker);
}

TEST_CASE("lane creeps: an attack order on an allied unit drops the aggro drawn on the hero (de-aggro)", "[lanecreep][aggro]") {
    Match m;
    const Entity attacker = m.hero(at(0, 0), kRadiant);
    const Entity victim = m.hero(at(3, 0), kDire);
    const Entity creep = m.creep(at(0, 3), kDire, at(0, 30));
    const Entity ally = m.idle_creep(at(0, 5), kRadiant);
    m.run(5);
    m.order(Command::attack_target(attacker, victim, 6.0));
    m.order(Command::move_to(attacker, at(-6, -6), 6.0));
    m.tick();
    REQUIRE(m.chase_target(creep) == attacker);

    m.order(Command::attack_target(attacker, ally, 6.0));  // a deny attempt on its own creep
    CHECK(m.ai(creep).aggro_ticks == 0);
    m.tick();
    CHECK(m.chase_target(creep) == ally);  // the nearest enemy creep again
}

TEST_CASE("lane creeps: GameData checks and keeps the lane creep rules", "[lanecreep][gamedata]") {
    const sim::GameData& base = *sim::GameData::builtin();
    CHECK(base.economy().lane_creep_aggro_radius == 5.0);
    CHECK(base.economy().lane_creep_aggro_seconds == 2.3);
    CHECK(base.economy().lane_creep_give_up_seconds == 3.0);
    CHECK(base.economy().lane_creep_leash_radius == 8.0);

    sim::EconomyRules rules = base.economy();
    rules.lane_creep_aggro_radius = 7.0;
    rules.lane_creep_aggro_seconds = 1.5;
    rules.lane_creep_give_up_seconds = 4.0;
    rules.lane_creep_leash_radius = 12.0;
    const auto changed = data_with(base.tables().units, rules);
    REQUIRE(changed != nullptr);
    CHECK(changed->hash() != base.hash());
    const auto copy = sim::GameData::deserialize(changed->serialize());
    REQUIRE(copy != nullptr);
    CHECK(copy->hash() == changed->hash());
    CHECK(copy->economy().lane_creep_aggro_radius == 7.0);
    CHECK(copy->economy().lane_creep_aggro_seconds == 1.5);
    CHECK(copy->economy().lane_creep_give_up_seconds == 4.0);
    CHECK(copy->economy().lane_creep_leash_radius == 12.0);

    rules = base.economy();
    rules.lane_creep_aggro_radius = -1.0;
    CHECK(data_with(base.tables().units, rules) == nullptr);
    rules = base.economy();
    rules.lane_creep_aggro_seconds = 120.0;
    CHECK(data_with(base.tables().units, rules) == nullptr);
    rules = base.economy();
    rules.lane_creep_give_up_seconds = 0.0;  // would give up every chase at once
    CHECK(data_with(base.tables().units, rules) == nullptr);
    rules = base.economy();
    rules.lane_creep_leash_radius = -1.0;
    CHECK(data_with(base.tables().units, rules) == nullptr);
}

TEST_CASE("lane creeps: aggro and given-up targets survive snapshots exactly", "[lanecreep][replay]") {
    Match a(even_speed_data());
    const Entity attacker = a.hero(at(0, 0), kRadiant);
    const Entity victim = a.hero(at(3, 0), kDire);
    (void)a.creep(at(0, 3), kDire, at(0, 30));
    const Entity runner_creep = a.creep(at(20, 0), kRadiant, at(-20, 0));
    const Entity runner = a.hero(at(23.5, 0), kDire);
    a.run(2);
    a.order(Command::attack_target(attacker, victim, 6.0));
    a.order(Command::move_to(runner, at(100, 0), 5.5));
    a.run(60);  // mid-aggro, mid-chase

    core::serialization::ByteWriter w;
    sim::save_world(a.world, w);
    SimWorld c(1);
    c.set_game_data(a.world.game_data());
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(c, r);
    CHECK(sim::world_checksum(c) == sim::world_checksum(a.world));
    for (int i = 0; i < 300; ++i) {  // past the aggro and the give-up
        a.tick();
        c.tick(SimTick{c.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(c) == sim::world_checksum(a.world));
    CHECK(c.world().get<comp::LaneCreepAI>(runner_creep).chased != runner);  // gave the runner up, in both worlds alike
}
