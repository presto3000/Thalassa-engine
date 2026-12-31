#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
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

struct Match {
    Match() : world(1) {}
    SimWorld world;
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    Entity spawn(std::uint32_t def, Vec3 p, int team, std::uint32_t player) {
        const sim::CommandContext ctx = world.command_context();
        return sim::apply_commands(world.world(), {Command::spawn_from_def(def, p, PlayerId{player}, team)}, &ctx).at(0);
    }
    void kill(Entity killer, Entity victim) {
        (void)sim::apply_damage(world.world(), sim::make_damage(world.world(), killer, victim, 1.0e6, comp::DamageType::Pure));
        tick();
    }
    int xp(Entity e) { return world.world().get<comp::Experience>(e).xp; }
    int level(Entity e) { return world.world().get<comp::Experience>(e).level; }
};

}  // namespace

TEST_CASE("xp: heroes start at level 1 with a skill point; creeps have no experience", "[xp]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    const Entity creep = m.spawn(sim::kUnitMeleeCreep, at(5, 0), 1, 9);
    CHECK(m.level(hero) == 1);
    CHECK(m.world.world().get<comp::Experience>(hero).skill_points == 1);
    CHECK_FALSE(m.world.world().has<comp::Experience>(creep));
}

TEST_CASE("xp: a lone hero gets the whole creep bounty; kills pay gold and XP together", "[xp]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    m.kill(hero, m.spawn(sim::kUnitMeleeCreep, at(5, 0), 1, 9));
    CHECK(m.xp(hero) == 57);
    m.kill(hero, m.spawn(sim::kUnitRangedCreep, at(5, 0), 1, 9));
    CHECK(m.xp(hero) == 57 + 69);
}

TEST_CASE("xp: shared evenly (rounded down) among enemy heroes in range; far heroes get nothing", "[xp]") {
    Match m;
    const Entity h1 = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    const Entity h2 = m.spawn(sim::kUnitArcher, at(6, 0), 0, 2);
    const Entity far_hero = m.spawn(sim::kUnitFootman, at(500, 0), 0, 3);
    const Entity enemy_hero = m.spawn(sim::kUnitFootman, at(8, 0), 1, 4);  // victim's own side: no share
    m.kill(h1, m.spawn(sim::kUnitMeleeCreep, at(3, 0), 1, 9));
    CHECK(m.xp(h1) == 28);  // 57 / 2
    CHECK(m.xp(h2) == 28);
    CHECK(m.xp(far_hero) == 0);
    CHECK(m.xp(enemy_hero) == 0);
}

TEST_CASE("xp: the killer always gets a share, however far; with no hero near the XP is lost", "[xp]") {
    Match m;
    const Entity sniper = m.spawn(sim::kUnitArcher, at(0, 0), 0, 1);
    m.kill(sniper, m.spawn(sim::kUnitMeleeCreep, at(200, 0), 1, 9));  // victim is far from everybody
    CHECK(m.xp(sniper) == 57);

    const Entity enemy_creep = m.spawn(sim::kUnitMeleeCreep, at(400, 0), 1, 8);
    const Entity my_creep = m.spawn(sim::kUnitMeleeCreep, at(401, 0), 0, 9);
    m.kill(my_creep, enemy_creep);  // a creep killed it and no hero is near
    CHECK(m.xp(sniper) == 57);
}

TEST_CASE("xp: denied creep gives enemy heroes half, denied hero gives nothing", "[xp]") {
    Match m;
    const Entity mine = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    const Entity enemy = m.spawn(sim::kUnitFootman, at(4, 0), 1, 2);
    m.kill(mine, m.spawn(sim::kUnitMeleeCreep, at(2, 0), 0, 9));  // I deny my own creep
    CHECK(m.xp(mine) == 0);
    CHECK(m.xp(enemy) == 28);  // 57 / 2

    const Entity buddy = m.spawn(sim::kUnitArcher, at(1, 1), 0, 3);
    m.kill(mine, buddy);  // deny a hero
    CHECK(m.xp(enemy) == 28);
}

TEST_CASE("xp: a hero kill is worth 100 + 13 % of the victim's XP, and gold scales with its level", "[xp][economy]") {
    Match m;
    const Entity killer = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    const Entity victim = m.spawn(sim::kUnitArcher, at(5, 0), 1, 2);
    REQUIRE(sim::grant_xp(m.world.world(), *m.world.game_data(), victim, 1760, nullptr) == 4);  // level 5
    const int gold_before = sim::gold_of(m.world.world(), PlayerId{1});
    m.kill(killer, victim);
    CHECK(m.xp(killer) == 100 + 228);  // 100 + floor(0.13 * 1760)
    CHECK(sim::gold_of(m.world.world(), PlayerId{1}) - gold_before == 125 + 8 * 5);
}

TEST_CASE("xp: level-ups grow the hero's base stats and give skill points", "[xp]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    auto& w = m.world.world();
    const double hp = w.get<comp::Health>(hero).max;
    const double dmg = w.get<comp::CombatStats>(hero).attack_damage;
    const double armor = w.get<comp::Defense>(hero).armor;
    const double mana = w.get<comp::Mana>(hero).max;

    CHECK(sim::grant_xp(w, *m.world.game_data(), hero, 239, nullptr) == 0);
    CHECK(sim::grant_xp(w, *m.world.game_data(), hero, 1, nullptr) == 1);
    CHECK(m.level(hero) == 2);
    CHECK(w.get<comp::Experience>(hero).skill_points == 2);
    CHECK(w.get<comp::Health>(hero).max == hp + 90.0);
    CHECK(w.get<comp::Health>(hero).current == hp + 90.0);
    CHECK(w.get<comp::CombatStats>(hero).attack_damage == dmg + 3.0);
    CHECK(w.get<comp::Defense>(hero).armor == armor + 0.3);
    CHECK(w.get<comp::Mana>(hero).max == mana + 30.0);

    // Several levels at once, then the cap at level 30.
    CHECK(sim::grant_xp(w, *m.world.game_data(), hero, 100000, nullptr) == 28);
    CHECK(m.level(hero) == 30);
    CHECK(sim::grant_xp(w, *m.world.game_data(), hero, 100, nullptr) == 0);
    CHECK(w.get<comp::Experience>(hero).skill_points == 30);
    CHECK(sim::grant_xp(w, *m.world.game_data(), Entity{}, 100, nullptr) == 0);
    CHECK(sim::grant_xp(w, *m.world.game_data(), hero, -5, nullptr) == 0);
}

TEST_CASE("xp: events announce XP and level-ups", "[xp][events]") {
    Match m;
    m.world.set_events_enabled(true);
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    m.kill(hero, m.spawn(sim::kUnitMeleeCreep, at(3, 0), 1, 9));
    (void)sim::grant_xp(m.world.world(), *m.world.game_data(), hero, 300, nullptr);
    m.kill(hero, m.spawn(sim::kUnitMeleeCreep, at(3, 0), 1, 9));
    bool xp_seen = false;
    for (const auto& e : m.world.drain_events()) xp_seen |= e.type == sim::SimEvent::Type::XpGained && e.value == 57.0;
    CHECK(xp_seen);

    // grant_xp with an event buffer reports the level-up.
    sim::EventBuffer buf;
    buf.set_enabled(true);
    (void)sim::grant_xp(m.world.world(), *m.world.game_data(), hero, 1000, &buf);
    bool level_seen = false;
    for (const auto& e : buf.drain()) level_seen |= e.type == sim::SimEvent::Type::LevelUp;
    CHECK(level_seen);
}

TEST_CASE("xp: experience survives snapshots and replays bit-exactly", "[xp][replay]") {
    auto play = [](Match& m) {
        const Entity h = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
        for (int i = 0; i < 12; ++i) m.kill(h, m.spawn(sim::kUnitRangedCreep, at(3, i), 1, 9));
        return h;
    };
    Match a, b;
    const Entity ha = play(a);
    (void)play(b);
    CHECK(sim::world_checksum(a.world) == sim::world_checksum(b.world));
    CHECK(a.xp(ha) == 12 * 69);
    CHECK(a.level(ha) == 3);  // 828 XP: passed 240 and 640, not 1160

    core::serialization::ByteWriter w;
    sim::save_world(a.world, w);
    SimWorld c(1);
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(c, r);
    CHECK(sim::world_checksum(c) == sim::world_checksum(a.world));
    CHECK(c.world().get<comp::Experience>(ha).xp == 12 * 69);
}

TEST_CASE("xp: economy data validation", "[xp][data]") {
    const auto copy = sim::GameData::deserialize(sim::GameData::builtin()->serialize());
    REQUIRE(copy != nullptr);
    CHECK(copy->economy().level_xp == sim::default_level_xp());
    CHECK(copy->hash() == sim::GameData::builtin()->hash());

    sim::UnitDef u;
    u.id = 1;
    u.name = "x";
    sim::EconomyRules rules;
    rules.level_xp = {100, 100};  // not increasing
    CHECK(sim::GameData::create({u}, sim::builtin_catalog(), {}, rules) == nullptr);
    rules.level_xp = {100, 200};
    CHECK(sim::GameData::create({u}, sim::builtin_catalog(), {}, rules) != nullptr);
    rules.xp_share_radius = 0.0;
    CHECK(sim::GameData::create({u}, sim::builtin_catalog(), {}, rules) == nullptr);
    u.xp_bounty = -1;
    CHECK(sim::GameData::create({u}, sim::builtin_catalog()) == nullptr);
}
