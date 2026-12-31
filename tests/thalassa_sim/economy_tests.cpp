#include <set>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "test_game_data.hpp"
#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/abilities.hpp"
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
    explicit Match(std::uint64_t seed = 1, std::shared_ptr<const sim::GameData> data = nullptr) : world(seed) {
        if (data) world.set_game_data(std::move(data));
    }
    SimWorld world;
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    void run(int n) { for (int i = 0; i < n; ++i) tick(); }
    Entity spawn(std::uint32_t def, Vec3 p, int team, std::uint32_t player) {
        const sim::CommandContext ctx = world.command_context();
        return sim::apply_commands(world.world(), {Command::spawn_from_def(def, p, PlayerId{player}, team)}, &ctx).at(0);
    }
    int gold(std::uint32_t player) { return sim::gold_of(world.world(), PlayerId{player}); }
    // Kills `victim` with `killer` as the credited attacker (a 1000-damage hit, then a tick for the death system).
    void kill(Entity killer, Entity victim) {
        (void)sim::apply_damage(world.world(), sim::make_damage(world.world(), killer, victim, 1000.0,
                                                                comp::DamageType::Pure));
        tick();
    }
};

}  // namespace

TEST_CASE("economy: a player's first hero opens a wallet with 600 gold; creeps and legacy units do not", "[economy]") {
    Match m;
    (void)m.spawn(sim::kUnitMeleeCreep, at(0, 0), 0, 7);
    CHECK(m.gold(7) == 0);
    CHECK_FALSE(sim::find_wallet(m.world.world(), PlayerId{7}).is_valid());
    (void)m.spawn(sim::kUnitFootman, at(1, 0), 0, 1);
    CHECK(m.gold(1) == 600);
    (void)m.spawn(sim::kUnitArcher, at(2, 0), 0, 1);  // second hero, same wallet
    std::size_t wallets = 0;
    m.world.world().each<comp::Wallet>([&](Entity, const comp::Wallet&) { ++wallets; });
    CHECK(wallets == 1);
    CHECK(m.gold(1) == 600);
}

TEST_CASE("economy: passive income is 1 gold per 0.67 s (90 per minute)", "[economy]") {
    Match m;
    (void)m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    (void)m.spawn(sim::kUnitFootman, at(50, 0), 1, 2);
    m.run(3600);  // one minute
    CHECK(m.gold(1) == 600 + 90);
    CHECK(m.gold(2) == 600 + 90);
}

TEST_CASE("economy: a last hit on an enemy creep pays its bounty range to the killer's player", "[economy]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    (void)m.spawn(sim::kUnitFootman, at(50, 0), 1, 2);
    std::set<int> seen;
    for (int i = 0; i < 30; ++i) {
        const int before = m.gold(1);
        const Entity creep = m.spawn(sim::kUnitMeleeCreep, at(5, 0), 1, 9);
        m.kill(hero, creep);
        const int paid = m.gold(1) - before;
        REQUIRE(paid >= 34);
        REQUIRE(paid <= 39);
        seen.insert(paid);
    }
    CHECK(seen.size() > 1);      // a real range, not a constant
    CHECK(m.gold(2) == 600);     // the enemy player got nothing (tick count too small for passive income)
}

TEST_CASE("economy: denies, creep kills and environment kills pay nothing", "[economy]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    const Entity ally_creep = m.spawn(sim::kUnitMeleeCreep, at(3, 0), 0, 9);
    m.kill(hero, ally_creep);  // deny
    CHECK(m.gold(1) == 600);

    const Entity enemy_creep = m.spawn(sim::kUnitMeleeCreep, at(5, 0), 1, 8);
    const Entity my_creep = m.spawn(sim::kUnitMeleeCreep, at(9, 0), 0, 9);
    m.kill(my_creep, enemy_creep);  // killer owns no wallet
    CHECK(m.gold(1) == 600);

    const Entity lone = m.spawn(sim::kUnitMeleeCreep, at(12, 0), 1, 8);
    m.world.world().get<comp::Health>(lone).current = 0.0;  // died to nothing
    m.tick();
    CHECK(m.gold(1) == 600);
}

TEST_CASE("economy: a hero kill and a spell kill pay the hero bounty", "[economy]") {
    Match m;
    const Entity archer = m.spawn(sim::kUnitArcher, at(0, 0), 0, 1);
    const Entity victim = m.spawn(sim::kUnitFootman, at(8, 0), 1, 2);
    m.world.world().get<comp::Health>(victim).current = 10.0;
    REQUIRE(sim::learn_ability(m.world.world(), *m.world.game_data(), nullptr, archer, 0) == sim::LearnResult::Ok);
    m.tick({Command::cast_ability(archer, 0, victim)});  // fire bolt
    CHECK(m.gold(1) == 600 + 133);
}

TEST_CASE("economy: spending", "[economy]") {
    Match m;
    (void)m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    CHECK(sim::spend_gold(m.world.world(), PlayerId{1}, 500));
    CHECK(m.gold(1) == 100);
    CHECK_FALSE(sim::spend_gold(m.world.world(), PlayerId{1}, 101));
    CHECK_FALSE(sim::spend_gold(m.world.world(), PlayerId{1}, 0));
    CHECK_FALSE(sim::spend_gold(m.world.world(), PlayerId{2}, 1));  // no wallet
    CHECK(m.gold(1) == 100);
}

TEST_CASE("economy: building bounty - last hitter plus a team share", "[economy]") {
    std::vector<sim::UnitDef> units;
    for (const auto& [id, d] : sim::GameData::builtin()->units()) units.push_back(d);
    sim::UnitDef tower;
    tower.id = 300;
    tower.name = "tower";
    tower.kind = static_cast<std::uint32_t>(comp::UnitKind::Building);
    tower.max_health = 1300.0;
    tower.bounty_min = tower.bounty_max = 50;
    tower.team_bounty = 100;
    units.push_back(tower);
    std::vector<sim::AbilityDef> abilities;
    for (const auto& [id, a] : sim::GameData::builtin()->abilities()) abilities.push_back(a);
    const auto data = sim::GameData::create(std::move(units), sim::GameData::builtin()->modifiers(), std::move(abilities));
    REQUIRE(data != nullptr);

    Match m(1, data);
    const Entity h1 = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    (void)m.spawn(sim::kUnitFootman, at(1, 0), 0, 2);  // teammate, did not hit
    (void)m.spawn(sim::kUnitFootman, at(90, 0), 1, 3);
    const Entity t = m.spawn(300, at(5, 0), 1, 9);
    m.world.world().get<comp::Health>(t).current = 10.0;
    m.kill(h1, t);
    CHECK(m.gold(1) == 600 + 50 + 100);
    CHECK(m.gold(2) == 600 + 100);
    CHECK(m.gold(3) == 600);
}

TEST_CASE("economy: wallets survive snapshots and replays; gold rolls are deterministic", "[economy][replay]") {
    auto play = [](Match& m) {
        const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
        for (int i = 0; i < 10; ++i) {
            m.kill(hero, m.spawn(sim::kUnitRangedCreep, at(4, i), 1, 9));
            m.run(50);
        }
    };
    Match a(5), b(5);
    play(a);
    play(b);
    CHECK(a.gold(1) == b.gold(1));
    CHECK(sim::world_checksum(a.world) == sim::world_checksum(b.world));
    CHECK(a.gold(1) > 600 + 10 * 43 - 1);

    core::serialization::ByteWriter w;
    sim::save_world(a.world, w);
    SimWorld c(5);
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(c, r);
    CHECK(sim::world_checksum(c) == sim::world_checksum(a.world));
    CHECK(sim::gold_of(c.world(), PlayerId{1}) == a.gold(1));
}

TEST_CASE("economy: data validation and round trip", "[economy][data]") {
    const auto data = sim::GameData::builtin();
    CHECK(data->economy().start_gold == 600);
    const auto copy = sim::GameData::deserialize(data->serialize());
    REQUIRE(copy != nullptr);
    CHECK(copy->hash() == data->hash());
    CHECK(copy->unit(sim::kUnitRangedCreep)->bounty_max == 52);

    sim::UnitDef u;
    u.id = 1;
    u.name = "x";
    u.bounty_min = 10;
    u.bounty_max = 5;  // inverted range
    CHECK(sim::GameData::create({u}, sim::builtin_catalog()) == nullptr);
    u.bounty_max = 10;
    u.team_bounty = -1;
    CHECK(sim::GameData::create({u}, sim::builtin_catalog()) == nullptr);
    u.team_bounty = 0;
    CHECK(sim::GameData::create({u}, sim::builtin_catalog()) != nullptr);
    sim::EconomyRules bad;
    bad.income_interval_seconds = 0.0;
    CHECK(sim::test::data_of({u}, {}, bad) == nullptr);
}
