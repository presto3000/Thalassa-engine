// Kill streaks (docs/kill_streaks.md; kill_streaks.hpp): first blood, Dota's kill streak (hero kills since the last
// death) and multi-kill (kills within 18 s of each other) per player, ended by any death of the player's hero; the
// window is GameData; snapshots keep it all.

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/kill_streaks.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"

using namespace thalassa;
using core::PlayerId;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::SimEvent;
using sim::SimWorld;
namespace comp = sim::components;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

constexpr std::uint32_t kKiller = 1;      // team 0
constexpr std::uint32_t kAvenger = 2;     // team 1
constexpr std::uint32_t kFirstVictim = 3;  // team 1, players 3, 4, 5 ...
constexpr int kTicksPerSecond = 60;

std::shared_ptr<const sim::GameData> data_with(const sim::EconomyRules& rules) {
    sim::GameDataTables tables = sim::GameData::builtin()->tables();
    tables.economy = rules;
    return sim::GameData::create(std::move(tables));
}

struct Match {
    Match() : world(1) { world.set_events_enabled(true); }
    SimWorld world;
    void tick() { world.tick(SimTick{world.ticks_simulated()}, {}); }
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) tick();
    }
    Entity spawn(std::uint32_t def, Vec3 p, int team, std::uint32_t player) {
        const sim::CommandContext ctx = world.command_context();
        return sim::apply_commands(world.world(), {Command::spawn_from_def(def, p, PlayerId{player}, team)}, &ctx).at(0);
    }
    Entity hero(int team, std::uint32_t player) { return spawn(sim::kUnitFootman, at(player * 3.0, team * 3.0), team, player); }
    // A blow that kills `victim`, credited to `killer` (the tick that settles it is up to the caller).
    void strike(Entity killer, Entity victim) {
        (void)sim::apply_damage(world.world(), sim::make_damage(world.world(), killer, victim, 1.0e6, comp::DamageType::Pure));
    }
    void kill(Entity killer, Entity victim) {
        strike(killer, victim);
        tick();
    }
    const comp::Wallet& wallet(std::uint32_t player) {
        return world.world().get<comp::Wallet>(sim::find_wallet(world.world(), PlayerId{player}));
    }
    std::vector<SimEvent> streak_events() {
        std::vector<SimEvent> out;
        for (const SimEvent& e : world.drain_events()) {
            if (e.type == SimEvent::Type::FirstBlood || e.type == SimEvent::Type::HeroKilled ||
                e.type == SimEvent::Type::StreakEnded) {
                out.push_back(e);
            }
        }
        return out;
    }
};

}  // namespace

TEST_CASE("kill streaks: the first hero kill is first blood, then streak and multi-kill count up", "[killstreak]") {
    Match m;
    const Entity killer = m.hero(0, kKiller);
    std::vector<Entity> victims;
    for (std::uint32_t i = 0; i < 5; ++i) victims.push_back(m.hero(1, kFirstVictim + i));
    (void)m.world.drain_events();

    m.kill(killer, victims[0]);
    auto events = m.streak_events();
    REQUIRE(events.size() == 2);
    CHECK(events[0].type == SimEvent::Type::FirstBlood);
    CHECK(events[0].source == killer);
    CHECK(events[0].target == victims[0]);
    CHECK(events[1].type == SimEvent::Type::HeroKilled);
    CHECK(events[1].source == killer);
    CHECK(events[1].target == victims[0]);
    CHECK(events[1].value == 1.0);   // streak
    CHECK(events[1].value2 == 1.0);  // a single kill

    for (std::uint32_t i = 1; i < 5; ++i) {
        m.run(5 * kTicksPerSecond);  // well inside the 18 s window
        m.kill(killer, victims[i]);
        events = m.streak_events();
        REQUIRE(events.size() == 1);  // first blood only once
        CHECK(events[0].type == SimEvent::Type::HeroKilled);
        CHECK(events[0].value == static_cast<double>(i + 1));
        CHECK(events[0].value2 == static_cast<double>(i + 1));  // ... triple, ultra, rampage
    }
    CHECK(m.wallet(kKiller).kill_streak == 5);
    CHECK(m.wallet(kKiller).multi_kill == 5);
    CHECK(m.wallet(kKiller).hero_kills == 5);  // the scoreboard agrees
}

TEST_CASE("kill streaks: a multi-kill needs each kill within the window, the streak does not", "[killstreak]") {
    Match m;
    const Entity killer = m.hero(0, kKiller);
    std::vector<Entity> victims;
    for (std::uint32_t i = 0; i < 4; ++i) victims.push_back(m.hero(1, kFirstVictim + i));

    m.kill(killer, victims[0]);
    m.run(18 * kTicksPerSecond - 1);  // the next kill lands exactly 18 s later: still a double kill
    m.kill(killer, victims[1]);
    CHECK(m.wallet(kKiller).multi_kill == 2);
    m.run(18 * kTicksPerSecond);      // one tick too late: a new chain
    (void)m.world.drain_events();
    m.kill(killer, victims[2]);
    auto events = m.streak_events();
    REQUIRE(events.size() == 1);
    CHECK(events[0].value == 3.0);   // the streak goes on
    CHECK(events[0].value2 == 1.0);  // the chain starts again

    SECTION("two kills in one tick chain up in death order") {
        m.run(60 * kTicksPerSecond);
        const Entity extra = m.hero(1, 20);
        m.strike(killer, victims[3]);
        m.strike(killer, extra);
        m.tick();
        events = m.streak_events();
        REQUIRE(events.size() == 2);
        CHECK(events[0].value2 == 1.0);
        CHECK(events[1].value2 == 2.0);
        CHECK(events[1].value == 5.0);
    }
}

TEST_CASE("kill streaks: any death of the hero ends its player's streak and chain", "[killstreak]") {
    Match m;
    const Entity killer = m.hero(0, kKiller);
    const Entity avenger = m.hero(1, kAvenger);
    std::vector<Entity> victims;
    for (std::uint32_t i = 0; i < 3; ++i) victims.push_back(m.hero(1, kFirstVictim + i));
    for (const Entity v : victims) m.kill(killer, v);
    REQUIRE(m.wallet(kKiller).kill_streak == 3);
    (void)m.world.drain_events();

    SECTION("killed by an enemy hero: the shutdown is reported after the avenger's kill") {
        m.kill(avenger, killer);
        const auto events = m.streak_events();
        REQUIRE(events.size() == 2);
        CHECK(events[0].type == SimEvent::Type::HeroKilled);
        CHECK(events[0].source == avenger);
        CHECK(events[0].value == 1.0);
        CHECK(events[1].type == SimEvent::Type::StreakEnded);
        CHECK(events[1].source == avenger);
        CHECK(events[1].target == killer);
        CHECK(events[1].value == 3.0);
        CHECK(m.wallet(kKiller).kill_streak == 0);
        CHECK(m.wallet(kKiller).multi_kill == 0);
        CHECK(m.wallet(kAvenger).kill_streak == 1);
    }
    SECTION("killed by a creep: the streak ends, nobody scores") {
        const Entity creep = m.spawn(sim::kUnitMeleeCreep, at(-3, 0), 1, 9);  // player 9 has no hero, no wallet
        m.kill(creep, killer);
        const auto events = m.streak_events();
        REQUIRE(events.size() == 1);
        CHECK(events[0].type == SimEvent::Type::StreakEnded);
        CHECK(events[0].source == creep);
        CHECK(events[0].value == 3.0);
        CHECK(m.wallet(kKiller).kill_streak == 0);
    }
    SECTION("denied by an ally: the streak ends, the deny scores no kill") {
        const Entity ally = m.hero(0, 7);
        m.kill(ally, killer);
        const auto events = m.streak_events();
        REQUIRE(events.size() == 1);
        CHECK(events[0].type == SimEvent::Type::StreakEnded);
        CHECK(m.wallet(7).kill_streak == 0);
        CHECK(m.wallet(7).hero_kills == 0);
    }
    SECTION("after a respawn the next kill starts a new streak") {
        m.kill(avenger, killer);
        m.run(10 * kTicksPerSecond);  // respawned (level 1: 6 s)
        (void)m.world.drain_events();
        m.kill(killer, avenger);
        const auto events = m.streak_events();
        REQUIRE(events.size() == 2);
        CHECK(events[0].type == SimEvent::Type::HeroKilled);
        CHECK(events[0].value == 1.0);
        CHECK(events[0].value2 == 1.0);
        CHECK(events[1].type == SimEvent::Type::StreakEnded);  // the avenger's streak of one
        CHECK(events[1].value == 1.0);
    }
}

TEST_CASE("kill streaks: creep kills and a hero killed by a player without a wallet score nothing", "[killstreak]") {
    Match m;
    const Entity hero = m.hero(0, kKiller);
    const Entity victim = m.hero(1, kFirstVictim);
    m.kill(hero, m.spawn(sim::kUnitMeleeCreep, at(-3, 0), 1, 9));
    CHECK(m.streak_events().empty());
    CHECK(m.wallet(kKiller).kill_streak == 0);

    m.kill(m.spawn(sim::kUnitMeleeCreep, at(-6, 0), 0, 9), victim);  // no wallet behind the creep: no first blood
    CHECK(m.streak_events().empty());
    m.run(10 * kTicksPerSecond);
    m.kill(hero, victim);
    const auto events = m.streak_events();
    REQUIRE(events.size() == 2);
    CHECK(events[0].type == SimEvent::Type::FirstBlood);  // the first kill a player scored
}

TEST_CASE("kill streaks: the multi-kill window is GameData", "[killstreak][gamedata]") {
    CHECK(sim::GameData::builtin()->economy().multi_kill_window_seconds == 18.0);
    sim::EconomyRules rules = sim::GameData::builtin()->economy();
    rules.multi_kill_window_seconds = 0.0;
    CHECK(data_with(rules) == nullptr);
    rules.multi_kill_window_seconds = 120.0;
    CHECK(data_with(rules) == nullptr);

    rules.multi_kill_window_seconds = 2.0;
    const auto data = data_with(rules);
    REQUIRE(data != nullptr);
    const auto copy = sim::GameData::deserialize(data->serialize());
    REQUIRE(copy != nullptr);
    CHECK(copy->economy().multi_kill_window_seconds == 2.0);
    CHECK(copy->hash() == data->hash());

    Match m;
    m.world.set_game_data(data);
    const Entity killer = m.hero(0, kKiller);
    const Entity a = m.hero(1, kFirstVictim);
    const Entity b = m.hero(1, kFirstVictim + 1);
    m.kill(killer, a);
    m.run(3 * kTicksPerSecond);  // past the shorter window
    m.kill(killer, b);
    CHECK(m.wallet(kKiller).multi_kill == 1);
    CHECK(m.wallet(kKiller).kill_streak == 2);
}

TEST_CASE("kill streaks: streaks and chains survive snapshots exactly", "[killstreak][replay]") {
    Match a;
    const Entity killer = a.hero(0, kKiller);
    const Entity first = a.hero(1, kFirstVictim);
    const Entity second = a.hero(1, kFirstVictim + 1);
    a.kill(killer, first);
    a.run(kTicksPerSecond);

    core::serialization::ByteWriter w;
    sim::save_world(a.world, w);
    SimWorld c(1);
    c.set_game_data(a.world.game_data());
    c.set_events_enabled(true);
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(c, r);
    CHECK(sim::world_checksum(c) == sim::world_checksum(a.world));

    // The same kill on both: the copy continues the chain (a double kill) and takes no second first blood.
    a.kill(killer, second);
    (void)sim::apply_damage(c.world(), sim::make_damage(c.world(), killer, second, 1.0e6, comp::DamageType::Pure));
    c.tick(SimTick{c.ticks_simulated()}, {});
    CHECK(sim::world_checksum(c) == sim::world_checksum(a.world));
    std::vector<SimEvent> streaks;
    for (const SimEvent& e : c.drain_events()) {
        if (e.type == SimEvent::Type::HeroKilled || e.type == SimEvent::Type::FirstBlood) streaks.push_back(e);
    }
    REQUIRE(streaks.size() == 1);
    CHECK(streaks[0].type == SimEvent::Type::HeroKilled);
    CHECK(streaks[0].value == 2.0);
    CHECK(streaks[0].value2 == 2.0);
}
