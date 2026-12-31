// Item orders (docs/shop.md; item_orders.hpp; Dota 2 rules): a hero drops an item on the ground, picks it up again and
// gives them to another hero, walking within reach first; given to the courier, the courier comes for them.

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "test_game_data.hpp"
#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/item_orders.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/stats.hpp"

using namespace thalassa;
using core::PlayerId;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::ItemResult;
using sim::SimEvent;
using sim::SimWorld;
namespace comp = sim::components;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

constexpr int kTicksPerSecond = 60;

struct Match {
    explicit Match(std::shared_ptr<const sim::GameData> data = sim::test::builtin_without_fog()) : world(5) {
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
    // A hero standing in its base shop with `items` bought (the shop then disappears from the test's concern: 7 m).
    Entity hero_with(std::uint32_t def, Vec3 p, int team, const std::vector<std::uint32_t>& items) {
        const Entity hero = spawn(def, p, team);
        (void)world.submit(Command::spawn_shop(p, sim::kShopAll, 7.0, team));
        sim::grant_gold(world.world(), player(team), 10000);
        std::vector<Command> buys;
        for (const std::uint32_t item : items) buys.push_back(Command::buy_item(hero, item));
        tick(buys);
        return hero;
    }
    const comp::ItemSlot& slot(Entity hero, std::uint32_t i) const { return w().get<comp::Inventory>(hero).slots[i]; }
    Vec3 where(Entity e) const { return w().get<comp::Position>(e).value; }
    std::vector<Entity> ground_items() const {
        std::vector<Entity> out;
        w().each<comp::GroundItem>([&out](Entity e, const comp::GroundItem&) { out.push_back(e); });
        return out;
    }
    std::vector<SimEvent> events_of(SimEvent::Type type) {
        std::vector<SimEvent> out;
        for (const SimEvent& e : world.drain_events()) {
            if (e.type == type) out.push_back(e);
        }
        return out;
    }
    std::vector<ItemResult> failures() {
        std::vector<ItemResult> out;
        for (const SimEvent& e : events_of(SimEvent::Type::ItemFailed)) out.push_back(static_cast<ItemResult>(static_cast<int>(e.value)));
        return out;
    }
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

TEST_CASE("item orders: a hero drops an item where it stands; it lies there with its state and gives nothing", "[items][item_orders]") {
    Match m;
    const Entity hero = m.hero_with(sim::kUnitFootman, at(0, 0), 0, {sim::kItemShortBlade, sim::kItemHealingPotion,
                                                                      sim::kItemHealingPotion});
    m.tick();
    const double damage_with_blade = sim::get_stats(m.w(), hero).attack_damage;
    (void)m.world.drain_events();

    m.tick({Command::drop_item(hero, 0, at(0.5, 0))});  // within reach: dropped this tick
    CHECK(m.slot(hero, 0).item == 0);
    const std::vector<Entity> lying = m.ground_items();
    REQUIRE(lying.size() == 1);
    const comp::GroundItem& item = m.w().get<comp::GroundItem>(lying[0]);
    CHECK(item.item.item == sim::kItemShortBlade);
    CHECK(item.owner == Match::player(0));
    CHECK(item.team == 0);
    CHECK(m.where(lying[0]) == at(0.5, 0));
    CHECK_FALSE(m.w().has<comp::Team>(lying[0]));  // no unit: never attacked, gives no vision
    CHECK_FALSE(m.w().has<comp::Health>(lying[0]));
    const auto dropped = m.events_of(SimEvent::Type::ItemDropped);
    REQUIRE(dropped.size() == 1);
    CHECK(dropped[0].source == hero);
    CHECK(dropped[0].target == lying[0]);
    CHECK(dropped[0].value == static_cast<double>(sim::kItemShortBlade));
    m.tick();
    CHECK(sim::get_stats(m.w(), hero).attack_damage == damage_with_blade - 10.0);

    // A consumable keeps its charges on the ground.
    m.tick({Command::drop_item(hero, 1, at(0, 0))});
    REQUIRE(m.ground_items().size() == 2);
    CHECK(m.w().get<comp::GroundItem>(m.ground_items()[1]).item.charges == 2);
}

TEST_CASE("item orders: a far drop point or item on the ground is walked to first; a move order ends the walk", "[items][item_orders]") {
    Match m;
    const Entity hero = m.hero_with(sim::kUnitFootman, at(0, 0), 0, {sim::kItemChainVest, sim::kItemShortBlade});
    m.tick({Command::drop_item(hero, 0, at(10, 0))});
    CHECK(m.slot(hero, 0).item == sim::kItemChainVest);  // still carried: walking there
    CHECK(m.w().has<comp::ItemOrder>(hero));
    CHECK(m.w().has<comp::Destination>(hero));
    REQUIRE(m.run_until([&] { return !m.ground_items().empty(); }, 5 * kTicksPerSecond));
    CHECK(m.slot(hero, 0).item == 0);
    CHECK(m.where(m.ground_items()[0]) == at(10, 0));
    CHECK(m.where(hero).x >= 10.0 - m.world.game_data()->economy().item_reach - 1e-9);
    CHECK_FALSE(m.w().has<comp::ItemOrder>(hero));

    // Back away, then pick it up: walked to and taken into the first free slot.
    m.tick({Command::move_to(hero, at(0, 0), 5.0)});
    m.run(4 * kTicksPerSecond);
    (void)m.world.drain_events();
    const Entity vest = m.ground_items()[0];
    m.tick({Command::pick_up_item(hero, vest)});
    REQUIRE(m.run_until([&] { return m.ground_items().empty(); }, 5 * kTicksPerSecond));
    CHECK(m.slot(hero, 0).item == sim::kItemChainVest);
    CHECK_FALSE(m.w().is_alive(vest));
    const auto picked = m.events_of(SimEvent::Type::ItemPickedUp);
    REQUIRE(picked.size() == 1);
    CHECK(picked[0].value == static_cast<double>(sim::kItemChainVest));
    CHECK(picked[0].value2 == 0.0);

    // A move order in between ends the order: nothing is dropped.
    m.tick({Command::drop_item(hero, 1, at(-12, 0))});
    m.tick({Command::move_to(hero, at(0, 5), 5.0)});
    CHECK_FALSE(m.w().has<comp::ItemOrder>(hero));
    m.run(5 * kTicksPerSecond);
    CHECK(m.slot(hero, 1).item == sim::kItemShortBlade);
    CHECK(m.ground_items().empty());
}

TEST_CASE("item orders: refused ones change nothing; a slot emptied on the way fails when the hero arrives", "[items][item_orders]") {
    Match a;
    Match b;
    Entity heroes[2];
    Entity foes[2];
    for (int i = 0; i < 2; ++i) {
        Match& m = i == 0 ? a : b;
        heroes[i] = m.hero_with(sim::kUnitFootman, at(0, 0), 0, {sim::kItemShortBlade});
        foes[i] = m.hero_with(sim::kUnitArcher, at(3, 0), 1, {sim::kItemChainVest});
        m.tick({Command::drop_item(foes[i], 0, at(3, 1))});  // the enemy's vest on the ground
        (void)m.world.drain_events();
    }
    const Entity hero = heroes[0];
    const Entity vest = a.ground_items().at(0);
    a.tick({Command::drop_item(hero, 4, at(0, 0)),              // an empty slot
            Command::drop_item(hero, 9, at(0, 0)),              // no such slot
            Command::give_item(hero, 0, foes[0]),               // not the same owner
            Command::give_item(hero, 0, hero),                  // itself
            Command::pick_up_item(hero, vest),                  // another player's item
            Command::pick_up_item(hero, hero)});                // not an item on the ground
    b.tick();
    CHECK(a.failures() == std::vector<ItemResult>{ItemResult::EmptySlot, ItemResult::BadSlot, ItemResult::BadTarget,
                                                  ItemResult::BadTarget, ItemResult::BadTarget, ItemResult::BadTarget});
    CHECK(sim::world_checksum(a.world) == sim::world_checksum(b.world));

    // On the way to a far drop point the item is moved to another slot: the order fails at arrival, nothing drops.
    a.tick({Command::drop_item(hero, 0, at(-8, 0))});
    a.tick({Command::move_item(hero, 0, 6)});
    a.run(4 * kTicksPerSecond);
    CHECK(a.failures() == std::vector<ItemResult>{ItemResult::EmptySlot});
    CHECK(a.slot(hero, 6).item == sim::kItemShortBlade);
    CHECK(a.ground_items().size() == 1);  // only the enemy's vest

    // A hero that dies on the way drops nothing: its order ends with its other orders.
    a.tick({Command::drop_item(hero, 6, at(-15, 0))});
    REQUIRE(a.w().has<comp::ItemOrder>(hero));
    (void)sim::apply_damage(a.world.world(), sim::make_damage(a.w(), foes[0], hero, 1.0e6, comp::DamageType::Pure));
    a.tick();
    CHECK_FALSE(a.w().has<comp::ItemOrder>(hero));
    CHECK(a.slot(hero, 6).item == sim::kItemShortBlade);
}

TEST_CASE("item orders: the courier comes for given items and flies home; its delivery brings them back", "[items][item_orders][courier]") {
    Match m;
    const Entity hero = m.hero_with(sim::kUnitWizard, at(0, 0), 0, {sim::kItemShortBlade, sim::kItemRegenRing});
    const Entity courier = sim::courier_of(m.w(), Match::player(0));
    REQUIRE(courier.is_valid());

    // Walk 20 m away and give two items: the hero stands still (no order of its own), the courier flies over.
    m.tick({Command::move_to(hero, at(20, 0), 6.0)});
    m.run(4 * kTicksPerSecond);
    (void)m.world.drain_events();
    const Vec3 stand = m.where(hero);
    m.tick({Command::give_item(hero, 0, courier), Command::give_item(hero, 1, courier)});
    CHECK(m.w().get<comp::Courier>(courier).state == comp::Courier::kCollect);
    CHECK_FALSE(m.w().has<comp::ItemOrder>(hero));
    CHECK(m.slot(hero, 0).item == sim::kItemShortBlade);  // still the hero's until the courier arrives
    REQUIRE(m.run_until([&] { return m.slot(hero, 0).item == 0; }, 10 * kTicksPerSecond));
    CHECK(m.where(hero) == stand);
    CHECK(m.slot(hero, 1).item == 0);
    CHECK(m.w().get<comp::Courier>(courier).slots[0].item == sim::kItemShortBlade);
    CHECK(m.w().get<comp::Courier>(courier).slots[1].item == sim::kItemRegenRing);
    const auto given = m.events_of(SimEvent::Type::ItemGiven);
    REQUIRE(given.size() == 2);
    CHECK(given[0].source == hero);
    CHECK(given[0].target == courier);
    CHECK(m.w().get<comp::Courier>(courier).state == comp::Courier::kReturning);  // home with them

    // An item moved away before the courier arrives stays with the hero; a move order ends the trip.
    REQUIRE(m.run_until([&] { return m.w().get<comp::Courier>(courier).state == comp::Courier::kIdle; }, 10 * kTicksPerSecond));
    (void)m.world.submit(Command::spawn_shop(stand, sim::kShopBase, 7.0, 0));
    m.tick({Command::buy_item(hero, sim::kItemChainVest)});
    m.tick({Command::give_item(hero, 0, courier)});
    m.tick({Command::move_item(hero, 0, 4)});
    REQUIRE(m.run_until([&] { return m.w().get<comp::Courier>(courier).state != comp::Courier::kCollect; }, 10 * kTicksPerSecond));
    CHECK(m.slot(hero, 4).item == sim::kItemChainVest);
    m.tick({Command::give_item(hero, 4, courier)});
    m.tick({Command::move_to(courier, at(0, 5), 8.0)});
    CHECK(m.w().get<comp::Courier>(courier).state == comp::Courier::kIdle);
    for (const std::uint32_t item : m.w().get<comp::Courier>(courier).collect) CHECK(item == 0);

    // The courier keeps what it was given (home too); its delivery hands it back to the hero.
    m.tick({Command::courier_order(courier, sim::kCourierReturn)});
    REQUIRE(m.run_until([&] { return m.w().get<comp::Courier>(courier).state == comp::Courier::kIdle; }, 10 * kTicksPerSecond));
    CHECK(m.w().get<comp::Courier>(courier).slots[0].item == sim::kItemShortBlade);
    m.tick({Command::courier_order(courier, sim::kCourierDeliver)});
    REQUIRE(m.run_until([&] { return m.slot(hero, 0).item == sim::kItemShortBlade; }, 15 * kTicksPerSecond));

    // A full courier refuses: six slots carried (it got two and the vest; three more fill it).
    m.tick({Command::buy_item(hero, sim::kItemQuellingBlade), Command::buy_item(hero, sim::kItemSpellCloak),
            Command::buy_item(hero, sim::kItemQuickGloves), Command::buy_item(hero, sim::kItemSwiftBoots)});
    (void)m.world.drain_events();
    std::vector<Command> gifts;
    for (std::uint32_t slot = 0; slot < comp::kItemSlots; ++slot) {
        if (m.slot(hero, slot).item != 0) gifts.push_back(Command::give_item(hero, slot, courier));
    }
    m.tick(gifts);
    const std::vector<ItemResult> refused = m.failures();
    CHECK_FALSE(refused.empty());
    for (const ItemResult r : refused) CHECK(r == ItemResult::InventoryFull);
}

TEST_CASE("item orders: a hero walks to another hero of its player to give it an item; a full one refuses", "[items][item_orders]") {
    Match m;
    const Entity hero = m.hero_with(sim::kUnitFootman, at(0, 0), 0, {sim::kItemShortBlade, sim::kItemRegenRing});
    const Entity second = m.spawn(sim::kUnitFootman, at(8, 0), 0);
    (void)m.world.drain_events();
    m.tick({Command::give_item(hero, 0, second)});
    REQUIRE(m.w().has<comp::ItemOrder>(hero));
    REQUIRE(m.run_until([&] { return m.slot(hero, 0).item == 0; }, 5 * kTicksPerSecond));
    CHECK(m.slot(second, 0).item == sim::kItemShortBlade);
    CHECK(m.events_of(SimEvent::Type::ItemGiven).size() == 1);

    (void)m.world.submit(Command::spawn_shop(m.where(second), sim::kShopBase, 7.0, 0));
    sim::grant_gold(m.world.world(), Match::player(0), 10000);
    std::vector<Command> eight(8, Command::buy_item(second, sim::kItemChainVest));
    m.tick(eight);
    (void)m.world.drain_events();
    m.tick({Command::give_item(hero, 1, second)});
    CHECK(m.failures() == std::vector<ItemResult>{ItemResult::InventoryFull});
    CHECK(m.slot(hero, 1).item == sim::kItemRegenRing);
}

TEST_CASE("item orders: items on the ground and orders survive snapshots and stay deterministic", "[items][item_orders][replay]") {
    Match a;
    const Entity hero = a.hero_with(sim::kUnitFootman, at(0, 0), 0, {sim::kItemShortBlade, sim::kItemChainVest});
    a.tick({Command::drop_item(hero, 0, at(0, 0.5))});
    a.tick({Command::drop_item(hero, 1, at(12, 0))});  // walking there
    a.run(10);
    REQUIRE(a.w().has<comp::ItemOrder>(hero));

    core::serialization::ByteWriter w;
    sim::save_world(a.world, w);
    SimWorld restored(5);
    restored.set_game_data(sim::test::builtin_without_fog());
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(restored, r);
    CHECK(sim::world_checksum(restored) == sim::world_checksum(a.world));
    REQUIRE(restored.world().has<comp::ItemOrder>(hero));
    for (int i = 0; i < 3 * kTicksPerSecond; ++i) {
        a.tick();
        restored.tick(SimTick{restored.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(restored) == sim::world_checksum(a.world));
    CHECK(a.ground_items().size() == 2);

    // The same orders on both (a pick-up, then a give: the courier comes over): still bit-identical.
    const Entity courier = sim::courier_of(a.w(), Match::player(0));
    const auto both = [&](const std::vector<Command>& cmds, int ticks) {
        for (int i = 0; i < ticks; ++i) {
            a.tick(i == 0 ? cmds : std::vector<Command>{});
            restored.tick(SimTick{restored.ticks_simulated()}, i == 0 ? cmds : std::vector<Command>{});
        }
    };
    both({Command::pick_up_item(hero, a.ground_items()[0])}, 3 * kTicksPerSecond);
    both({Command::give_item(hero, 0, courier)}, 5 * kTicksPerSecond);
    CHECK(a.w().get<comp::Courier>(courier).slots[0].item != 0);
    CHECK(sim::world_checksum(restored) == sim::world_checksum(a.world));
}

TEST_CASE("item orders: GameData checks and round-trips the item reach", "[items][item_orders][gamedata]") {
    const sim::GameData& base = *sim::GameData::builtin();
    CHECK(base.economy().item_reach == 1.5);
    sim::EconomyRules rules = base.economy();
    const auto make = [&base](const sim::EconomyRules& economy) {
        sim::GameDataTables tables = base.tables();
        tables.economy = economy;
        return sim::GameData::create(std::move(tables));
    };
    rules.item_reach = 0.0;
    CHECK(make(rules) == nullptr);
    rules.item_reach = 3.25;
    const auto data = make(rules);
    REQUIRE(data != nullptr);
    const auto copy = sim::GameData::deserialize(data->serialize());
    REQUIRE(copy != nullptr);
    CHECK(copy->economy().item_reach == 3.25);
    CHECK(copy->hash() == data->hash());
}
