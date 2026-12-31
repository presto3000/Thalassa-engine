#include "thalassa/sim/player_view.hpp"

#include <algorithm>
#include <iterator>

#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/cheats.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/fountain.hpp"
#include "thalassa/sim/respawn.hpp"
#include "thalassa/sim/spellbook.hpp"
#include "thalassa/sim/stats.hpp"

namespace thalassa::sim {

using core::ecs::Entity;
using core::ecs::World;

Entity hero_of(const World& world, core::PlayerId player) {
    Entity found{};
    world.each<components::Experience>([&](Entity e, const components::Experience&) {
        if (found.is_valid()) return;
        if (world.has<components::Owner>(e) && world.get<components::Owner>(e).player == player) found = e;
    });
    return found;
}

Entity courier_of(const World& world, core::PlayerId player) {
    Entity found{};
    world.each<components::Courier>([&](Entity e, const components::Courier&) {
        if (found.is_valid()) return;
        if (world.has<components::Owner>(e) && world.get<components::Owner>(e).player == player) found = e;
    });
    return found;
}

namespace {
// A carried item's slot as a status: what it is, its charges and what selling it pays (stash and courier items do
// nothing while carried).
void fill_carried(const GameData& data, const components::ItemSlot* slots, std::uint32_t count, ItemStatus* out) {
    for (std::uint32_t i = 0; i < count; ++i) {
        out[i].item_id = slots[i].item;
        out[i].charges = slots[i].charges;
        out[i].sell_value = sell_value(data, slots[i]);
    }
}
}  // namespace

bool can_learn_ability(const World& world, const GameData& data, Entity hero, std::uint32_t slot) {
    if (!world.is_alive(hero) || !world.has<components::Abilities>(hero) || !world.has<components::Experience>(hero)) {
        return false;
    }
    if (slot >= components::kMaxAbilitySlots) return false;
    const components::Abilities& slots = world.get<components::Abilities>(hero);
    const components::Experience& xp = world.get<components::Experience>(hero);
    const AbilityDef* def = slots.id[slot] != 0 ? data.ability(slots.id[slot]) : nullptr;
    if (def == nullptr || slots.level[slot] >= def->max_level || xp.skill_points <= 0) return false;
    return static_cast<std::uint64_t>(xp.level) >= required_hero_level(*def, slots.level[slot] + 1);
}

UnitStatus unit_status(const World& world, const GameData& data, Entity unit, core::Scalar dt) {
    UnitStatus s;
    if (!world.is_alive(unit)) return s;
    s.valid = true;
    s.dead = is_awaiting_respawn(world, unit);
    s.respawn_seconds = respawn_seconds_left(world, unit, dt);
    if (world.has<components::Health>(unit)) {
        s.health = world.get<components::Health>(unit).current;
        s.max_health = world.get<components::Health>(unit).max;
    }
    const ItemBonuses bonuses = item_bonuses(world, data, unit);
    s.health_regen = bonuses.health_regen;
    const bool restored = at_fountain(world, data, unit);
    if (restored) s.health_regen += s.max_health * data.economy().fountain_health_regen_pct;
    if (world.has<components::Mana>(unit)) {
        const components::Mana& mana = world.get<components::Mana>(unit);
        s.mana = mana.current;
        s.max_mana = mana.max;
        s.mana_regen = mana.regen_per_second + bonuses.mana_regen;
        if (restored) s.mana_regen += mana.max * data.economy().fountain_mana_regen_pct;
    }

    // Derived stats as of the last stats pass; derived now with the match's data for a unit spawned since.
    const components::Stats stats =
        world.has<components::Stats>(unit) ? world.get<components::Stats>(unit) : derive_stats(world, unit, &data);
    s.attack_damage = stats.attack_damage;
    s.armor = stats.armor;
    s.magic_resist = stats.magic_resist;
    s.speed_scale = stats.speed_scale;
    if (world.has<components::UnitInfo>(unit)) {
        if (const UnitDef* def = data.unit(world.get<components::UnitInfo>(unit).def_id)) {
            s.move_speed = def->move_speed * stats.speed_scale;
        }
    }

    if (world.has<components::Experience>(unit)) {
        const components::Experience& xp = world.get<components::Experience>(unit);
        const auto& table = data.economy().level_xp;
        s.level = xp.level;
        s.xp = xp.xp;
        s.skill_points = xp.skill_points;
        s.xp_level_start = xp.level >= 2 ? table[static_cast<std::size_t>(xp.level - 2)] : 0;
        s.xp_next_level =
            static_cast<std::size_t>(xp.level - 1) < table.size() ? table[static_cast<std::size_t>(xp.level - 1)] : 0;
    }

    s.cheats = cheat_flags(world, unit);
    const bool free_spells = (s.cheats & components::kCheatFreeSpells) != 0;  // castable whatever mana / cooldowns say

    if (world.has<components::Abilities>(unit)) {
        s.has_abilities = true;
        const components::Abilities& slots = world.get<components::Abilities>(unit);
        const std::uint32_t disabled = stats.state_flags & (kStateStunned | kStateSilenced);
        for (std::uint32_t i = 0; i < components::kMaxAbilitySlots; ++i) {
            AbilityStatus& a = s.abilities[i];
            a.ability_id = slots.id[i];
            const AbilityDef* def = a.ability_id != 0 ? data.ability(a.ability_id) : nullptr;
            if (def == nullptr) continue;
            a.level = slots.level[i];
            a.max_level = def->max_level;
            a.target = def->target;
            a.cooldown_remaining_seconds = static_cast<core::Scalar>(slots.cooldown_ticks[i]) * dt;
            const AbilityNumbers numbers = ability_numbers(*def, a.level > 0 ? a.level : 1, stats);
            a.mana_cost = numbers.mana_cost;
            a.cooldown_seconds = numbers.cooldown_seconds;
            a.learnable = can_learn_ability(world, data, unit, i);
            a.castable = a.level > 0 && (free_spells || (slots.cooldown_ticks[i] == 0 && s.mana >= a.mana_cost)) &&
                         disabled == 0 && !s.dead;
        }
    }

    if (const UnitDef* book_def = spellbook_def(world, data, unit); book_def != nullptr) {
        SpellbookStatus& b = s.spellbook;
        const components::Abilities& slots = world.get<components::Abilities>(unit);
        const components::Spellbook& book = world.get<components::Spellbook>(unit);
        b.valid = true;
        b.can_change_now = can_change_loadout_now(world, unit);
        b.loadout = current_loadout(world, data, unit);
        b.pending = book.pending;
        for (std::uint32_t i = 0; i < components::kSpellbookSize; ++i) {
            b.spells[i] = book_def->spellbook[i];
            const AbilityDef* spell = b.spells[i] != 0 ? data.ability(b.spells[i]) : nullptr;
            if (spell == nullptr) continue;
            std::uint32_t ticks = book.cooldown_ticks[i];
            for (std::uint32_t slot = 0; slot < components::kMaxAbilitySlots; ++slot) {
                const AbilityDef* start = data.ability(book_def->abilities[slot]);
                if (start != nullptr && same_level_rules(*spell, *start)) b.fits_slots[i] |= 1u << slot;
                if (slots.id[slot] == b.spells[i]) ticks = slots.cooldown_ticks[slot];  // slotted: the slot's is live
            }
            b.cooldown_remaining_seconds[i] = static_cast<core::Scalar>(ticks) * dt;
        }
    }

    if (world.has<components::Courier>(unit)) {  // carried items only: shown, never active or usable
        s.has_inventory = true;
        s.items_carried_only = true;
        fill_carried(data, world.get<components::Courier>(unit).slots, components::kCourierSlots, s.items);
    }
    if (world.has<components::Inventory>(unit)) {
        s.has_inventory = true;
        const components::Inventory& inv = world.get<components::Inventory>(unit);
        const bool stunned = (stats.state_flags & kStateStunned) != 0;  // Dota: items work while silenced
        for (std::uint32_t i = 0; i < components::kItemSlots; ++i) {
            const components::ItemSlot& slot = inv.slots[i];
            ItemStatus& item = s.items[i];
            item.item_id = slot.item;
            const ItemDef* def = slot.item != 0 ? data.item(slot.item) : nullptr;
            if (def == nullptr) continue;
            item.charges = slot.charges;
            item.cooldown_remaining_seconds = static_cast<core::Scalar>(slot.cooldown_ticks) * dt;
            item.ready_remaining_seconds = static_cast<core::Scalar>(slot.ready_ticks) * dt;
            item.ready_seconds = data.economy().backpack_swap_seconds;
            item.sell_value = sell_value(world, data, unit, i);
            item.active = item_active(inv, i);
            const AbilityDef* ability = def->ability != 0 ? data.ability(def->ability) : nullptr;
            item.has_active = ability != nullptr;
            item.target = ability != nullptr ? ability->target : static_cast<std::uint32_t>(AbilityTarget::None);
            const AbilityNumbers numbers = ability != nullptr ? ability_numbers(*ability, 1, stats) : AbilityNumbers{};
            item.cooldown_seconds = numbers.cooldown_seconds;
            item.usable = item.active && ability != nullptr && !stunned && !s.dead &&
                          (free_spells || (slot.cooldown_ticks == 0 && s.mana >= numbers.mana_cost));
        }
    }
    return s;
}

PlayerStatus player_status(const World& world, const GameData& data, core::PlayerId player, core::Scalar dt) {
    PlayerStatus s;
    s.player = player;
    const Entity wallet = find_wallet(world, player);
    if (wallet.is_valid()) {
        const components::Wallet& w = world.get<components::Wallet>(wallet);
        s.has_wallet = true;
        s.team = w.team;
        s.gold = w.gold;
        s.gold_earned = w.earned;
        s.hero_kills = w.hero_kills;
        s.deaths = w.deaths;
        s.last_hits = w.last_hits;
        s.denies = w.denies;
    }

    if (const components::Stash* stash = stash_of(world, player)) {
        fill_carried(data, stash->slots, components::kStashSlots, s.stash);
    }
    s.courier = courier_of(world, player);
    if (s.courier.is_valid()) {
        const components::Courier& courier = world.get<components::Courier>(s.courier);
        s.courier_state = courier.state;
        s.courier_dead = courier.dead != 0;
        s.courier_respawn_seconds = respawn_seconds_left(world, s.courier, dt);
        fill_carried(data, courier.slots, components::kCourierSlots, s.courier_items);
    }

    const Entity hero = hero_of(world, player);
    if (!hero.is_valid()) return s;
    s.hero = hero;
    if (world.has<components::Team>(hero)) s.team = world.get<components::Team>(hero).id;
    const UnitStatus unit = unit_status(world, data, hero, dt);
    s.hero_dead = unit.dead;
    s.respawn_seconds = unit.respawn_seconds;
    s.buyback_cost = buyback_cost(world, data, hero);
    s.buyback_cooldown_seconds = buyback_cooldown_left(world, hero, dt);
    s.can_buy_back = can_buy_back(world, data, hero) == BuybackResult::Ok;
    s.health = unit.health;
    s.max_health = unit.max_health;
    s.mana = unit.mana;
    s.max_mana = unit.max_mana;
    s.level = unit.level;
    s.xp = unit.xp;
    s.xp_level_start = unit.xp_level_start;
    s.xp_next_level = unit.xp_next_level;
    s.skill_points = unit.skill_points;
    std::copy(std::begin(unit.abilities), std::end(unit.abilities), std::begin(s.abilities));
    s.spellbook = unit.spellbook;
    std::copy(std::begin(unit.items), std::end(unit.items), std::begin(s.items));
    s.shops_in_range = shops_in_range(world, hero);
    return s;
}

std::vector<PlayerStatus> all_player_status(const World& world, const GameData& data, core::Scalar dt) {
    std::vector<core::PlayerId> players;
    world.each<components::Wallet>([&](Entity, const components::Wallet& w) { players.push_back(core::PlayerId{w.player}); });
    std::sort(players.begin(), players.end(),
              [](core::PlayerId a, core::PlayerId b) { return a.value() < b.value(); });
    std::vector<PlayerStatus> out;
    out.reserve(players.size());
    for (const core::PlayerId p : players) out.push_back(player_status(world, data, p, dt));
    return out;
}

}  // namespace thalassa::sim
