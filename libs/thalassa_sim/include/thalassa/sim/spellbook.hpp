#pragma once

#include <cstdint>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/events.hpp"
#include "thalassa/sim/game_data.hpp"

// Spellbooks (docs/arcanist_abilities.md; the Moba rule set): a hero with more spells than ability slots.
//
// The UnitDef lists the book (UnitDef::spellbook, up to kSpellbookSize spells) and the starting loadout (its
// `abilities`). The loadout says which book spell sits in each of the four slots; the Abilities component always holds
// the slotted spells, so casting, learning, the HUD and every other system see an ordinary hero.
//   - Levels belong to the slots: a skill point raises the slot, whichever spell it holds, so a swap never wastes one.
//     A spell fits a slot whose starting spell is learned by the same rules (same_level_rules: basics in Q / W / E,
//     ultimates in R).
//   - Cooldowns belong to the spells: a spell taken out of its slot keeps its cooldown in components::Spellbook, which
//     keeps counting down, and brings what is left back into whichever slot it goes to.
//   - Where: a hero changes its loadout in its base (in range of a base shop of its team, where it buys) or while dead.
//     A loadout chosen elsewhere is queued (Spellbook::pending) and applied the moment the hero gets there; choosing
//     the current loadout cancels a queued one. A swap that changes the spell of a slot in its cast point interrupts
//     that cast.
// One command, Command::SetLoadout, sets all four slots at once: a single swap and a whole saved set cost the same.
namespace thalassa::sim {

enum class LoadoutResult : std::uint8_t {
    Ok = 0,
    NoHero,     // dead / unknown entity, or not a spellbook hero
    BadSpell,   // a book index past the book or at an empty entry
    Duplicate,  // one spell in two slots
    WrongSlot,  // a spell in a slot it does not fit (an ultimate in a basic slot, a basic in the ultimate's)
};

// A loadout: per slot the book index of its spell, four bits each, slot 0 in the lowest bits. 16 bits in all, so a
// packed loadout is exact in any event value (the plugin carries them as float).
inline constexpr std::uint32_t kLoadoutBitsPerSlot = 4;
inline constexpr std::uint32_t kLoadoutSlotMask = (1u << kLoadoutBitsPerSlot) - 1;
static_assert(components::kSpellbookSize <= kLoadoutSlotMask + 1, "a book index must fit its bits");
static_assert(components::kMaxAbilitySlots * kLoadoutBitsPerSlot <= 24, "a packed loadout must be exact in a float");

[[nodiscard]] constexpr std::uint32_t pack_loadout(std::uint32_t slot0, std::uint32_t slot1, std::uint32_t slot2,
                                                   std::uint32_t slot3) noexcept {
    return (slot0 & kLoadoutSlotMask) | (slot1 & kLoadoutSlotMask) << kLoadoutBitsPerSlot |
           (slot2 & kLoadoutSlotMask) << (2 * kLoadoutBitsPerSlot) | (slot3 & kLoadoutSlotMask) << (3 * kLoadoutBitsPerSlot);
}
[[nodiscard]] constexpr std::uint32_t loadout_book_index(std::uint32_t packed, std::uint32_t slot) noexcept {
    return (packed >> (kLoadoutBitsPerSlot * slot)) & kLoadoutSlotMask;
}
// A well-formed packed loadout: no bits past the four slots, every index within a book (kSpellbookSize). Whether the
// spells exist and fit is check_loadout's question. What the protocol and the server check.
[[nodiscard]] constexpr bool loadout_in_range(std::uint32_t packed) noexcept {
    if ((packed >> (components::kMaxAbilitySlots * kLoadoutBitsPerSlot)) != 0) return false;
    for (std::uint32_t slot = 0; slot < components::kMaxAbilitySlots; ++slot) {
        if (loadout_book_index(packed, slot) >= components::kSpellbookSize) return false;
    }
    return true;
}

// Whether `def` has a book (any spellbook entry).
[[nodiscard]] bool has_spellbook(const UnitDef& def) noexcept;
// The book index of `ability` in `def`'s book; kSpellbookSize when it is not in it.
[[nodiscard]] std::uint32_t spellbook_index(const UnitDef& def, std::uint32_t ability) noexcept;
// `def`'s starting loadout (its `abilities` as book indices); only meaningful when has_spellbook(def).
[[nodiscard]] std::uint32_t starting_loadout(const UnitDef& def) noexcept;

// The UnitDef of a spellbook hero (alive entity with Spellbook, Abilities and UnitInfo); null otherwise.
[[nodiscard]] const UnitDef* spellbook_def(const core::ecs::World& world, const GameData& data, core::ecs::Entity hero);
// The hero's loadout now (packed); kNoPendingLoadout when it is not a spellbook hero.
[[nodiscard]] std::uint32_t current_loadout(const core::ecs::World& world, const GameData& data, core::ecs::Entity hero);
// Whether `hero` may change its slots right now: dead, or in range of a base shop of its team.
[[nodiscard]] bool can_change_loadout_now(const core::ecs::World& world, core::ecs::Entity hero);
// Would `packed` be a valid loadout for `hero`? (The rules of set_loadout, no side effects.)
[[nodiscard]] LoadoutResult check_loadout(const core::ecs::World& world, const GameData& data, core::ecs::Entity hero,
                                          std::uint32_t packed);

// Command::SetLoadout. Refused (LoadoutFailed, nothing changes) unless check_loadout passes. Then: applied now when
// can_change_loadout_now (LoadoutChanged; a queued loadout is dropped), else queued (LoadoutQueued); the current
// loadout cancels a queued one without an event.
LoadoutResult set_loadout(core::ecs::World& world, const GameData& data, EventBuffer* events, core::ecs::Entity hero,
                          std::uint32_t packed);

namespace systems {
// Once per tick (Moba rule set, before ability_system): applies the queued loadouts of the heroes that are now in their
// base or dead, then counts the book's cooldowns down (like ability_system counts the slots'). Heroes in entity order.
void spellbook_system(core::ecs::World& world, const GameData& data, EventBuffer* events);
}  // namespace systems

}  // namespace thalassa::sim
