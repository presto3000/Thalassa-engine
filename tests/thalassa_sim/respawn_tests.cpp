// Hero death and respawn (docs/respawn.md; respawn.hpp): a dead hero keeps its entity, leaves the map (no Position:
// untargetable, no orders, no status effects, no shared XP) for Dota's respawn time of its level, then comes back home
// with full health and mana, its level and items intact; the time table is GameData; snapshots keep it all.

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
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/respawn.hpp"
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

constexpr std::uint32_t kHeroPlayer = 1;
constexpr std::uint32_t kEnemyPlayer = 2;
constexpr int kTicksPerSecond = 60;

std::shared_ptr<const sim::GameData> data_with(const sim::EconomyRules& rules) {
    sim::GameDataTables tables = sim::GameData::builtin()->tables();
    tables.economy = rules;
    tables.waves.clear();
    return sim::GameData::create(std::move(tables));
}

struct Match {
    Match() : world(1) { world.set_events_enabled(true); }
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
    // Kills `victim` (credited to `killer`) and runs the tick that reports it.
    void kill(Entity killer, Entity victim) {
        (void)sim::apply_damage(world.world(), sim::make_damage(world.world(), killer, victim, 1.0e6, comp::DamageType::Pure));
        tick();
    }
    bool on_map(Entity e) { return world.world().has<comp::Position>(e); }
    std::vector<SimEvent> events_of(SimEvent::Type type) {
        std::vector<SimEvent> out;
        for (const SimEvent& e : world.drain_events()) {
            if (e.type == type) out.push_back(e);
        }
        return out;
    }
};

}  // namespace

TEST_CASE("respawn: Dota's respawn time grows with the hero's level", "[respawn][gamedata]") {
    const sim::EconomyRules& rules = sim::GameData::builtin()->economy();
    CHECK(sim::respawn_seconds(rules, 1) == 6.0);
    CHECK(sim::respawn_seconds(rules, 0) == 6.0);  // below the table: its first entry
    CHECK(sim::respawn_seconds(rules, 6) == 26.0);
    CHECK(sim::respawn_seconds(rules, 18) == 65.0);
    CHECK(sim::respawn_seconds(rules, 25) == 100.0);
    CHECK(sim::respawn_seconds(rules, 30) == 100.0);  // past the table: its last entry
    for (std::int32_t level = 2; level <= 30; ++level) {
        CHECK(sim::respawn_seconds(rules, level) >= sim::respawn_seconds(rules, level - 1));
    }
}

TEST_CASE("respawn: a dead hero keeps its entity, leaves the map and comes back home after its respawn time", "[respawn]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, kHeroPlayer);
    const Entity enemy = m.spawn(sim::kUnitFootman, at(30, 0), 1, kEnemyPlayer);
    m.order(Command::move_to(hero, at(10, 0), 6.0));
    m.run(60);
    (void)m.world.drain_events();

    m.kill(enemy, hero);
    const auto& w = m.world.world();
    REQUIRE(w.is_alive(hero));
    CHECK(sim::is_dead_hero(w, hero));
    CHECK_FALSE(m.on_map(hero));
    CHECK_FALSE(w.has<comp::Destination>(hero));
    CHECK(w.get<comp::Health>(hero).current == 0.0);
    const auto died = m.events_of(SimEvent::Type::HeroDied);
    REQUIRE(died.size() == 1);
    CHECK(died[0].target == hero);
    CHECK(died[0].source == enemy);  // the credited killer (the kill feed names it)
    CHECK(died[0].value == 6.0);  // level 1
    CHECK(died[0].value2 == 0.0);  // not a deny
    const sim::PlayerStatus status = sim::player_status(w, *m.world.game_data(), PlayerId{kHeroPlayer}, 1.0 / 60.0);
    CHECK(status.hero == hero);
    CHECK(status.hero_dead);
    CHECK(status.deaths == 1);
    CHECK(status.respawn_seconds > 5.9);

    // Orders while dead change nothing.
    m.order(Command::move_to(hero, at(5, 5), 6.0));
    CHECK_FALSE(w.has<comp::Destination>(hero));

    m.run(6 * kTicksPerSecond - 1);
    CHECK(sim::is_dead_hero(w, hero));
    CHECK(sim::respawn_seconds_left(w, hero, 1.0 / 60.0) > 0.0);
    (void)m.world.drain_events();
    m.tick();  // exactly 6 s after the death
    CHECK_FALSE(sim::is_dead_hero(w, hero));
    REQUIRE(m.on_map(hero));
    CHECK(w.get<comp::Position>(hero).value == at(0, 0));  // home: where it was spawned
    CHECK(w.get<comp::Health>(hero).current == w.get<comp::Health>(hero).max);
    CHECK(w.get<comp::Mana>(hero).current == w.get<comp::Mana>(hero).max);
    CHECK_FALSE(w.has<comp::LastAttacker>(hero));
    const auto back = m.events_of(SimEvent::Type::HeroRespawned);
    REQUIRE(back.size() == 1);
    CHECK(back[0].target == hero);

    m.order(Command::move_to(hero, at(3, 0), 6.0));  // it obeys again
    m.run(60);
    CHECK(w.get<comp::Position>(hero).value.x > 2.5);
}

TEST_CASE("respawn: a level 6 hero waits 26 s and keeps its level and items", "[respawn]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, kHeroPlayer);
    const Entity enemy = m.spawn(sim::kUnitFootman, at(30, 0), 1, kEnemyPlayer);
    m.order(Command::grant_experience(hero, 2440));  // Dota: level 6
    REQUIRE(m.world.world().get<comp::Experience>(hero).level == 6);
    m.world.world().get<comp::Inventory>(hero).slots[0].item = sim::kItemRegenRing;  // as if bought

    m.kill(enemy, hero);
    m.run(26 * kTicksPerSecond - 2);
    CHECK(sim::is_dead_hero(m.world.world(), hero));
    m.run(2);
    REQUIRE_FALSE(sim::is_dead_hero(m.world.world(), hero));
    CHECK(m.world.world().get<comp::Experience>(hero).level == 6);
    CHECK(m.world.world().get<comp::Inventory>(hero).slots[0].item == sim::kItemRegenRing);
}

TEST_CASE("respawn: death ends the hero's orders and status effects; nobody targets or shares XP with a dead hero", "[respawn]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, kHeroPlayer);
    const Entity enemy = m.spawn(sim::kUnitFootman, at(2, 0), 1, kEnemyPlayer);
    const Entity ally_creep = m.spawn(sim::kUnitMeleeCreep, at(-6, 0), 0, 9);  // lands the last hits below
    // Control: a living hero near an enemy creep's death shares its XP.
    m.kill(ally_creep, m.spawn(sim::kUnitMeleeCreep, at(-3, 0), 1, 9));
    const std::int32_t xp_alive = m.world.world().get<comp::Experience>(hero).xp;
    REQUIRE(xp_alive > 0);
    m.order(Command::attack_target(hero, enemy, 6.0));
    m.order(Command::apply_modifier(hero, sim::kModPoison, enemy, 0.0));
    m.order(Command::attack_target(enemy, hero, 6.0));
    m.run(2);
    REQUIRE(m.world.world().has<comp::Chase>(hero));

    m.kill(enemy, hero);
    const auto& w = m.world.world();
    CHECK_FALSE(w.has<comp::Chase>(hero));
    std::size_t modifiers_on_hero = 0;
    w.each<comp::Modifier>([&](Entity, const comp::Modifier& mod) { modifiers_on_hero += mod.target == hero ? 1u : 0u; });
    CHECK(modifiers_on_hero == 0);
    m.run(2);
    CHECK_FALSE(w.has<comp::Chase>(enemy));  // its attack order on the dead hero ended

    m.kill(ally_creep, m.spawn(sim::kUnitMeleeCreep, at(-3, 0), 1, 9));  // the same kill, the hero dead: no share
    CHECK(w.get<comp::Experience>(hero).xp == xp_alive);
}

TEST_CASE("respawn: GameData checks and keeps the respawn table", "[respawn][gamedata]") {
    const sim::GameData& base = *sim::GameData::builtin();
    sim::EconomyRules rules = base.economy();
    rules.respawn_seconds = {3.0, 9.0};
    const auto changed = data_with(rules);
    REQUIRE(changed != nullptr);
    CHECK(changed->hash() != base.hash());
    const auto copy = sim::GameData::deserialize(changed->serialize());
    REQUIRE(copy != nullptr);
    CHECK(copy->hash() == changed->hash());
    CHECK(copy->economy().respawn_seconds == std::vector<core::Scalar>{3.0, 9.0});
    CHECK(sim::respawn_seconds(copy->economy(), 7) == 9.0);

    rules.respawn_seconds = {};
    CHECK(data_with(rules) == nullptr);
    rules.respawn_seconds = {5.0, -1.0};
    CHECK(data_with(rules) == nullptr);
    rules.respawn_seconds = {7200.0};
    CHECK(data_with(rules) == nullptr);
}

TEST_CASE("respawn: a dead hero and its countdown survive snapshots exactly", "[respawn][replay]") {
    Match a;
    const Entity hero = a.spawn(sim::kUnitFootman, at(0, 0), 0, kHeroPlayer);
    const Entity enemy = a.spawn(sim::kUnitFootman, at(30, 0), 1, kEnemyPlayer);
    a.kill(enemy, hero);
    a.run(120);  // mid-countdown

    core::serialization::ByteWriter w;
    sim::save_world(a.world, w);
    SimWorld c(1);
    c.set_game_data(a.world.game_data());
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(c, r);
    CHECK(sim::world_checksum(c) == sim::world_checksum(a.world));
    CHECK(sim::is_dead_hero(c.world(), hero));
    for (int i = 0; i < 400; ++i) {  // past the respawn
        a.tick();
        c.tick(SimTick{c.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(c) == sim::world_checksum(a.world));
    CHECK_FALSE(sim::is_dead_hero(c.world(), hero));
    CHECK(c.world().has<comp::Position>(hero));
}

TEST_CASE("respawn: the death names its killer and a deny", "[respawn]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, kHeroPlayer);
    const Entity ally = m.spawn(sim::kUnitFootman, at(2, 0), 0, 7);
    (void)m.world.drain_events();
    m.kill(ally, hero);
    const auto died = m.events_of(SimEvent::Type::HeroDied);
    REQUIRE(died.size() == 1);
    CHECK(died[0].source == ally);
    CHECK(died[0].value2 == 1.0);  // denied by its own team
}

namespace {

std::int32_t gold(const Match& m) { return sim::gold_of(m.world.world(), PlayerId{kHeroPlayer}); }

struct DeadHero : Match {
    Entity hero = spawn(sim::kUnitFootman, at(0, 0), 0, kHeroPlayer);
    Entity enemy = spawn(sim::kUnitFootman, at(30, 0), 1, kEnemyPlayer);
    void die() {
        kill(enemy, hero);
        REQUIRE(sim::is_dead_hero(world.world(), hero));
        (void)world.drain_events();
    }
    void give_gold(std::int32_t amount) {
        const Entity wallet = sim::find_wallet(world.world(), PlayerId{kHeroPlayer});
        world.world().get<comp::Wallet>(wallet).gold = amount;
    }
};

}  // namespace

TEST_CASE("buyback: a dead hero pays 200 + net worth / 13 and is back at once with full pools", "[buyback]") {
    DeadHero m;
    m.die();
    m.give_gold(1300);
    m.world.world().get<comp::Inventory>(m.hero).slots[0].item = sim::kItemRegenRing;
    const sim::ItemDef* ring = m.world.game_data()->item(sim::kItemRegenRing);
    REQUIRE(ring != nullptr);
    const std::int32_t ring_cost = ring != nullptr ? ring->cost : 0;
    const std::int32_t cost = 200 + (1300 + ring_cost) / 13;
    CHECK(sim::net_worth(m.world.world(), *m.world.game_data(), m.hero) == 1300 + ring_cost);
    CHECK(sim::buyback_cost(m.world.world(), *m.world.game_data(), m.hero) == cost);
    const auto before = sim::player_status(m.world.world(), *m.world.game_data(), PlayerId{kHeroPlayer}, 1.0 / 60.0);
    CHECK(before.can_buy_back);
    CHECK(before.buyback_cost == cost);

    m.order(Command::buy_back(m.hero));
    m.tick();
    const auto& w = m.world.world();
    REQUIRE_FALSE(sim::is_dead_hero(w, m.hero));
    REQUIRE(m.on_map(m.hero));
    CHECK(w.get<comp::Position>(m.hero).value == at(0, 0));
    CHECK(w.get<comp::Health>(m.hero).current == w.get<comp::Health>(m.hero).max);
    CHECK(gold(m) >= 1300 - cost);
    CHECK(gold(m) <= 1300 - cost + 1);  // at most one passive income tick
    std::vector<SimEvent::Type> types;
    for (const SimEvent& e : m.world.drain_events()) {
        if (e.type == SimEvent::Type::HeroRespawned || e.type == SimEvent::Type::HeroBoughtBack) {
            types.push_back(e.type);
            CHECK(e.target == m.hero);
            if (e.type == SimEvent::Type::HeroBoughtBack) CHECK(e.value == cost);
        }
    }
    CHECK(types == std::vector<SimEvent::Type>{SimEvent::Type::HeroRespawned, SimEvent::Type::HeroBoughtBack});

    m.order(Command::move_to(m.hero, at(3, 0), 6.0));  // it plays on
    m.run(60);
    CHECK(w.get<comp::Position>(m.hero).value.x > 2.5);
}

TEST_CASE("buyback: refused alive, without the gold and on cooldown; a refusal changes nothing", "[buyback]") {
    DeadHero m;
    const auto refused = [&m](sim::BuybackResult why) {
        const std::int32_t gold_before = gold(m);
        const bool dead_before = sim::is_dead_hero(m.world.world(), m.hero);
        const sim::CommandContext ctx = m.world.command_context();
        (void)m.world.drain_events();
        CHECK(sim::buy_back(m.world.world(), *m.world.game_data(), 1.0 / 60.0, ctx.events, m.hero) == why);
        const auto failed = m.events_of(SimEvent::Type::BuybackFailed);
        REQUIRE(failed.size() == 1);
        CHECK(failed[0].source == m.hero);
        CHECK(failed[0].value == static_cast<core::Scalar>(why));
        CHECK(gold(m) == gold_before);
        CHECK(sim::is_dead_hero(m.world.world(), m.hero) == dead_before);
    };
    m.give_gold(5000);
    refused(sim::BuybackResult::NotDead);

    m.die();
    m.give_gold(216);  // costs 200 + 216 / 13 = 216: exactly enough
    CHECK(sim::can_buy_back(m.world.world(), *m.world.game_data(), m.hero) == sim::BuybackResult::Ok);
    m.give_gold(215);
    refused(sim::BuybackResult::NotEnoughGold);
    m.give_gold(5000);
    m.order(Command::buy_back(m.hero));
    m.tick();
    REQUIRE_FALSE(sim::is_dead_hero(m.world.world(), m.hero));

    m.die();
    refused(sim::BuybackResult::OnCooldown);
    CHECK(sim::buyback_cooldown_left(m.world.world(), m.hero, 1.0 / 60.0) > 479.0);
    m.run(7 * kTicksPerSecond);  // the countdown brings it back as ever; the cooldown runs on, dead or alive
    REQUIRE_FALSE(sim::is_dead_hero(m.world.world(), m.hero));
    CHECK(sim::buyback_cooldown_left(m.world.world(), m.hero, 1.0 / 60.0) < 473.0);
    m.world.world().get<comp::HeroRespawn>(m.hero).buyback_cooldown_ticks = 1;
    m.die();  // the death's tick ends the cooldown
    CHECK(sim::can_buy_back(m.world.world(), *m.world.game_data(), m.hero) == sim::BuybackResult::Ok);
}

TEST_CASE("buyback: the cooldown survives snapshots; GameData checks and keeps the rules", "[buyback][gamedata]") {
    DeadHero m;
    m.die();
    m.give_gold(5000);
    m.order(Command::buy_back(m.hero));
    m.run(30);
    core::serialization::ByteWriter w;
    sim::save_world(m.world, w);
    SimWorld copy(1);
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(copy, r);
    REQUIRE(r.at_end());
    CHECK(copy.world().get<comp::HeroRespawn>(m.hero).buyback_cooldown_ticks ==
          m.world.world().get<comp::HeroRespawn>(m.hero).buyback_cooldown_ticks);

    sim::EconomyRules rules = sim::GameData::builtin()->economy();
    rules.buyback_base_cost = 50;
    rules.buyback_net_worth_divisor = 7;
    rules.buyback_cooldown_seconds = 12.0;
    const auto changed = data_with(rules);
    REQUIRE(changed != nullptr);
    const auto read = sim::GameData::deserialize(changed->serialize());
    REQUIRE(read != nullptr);
    CHECK(read->economy().buyback_base_cost == 50);
    CHECK(read->economy().buyback_net_worth_divisor == 7);
    CHECK(read->economy().buyback_cooldown_seconds == 12.0);
    rules.buyback_net_worth_divisor = 0;
    CHECK(data_with(rules) == nullptr);
    rules.buyback_net_worth_divisor = 1;
    rules.buyback_base_cost = -1;
    CHECK(data_with(rules) == nullptr);
}
