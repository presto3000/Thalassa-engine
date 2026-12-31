#include "thalassa/sim/spellbook.hpp"

#include <algorithm>
#include <iterator>
#include <vector>

#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/respawn.hpp"

namespace thalassa::sim {

using core::ecs::Entity;
using core::ecs::World;

namespace {

void emit(EventBuffer* events, SimEvent::Type type, Entity hero, std::uint32_t value, std::uint32_t value2 = 0) {
    if (events == nullptr) return;
    SimEvent ev;
    ev.type = type;
    ev.source = hero;
    ev.value = static_cast<core::Scalar>(value);
    ev.value2 = static_cast<core::Scalar>(value2);
    events->emit(ev);
}

// Puts `packed` (checked) into the slots: the outgoing spells' cooldowns go into the book, the incoming ones' come out.
// A cast point on a slot whose spell changes is interrupted first (it would otherwise cast the new spell).
void apply_loadout(World& world, const UnitDef& def, EventBuffer* events, Entity hero, std::uint32_t packed) {
    const auto incoming = [&](std::uint32_t slot) { return def.spellbook[loadout_book_index(packed, slot)]; };
    if (world.has<components::Casting>(hero)) {
        const std::uint32_t casting_slot = world.get<components::Casting>(hero).slot;
        if (casting_slot < components::kMaxAbilitySlots &&
            incoming(casting_slot) != world.get<components::Abilities>(hero).id[casting_slot]) {
            (void)interrupt_cast(world, events, hero);
        }
    }
    components::Abilities& slots = world.get<components::Abilities>(hero);
    components::Spellbook& book = world.get<components::Spellbook>(hero);
    // All out first, then all in: a spell may move from one slot to another.
    for (std::uint32_t slot = 0; slot < components::kMaxAbilitySlots; ++slot) {
        const std::uint32_t index = spellbook_index(def, slots.id[slot]);
        if (index < components::kSpellbookSize) book.cooldown_ticks[index] = slots.cooldown_ticks[slot];
    }
    for (std::uint32_t slot = 0; slot < components::kMaxAbilitySlots; ++slot) {
        const std::uint32_t index = loadout_book_index(packed, slot);
        slots.id[slot] = def.spellbook[index];
        slots.cooldown_ticks[slot] = book.cooldown_ticks[index];
    }
    book.pending = components::kNoPendingLoadout;
    emit(events, SimEvent::Type::LoadoutChanged, hero, packed);
}

}  // namespace

bool has_spellbook(const UnitDef& def) noexcept {
    return std::any_of(std::begin(def.spellbook), std::end(def.spellbook), [](std::uint32_t spell) { return spell != 0; });
}

std::uint32_t spellbook_index(const UnitDef& def, std::uint32_t ability) noexcept {
    if (ability == 0) return components::kSpellbookSize;
    const auto* const it = std::find(std::begin(def.spellbook), std::end(def.spellbook), ability);
    return static_cast<std::uint32_t>(it - std::begin(def.spellbook));
}

std::uint32_t starting_loadout(const UnitDef& def) noexcept {
    return pack_loadout(spellbook_index(def, def.abilities[0]), spellbook_index(def, def.abilities[1]),
                        spellbook_index(def, def.abilities[2]), spellbook_index(def, def.abilities[3]));
}

const UnitDef* spellbook_def(const World& world, const GameData& data, Entity hero) {
    if (!world.is_alive(hero) || !world.has<components::Spellbook>(hero) || !world.has<components::Abilities>(hero) ||
        !world.has<components::UnitInfo>(hero)) {
        return nullptr;
    }
    const UnitDef* def = data.unit(world.get<components::UnitInfo>(hero).def_id);
    return def != nullptr && has_spellbook(*def) ? def : nullptr;
}

std::uint32_t current_loadout(const World& world, const GameData& data, Entity hero) {
    const UnitDef* def = spellbook_def(world, data, hero);
    if (def == nullptr) return components::kNoPendingLoadout;
    const components::Abilities& slots = world.get<components::Abilities>(hero);
    return pack_loadout(spellbook_index(*def, slots.id[0]), spellbook_index(*def, slots.id[1]),
                        spellbook_index(*def, slots.id[2]), spellbook_index(*def, slots.id[3]));
}

bool can_change_loadout_now(const World& world, Entity hero) {
    return is_dead_hero(world, hero) || (shops_in_range(world, hero) & kShopBase) != 0;
}

LoadoutResult check_loadout(const World& world, const GameData& data, Entity hero, std::uint32_t packed) {
    const UnitDef* def = spellbook_def(world, data, hero);
    if (def == nullptr) return LoadoutResult::NoHero;
    if (!loadout_in_range(packed)) return LoadoutResult::BadSpell;
    std::uint32_t used[components::kMaxAbilitySlots] = {};
    for (std::uint32_t slot = 0; slot < components::kMaxAbilitySlots; ++slot) {
        const std::uint32_t index = loadout_book_index(packed, slot);
        if (def->spellbook[index] == 0) return LoadoutResult::BadSpell;
        if (std::find(used, used + slot, index) != used + slot) return LoadoutResult::Duplicate;
        used[slot] = index;
    }
    for (std::uint32_t slot = 0; slot < components::kMaxAbilitySlots; ++slot) {
        const AbilityDef* spell = data.ability(def->spellbook[used[slot]]);
        const AbilityDef* start = data.ability(def->abilities[slot]);  // GameData::create checked both exist
        if (spell == nullptr || start == nullptr || !same_level_rules(*spell, *start)) return LoadoutResult::WrongSlot;
    }
    return LoadoutResult::Ok;
}

LoadoutResult set_loadout(World& world, const GameData& data, EventBuffer* events, Entity hero, std::uint32_t packed) {
    const LoadoutResult result = check_loadout(world, data, hero, packed);
    const UnitDef* def = result == LoadoutResult::Ok ? spellbook_def(world, data, hero) : nullptr;
    if (def == nullptr) {
        emit(events, SimEvent::Type::LoadoutFailed, hero, static_cast<std::uint32_t>(result), packed);
        return result;
    }
    components::Spellbook& book = world.get<components::Spellbook>(hero);
    if (packed == current_loadout(world, data, hero)) {
        book.pending = components::kNoPendingLoadout;  // nothing to change; a queued loadout is cancelled
    } else if (can_change_loadout_now(world, hero)) {
        apply_loadout(world, *def, events, hero, packed);
    } else {
        book.pending = packed;
        emit(events, SimEvent::Type::LoadoutQueued, hero, packed);
    }
    return LoadoutResult::Ok;
}

namespace systems {

void spellbook_system(World& world, const GameData& data, EventBuffer* events) {
    std::vector<Entity> heroes;
    world.each<components::Spellbook>([&heroes](Entity e, const components::Spellbook&) { heroes.push_back(e); });
    std::sort(heroes.begin(), heroes.end(), [](Entity a, Entity b) { return a.index() < b.index(); });
    for (const Entity e : heroes) {
        const std::uint32_t pending = world.get<components::Spellbook>(e).pending;
        if (pending != components::kNoPendingLoadout && can_change_loadout_now(world, e)) {
            // Checked when it was queued, and the book cannot change during a match: checked again all the same.
            const UnitDef* def = spellbook_def(world, data, e);
            if (def != nullptr && check_loadout(world, data, e, pending) == LoadoutResult::Ok) {
                apply_loadout(world, *def, events, e, pending);
            } else {
                world.get<components::Spellbook>(e).pending = components::kNoPendingLoadout;
            }
        }
        for (std::uint32_t& ticks : world.get<components::Spellbook>(e).cooldown_ticks) {
            if (ticks > 0) --ticks;
        }
    }
}

}  // namespace systems

}  // namespace thalassa::sim
