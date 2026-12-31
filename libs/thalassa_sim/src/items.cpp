#include "thalassa/sim/items.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/cheats.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/stats.hpp"
#include "thalassa/sim/ticks.hpp"

namespace thalassa::sim {

using components::Inventory;
using components::ItemSlot;
using components::kInventorySlots;
using components::kItemSlots;
using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;

namespace {

// A hero that owns items: alive as an entity, with an Inventory, an owner and a team. A hero waiting to respawn is one
// too (it has no Position): it buys into the stash and sells from it, as in Dota.
bool is_item_owner(const World& world, Entity hero) {
    return world.is_alive(hero) && world.has<Inventory>(hero) && world.has<components::Owner>(hero) &&
           world.has<components::Team>(hero);
}

// An item owner on the map: it can also use, move and sell its own slots (selling them needs a shop in range).
bool is_item_holder(const World& world, Entity hero) {
    return is_item_owner(world, hero) && world.has<components::Position>(hero);
}

void count_down_refund(std::span<ItemSlot> slots) {
    for (ItemSlot& s : slots) {
        if (s.refund_ticks > 0) --s.refund_ticks;
    }
}

void emit(EventBuffer* events, SimEvent::Type type, const World& world, Entity hero, Scalar value, Scalar value2,
          Entity target = {}) {
    if (events == nullptr) return;
    SimEvent ev;
    ev.type = type;
    ev.source = hero;
    ev.target = target;
    if (world.is_alive(hero) && world.has<components::Position>(hero)) {
        ev.position = world.get<components::Position>(hero).value;
    }
    ev.value = value;
    ev.value2 = value2;
    events->emit(ev);
}

ItemResult refuse(EventBuffer* events, const World& world, Entity hero, ItemResult result, std::uint32_t argument) {
    emit(events, SimEvent::Type::ItemFailed, world, hero, static_cast<Scalar>(result), static_cast<Scalar>(argument));
    return result;
}

ItemResult from_cast(CastResult r) {
    switch (r) {
        case CastResult::OutOfRange: return ItemResult::OutOfRange;
        case CastResult::NotVisible: return ItemResult::NotVisible;
        default: return ItemResult::BadTarget;
    }
}

// Keeps `max` (and `current`, by percentage) in step with an item bonus that changed from `applied` to `bonus`.
void rescale_pool(Scalar& current, Scalar& max, Scalar& applied, Scalar bonus) {
    if (bonus == applied) return;
    const Scalar old_max = max;
    const Scalar new_max = std::max(0.0, old_max + (bonus - applied));
    if (old_max > 0.0) current = std::min(new_max, current * new_max / old_max);
    max = new_max;
    applied = bonus;
}

}  // namespace

std::size_t slot_for_item(std::span<const ItemSlot> slots, std::uint32_t item_id, bool stacks) {
    if (stacks) {
        for (std::size_t s = 0; s < slots.size(); ++s) {
            if (slots[s].item == item_id) return s;
        }
    }
    for (std::size_t s = 0; s < slots.size(); ++s) {
        if (slots[s].item == 0) return s;
    }
    return slots.size();
}

std::size_t put_item(const GameData& data, std::span<ItemSlot> to, const ItemSlot& item) {
    const ItemDef* def = data.item(item.item);
    const bool stacks = def != nullptr && def->charges > 0;
    const std::size_t slot = slot_for_item(to, item.item, stacks);
    if (slot == to.size()) return slot;  // no room
    ItemSlot& dest = to[slot];
    if (dest.item == item.item) {  // a consumable joins its stack
        dest.charges += item.charges;
        dest.cooldown_ticks = std::max(dest.cooldown_ticks, item.cooldown_ticks);
        dest.refund_ticks = std::max(dest.refund_ticks, item.refund_ticks);
    } else {
        dest = item;
    }
    return slot;
}

std::uint32_t transfer_items(const GameData& data, std::span<ItemSlot> from, std::span<ItemSlot> to) {
    std::uint32_t moved = 0;
    for (ItemSlot& item : from) {
        if (item.item == 0) continue;
        if (put_item(data, to, item) == to.size()) continue;  // no room: it stays
        item = ItemSlot{};
        ++moved;
    }
    return moved;
}

components::Stash* stash_of(World& world, core::PlayerId player) {
    const Entity wallet = find_wallet(world, player);
    return wallet.is_valid() && world.has<components::Stash>(wallet) ? &world.get<components::Stash>(wallet) : nullptr;
}

const components::Stash* stash_of(const World& world, core::PlayerId player) {
    const Entity wallet = find_wallet(world, player);
    return wallet.is_valid() && world.has<components::Stash>(wallet) ? &world.get<components::Stash>(wallet) : nullptr;
}

bool item_active(const Inventory& inventory, std::uint32_t slot) {
    return slot < kInventorySlots && inventory.slots[slot].item != 0 && inventory.slots[slot].ready_ticks == 0;
}

ItemBonuses item_bonuses(const World& world, const GameData& data, Entity unit) {
    ItemBonuses b;
    if (!world.has<Inventory>(unit)) return b;
    const Inventory& inv = world.get<Inventory>(unit);
    for (std::uint32_t slot = 0; slot < kInventorySlots; ++slot) {
        if (!item_active(inv, slot)) continue;
        const ItemDef* def = data.item(inv.slots[slot].item);
        if (def == nullptr) continue;
        b.damage += def->bonus_damage;
        b.armor += def->bonus_armor;
        b.magic_resist += def->bonus_magic_resist;
        b.health += def->bonus_health;
        b.mana += def->bonus_mana;
        b.health_regen += def->health_regen;
        b.mana_regen += def->mana_regen;
        b.move_speed_pct += def->move_speed_pct;
        b.attack_speed_pct += def->attack_speed_pct;
    }
    return b;
}

std::uint32_t shops_in_range(const World& world, Entity hero) {
    if (!world.is_alive(hero) || !world.has<components::Position>(hero) || !world.has<components::Team>(hero)) return 0;
    const Vec3 at = world.get<components::Position>(hero).value;
    const std::int32_t team = world.get<components::Team>(hero).id;
    std::uint32_t kinds = 0;
    world.each<components::Shop>([&](Entity e, const components::Shop& shop) {
        if (!world.has<components::Position>(e) || (shop.team != -1 && shop.team != team)) return;
        const Vec3 p = world.get<components::Position>(e).value;
        const Scalar dx = p.x - at.x;
        const Scalar dy = p.y - at.y;
        if (dx * dx + dy * dy <= shop.radius * shop.radius) kinds |= shop.kinds;  // on the ground: height ignored
    });
    return kinds;
}

ItemResult can_buy_item(const World& world, const GameData& data, Entity hero, std::uint32_t item_id,
                        std::uint32_t* slot_out) {
    if (!is_item_owner(world, hero)) return ItemResult::NoHero;
    const ItemDef* def = data.item(item_id);
    if (def == nullptr) return ItemResult::UnknownItem;
    const bool at_shop = (shops_in_range(world, hero) & def->shops) != 0;  // never while dead: no Position
    // Away from a shop that sells it (or dead), only what the base shop sells can be bought: into the stash (Dota).
    if (!at_shop && (def->shops & kShopBase) == 0) return ItemResult::NoShop;

    const bool stacks = def->charges > 0;  // a consumable joins the stack it already has
    const core::PlayerId owner = world.get<components::Owner>(hero).player;
    std::uint32_t slot = kItemSlots;
    if (at_shop) {  // inventory first, then the backpack
        slot = static_cast<std::uint32_t>(slot_for_item(world.get<Inventory>(hero).slots, item_id, stacks));
    }
    if (slot == kItemSlots) {  // away from the shop, or the hero's nine slots are full: the stash
        const components::Stash* stash = stash_of(world, owner);
        const std::size_t stash_slot = stash != nullptr ? slot_for_item(stash->slots, item_id, stacks) : components::kStashSlots;
        if (stash_slot == components::kStashSlots) return at_shop ? ItemResult::InventoryFull : ItemResult::StashFull;
        slot = kStashSlotBase + static_cast<std::uint32_t>(stash_slot);
    }
    if (gold_of(world, owner) < def->cost) return ItemResult::NotEnoughGold;
    if (slot_out != nullptr) *slot_out = slot;
    return ItemResult::Ok;
}

namespace {

// The price of what is in a slot: of a consumable, what is left of it.
std::int64_t full_value(const GameData& data, const ItemSlot& s) {
    const ItemDef* def = s.item != 0 ? data.item(s.item) : nullptr;
    if (def == nullptr) return 0;
    const std::int64_t value = def->cost;
    return def->charges > 0 ? value * s.charges / def->charges : value;
}

}  // namespace

std::int64_t net_worth(const World& world, const GameData& data, Entity hero) {
    if (!world.is_alive(hero) || !world.has<components::Owner>(hero)) return 0;
    const core::PlayerId player = world.get<components::Owner>(hero).player;
    std::int64_t total = gold_of(world, player);
    if (world.has<Inventory>(hero)) {
        for (const ItemSlot& s : world.get<Inventory>(hero).slots) total += full_value(data, s);
    }
    if (const components::Stash* stash = stash_of(world, player)) {
        for (const ItemSlot& s : stash->slots) total += full_value(data, s);
    }
    world.each<components::Courier>([&](Entity e, const components::Courier& courier) {
        if (!world.has<components::Owner>(e) || world.get<components::Owner>(e).player != player) return;
        for (const ItemSlot& s : courier.slots) total += full_value(data, s);
    });
    return total;
}

std::int32_t sell_value(const GameData& data, const ItemSlot& s) {
    std::int64_t value = full_value(data, s);
    if (s.refund_ticks == 0) value = value * data.economy().sell_percent / 100;
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(value, 0, 0x7FFFFFFF));
}

std::int32_t sell_value(const World& world, const GameData& data, Entity hero, std::uint32_t slot) {
    if (!world.is_alive(hero) || !world.has<Inventory>(hero)) return 0;
    if (slot < kItemSlots) return sell_value(data, world.get<Inventory>(hero).slots[slot]);
    if (slot >= kStashSlotBase + components::kStashSlots || !world.has<components::Owner>(hero)) return 0;
    const components::Stash* stash = stash_of(world, world.get<components::Owner>(hero).player);
    return stash != nullptr ? sell_value(data, stash->slots[slot - kStashSlotBase]) : 0;
}

ItemResult buy_item(World& world, const GameData& data, Scalar dt, EventBuffer* events, Entity hero,
                    std::uint32_t item_id) {
    std::uint32_t slot = 0;
    const ItemResult result = can_buy_item(world, data, hero, item_id, &slot);
    if (result != ItemResult::Ok) return refuse(events, world, hero, result, item_id);
    const ItemDef* def = data.item(item_id);  // found by can_buy_item; checked again for the compiler's null analysis
    if (def == nullptr) return refuse(events, world, hero, ItemResult::UnknownItem, item_id);
    const core::PlayerId owner = world.get<components::Owner>(hero).player;
    components::Stash* stash = slot >= kStashSlotBase ? stash_of(world, owner) : nullptr;
    if (slot >= kStashSlotBase && stash == nullptr) {
        return refuse(events, world, hero, ItemResult::StashFull, item_id);  // unreachable: can_buy_item found it
    }
    if (!spend_gold(world, owner, def->cost)) {
        return refuse(events, world, hero, ItemResult::NotEnoughGold, item_id);  // unreachable: checked above
    }
    ItemSlot& s = stash != nullptr ? stash->slots[slot - kStashSlotBase] : world.get<Inventory>(hero).slots[slot];
    if (s.item == item_id) {
        s.charges += def->charges;  // stacked consumable
    } else {
        s = ItemSlot{};
        s.item = item_id;
        s.charges = def->charges;
    }
    s.refund_ticks = seconds_to_ticks(data.economy().full_refund_seconds, dt);
    emit(events, SimEvent::Type::ItemBought, world, hero, static_cast<Scalar>(item_id), static_cast<Scalar>(slot));
    return ItemResult::Ok;
}

ItemResult sell_item(World& world, const GameData& data, EventBuffer* events, Entity hero, std::uint32_t slot) {
    if (!is_item_owner(world, hero)) return refuse(events, world, hero, ItemResult::NoHero, slot);
    if (slot >= kStashSlotBase + components::kStashSlots) return refuse(events, world, hero, ItemResult::BadSlot, slot);
    const core::PlayerId owner = world.get<components::Owner>(hero).player;
    ItemSlot* held = nullptr;
    if (slot < kItemSlots) {
        // The hero's own slots: at a shop that serves its team (which needs the hero on the map).
        held = &world.get<Inventory>(hero).slots[slot];
        if (held->item == 0) return refuse(events, world, hero, ItemResult::EmptySlot, slot);
        if (shops_in_range(world, hero) == 0) return refuse(events, world, hero, ItemResult::NoShop, slot);
    } else {
        // The stash: from anywhere, also while dead (Dota).
        components::Stash* stash = stash_of(world, owner);
        held = stash != nullptr ? &stash->slots[slot - kStashSlotBase] : nullptr;
        if (held == nullptr || held->item == 0) return refuse(events, world, hero, ItemResult::EmptySlot, slot);
    }

    const std::uint32_t item_id = held->item;
    const std::int32_t value = sell_value(data, *held);
    *held = ItemSlot{};
    // Back into the wallet; not income, so `earned` (lifetime gold) does not grow.
    const Entity wallet = find_wallet(world, owner);
    if (wallet.is_valid() && value > 0) world.get<components::Wallet>(wallet).gold += value;
    emit(events, SimEvent::Type::ItemSold, world, hero, static_cast<Scalar>(item_id), static_cast<Scalar>(value));
    return ItemResult::Ok;
}

ItemResult move_item(World& world, const GameData& data, Scalar dt, EventBuffer* events, Entity hero,
                     std::uint32_t from, std::uint32_t to) {
    if (!is_item_holder(world, hero)) return refuse(events, world, hero, ItemResult::NoHero, from);
    if (from >= kItemSlots || to >= kItemSlots || from == to) return refuse(events, world, hero, ItemResult::BadSlot, from);
    Inventory& inv = world.get<Inventory>(hero);
    if (inv.slots[from].item == 0 && inv.slots[to].item == 0) {
        return refuse(events, world, hero, ItemResult::EmptySlot, from);
    }
    std::swap(inv.slots[from], inv.slots[to]);
    // Whatever crossed from the backpack into the inventory waits before it works (a longer wait already running
    // is kept); moves within the inventory or into the backpack change nothing else.
    const std::uint32_t wait = seconds_to_ticks(data.economy().backpack_swap_seconds, dt);
    const auto entered = [&](std::uint32_t now_in, std::uint32_t came_from) {
        if (now_in < kInventorySlots && came_from >= kInventorySlots && inv.slots[now_in].item != 0) {
            inv.slots[now_in].ready_ticks = std::max(inv.slots[now_in].ready_ticks, wait);
        }
    };
    entered(to, from);
    entered(from, to);
    return ItemResult::Ok;
}

ItemResult use_item(World& world, const GameData& data, Scalar dt, EventBuffer* events, Entity hero,
                    std::uint32_t slot, Entity target, Vec3 point, const Vision* vision) {
    const auto fail = [&](ItemResult r) { return refuse(events, world, hero, r, slot); };
    if (!is_item_holder(world, hero)) return fail(ItemResult::NoHero);
    if (slot >= kItemSlots) return fail(ItemResult::BadSlot);
    if (slot >= kInventorySlots) return fail(ItemResult::InBackpack);
    const ItemSlot held = world.get<Inventory>(hero).slots[slot];
    if (held.item == 0) return fail(ItemResult::EmptySlot);
    const ItemDef* def = data.item(held.item);
    if (def == nullptr) return fail(ItemResult::UnknownItem);
    if (held.ready_ticks > 0) return fail(ItemResult::NotReady);
    const AbilityDef* ability = def->ability != 0 ? data.ability(def->ability) : nullptr;
    if (ability == nullptr) return fail(ItemResult::NotUsable);
    const components::Stats stats = get_stats(world, hero);
    if ((stats.state_flags & kStateStunned) != 0) return fail(ItemResult::Disabled);
    AbilityNumbers numbers = ability_numbers(*ability, 1, stats);
    if ((cheat_flags(world, hero) & components::kCheatFreeSpells) != 0) {
        numbers.mana_cost = 0.0;  // free spells: nothing to pay, no cooldown to start or wait for
        numbers.cooldown_seconds = 0.0;
    } else if (held.cooldown_ticks > 0) {
        return fail(ItemResult::OnCooldown);
    }
    if (numbers.mana_cost > 0.0 &&
        (!world.has<components::Mana>(hero) || world.get<components::Mana>(hero).current < numbers.mana_cost)) {
        return fail(ItemResult::NotEnoughMana);
    }
    AbilityAim aim;
    const CastResult aimed = resolve_ability_aim(world, *ability, hero, target, point, vision, aim);
    if (aimed != CastResult::Ok) return fail(from_cast(aimed));

    // Used: pay, start the cooldown, spend a charge (the last one empties the slot), then the effects.
    if (numbers.mana_cost > 0.0) world.get<components::Mana>(hero).current -= numbers.mana_cost;
    ItemSlot& s = world.get<Inventory>(hero).slots[slot];
    s.cooldown_ticks = seconds_to_ticks(numbers.cooldown_seconds, dt);
    if (def->charges > 0) {
        if (s.charges <= 1) {
            s = ItemSlot{};
        } else {
            --s.charges;
        }
    }
    const std::uint32_t item_id = held.item;
    apply_ability_effects(world, data, dt, events, hero, *ability, numbers, aim);

    if (events != nullptr) {
        SimEvent ev;
        ev.type = SimEvent::Type::ItemUsed;
        ev.source = hero;
        ev.target = aimed_entity(*ability, target);
        ev.position = aim.center;
        ev.value = static_cast<Scalar>(item_id);
        ev.value2 = static_cast<Scalar>(slot);
        events->emit(ev);
    }
    return ItemResult::Ok;
}

namespace systems {

void item_system(World& world, const GameData& data, Scalar dt) {
    // Collected first: a unit may get a Mana pool below, and pools must not change while one is iterated.
    std::vector<Entity> holders;
    world.each<Inventory>([&holders](Entity e, const Inventory&) { holders.push_back(e); });
    for (const Entity e : holders) {
        // At its base shop a hero takes what waits in its stash, as far as its slots have room (Dota).
        if (world.has<components::Owner>(e) && (shops_in_range(world, e) & kShopBase) != 0) {
            components::Stash* stash = stash_of(world, world.get<components::Owner>(e).player);
            if (stash != nullptr) (void)transfer_items(data, stash->slots, world.get<Inventory>(e).slots);
        }
        for (ItemSlot& s : world.get<Inventory>(e).slots) {
            if (s.cooldown_ticks > 0) --s.cooldown_ticks;
            if (s.ready_ticks > 0) --s.ready_ticks;
        }
        count_down_refund(world.get<Inventory>(e).slots);
        const ItemBonuses bonus = item_bonuses(world, data, e);
        if (world.has<components::Health>(e)) {
            components::Health& h = world.get<components::Health>(e);
            rescale_pool(h.current, h.max, world.get<Inventory>(e).applied_health, bonus.health);
            if (bonus.health_regen > 0.0 && h.current > 0.0) h.current = std::min(h.max, h.current + bonus.health_regen * dt);
        }
        if (bonus.mana != world.get<Inventory>(e).applied_mana && !world.has<components::Mana>(e)) {
            world.emplace<components::Mana>(e, components::Mana{0.0, 0.0, 0.0});  // a unit without mana buys mana
        }
        if (world.has<components::Mana>(e)) {
            components::Mana& m = world.get<components::Mana>(e);
            rescale_pool(m.current, m.max, world.get<Inventory>(e).applied_mana, bonus.mana);
            if (bonus.mana_regen > 0.0) m.current = std::min(m.max, m.current + bonus.mana_regen * dt);
        }
    }
    // The refund window of a purchase keeps running wherever the item waits (stash, courier): Dota's.
    world.each<components::Stash>([](Entity, components::Stash& stash) { count_down_refund(stash.slots); });
    world.each<components::Courier>([](Entity, components::Courier& courier) { count_down_refund(courier.slots); });
}

}  // namespace systems

}  // namespace thalassa::sim
