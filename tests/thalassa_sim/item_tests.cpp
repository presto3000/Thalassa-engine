#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "test_game_data.hpp"
#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/stats.hpp"

using namespace thalassa;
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

// 6 s backpack delay and 10 s full refund at 60 ticks per second.
constexpr int kSwapTicks = 360;
constexpr int kRefundTicks = 600;

struct Shopfront {
    SimWorld world{7};
    Shopfront() { world.set_events_enabled(true); }
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    void run(int n) { for (int i = 0; i < n; ++i) tick(); }

    Entity spawn(std::uint32_t def, Vec3 p, int team) {
        return world.submit(Command::spawn_from_def(def, p, player(team), team)).at(0);
    }
    static core::PlayerId player(int team) { return core::PlayerId{static_cast<std::uint32_t>(team + 1)}; }
    Entity shop(Vec3 p, std::uint32_t kinds, int team = -1) {
        return world.submit(Command::spawn_shop(p, kinds, 7.0, team)).at(0);
    }
    void give_gold(int team, std::int32_t amount) { sim::grant_gold(world.world(), player(team), amount); }
    std::int32_t gold(int team) const { return sim::gold_of(world.world(), player(team)); }
    // Gold that went into trades (purchases minus sales): passive income raises gold and `earned` alike.
    std::int64_t traded(int team) const {
        const comp::Wallet& w = world.world().get<comp::Wallet>(sim::find_wallet(world.world(), player(team)));
        return static_cast<std::int64_t>(w.earned) - w.gold;
    }
    const comp::ItemSlot& slot(Entity hero, std::uint32_t i) const { return world.world().get<comp::Inventory>(hero).slots[i]; }
    const comp::ItemSlot& stash(int team, std::uint32_t i) const { return sim::stash_of(world.world(), player(team))->slots[i]; }
    comp::Stats stats(Entity e) const { return sim::get_stats(world.world(), e); }
    comp::Health& health(Entity e) { return world.world().get<comp::Health>(e); }
    // The ItemFailed codes of the last tick(s), in order.
    std::vector<ItemResult> failures() {
        std::vector<ItemResult> out;
        for (const SimEvent& ev : world.drain_events()) {
            if (ev.type == SimEvent::Type::ItemFailed) out.push_back(static_cast<ItemResult>(static_cast<int>(ev.value)));
        }
        return out;
    }
    std::uint64_t checksum() const { return sim::world_checksum(world); }
};

}  // namespace

TEST_CASE("items: heroes get an empty 6 + 3 inventory, creeps none; the built-in shop list", "[items]") {
    Shopfront s;
    const Entity hero = s.spawn(sim::kUnitFootman, at(0, 0), 0);
    const Entity creep = s.spawn(sim::kUnitMeleeCreep, at(5, 0), 1);
    REQUIRE(s.world.world().has<comp::Inventory>(hero));
    CHECK_FALSE(s.world.world().has<comp::Inventory>(creep));
    for (std::uint32_t i = 0; i < comp::kItemSlots; ++i) CHECK(s.slot(hero, i).item == 0);

    const sim::GameData& data = *sim::GameData::builtin();
    CHECK(data.items().size() == 12);
    for (const auto& [id, item] : data.items()) {
        CHECK(item.cost > 0);
        if (item.ability != 0) CHECK(data.ability(item.ability) != nullptr);
    }
    CHECK(data.item(sim::kItemStunRod)->shops == sim::kShopNpc);
    CHECK(data.item(sim::kItemHealingPotion)->shops == sim::kShopAll);
}

TEST_CASE("items: buying needs a shop in range that serves the team and sells the item", "[items]") {
    // (Away from a shop, what the base shop sells still can be bought: it goes to the stash; courier_tests.cpp.)
    Shopfront s;
    const Entity hero = s.spawn(sim::kUnitFootman, at(0, 0), 0);
    REQUIRE(s.gold(0) == 600);

    s.tick({Command::buy_item(hero, sim::kItemStunRod)});  // no shop at all (an NPC shop item)
    CHECK(s.failures() == std::vector<ItemResult>{ItemResult::NoShop});

    (void)s.shop(at(3, 0), sim::kShopBase, 1);  // the enemy's base shop
    (void)s.shop(at(-30, 0), sim::kShopBase, 0);  // our own, out of range (30 m > 7 m)
    s.tick({Command::buy_item(hero, sim::kItemStunRod)});
    CHECK(s.failures() == std::vector<ItemResult>{ItemResult::NoShop});
    CHECK(sim::shops_in_range(s.world.world(), hero) == 0);

    (void)s.shop(at(0, 5), sim::kShopBase, 0);  // our base shop, in range
    s.tick({Command::buy_item(hero, sim::kItemStunRod), Command::buy_item(hero, 9999)});
    CHECK(s.failures() == std::vector<ItemResult>{ItemResult::NoShop, ItemResult::UnknownItem});  // NPC shop only
    CHECK(sim::shops_in_range(s.world.world(), hero) == sim::kShopBase);

    const std::int64_t traded = s.traded(0);
    s.tick({Command::buy_item(hero, sim::kItemShortBlade)});
    bool bought = false;
    for (const SimEvent& ev : s.world.drain_events()) {
        if (ev.type == SimEvent::Type::ItemBought) {
            bought = ev.source == hero && ev.value == sim::kItemShortBlade && ev.value2 == 0.0;
        }
    }
    CHECK(bought);
    CHECK(s.traded(0) == traded + 450);
    CHECK(s.slot(hero, 0).item == sim::kItemShortBlade);

    // An NPC shopkeeper serves every team and sells its own items.
    const Entity foe = s.spawn(sim::kUnitFootman, at(50, 0), 1);
    (void)s.shop(at(52, 0), sim::kShopNpc);
    s.give_gold(1, 2000);
    s.tick({Command::buy_item(foe, sim::kItemStunRod), Command::buy_item(foe, sim::kItemChainVest)});
    CHECK(s.slot(foe, 0).item == sim::kItemStunRod);
    CHECK(s.failures().empty());
    CHECK(s.slot(foe, 1).item == 0);  // the chain vest is a base shop item: bought here, it waits in the stash
    CHECK(s.stash(1, 0).item == sim::kItemChainVest);
}

TEST_CASE("items: gold and space; the inventory fills first, then the backpack", "[items]") {
    Shopfront s;
    const Entity hero = s.spawn(sim::kUnitFootman, at(0, 0), 0);
    (void)s.shop(at(0, 0), sim::kShopBase, 0);
    s.tick({Command::buy_item(hero, sim::kItemVitalityGem)});  // 1000 > 600
    CHECK(s.failures() == std::vector<ItemResult>{ItemResult::NotEnoughGold});
    CHECK(s.slot(hero, 0).item == 0);

    s.give_gold(0, 10000);
    std::vector<Command> nine(9, Command::buy_item(hero, sim::kItemRegenRing));
    s.tick(nine);
    CHECK(s.failures().empty());
    for (std::uint32_t i = 0; i < comp::kItemSlots; ++i) CHECK(s.slot(hero, i).item == sim::kItemRegenRing);
    s.tick({Command::buy_item(hero, sim::kItemRegenRing)});  // all nine slots full: into the stash
    CHECK(s.failures().empty());
    CHECK(s.stash(0, 0).item == sim::kItemRegenRing);
    std::vector<Command> five(5, Command::buy_item(hero, sim::kItemRegenRing));
    s.tick(five);  // the stash's six slots full too
    const std::int64_t traded = s.traded(0);
    s.tick({Command::buy_item(hero, sim::kItemRegenRing)});
    CHECK(s.failures() == std::vector<ItemResult>{ItemResult::InventoryFull});
    CHECK(s.traded(0) == traded);  // a refused purchase costs nothing
}

TEST_CASE("items: passive bonuses count only in the inventory, after the backpack delay", "[items]") {
    Shopfront s;
    const Entity hero = s.spawn(sim::kUnitFootman, at(0, 0), 0);
    (void)s.shop(at(0, 0), sim::kShopBase, 0);
    s.give_gold(0, 5000);
    s.tick();
    const comp::Stats base = s.stats(hero);
    s.tick({Command::buy_item(hero, sim::kItemShortBlade), Command::buy_item(hero, sim::kItemChainVest),
            Command::buy_item(hero, sim::kItemQuickGloves), Command::buy_item(hero, sim::kItemSwiftBoots),
            Command::buy_item(hero, sim::kItemSpellCloak)});
    comp::Stats now = s.stats(hero);
    CHECK(now.attack_damage == base.attack_damage + 10.0);  // bought items work at once
    CHECK(now.armor == base.armor + 4.0);
    CHECK(now.magic_resist == base.magic_resist + 0.15);
    CHECK(now.speed_scale == 1.0 + 0.15);
    CHECK(now.attack_cooldown_seconds == base.attack_cooldown_seconds / (1.0 + 0.2));

    s.tick({Command::move_item(hero, 0, 7)});  // the blade into the backpack: no damage
    CHECK(s.stats(hero).attack_damage == base.attack_damage);
    CHECK(s.slot(hero, 7).ready_ticks == 0);

    s.tick({Command::move_item(hero, 7, 5)});  // back out: works after 6 s, not before
    CHECK(s.slot(hero, 5).ready_ticks == kSwapTicks - 1);
    s.run(kSwapTicks - 2);
    CHECK(s.stats(hero).attack_damage == base.attack_damage);
    CHECK(sim::player_status(s.world.world(), *s.world.game_data(), Shopfront::player(0), 1.0 / 60.0).items[5].active == false);
    s.tick();
    CHECK(s.stats(hero).attack_damage == base.attack_damage + 10.0);

    // A swap between the inventory and the backpack delays only what came out of the backpack; moves inside the
    // inventory change nothing.
    s.tick({Command::move_item(hero, 1, 6), Command::move_item(hero, 2, 3)});
    s.tick({Command::move_item(hero, 6, 4)});  // vest (backpack) <-> cloak (inventory)
    CHECK(s.slot(hero, 4).item == sim::kItemChainVest);
    CHECK(s.slot(hero, 4).ready_ticks == kSwapTicks - 1);
    CHECK(s.slot(hero, 6).item == sim::kItemSpellCloak);
    CHECK(s.slot(hero, 6).ready_ticks == 0);
    CHECK(s.slot(hero, 3).item == sim::kItemQuickGloves);
    CHECK(s.slot(hero, 3).ready_ticks == 0);

    s.tick({Command::move_item(hero, 9, 0), Command::move_item(hero, 0, 0), Command::move_item(hero, 1, 7)});
    CHECK(s.failures() == std::vector<ItemResult>{ItemResult::BadSlot, ItemResult::BadSlot, ItemResult::EmptySlot});
}

TEST_CASE("items: max health and mana bonuses keep the percentage; regeneration", "[items]") {
    Shopfront s;
    const Entity hero = s.spawn(sim::kUnitFootman, at(0, 0), 0);
    (void)s.shop(at(0, 0), sim::kShopBase, 0);
    s.give_gold(0, 5000);
    s.health(hero).current = 70.0;  // 50 % of 140
    s.tick({Command::buy_item(hero, sim::kItemVitalityGem), Command::buy_item(hero, sim::kItemEnergyGem)});
    CHECK(s.health(hero).max == 390.0);
    CHECK(s.health(hero).current == 195.0);
    CHECK(s.world.world().get<comp::Mana>(hero).max == 350.0);

    s.tick({Command::move_item(hero, 0, 8)});  // the gem into the backpack: back to 140, still 50 %
    CHECK(s.health(hero).max == 140.0);
    CHECK(s.health(hero).current == 70.0);

    s.tick({Command::buy_item(hero, sim::kItemRegenRing)});  // +2 HP per second
    const double before = s.health(hero).current;
    s.run(60);
    CHECK(s.health(hero).current > before + 1.9);
    CHECK(s.health(hero).current < before + 2.1);

    // A hero without mana gets a pool from an energy gem.
    const Entity scout = s.spawn(sim::kUnitScout, at(1, 0), 0);
    REQUIRE_FALSE(s.world.world().has<comp::Mana>(scout));
    s.give_gold(0, 1000);
    s.tick({Command::buy_item(scout, sim::kItemEnergyGem)});
    REQUIRE(s.world.world().has<comp::Mana>(scout));
    CHECK(s.world.world().get<comp::Mana>(scout).max == 250.0);
}

TEST_CASE("items: consumables stack, heal and are used up", "[items]") {
    Shopfront s;
    const Entity hero = s.spawn(sim::kUnitFootman, at(0, 0), 0);
    (void)s.shop(at(0, 0), sim::kShopNpc);
    s.tick({Command::buy_item(hero, sim::kItemHealingPotion), Command::buy_item(hero, sim::kItemHealingPotion)});
    CHECK(s.slot(hero, 0).charges == 2);
    CHECK(s.slot(hero, 1).item == 0);

    s.health(hero).current = 10.0;
    (void)s.world.drain_events();
    s.tick({Command::use_item(hero, 0)});
    CHECK(s.health(hero).current == 140.0);  // heals 250, capped
    CHECK(s.slot(hero, 0).charges == 1);
    bool used = false;
    for (const SimEvent& ev : s.world.drain_events()) {
        used = used || (ev.type == SimEvent::Type::ItemUsed && ev.value == sim::kItemHealingPotion && ev.source == hero);
    }
    CHECK(used);
    s.tick({Command::use_item(hero, 0)});
    CHECK(s.slot(hero, 0).item == 0);  // the last charge empties the slot
    s.tick({Command::use_item(hero, 0)});
    CHECK(s.failures() == std::vector<ItemResult>{ItemResult::EmptySlot});
}

TEST_CASE("items: an active item - range, mana, cooldown, stun; it works while silenced", "[items]") {
    Shopfront s;
    const Entity hero = s.spawn(sim::kUnitFootman, at(0, 0), 0);
    const Entity foe = s.spawn(sim::kUnitFootman, at(10, 0), 1);
    (void)s.shop(at(0, 0), sim::kShopNpc);
    s.give_gold(0, 5000);
    s.tick({Command::buy_item(hero, sim::kItemStunRod), Command::buy_item(hero, sim::kItemHasteCharm),
            Command::buy_item(hero, sim::kItemShortBlade)});
    CHECK(s.failures().empty());
    CHECK(s.stash(0, 0).item == sim::kItemShortBlade);  // sold at bases: it waits in the stash, giving nothing
    CHECK(s.stats(hero).attack_damage == 14.0 + 6.0);  // the rod's passive damage

    s.tick({Command::use_item(hero, 0, foe), Command::use_item(hero, 2), Command::use_item(hero, 0, hero)});
    CHECK(s.failures() == std::vector<ItemResult>{ItemResult::OutOfRange, ItemResult::EmptySlot, ItemResult::BadTarget});

    s.world.world().get<comp::Position>(foe).value = at(5, 0);
    const double mana = s.world.world().get<comp::Mana>(hero).current;
    s.tick({Command::use_item(hero, 0, foe)});
    CHECK((s.stats(foe).state_flags & sim::kStateStunned) != 0);
    CHECK(s.world.world().get<comp::Mana>(hero).current < mana - 49.0);
    s.tick({Command::use_item(hero, 0, foe)});
    CHECK(s.failures() == std::vector<ItemResult>{ItemResult::OnCooldown});

    s.tick({Command::apply_modifier(hero, sim::kModSilence)});
    s.tick({Command::use_item(hero, 1)});  // haste charm while silenced: fine
    CHECK(s.failures().empty());
    CHECK(s.stats(hero).speed_scale > 1.0);

    s.world.world().get<comp::Inventory>(hero).slots[0].cooldown_ticks = 0;
    s.tick({Command::apply_modifier(hero, sim::kModStun)});
    s.tick({Command::use_item(hero, 0, foe)});
    CHECK(s.failures() == std::vector<ItemResult>{ItemResult::Disabled});

    s.tick({Command::move_item(hero, 0, 6)});
    s.tick({Command::use_item(hero, 6, foe), Command::move_item(hero, 6, 0)});
    s.tick({Command::use_item(hero, 0, foe)});
    CHECK(s.failures() == std::vector<ItemResult>{ItemResult::InBackpack, ItemResult::NotReady});

    s.world.world().get<comp::Mana>(hero).current = 10.0;
    s.world.world().get<comp::Inventory>(hero).slots[0].ready_ticks = 0;
    s.run(200);  // the stun wears off
    s.world.world().get<comp::Mana>(hero).current = 10.0;
    s.tick({Command::use_item(hero, 0, foe)});
    CHECK(s.failures() == std::vector<ItemResult>{ItemResult::NotEnoughMana});
}

TEST_CASE("items: selling pays everything within 10 s, then half; needs a shop", "[items]") {
    Shopfront s;
    const Entity hero = s.spawn(sim::kUnitFootman, at(0, 0), 0);
    (void)s.shop(at(0, 0), sim::kShopBase, 0);
    s.give_gold(0, 1000);
    s.tick({Command::buy_item(hero, sim::kItemChainVest), Command::buy_item(hero, sim::kItemChainVest)});
    CHECK(sim::sell_value(s.world.world(), *s.world.game_data(), hero, 0) == 550);
    std::int64_t traded = s.traded(0);
    s.tick({Command::sell_item(hero, 0)});
    CHECK(s.traded(0) == traded - 550);  // back into the wallet, not counted as earned
    CHECK(s.slot(hero, 0).item == 0);

    s.run(kRefundTicks);
    traded = s.traded(0);
    s.tick({Command::sell_item(hero, 1)});
    CHECK(s.traded(0) == traded - 275);

    s.tick({Command::buy_item(hero, sim::kItemRegenRing)});
    s.world.world().get<comp::Position>(hero).value = at(20, 0);
    // Slots 9-14 are the stash (empty here); 15 is no slot.
    s.tick({Command::sell_item(hero, 0), Command::sell_item(hero, 4), Command::sell_item(hero, 12),
            Command::sell_item(hero, 15)});
    CHECK(s.failures() ==
          std::vector<ItemResult>{ItemResult::NoShop, ItemResult::EmptySlot, ItemResult::EmptySlot, ItemResult::BadSlot});
}

TEST_CASE("items: the stash sells from anywhere; its refund window keeps running", "[items]") {
    Shopfront s;
    const Entity hero = s.spawn(sim::kUnitFootman, at(0, 0), 0);
    (void)s.shop(at(40, 0), sim::kShopBase, 0);  // far away: purchases go to the stash
    s.give_gold(0, 2000);
    s.tick({Command::buy_item(hero, sim::kItemChainVest), Command::buy_item(hero, sim::kItemHealingPotion),
            Command::buy_item(hero, sim::kItemHealingPotion)});
    REQUIRE(s.stash(0, 0).item == sim::kItemChainVest);
    REQUIRE(s.stash(0, 1).charges == 2);
    const sim::GameData& data = *s.world.game_data();
    CHECK(sim::sell_value(s.world.world(), data, hero, sim::kStashSlotBase) == 550);  // within the refund window
    CHECK(sim::sell_value(s.world.world(), data, hero, sim::kStashSlotBase + 1) == 220);
    CHECK(sim::sell_value(data, s.stash(0, 0)) == 550);
    // The HUD status carries the stash's sell values.
    const sim::PlayerStatus status = sim::player_status(s.world.world(), data, Shopfront::player(0), 1.0 / 60.0);
    CHECK(status.stash[0].sell_value == 550);

    std::int64_t traded = s.traded(0);
    s.tick({Command::sell_item(hero, sim::kStashSlotBase)});  // 40 m from the shop: the stash sells anyway (Dota)
    CHECK(s.failures().empty());
    CHECK(s.traded(0) == traded - 550);
    CHECK(s.stash(0, 0).item == 0);

    // The window runs while the item waits in the stash: after it, half; a consumable's value follows its charges.
    s.run(kRefundTicks);
    CHECK(sim::sell_value(s.world.world(), data, hero, sim::kStashSlotBase + 1) == 110);
    traded = s.traded(0);
    s.tick({Command::sell_item(hero, sim::kStashSlotBase + 1)});
    CHECK(s.traded(0) == traded - 110);
    s.tick({Command::sell_item(hero, sim::kStashSlotBase + 1)});
    CHECK(s.failures() == std::vector<ItemResult>{ItemResult::EmptySlot});
}

TEST_CASE("items: shops - bad spawns create nothing; refused commands change nothing", "[items]") {
    Shopfront a;
    Shopfront b;
    for (Shopfront* s : {&a, &b}) {
        const Entity hero = s->spawn(sim::kUnitFootman, at(0, 0), 0);
        (void)s->shop(at(0, 0), sim::kShopBase, 0);
        s->tick({Command::buy_item(hero, sim::kItemShortBlade)});
    }
    CHECK(a.world.submit(Command::spawn_shop(at(0, 0), sim::kShopBase, 0.0)).empty());
    CHECK(a.world.submit(Command::spawn_shop(at(0, 0), 0, 5.0)).empty());
    CHECK(a.world.submit(Command::spawn_shop(at(0, 0), 4, 5.0)).empty());
    CHECK(a.world.submit(Command::spawn_shop(at(0, 0), sim::kShopNpc, 5.0, -2)).empty());

    Entity hero{};
    a.world.world().each<comp::Inventory>([&](Entity e, const comp::Inventory&) { hero = e; });
    (void)a.world.drain_events();
    a.tick({Command::buy_item(hero, sim::kItemStunRod), Command::sell_item(hero, 5), Command::use_item(hero, 0),
            Command::move_item(hero, 3, 4), Command::buy_item(Entity{}, sim::kItemShortBlade),
            Command::use_item(hero, 8)});
    b.tick();
    CHECK(a.failures() == std::vector<ItemResult>{ItemResult::NoShop, ItemResult::EmptySlot, ItemResult::NotUsable,
                                                  ItemResult::EmptySlot, ItemResult::NoHero, ItemResult::InBackpack});
    CHECK(a.checksum() == b.checksum());
}

TEST_CASE("items: inventories and shops survive snapshots; a recorded match replays exactly", "[items][replay]") {
    Shopfront a;
    const Entity hero = a.spawn(sim::kUnitArcher, at(0, 0), 0);
    const Entity foe = a.spawn(sim::kUnitFootman, at(5, 0), 1);
    (void)a.shop(at(0, 0), sim::kShopAll, 0);
    a.give_gold(0, 5000);
    a.tick({Command::buy_item(hero, sim::kItemStunRod), Command::buy_item(hero, sim::kItemVitalityGem),
            Command::buy_item(hero, sim::kItemHealingPotion)});
    a.tick({Command::use_item(hero, 0, foe), Command::move_item(hero, 1, 7)});
    a.tick({Command::move_item(hero, 7, 4)});

    core::serialization::ByteWriter w;
    sim::save_world(a.world, w);
    SimWorld b(7);
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(b, r);
    REQUIRE(sim::world_checksum(b) == a.checksum());
    CHECK(b.world().get<comp::Inventory>(hero).slots[4].ready_ticks == a.slot(hero, 4).ready_ticks);
    for (int i = 0; i < 400; ++i) {
        const std::vector<Command> cmds = i == 200 ? std::vector<Command>{Command::use_item(hero, 2), Command::sell_item(hero, 4)}
                                                   : std::vector<Command>{};
        a.tick(cmds);
        b.tick(SimTick{b.ticks_simulated()}, cmds);
    }
    CHECK(sim::world_checksum(b) == a.checksum());
    CHECK(a.slot(hero, 4).item == 0);
}

TEST_CASE("items: game data validates and round-trips items", "[items][data]") {
    const sim::GameData& builtin = *sim::GameData::builtin();
    const auto blob = builtin.serialize();
    const auto copy = sim::GameData::deserialize(blob);
    REQUIRE(copy != nullptr);
    CHECK(copy->hash() == builtin.hash());
    CHECK(copy->items().size() == builtin.items().size());
    CHECK(copy->item(sim::kItemHealingPotion)->charges == 1);

    sim::ItemDef ok;
    ok.id = 900;
    ok.name = "test";
    ok.cost = 10;
    CHECK(sim::test::data_of({}, {ok}) != nullptr);
    CHECK(sim::test::data_of({}, {ok, ok}) == nullptr);  // duplicate id
    sim::ItemDef bad = ok;
    bad.shops = 0;
    CHECK(sim::test::data_of({}, {bad}) == nullptr);
    bad = ok;
    bad.shops = 4;
    CHECK(sim::test::data_of({}, {bad}) == nullptr);
    bad = ok;
    bad.ability = 12345;  // unknown ability
    CHECK(sim::test::data_of({}, {bad}) == nullptr);
    bad = ok;
    bad.bonus_health = -10.0;
    CHECK(sim::test::data_of({}, {bad}) == nullptr);
    bad = ok;
    bad.cost = -1;
    CHECK(sim::test::data_of({}, {bad}) == nullptr);
    sim::EconomyRules rules;
    rules.sell_percent = 101;
    CHECK(sim::test::data_of({}, {ok}, rules) == nullptr);
    rules = {};
    rules.backpack_swap_seconds = -1.0;
    CHECK(sim::test::data_of({}, {ok}, rules) == nullptr);
}

TEST_CASE("items: the HUD status shows slots, cooldowns, delays, sell values and shops", "[items][hud]") {
    Shopfront s;
    const Entity hero = s.spawn(sim::kUnitFootman, at(0, 0), 0);
    (void)s.shop(at(0, 0), sim::kShopAll, 0);
    s.give_gold(0, 5000);
    s.tick({Command::buy_item(hero, sim::kItemStunRod), Command::buy_item(hero, sim::kItemChainVest),
            Command::buy_item(hero, sim::kItemShortBlade)});
    s.tick({Command::move_item(hero, 2, 6)});
    s.tick({Command::move_item(hero, 6, 2)});
    const sim::PlayerStatus st = sim::player_status(s.world.world(), *s.world.game_data(), Shopfront::player(0), 1.0 / 60.0);
    CHECK(st.shops_in_range == sim::kShopAll);
    CHECK(st.items[0].item_id == sim::kItemStunRod);
    CHECK(st.items[0].usable);
    CHECK(st.items[0].active);
    CHECK(st.items[0].sell_value == 2000);
    CHECK(st.items[1].active);
    CHECK_FALSE(st.items[1].usable);  // passive
    CHECK(st.items[2].item_id == sim::kItemShortBlade);
    CHECK_FALSE(st.items[2].active);
    CHECK(st.items[2].ready_remaining_seconds > 5.9);
    CHECK(st.items[3].item_id == 0);
    CHECK(st.items[6].item_id == 0);
}
