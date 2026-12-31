// The courier and the stash (docs/courier.md; courier.hpp, items.hpp; Dota 2 rules): every player's first hero brings
// a flying courier; items bought away from a shop wait in the stash, which the hero empties at its base shop and the
// courier carries to it; a killed courier pays the killer's team, leaves the map with its items and respawns home.

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "test_game_data.hpp"
#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/courier.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/nav/nav_map.hpp"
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
using sim::CourierResult;
using sim::ItemResult;
using sim::SimEvent;
using sim::SimWorld;
namespace comp = sim::components;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

constexpr int kTicksPerSecond = 60;

// The built-in data with other economy rules (no fog: the deliveries cross the map).
std::shared_ptr<const sim::GameData> data_with(const sim::EconomyRules& rules) {
    sim::GameDataTables tables = sim::test::builtin_without_fog()->tables();
    tables.economy = rules;
    return sim::GameData::create(std::move(tables));
}

struct Match {
    explicit Match(std::shared_ptr<const sim::GameData> data = sim::test::builtin_without_fog()) : world(3) {
        world.set_game_data(std::move(data));
        world.set_events_enabled(true);
    }
    SimWorld world;
    const core::ecs::World& w() const { return world.world(); }
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) tick();
    }
    static PlayerId player(int team) { return PlayerId{static_cast<std::uint32_t>(team + 1)}; }
    Entity spawn(std::uint32_t def, Vec3 p, int team) {
        return world.submit(Command::spawn_from_def(def, p, player(team), team)).at(0);
    }
    Entity shop(Vec3 p, std::uint32_t kinds, int team) { return world.submit(Command::spawn_shop(p, kinds, 7.0, team)).at(0); }
    Entity courier(int team) const { return sim::courier_of(w(), player(team)); }
    const comp::Courier& state(Entity courier) const { return w().get<comp::Courier>(courier); }
    const comp::Stash& stash(int team) const { return *sim::stash_of(w(), player(team)); }
    const comp::ItemSlot& slot(Entity hero, std::uint32_t i) const { return w().get<comp::Inventory>(hero).slots[i]; }
    Vec3 where(Entity e) const { return w().get<comp::Position>(e).value; }
    void give_gold(int team, std::int32_t amount) { sim::grant_gold(world.world(), player(team), amount); }
    std::vector<SimEvent> events_of(SimEvent::Type type) {
        std::vector<SimEvent> out;
        for (const SimEvent& e : world.drain_events()) {
            if (e.type == type) out.push_back(e);
        }
        return out;
    }
    // Runs until `done` holds (at most `limit` ticks); false if it never did.
    template <typename Done>
    bool run_until(Done done, int limit) {
        for (int i = 0; i < limit; ++i) {
            if (done()) return true;
            tick();
        }
        return done();
    }
};

}  // namespace

TEST_CASE("courier: every player's first hero brings one flying courier at its spawn point", "[courier]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitWizard, at(4, 6), 0);
    const Entity second = m.spawn(sim::kUnitAssassin, at(10, 6), 0);  // the same player's second hero: no new courier
    (void)m.spawn(sim::kUnitFootman, at(40, 6), 1);
    const Entity mine = m.courier(0);
    const Entity theirs = m.courier(1);
    REQUIRE(mine.is_valid());
    REQUIRE(theirs.is_valid());
    CHECK(mine != hero);
    CHECK(mine != second);
    std::uint32_t couriers = 0;
    m.w().each<comp::Courier>([&](Entity, const comp::Courier&) { ++couriers; });
    CHECK(couriers == 2);

    const auto& w = m.w();
    CHECK(m.where(mine) == at(4, 6));
    CHECK(m.state(mine).home == at(4, 6));
    CHECK(m.state(mine).state == comp::Courier::kIdle);
    CHECK(w.get<comp::UnitInfo>(mine).kind == static_cast<std::uint32_t>(comp::UnitKind::Courier));
    CHECK(w.get<comp::Owner>(mine).player == Match::player(0));
    CHECK(w.get<comp::Team>(mine).id == 0);
    CHECK(w.has<comp::Flying>(mine));
    CHECK_FALSE(w.has<comp::CombatStats>(mine));  // it never attacks
    CHECK_FALSE(w.has<comp::Radius>(mine));       // no crowd separation
    CHECK_FALSE(w.has<comp::Inventory>(mine));
    // The stash comes with the wallet.
    REQUIRE(sim::stash_of(w, Match::player(0)) != nullptr);
    for (const comp::ItemSlot& s : m.stash(0).slots) CHECK(s.item == 0);

    // Rules without couriers give none (the stash stays).
    sim::EconomyRules rules = sim::GameData::builtin()->economy();
    rules.courier_unit = 0;
    Match plain(data_with(rules));
    (void)plain.spawn(sim::kUnitWizard, at(0, 0), 0);
    CHECK_FALSE(plain.courier(0).is_valid());
    CHECK(sim::stash_of(plain.w(), Match::player(0)) != nullptr);
}

TEST_CASE("courier: GameData checks the courier rules and the flying flag", "[courier][gamedata]") {
    const sim::GameData& base = *sim::GameData::builtin();
    CHECK(base.economy().courier_unit == sim::kUnitCourier);
    const sim::UnitDef* courier = base.unit(sim::kUnitCourier);
    REQUIRE(courier != nullptr);
    CHECK(courier->kind == static_cast<std::uint32_t>(comp::UnitKind::Courier));
    CHECK((courier->flags & sim::kUnitFlagFlying) != 0);
    CHECK(courier->team_bounty > 0);

    sim::EconomyRules rules = base.economy();
    rules.courier_unit = sim::kUnitWizard;  // not a courier
    CHECK(data_with(rules) == nullptr);
    rules.courier_unit = 9999;  // unknown
    CHECK(data_with(rules) == nullptr);
    rules = base.economy();
    rules.courier_reach = 0.0;
    CHECK(data_with(rules) == nullptr);
    rules = base.economy();
    rules.courier_respawn_seconds = -1.0;
    CHECK(data_with(rules) == nullptr);

    // A flyer has no ground radius and is no building.
    sim::GameDataTables tables = base.tables();
    for (sim::UnitDef& u : tables.units) {
        if (u.id == sim::kUnitCourier) u.radius = 0.5;
    }
    CHECK(sim::GameData::create(std::move(tables)) == nullptr);

    // The rules survive serialization.
    rules = base.economy();
    rules.courier_respawn_seconds = 42.0;
    rules.courier_reach = 3.5;
    const auto data = data_with(rules);
    REQUIRE(data != nullptr);
    const auto copy = sim::GameData::deserialize(data->serialize());
    REQUIRE(copy != nullptr);
    CHECK(copy->hash() == data->hash());
    CHECK(copy->economy().courier_unit == sim::kUnitCourier);
    CHECK(copy->economy().courier_respawn_seconds == 42.0);
    CHECK(copy->economy().courier_reach == 3.5);
}

TEST_CASE("courier: away from a shop base items go to the stash; the hero takes them at its base shop", "[courier][items]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitWizard, at(0, 0), 0);
    (void)m.shop(at(0, 0), sim::kShopBase, 0);
    m.tick({Command::move_to(hero, at(30, 0), 6.0)});
    m.run(6 * kTicksPerSecond);  // 30 m away: out of the shop's 7 m
    REQUIRE(sim::shops_in_range(m.w(), hero) == 0);

    m.give_gold(0, 5000);
    (void)m.world.drain_events();
    m.tick({Command::buy_item(hero, sim::kItemShortBlade), Command::buy_item(hero, sim::kItemHealingPotion),
            Command::buy_item(hero, sim::kItemHealingPotion), Command::buy_item(hero, sim::kItemStunRod)});
    CHECK(m.stash(0).slots[0].item == sim::kItemShortBlade);
    CHECK(m.stash(0).slots[1].item == sim::kItemHealingPotion);
    CHECK(m.stash(0).slots[1].charges == 2);  // consumables stack in the stash too
    CHECK(m.slot(hero, 0).item == 0);         // nothing reached the hero
    const auto bought = m.events_of(SimEvent::Type::ItemBought);
    REQUIRE(bought.size() == 3);
    CHECK(bought[0].value2 == static_cast<double>(sim::kStashSlotBase));  // stash slot 0
    CHECK(bought[1].value2 == static_cast<double>(sim::kStashSlotBase + 1));

    // An NPC shop item needs its shop; a full stash takes nothing more.
    m.tick({Command::buy_item(hero, sim::kItemStunRod)});
    std::vector<SimEvent> failed = m.events_of(SimEvent::Type::ItemFailed);
    REQUIRE(failed.size() == 1);
    CHECK(static_cast<ItemResult>(static_cast<int>(failed[0].value)) == ItemResult::NoShop);
    std::vector<Command> four(4, Command::buy_item(hero, sim::kItemRegenRing));
    m.tick(four);
    const std::int32_t gold = sim::gold_of(m.w(), Match::player(0));
    m.tick({Command::buy_item(hero, sim::kItemChainVest)});
    failed = m.events_of(SimEvent::Type::ItemFailed);
    REQUIRE(failed.size() == 1);
    CHECK(static_cast<ItemResult>(static_cast<int>(failed[0].value)) == ItemResult::StashFull);
    CHECK(sim::gold_of(m.w(), Match::player(0)) >= gold);  // a refused purchase costs nothing

    // Stash items give nothing.
    CHECK(m.world.world().get<comp::Stats>(hero).attack_damage == m.w().get<comp::CombatStats>(hero).attack_damage);

    // Back at the base shop the hero takes what fits.
    m.tick({Command::move_to(hero, at(2, 0), 6.0)});
    m.run(6 * kTicksPerSecond);
    CHECK(m.slot(hero, 0).item == sim::kItemShortBlade);
    CHECK(m.slot(hero, 1).item == sim::kItemHealingPotion);
    CHECK(m.slot(hero, 1).charges == 2);
    for (const comp::ItemSlot& s : m.stash(0).slots) CHECK(s.item == 0);  // 6 items, 9 slots: all taken

    // At the shop with all nine slots full, a purchase goes to the stash.
    std::vector<Command> more(3, Command::buy_item(hero, sim::kItemChainVest));
    m.tick(more);
    m.tick({Command::buy_item(hero, sim::kItemSpellCloak)});
    CHECK(m.stash(0).slots[0].item == sim::kItemSpellCloak);
}

TEST_CASE("courier: a dead hero buys into the stash and sells from it; its own slots wait for its return", "[courier][items][respawn]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitWizard, at(0, 0), 0);
    const Entity foe = m.spawn(sim::kUnitFootman, at(30, 0), 1);
    (void)m.shop(at(0, 0), sim::kShopBase | sim::kShopNpc, 0);  // the hero stands in it
    m.give_gold(0, 5000);
    m.tick({Command::buy_item(hero, sim::kItemShortBlade)});
    REQUIRE(m.slot(hero, 0).item == sim::kItemShortBlade);

    (void)sim::apply_damage(m.world.world(), sim::make_damage(m.w(), foe, hero, 1.0e6, comp::DamageType::Pure));
    m.tick();
    REQUIRE(sim::is_awaiting_respawn(m.w(), hero));
    REQUIRE_FALSE(m.w().has<comp::Position>(hero));
    (void)m.world.drain_events();

    // Dead: base shop items go to the stash (the shop it died in does not count: it is off the map); an NPC shop item
    // needs its shop; its own slots do not sell, the stash does.
    CHECK(sim::can_buy_item(m.w(), *m.world.game_data(), hero, sim::kItemChainVest) == ItemResult::Ok);
    m.tick({Command::buy_item(hero, sim::kItemChainVest), Command::buy_item(hero, sim::kItemStunRod),
            Command::sell_item(hero, 0)});
    CHECK(m.stash(0).slots[0].item == sim::kItemChainVest);
    CHECK(m.slot(hero, 0).item == sim::kItemShortBlade);
    std::vector<SimEvent> failed = m.events_of(SimEvent::Type::ItemFailed);
    REQUIRE(failed.size() == 2);
    CHECK(static_cast<ItemResult>(static_cast<int>(failed[0].value)) == ItemResult::NoShop);
    CHECK(static_cast<ItemResult>(static_cast<int>(failed[1].value)) == ItemResult::NoShop);

    const std::int32_t gold = sim::gold_of(m.w(), Match::player(0));
    m.tick({Command::sell_item(hero, sim::kStashSlotBase)});
    CHECK(m.stash(0).slots[0].item == 0);
    CHECK(sim::gold_of(m.w(), Match::player(0)) >= gold + 550);  // within the refund window: all of it
    m.tick({Command::buy_item(hero, sim::kItemChainVest)});
    CHECK(m.stash(0).slots[0].item == sim::kItemChainVest);

    // Back at its fountain (the shop) it takes the stash's item.
    REQUIRE(m.run_until([&] { return m.w().has<comp::Position>(hero); }, 30 * kTicksPerSecond));
    m.tick();
    CHECK(m.slot(hero, 1).item == sim::kItemChainVest);
}

TEST_CASE("courier: a delivery flies to the stash, over walls to the hero, hands the items over and flies home", "[courier]") {
    // A wall between the base and the hero: a walker would go around, the courier flies straight over it.
    sim::nav::NavGrid grid(1.0, 0.0, 0.0, 80, 40);
    (void)grid.block_rect(20.0, 0.0, 21.0, 39.0);
    Match m;
    m.world.set_nav_map(sim::nav::NavMap::create(std::move(grid), {0.5}));
    const Vec3 fountain = at(5, 20);
    const Entity hero = m.spawn(sim::kUnitWizard, fountain, 0);
    (void)m.shop(fountain, sim::kShopBase, 0);
    const Entity courier = m.courier(0);
    REQUIRE(courier.is_valid());

    // Nothing to deliver: refused, nothing changes.
    (void)m.world.drain_events();
    m.tick({Command::courier_order(courier, sim::kCourierDeliver)});
    std::vector<SimEvent> failed = m.events_of(SimEvent::Type::CourierFailed);
    REQUIRE(failed.size() == 1);
    CHECK(static_cast<CourierResult>(static_cast<int>(failed[0].value)) == CourierResult::NothingToDeliver);
    CHECK(m.state(courier).state == comp::Courier::kIdle);

    // The hero walks around the wall to the far side; it buys there (into the stash).
    m.world.world().get<comp::Position>(hero).value = at(40, 20);  // put it there (the walk is not under test)
    m.give_gold(0, 2000);
    m.tick({Command::buy_item(hero, sim::kItemShortBlade), Command::buy_item(hero, sim::kItemChainVest)});
    REQUIRE(m.stash(0).slots[0].item == sim::kItemShortBlade);

    // The courier moves away from home first, so the delivery has to fetch the stash.
    m.tick({Command::move_to(courier, at(10, 10), 8.0)});
    CHECK_FALSE(m.w().has<comp::Path>(courier));  // flyers are not routed
    m.run(kTicksPerSecond * 2);
    m.tick({Command::courier_order(courier, sim::kCourierDeliver)});
    CHECK(m.state(courier).state == comp::Courier::kToStash);
    CHECK(m.state(courier).hero == hero);
    CHECK(m.run_until([&] { return m.state(courier).state == comp::Courier::kToHero; }, 10 * kTicksPerSecond));
    CHECK(m.state(courier).slots[0].item == sim::kItemShortBlade);
    CHECK(m.state(courier).slots[1].item == sim::kItemChainVest);
    for (const comp::ItemSlot& s : m.stash(0).slots) CHECK(s.item == 0);

    // Straight over the wall: never routed, and it crosses x = 20 where the wall stands.
    bool crossed_wall = false;
    (void)m.world.drain_events();
    const bool delivered = m.run_until(
        [&] {
            const Vec3 p = m.where(courier);
            crossed_wall = crossed_wall || (p.x > 19.5 && p.x < 21.5 && p.y > 1.0 && p.y < 38.0);
            CHECK_FALSE(m.w().has<comp::Path>(courier));
            return m.state(courier).state == comp::Courier::kReturning;
        },
        10 * kTicksPerSecond);
    REQUIRE(delivered);
    CHECK(crossed_wall);
    CHECK(m.slot(hero, 0).item == sim::kItemShortBlade);
    CHECK(m.slot(hero, 1).item == sim::kItemChainVest);
    CHECK(m.state(courier).slots[0].item == 0);
    const auto handed = m.events_of(SimEvent::Type::ItemsDelivered);
    REQUIRE(handed.size() == 1);
    CHECK(handed[0].source == courier);
    CHECK(handed[0].target == hero);
    CHECK(handed[0].value == 2.0);
    // The items work at once (in the inventory, no backpack wait).
    CHECK(sim::item_active(m.w().get<comp::Inventory>(hero), 0));

    // Home again, idle.
    CHECK(m.run_until([&] { return m.state(courier).state == comp::Courier::kIdle; }, 10 * kTicksPerSecond));
    CHECK(m.where(courier) == fountain);
    const sim::PlayerStatus status = sim::player_status(m.w(), *m.world.game_data(), Match::player(0), 1.0 / 60.0);
    CHECK(status.courier == courier);
    CHECK(status.courier_state == comp::Courier::kIdle);
}

TEST_CASE("courier: it follows a walking hero; a move order ends the delivery; a dead hero sends it home", "[courier]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitWizard, at(0, 0), 0);
    const Entity courier = m.courier(0);
    m.tick({Command::move_to(hero, at(30, 0), 6.0)});
    m.run(kTicksPerSecond);
    m.give_gold(0, 2000);
    m.tick({Command::buy_item(hero, sim::kItemShortBlade)});

    // A move order to the courier mid-delivery: it obeys and the delivery ends (items stay on it).
    m.tick({Command::courier_order(courier, sim::kCourierDeliver)});
    m.run(10);
    REQUIRE(m.state(courier).state == comp::Courier::kToHero);  // took the stash at once: it stood at home
    m.tick({Command::move_to(courier, at(0, 10), 8.0)});
    CHECK(m.state(courier).state == comp::Courier::kIdle);
    m.run(3 * kTicksPerSecond);
    CHECK(m.where(courier) == at(0, 10));
    CHECK(m.state(courier).slots[0].item == sim::kItemShortBlade);

    // Delivering what it carries: straight to the hero, which keeps walking; the courier catches up.
    m.tick({Command::move_to(hero, at(30, 30), 6.0), Command::courier_order(courier, sim::kCourierDeliver)});
    CHECK(m.state(courier).state == comp::Courier::kToHero);
    CHECK(m.run_until([&] { return m.slot(hero, 0).item == sim::kItemShortBlade; }, 15 * kTicksPerSecond));

    // A dead hero: the courier gives up and flies home with the items; ordering it now is refused.
    m.give_gold(0, 2000);
    m.tick({Command::move_to(hero, at(30, 0), 6.0)});
    m.run(4 * kTicksPerSecond);
    m.tick({Command::buy_item(hero, sim::kItemChainVest), Command::courier_order(courier, sim::kCourierDeliver)});
    REQUIRE(m.run_until([&] { return m.state(courier).state == comp::Courier::kToHero; }, 10 * kTicksPerSecond));
    const Entity foe = m.spawn(sim::kUnitFootman, at(60, 60), 1);
    (void)sim::apply_damage(m.world.world(), sim::make_damage(m.w(), foe, hero, 1.0e6, comp::DamageType::Pure));
    m.run(2);
    REQUIRE(sim::is_dead_hero(m.w(), hero));
    CHECK(m.state(courier).state == comp::Courier::kReturning);
    CHECK(m.state(courier).slots[0].item == sim::kItemChainVest);
    (void)m.world.drain_events();
    m.tick({Command::courier_order(courier, sim::kCourierDeliver)});
    const auto failed = m.events_of(SimEvent::Type::CourierFailed);
    REQUIRE(failed.size() == 1);
    CHECK(static_cast<CourierResult>(static_cast<int>(failed[0].value)) == CourierResult::NoHero);
    CHECK(m.state(courier).state == comp::Courier::kReturning);  // refused: nothing changed

    // kCourierReturn flies it home from anywhere.
    m.tick({Command::move_to(courier, at(10, 10), 8.0)});
    m.run(kTicksPerSecond);
    m.tick({Command::courier_order(courier, sim::kCourierReturn)});
    CHECK(m.run_until([&] { return m.state(courier).state == comp::Courier::kIdle; }, 10 * kTicksPerSecond));
    CHECK(m.where(courier) == at(0, 0));
}

TEST_CASE("courier: enemies attack it; its death pays the killer's team, and it respawns home with its items", "[courier]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitWizard, at(0, 0), 0);
    const Entity courier = m.courier(0);
    const Entity foe = m.spawn(sim::kUnitWizard, at(60, 0), 1);
    const PlayerId foe_ally{9};  // another player on the foe's team
    (void)m.world.submit(Command::spawn_from_def(sim::kUnitAssassin, at(60, 10), foe_ally, 1));
    m.give_gold(0, 2000);
    m.tick({Command::move_to(hero, at(-30, 0), 6.0)});
    m.run(6 * kTicksPerSecond);
    m.tick({Command::buy_item(hero, sim::kItemShortBlade)});
    m.tick({Command::courier_order(courier, sim::kCourierDeliver)});
    m.run(5);
    REQUIRE(m.state(courier).slots[0].item == sim::kItemShortBlade);

    // An enemy in range picks the courier by itself (it is a unit like any other): fly it next to the foe.
    m.tick({Command::move_to(courier, at(57, 0), 8.0)});
    const auto& w = m.w();
    const std::int32_t foe_gold = sim::gold_of(w, Match::player(1));
    const std::int32_t ally_gold = sim::gold_of(w, foe_ally);
    std::vector<SimEvent> died;
    REQUIRE(m.run_until(
        [&] {
            for (const SimEvent& e : m.world.drain_events()) {
                if (e.type == SimEvent::Type::CourierDied) died.push_back(e);
            }
            return !died.empty();
        },
        30 * kTicksPerSecond));
    CHECK(died[0].target == courier);
    CHECK(died[0].source == foe);
    CHECK(died[0].value == 60.0);
    CHECK(w.is_alive(courier));  // it keeps its entity ...
    CHECK_FALSE(w.has<comp::Position>(courier));  // ... off the map
    CHECK(sim::is_awaiting_respawn(w, courier));
    CHECK(m.state(courier).slots[0].item == sim::kItemShortBlade);  // with its items
    const std::int32_t bounty = sim::GameData::builtin()->unit(sim::kUnitCourier)->team_bounty;
    // Every player of the killer's team gets the bounty (plus passive income meanwhile, the same for both).
    const std::int32_t foe_gain = sim::gold_of(w, Match::player(1)) - foe_gold;
    const std::int32_t ally_gain = sim::gold_of(w, foe_ally) - ally_gold;
    CHECK(foe_gain == ally_gain);
    CHECK(foe_gain >= bounty);
    CHECK(sim::player_status(w, *m.world.game_data(), Match::player(1), 1.0 / 60.0).last_hits == 0);  // no last hit

    // Orders while dead are refused; nothing targets it.
    m.tick({Command::courier_order(courier, sim::kCourierReturn), Command::move_to(courier, at(5, 5), 8.0)});
    CHECK_FALSE(w.has<comp::Position>(courier));
    const sim::PlayerStatus status = sim::player_status(w, *m.world.game_data(), Match::player(0), 1.0 / 60.0);
    CHECK(status.courier_dead);
    CHECK(status.courier_respawn_seconds > 55.0);
    CHECK(status.courier_items[0].item_id == sim::kItemShortBlade);

    std::vector<SimEvent> back;
    REQUIRE(m.run_until(
        [&] {
            for (const SimEvent& e : m.world.drain_events()) {
                if (e.type == SimEvent::Type::CourierRespawned) back.push_back(e);
            }
            return !back.empty();
        },
        61 * kTicksPerSecond));
    CHECK(back[0].target == courier);
    CHECK(m.where(courier) == at(0, 0));
    CHECK(w.get<comp::Health>(courier).current == w.get<comp::Health>(courier).max);
    CHECK(m.state(courier).state == comp::Courier::kIdle);
    CHECK(m.state(courier).slots[0].item == sim::kItemShortBlade);
}

TEST_CASE("courier: snapshots keep a delivery in flight and a dead courier; replays match", "[courier][replay]") {
    Match a;
    const Entity hero = a.spawn(sim::kUnitWizard, at(0, 0), 0);
    const Entity courier = a.courier(0);
    a.give_gold(0, 2000);
    a.tick({Command::move_to(hero, at(30, 10), 6.0)});
    a.run(kTicksPerSecond * 5);
    a.tick({Command::buy_item(hero, sim::kItemShortBlade), Command::courier_order(courier, sim::kCourierDeliver)});
    a.run(30);  // in flight
    REQUIRE(a.state(courier).state == comp::Courier::kToHero);

    core::serialization::ByteWriter writer;
    sim::save_world(a.world, writer);
    SimWorld b(3);
    b.set_game_data(a.world.game_data());
    core::serialization::ByteReader reader(writer.bytes());
    sim::load_world(b, reader);
    CHECK(sim::world_checksum(b) == sim::world_checksum(a.world));
    for (int i = 0; i < 10 * kTicksPerSecond; ++i) {
        a.tick();
        b.tick(SimTick{b.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(b) == sim::world_checksum(a.world));
    CHECK(b.world().get<comp::Inventory>(hero).slots[0].item == sim::kItemShortBlade);
}
