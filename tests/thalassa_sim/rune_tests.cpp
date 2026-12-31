// Runes (docs/runes.md; runes.hpp; Dota 2 rules): the schedule puts them on the map's spots, heroes take them, and what
// each of them gives.

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/runes.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/stats.hpp"

using namespace thalassa;
using Catch::Approx;
using core::PlayerId;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::SimEvent;
using sim::SimWorld;
namespace comp = sim::components;

namespace {

constexpr double kDt = 1.0 / 60.0;

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

// The built-in data without fog, with these runes and schedule.
std::shared_ptr<const sim::GameData> data_with(std::vector<sim::RuneDef> runes, std::vector<sim::RuneSpawnDef> spawns) {
    sim::GameDataTables tables = sim::GameData::builtin()->tables();
    tables.vision.enabled = false;
    tables.runes = std::move(runes);
    tables.rune_spawns = std::move(spawns);
    return sim::GameData::create(std::move(tables));
}

std::shared_ptr<const sim::GameData> no_fog() {
    const sim::GameData& base = *sim::GameData::builtin();
    return data_with(base.tables().runes, base.tables().rune_spawns);
}

sim::RuneSpawnDef every_second(std::uint32_t kind, std::uint32_t spots, std::vector<std::uint32_t> runes) {
    sim::RuneSpawnDef spawn;
    spawn.id = 1;
    spawn.spot_kind = kind;
    spawn.spots = spots;
    spawn.first_seconds = 1.0;
    spawn.interval_seconds = 1.0;
    std::copy(runes.begin(), runes.end(), std::begin(spawn.runes));
    return spawn;
}

struct Match {
    explicit Match(std::shared_ptr<const sim::GameData> data = no_fog(), std::uint64_t seed = 5) : world(seed) {
        world.set_game_data(std::move(data));
        world.set_events_enabled(true);
    }
    SimWorld world;
    const core::ecs::World& w() const { return world.world(); }
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) tick();
    }
    Entity spawn(std::uint32_t def, Vec3 p, std::uint32_t player, int team) {
        return world.submit(Command::spawn_from_def(def, p, PlayerId{player}, team)).at(0);
    }
    Entity rune(std::uint32_t def, Vec3 p) { return world.submit(Command::spawn_rune(def, p)).at(0); }
    void take(Entity hero, std::uint32_t def) {  // a rune at its feet, taken this tick
        const Entity r = rune(def, w().get<comp::Position>(hero).value);
        tick({Command::pick_up_item(hero, r)});
        REQUIRE_FALSE(w().is_alive(r));
    }
    std::vector<Entity> runes() const {
        std::vector<Entity> out;
        w().each<comp::Rune>([&out](Entity e, const comp::Rune&) { out.push_back(e); });
        return out;
    }
    std::vector<SimEvent> events_of(SimEvent::Type type) {
        std::vector<SimEvent> out;
        for (const SimEvent& e : world.drain_events()) {
            if (e.type == type) out.push_back(e);
        }
        return out;
    }
    void hurt(Entity target, Entity source, double amount) {
        (void)sim::apply_damage(world.world(), sim::make_damage(w(), source, target, amount, comp::DamageType::Pure));
    }
    double& health(Entity e) { return world.world().get<comp::Health>(e).current; }
    double& mana(Entity e) { return world.world().get<comp::Mana>(e).current; }
};

}  // namespace

TEST_CASE("runes: Dota's schedule, bounties at 0:00, water at 2:00 and 4:00, one power rune from 6:00", "[runes]") {
    Match m;
    (void)m.world.submit(Command::spawn_rune_spot(sim::kRuneSpotRiver, at(-20, 0)));
    (void)m.world.submit(Command::spawn_rune_spot(sim::kRuneSpotRiver, at(20, 0)));
    (void)m.world.submit(Command::spawn_rune_spot(sim::kRuneSpotBounty, at(0, 20)));
    std::map<std::uint64_t, std::multiset<std::uint32_t>> seen;  // by second of match time
    for (int i = 0; i < 60 * 481; ++i) {
        m.tick();
        for (const SimEvent& e : m.events_of(SimEvent::Type::RuneSpawned)) {
            CHECK(e.tick % 60 == 0);
            seen[e.tick / 60].insert(static_cast<std::uint32_t>(e.value));
        }
    }
    REQUIRE(seen.size() == 5);
    CHECK(seen[0] == std::multiset<std::uint32_t>{sim::kRuneBounty});
    CHECK(seen[120] == std::multiset<std::uint32_t>{sim::kRuneWater, sim::kRuneWater});
    CHECK(seen[240] == std::multiset<std::uint32_t>{sim::kRuneWater, sim::kRuneWater, sim::kRuneBounty});
    CHECK(seen[360].size() == 1);
    CHECK(seen[480].size() == 2);  // the next power rune and the bounty
    for (const std::uint32_t rune : seen[360]) CHECK((rune >= sim::kRuneHaste && rune <= sim::kRuneArcane));
    CHECK(m.runes().size() == 2);  // the untaken ones were replaced, not stacked
}

TEST_CASE("runes: a wave replaces the untaken runes of its kind of spot only and draws spot and rune", "[runes]") {
    const auto builtin = sim::GameData::builtin();
    const auto data = data_with(builtin->tables().runes,
                                {every_second(sim::kRuneSpotRiver, 1, {sim::kRuneHaste, sim::kRuneArcane})});
    REQUIRE(data != nullptr);
    Match m(data);
    (void)m.world.submit(Command::spawn_rune_spot(sim::kRuneSpotRiver, at(-20, 0)));
    (void)m.world.submit(Command::spawn_rune_spot(sim::kRuneSpotRiver, at(20, 0)));
    const Entity elsewhere = m.rune(sim::kRuneBounty, at(0, 50));  // on no spot
    std::set<double> places;
    std::set<std::uint32_t> kinds;
    for (int second = 1; second <= 40; ++second) {
        m.run(second == 1 ? 61 : 60);
        const std::vector<Entity> all = m.runes();
        REQUIRE(all.size() == 2);
        for (const Entity e : all) {
            if (e == elsewhere) continue;
            places.insert(m.w().get<comp::Position>(e).value.x);
            kinds.insert(m.w().get<comp::Rune>(e).def);
        }
    }
    CHECK(m.w().is_alive(elsewhere));
    CHECK(places == std::set<double>{-20.0, 20.0});
    CHECK(kinds == std::set<std::uint32_t>{sim::kRuneHaste, sim::kRuneArcane});
}

TEST_CASE("runes: a hero walks to a rune and takes it; the second one comes too late", "[runes]") {
    Match m;
    const Entity near = m.spawn(sim::kUnitFootman, at(4, 0), 1, 0);
    const Entity far = m.spawn(sim::kUnitFootman, at(-9, 0), 2, 1);
    const Entity rune = m.rune(sim::kRuneHaste, at(0, 0));
    (void)m.world.drain_events();
    m.tick({Command::pick_up_item(near, rune), Command::pick_up_item(far, rune)});
    CHECK(m.w().is_alive(rune));  // out of reach: they walk
    std::vector<SimEvent> taken;
    std::vector<SimEvent> failed;
    for (int i = 0; i < 600 && failed.empty(); ++i) {
        m.tick();
        for (const SimEvent& e : m.world.drain_events()) {
            if (e.type == SimEvent::Type::RuneTaken) taken.push_back(e);
            if (e.type == SimEvent::Type::ItemFailed) failed.push_back(e);
        }
    }
    REQUIRE(taken.size() == 1);
    CHECK(taken[0].source == near);
    CHECK(taken[0].value == Approx(sim::kRuneHaste));
    REQUIRE(failed.size() == 1);
    CHECK(failed[0].source == far);
    CHECK_FALSE(m.w().has<comp::ItemOrder>(far));
    CHECK(sim::derive_stats(m.w(), near).speed_scale == Approx(1.8));
    CHECK(sim::derive_stats(m.w(), far).speed_scale == Approx(1.0));
}

TEST_CASE("runes: only heroes take them; unknown runes and spot kinds are refused", "[runes]") {
    Match m;
    const Entity creep = m.spawn(sim::kUnitMeleeCreep, at(0, 0), 1, 0);
    const Entity rune = m.rune(sim::kRuneHaste, at(0, 0));
    m.tick({Command::pick_up_item(creep, rune)});
    CHECK(m.w().is_alive(rune));
    CHECK(m.world.submit(Command::spawn_rune(9999, at(0, 0))).empty());
    CHECK(m.world.submit(Command::spawn_rune_spot(0, at(0, 0))).empty());
    CHECK(m.world.submit(Command::spawn_rune_spot(sim::kRuneSpotKinds + 1, at(0, 0))).empty());
}

TEST_CASE("runes: double damage doubles the base damage, not the items'", "[runes]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 1, 0);
    (void)m.world.submit(Command::spawn_shop(at(0, 0), sim::kShopAll, 7.0, 0));
    sim::grant_gold(m.world.world(), PlayerId{1}, 10000);
    m.tick({Command::buy_item(hero, sim::kItemShortBlade)});
    m.tick();
    const double base = m.w().get<comp::CombatStats>(hero).attack_damage;
    const double with_blade = sim::derive_stats(m.w(), hero).attack_damage;
    REQUIRE(with_blade > base);
    m.take(hero, sim::kRuneDoubleDamage);
    CHECK(sim::derive_stats(m.w(), hero).attack_damage == Approx(with_blade + base));
    m.run(60 * 45 + 1);
    CHECK(sim::derive_stats(m.w(), hero).attack_damage == Approx(with_blade));
}

TEST_CASE("runes: regeneration restores 6 % a second, ends when full or hurt, but not by creeps", "[runes]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitWizard, at(0, 0), 1, 0);
    const Entity enemy = m.spawn(sim::kUnitFootman, at(50, 0), 2, 1);
    const Entity creep = m.spawn(sim::kUnitMeleeCreep, at(-50, 0), 0, 1);
    const double max = m.w().get<comp::Health>(hero).max;
    const auto active = [&] {
        bool any = false;
        m.w().each<comp::Modifier>([&](Entity, const comp::Modifier& mod) { any = any || mod.target == hero; });
        return any;
    };
    m.health(hero) = max * 0.2;
    m.mana(hero) = 0.0;
    m.take(hero, sim::kRuneRegeneration);
    m.run(60);
    CHECK(m.health(hero) == Approx(max * 0.26));
    CHECK(m.mana(hero) > 0.06 * m.w().get<comp::Mana>(hero).max - 1.0e-6);

    m.hurt(hero, creep, 1.0);
    m.tick();
    CHECK(active());
    m.hurt(hero, enemy, 1.0);
    m.tick();
    CHECK_FALSE(active());

    m.take(hero, sim::kRuneRegeneration);
    m.run(60 * 17);
    CHECK(m.health(hero) == Approx(max));
    CHECK_FALSE(active());  // both pools full after ~16 s of its 30
}

TEST_CASE("runes: arcane cuts mana costs and cooldowns of spells, and the HUD shows it", "[runes]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitWizard, at(0, 0), 1, 0);
    m.world.world().get<comp::Abilities>(hero).level[0] = 1;
    const sim::AbilityDef* spell = m.world.game_data()->ability(m.w().get<comp::Abilities>(hero).id[0]);
    if (spell == nullptr) { FAIL("the wizard has no first spell"); return; }
    const sim::AbilityNumbers plain = sim::ability_numbers(*spell, 1);
    m.take(hero, sim::kRuneArcane);
    m.tick();
    const sim::UnitStatus status = sim::unit_status(m.w(), *m.world.game_data(), hero, kDt);
    CHECK(status.abilities[0].mana_cost == Approx(plain.mana_cost * 0.7));
    CHECK(status.abilities[0].cooldown_seconds == Approx(plain.cooldown_seconds * 0.7));
    const Entity enemy = m.spawn(sim::kUnitFootman, at(2, 0), 2, 1);
    const double before = m.mana(hero);
    REQUIRE(m.w().get<comp::Abilities>(hero).cooldown_ticks[0] == 0);
    m.tick({Command::cast_ability(hero, 0, enemy, at(2, 0))});
    for (int i = 0; i < 120 && m.w().get<comp::Abilities>(hero).cooldown_ticks[0] == 0; ++i) m.tick();
    CHECK(m.w().get<comp::Abilities>(hero).cooldown_ticks[0] <= plain.cooldown_seconds * 0.7 * 60.0 + 1.0);
    CHECK(m.w().get<comp::Abilities>(hero).cooldown_ticks[0] > plain.cooldown_seconds * 0.7 * 60.0 - 3.0);
    CHECK(m.mana(hero) >= before - plain.mana_cost * 0.7 - 1.0e-6);
    CHECK(m.mana(hero) < before);
}

TEST_CASE("runes: a bounty pays every player of the team, more as the match goes on; water restores", "[runes]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitWizard, at(0, 0), 1, 0);
    (void)m.spawn(sim::kUnitFootman, at(40, 0), 2, 0);
    (void)m.spawn(sim::kUnitFootman, at(80, 0), 3, 1);
    const auto gold = [&](std::uint32_t player) { return sim::gold_of(m.w(), PlayerId{player}); };
    const auto gained = [&](std::uint32_t player) {
        const std::int32_t before = gold(player);
        const std::int32_t other = gold(3);
        m.take(hero, sim::kRuneBounty);
        return gold(player) - before - (gold(3) - other);  // without the passive income
    };
    (void)m.world.drain_events();
    CHECK(gained(1) == 36);
    const std::vector<SimEvent> paid = m.events_of(SimEvent::Type::GoldEarned);
    REQUIRE(paid.size() == 2);
    CHECK(paid[0].source == hero);           // the taker's popup ...
    CHECK_FALSE(paid[1].source.is_valid());  // ... and a team share
    CHECK(gained(2) == 36);
    m.run(60 * 60 * 5);
    CHECK(gained(2) == 45);  // Dota: +9 every five minutes

    m.health(hero) = 10.0;
    m.mana(hero) = 5.0;
    m.take(hero, sim::kRuneWater);
    CHECK(m.health(hero) == Approx(50.0));
    CHECK(m.mana(hero) == Approx(85.0).margin(0.2));
    m.health(hero) = m.w().get<comp::Health>(hero).max - 1.0;
    m.take(hero, sim::kRuneWater);
    CHECK(m.health(hero) == Approx(m.w().get<comp::Health>(hero).max));
}

TEST_CASE("runes: snapshots carry runes and spots, and the loaded match goes on identically", "[runes][snapshot]") {
    const auto builtin = sim::GameData::builtin();
    const auto data = data_with(builtin->tables().runes,
                                {every_second(sim::kRuneSpotRiver, 1, {sim::kRuneHaste, sim::kRuneArcane, sim::kRuneWater})});
    Match a(data);
    (void)a.world.submit(Command::spawn_rune_spot(sim::kRuneSpotRiver, at(-3, 0)));
    (void)a.world.submit(Command::spawn_rune_spot(sim::kRuneSpotRiver, at(3, 0)));
    const Entity hero = a.spawn(sim::kUnitFootman, at(0, 0), 1, 0);
    a.run(90);
    core::serialization::ByteWriter saved;
    sim::save_world(a.world, saved);
    core::serialization::ByteReader reader(saved.bytes());
    Match b(data);
    sim::load_world(b.world, reader);
    for (int i = 0; i < 300; ++i) {
        std::vector<Command> commands;
        if (i % 60 == 10 && !a.runes().empty()) commands.push_back(Command::pick_up_item(hero, a.runes()[0]));
        a.tick(commands);
        b.tick(commands);
        REQUIRE(sim::world_checksum(a.world) == sim::world_checksum(b.world));
    }
}

TEST_CASE("runes: the data round-trips and refuses bad rows", "[runes][game_data]") {
    const auto builtin = sim::GameData::builtin();
    const auto copy = sim::GameData::deserialize(builtin->serialize());
    REQUIRE(copy != nullptr);
    CHECK(copy->hash() == builtin->hash());
    CHECK(copy->runes().size() == 6);
    CHECK(copy->rune_spawns().size() == 3);

    sim::RuneDef rune;
    rune.id = 1;
    CHECK(data_with({rune}, {}) == nullptr);  // gives nothing
    rune.modifier = 9999;
    CHECK(data_with({rune}, {}) == nullptr);  // unknown modifier
    rune.modifier = sim::kModRuneHaste;
    CHECK(data_with({rune}, {}) != nullptr);
    CHECK(data_with({rune, rune}, {}) == nullptr);  // twice
    sim::RuneSpawnDef spawn = every_second(sim::kRuneSpotRiver, 0, {1});
    CHECK(data_with({rune}, {spawn}) != nullptr);
    CHECK(data_with({}, {spawn}) == nullptr);  // unknown rune
    sim::RuneSpawnDef bad = spawn;
    bad.runes[0] = 0;
    CHECK(data_with({rune}, {bad}) == nullptr);
    bad = spawn;
    bad.spot_kind = sim::kRuneSpotKinds + 1;
    CHECK(data_with({rune}, {bad}) == nullptr);
    bad = spawn;
    bad.interval_seconds = 0.0;
    CHECK(data_with({rune}, {bad}) == nullptr);
    bad = spawn;
    bad.last_seconds = 0.5;  // before the first
    CHECK(data_with({rune}, {bad}) == nullptr);
}
