#pragma once

#include <cstdint>
#include <vector>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"

// Read-only views of a player's state for HUDs and scoreboards (economy step E4).
//
// Everything here is computed from the world on demand and is NOT state: it never feeds back into the simulation.
// Clients run the same deterministic world as the server, so a client can build these from its own predicted
// world (instant feedback for the local player) or its confirmed world (exactly what the server has finalized).
// Note for competitive play: in lockstep every client holds the full world, so enemy gold/XP is technically
// readable; a fog-of-war / interest-management layer would be needed to hide it.
namespace thalassa::sim {

struct AbilityStatus {
    std::uint32_t ability_id = 0;  // 0 = empty slot
    std::uint32_t level = 0;       // learned level (0 = not learned)
    std::uint32_t max_level = 0;
    core::Scalar cooldown_remaining_seconds = 0.0;
    core::Scalar cooldown_seconds = 0.0;  // the whole cooldown at the learned level (a HUD's sweep: remaining / this)
    core::Scalar mana_cost = 0.0;  // at the learned level (level 1 numbers when not learned)
    std::uint32_t target = 0;      // AbilityTarget: how a HUD button aims it (None: casts at once)
    bool learnable = false;        // a skill point could be spent on it right now
    bool castable = false;         // learned, off cooldown, enough mana, not stunned / silenced
};

struct ItemStatus {
    std::uint32_t item_id = 0;  // 0 = empty slot
    std::uint32_t charges = 0;  // consumables: uses left
    core::Scalar cooldown_remaining_seconds = 0.0;
    core::Scalar cooldown_seconds = 0.0;         // the active's whole cooldown (0 for a passive item)
    core::Scalar ready_remaining_seconds = 0.0;  // backpack -> inventory delay left
    core::Scalar ready_seconds = 0.0;            // the whole backpack -> inventory delay (EconomyRules)
    std::int32_t sell_value = 0;                 // gold a sale would pay now (hero slots: at a shop; stash: anywhere)
    std::uint32_t target = 0;  // AbilityTarget of the item's active (None for a passive item)
    bool has_active = false;   // the item has an active (an AbilityDef): a HUD button can use it
    bool active = false;  // in the inventory and ready: gives its bonuses
    bool usable = false;  // has an active and could be used now (ready, off cooldown, enough mana, not stunned)
};

// A spellbook hero's book (spellbook.hpp, docs/arcanist_abilities.md), for a HUD's book panel.
struct SpellbookStatus {
    bool valid = false;           // a spellbook hero: the fields below mean something
    bool can_change_now = false;  // in its base or dead: a new loadout applies at once (else it is queued)
    std::uint32_t loadout = 0;    // packed (pack_loadout): the book index of each slot's spell
    std::uint32_t pending = components::kNoPendingLoadout;  // a queued loadout waiting for the base (packed)
    std::uint32_t spells[components::kSpellbookSize] = {};  // AbilityDef ids by book index (0 = empty entry)
    std::uint32_t fits_slots[components::kSpellbookSize] = {};  // per spell: bit s set = it fits slot s
    core::Scalar cooldown_remaining_seconds[components::kSpellbookSize] = {};  // a slotted spell: its slot's
};

// One unit's panel, as Dota's HUD shows the selected unit: pools, regeneration, the derived stats, abilities and
// items. Works for every unit (a creep has no abilities / items, only a hero has a level). Built on demand, not state.
struct UnitStatus {
    bool valid = false;  // false: dead / unknown entity (a dead hero / courier waiting to respawn is valid, `dead` set)
    bool dead = false;   // a hero / courier off the map until it respawns (respawn.hpp): nothing is castable or usable
    core::Scalar respawn_seconds = 0.0;  // while dead: seconds until it respawns
    core::Scalar health = 0.0;
    core::Scalar max_health = 0.0;
    core::Scalar health_regen = 0.0;  // per second (items)
    core::Scalar mana = 0.0;
    core::Scalar max_mana = 0.0;      // 0: no mana pool
    core::Scalar mana_regen = 0.0;    // per second (base + items)
    // Derived stats (modifiers and items applied; components::Stats).
    core::Scalar attack_damage = 0.0;
    core::Scalar armor = 0.0;
    core::Scalar magic_resist = 0.0;  // fraction
    core::Scalar speed_scale = 1.0;   // move speed multiplier from slows / hastes / items (0 when stunned / rooted)
    core::Scalar move_speed = 0.0;    // meters per second: the UnitDef's speed x speed_scale (0 without a UnitDef)
    // Heroes (components::Experience); level 0 for other units.
    std::int32_t level = 0;
    std::int32_t xp = 0;
    std::int32_t xp_level_start = 0;  // total XP at which the current level began
    std::int32_t xp_next_level = 0;   // total XP needed for the next level (0 at max level)
    std::int32_t skill_points = 0;
    std::uint32_t cheats = 0;    // components::kCheat* bits (sandbox / admin), shown so a panel can say so
    bool has_abilities = false;  // components::Abilities: the slots below mean something
    bool has_inventory = false;  // components::Inventory, or a courier's slots (items_carried_only)
    bool items_carried_only = false;  // a courier: items[0..5] are what it carries; never used, no bonuses
    AbilityStatus abilities[components::kMaxAbilitySlots];
    SpellbookStatus spellbook;
    ItemStatus items[components::kItemSlots];  // 0-5 inventory, 6-8 backpack (items.hpp)
};

struct PlayerStatus {
    core::PlayerId player{};
    std::int32_t team = -1;
    bool has_wallet = false;
    std::int32_t gold = 0;
    std::uint32_t gold_earned = 0;
    // Scoreboard counters (from the wallet, see components::Wallet).
    std::uint32_t hero_kills = 0;
    std::uint32_t deaths = 0;
    std::uint32_t last_hits = 0;
    std::uint32_t denies = 0;
    core::ecs::Entity hero{};  // the player's hero entity (invalid if none; still valid while it waits to respawn)
    bool hero_dead = false;              // the hero is dead and off the map (respawn.hpp)
    core::Scalar respawn_seconds = 0.0;  // while dead: seconds until the hero respawns
    std::int32_t buyback_cost = 0;                // gold the hero's buyback costs now (respawn.hpp)
    core::Scalar buyback_cooldown_seconds = 0.0;  // until it may buy back again
    bool can_buy_back = false;                    // dead, off cooldown and enough gold
    std::int32_t level = 0;
    std::int32_t xp = 0;
    std::int32_t xp_level_start = 0;  // total XP at which the current level began
    std::int32_t xp_next_level = 0;   // total XP needed for the next level (0 at max level)
    std::int32_t skill_points = 0;
    core::Scalar health = 0.0;
    core::Scalar max_health = 0.0;
    core::Scalar mana = 0.0;
    core::Scalar max_mana = 0.0;
    AbilityStatus abilities[components::kMaxAbilitySlots];
    SpellbookStatus spellbook;
    ItemStatus items[components::kItemSlots];  // 0-5 inventory, 6-8 backpack (items.hpp)
    std::uint32_t shops_in_range = 0;         // kShop* bits of the shops the hero can trade with where it stands
    // The stash and the courier (items.hpp, courier.hpp): only item_id, charges and sell_value are set in these slots
    // (the stash sells from anywhere, Command::sell_item with slot kStashSlotBase + i).
    ItemStatus stash[components::kStashSlots];
    core::ecs::Entity courier{};               // the player's courier (invalid if none; valid while it is dead)
    std::uint32_t courier_state = 0;           // components::Courier::kIdle / kToStash / kToHero / kReturning
    bool courier_dead = false;
    core::Scalar courier_respawn_seconds = 0.0;  // while dead: seconds until it respawns
    ItemStatus courier_items[components::kCourierSlots];
};

// The first hero (an entity with Experience) owned by `player`; invalid if none.
[[nodiscard]] core::ecs::Entity hero_of(const core::ecs::World& world, core::PlayerId player);
// The first courier (components::Courier) owned by `player`; invalid if none.
[[nodiscard]] core::ecs::Entity courier_of(const core::ecs::World& world, core::PlayerId player);

// Would learn_ability() succeed for `slot` right now? (Same rules, no side effects.)
[[nodiscard]] bool can_learn_ability(const core::ecs::World& world, const GameData& data, core::ecs::Entity hero,
                                     std::uint32_t slot);

// One unit's panel (see UnitStatus); `valid` false for a dead / unknown entity.
[[nodiscard]] UnitStatus unit_status(const core::ecs::World& world, const GameData& data, core::ecs::Entity unit,
                                     core::Scalar tick_duration_seconds);

// One player's status (the hero's numbers come from unit_status). A player without a wallet or hero gets the default (zeros) with `player` set.
[[nodiscard]] PlayerStatus player_status(const core::ecs::World& world, const GameData& data, core::PlayerId player,
                                         core::Scalar tick_duration_seconds);

// Every wallet owner, ordered by player id: a scoreboard.
[[nodiscard]] std::vector<PlayerStatus> all_player_status(const core::ecs::World& world, const GameData& data,
                                                          core::Scalar tick_duration_seconds);

}  // namespace thalassa::sim
