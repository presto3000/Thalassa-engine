#pragma once

#include <cstdint>
#include <vector>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/events.hpp"
#include "thalassa/sim/game_data.hpp"

// Casting abilities (architecture step A4; cast points and leaps: docs/beast_abilities.md).
//
// A CastAbility command names a caster, a slot and an aim (target entity and/or point). The simulation decides
// at execution time whether the cast is legal, so a stale or cheating command simply fails with a CastResult
// (and an AbilityFailed event) and changes nothing.
//   - Instant ability (no cast point): mana is spent, the slot's cooldown starts and the effects (damage, heal,
//     modifier stacks) are applied to every affected unit at once (AbilityCast event).
//   - Cast point (Dota): the caster stops (its orders end) and winds up for AbilityDef::cast_point_seconds
//     (components::Casting, CastStarted event, the presentation plays the cast animation to hit at its end). Then
//     casting_system checks the cast again (the target may have moved: kCastRangeBuffer of slack) and it happens. A
//     move / attack order, another cast, a stun or a silence interrupts it at no cost (AbilityFailed, Interrupted).
//   - Leap (AbilityDef::leap_speed > 0): when the cast happens the caster takes off toward the aimed point
//     (components::Leap), cannot attack or be steered while in the air, and the effects hit around where it lands
//     (leap_system, AbilityImpact event). It lands early in front of a blocked nav cell.
namespace thalassa::sim {

class Vision;  // vision.hpp
namespace nav {
class NavWorld;  // nav/nav_world.hpp
}  // namespace nav

enum class CastResult : std::uint8_t {
    Ok = 0,
    NoCaster,       // caster is dead / has no abilities / no position
    BadSlot,        // slot out of range or empty
    Disabled,       // stunned or silenced
    OnCooldown,
    NotEnoughMana,
    BadTarget,      // missing, dead, or of the wrong team for the ability
    OutOfRange,
    NotLearned,     // the slot is at level 0 (a hero has not spent a skill point on it)
    NotVisible,     // unit target in the fog: the caster's team does not see it (vision.hpp)
    Interrupted,    // a cast point was cut short (order, stun, silence): nothing was paid
};

enum class LearnResult : std::uint8_t {
    Ok = 0,
    NoHero,         // dead, or no Abilities / Experience
    BadSlot,        // slot out of range or empty
    MaxLevel,       // already at AbilityDef::max_level
    NoSkillPoint,
    HeroLevelTooLow,
};

// Slack on the cast range when a cast point ends (Dota's cast range buffer: 250 units): a target that stepped back a
// little during the wind-up is still hit.
inline constexpr core::Scalar kCastRangeBuffer = 2.5;

// What an ability costs and does at a given level (1 = base values; each level above adds the per-level fields).
struct AbilityNumbers {
    core::Scalar mana_cost = 0.0;
    core::Scalar cooldown_seconds = 0.0;
    core::Scalar damage = 0.0;
    core::Scalar heal = 0.0;
    core::Scalar modifier_seconds = 0.0;  // 0 = the modifier's own default length
    std::uint32_t modifier_stacks = 1;    // applications of the modifier per affected unit
};
[[nodiscard]] AbilityNumbers ability_numbers(const AbilityDef& def, std::uint32_t level);
// The same for a caster with these stats: its mana cost and cooldown changes applied (the arcane rune). Ability slots,
// items and the HUD's numbers all go through it.
[[nodiscard]] AbilityNumbers ability_numbers(const AbilityDef& def, std::uint32_t level, const components::Stats& caster);
// The hero level needed to learn `level` (1..max_level) of `def`: unlock_level + level_step x (level - 1).
[[nodiscard]] std::uint64_t required_hero_level(const AbilityDef& def, std::uint32_t level);

// Where one use of an ability lands and whom it affects. Shared by ability slots (cast_ability) and active items
// (use_item, items.hpp), which differ only in what the use costs.
struct AbilityAim {
    core::math::Vec3 center{0.0, 0.0, 0.0};  // the caster, the target unit / tree or the aimed point
    std::vector<core::ecs::Entity> hit;      // affected units, in world order
    core::ecs::Entity tree{};                // AbilityTarget::Tree: the tree to cut
};

// The entity an ability's events name as its target: the unit or tree it was aimed at (none for point / no target).
[[nodiscard]] core::ecs::Entity aimed_entity(const AbilityDef& def, core::ecs::Entity target);

// Resolves the aim of `def` used by `caster` (alive, with Position and Team): the unit target (alive, not a building, of
// the right team, seen by the caster's team, within cast_range + range_bonus), the tree target (standing, its outline
// within the same range; trees are always seen), the point (finite, within the same range) or the caster itself, then
// every affected unit within the radius (buildings never: Dota's spells do not hit them; buildings.hpp). Returns Ok,
// BadTarget, NotVisible or OutOfRange; changes nothing. A leap's aim lists no units: they are found where it lands.
[[nodiscard]] CastResult resolve_ability_aim(const core::ecs::World& world, const AbilityDef& def,
                                             core::ecs::Entity caster, core::ecs::Entity target,
                                             core::math::Vec3 point, const Vision* vision, AbilityAim& out,
                                             core::Scalar range_bonus = 0.0);

// Applies the effects of one use (damage through apply_damage, heal, the modifier's stacks) to every unit of
// `aim.hit`, cuts `aim.tree` and, for kAbilityDestroysTrees, every tree within the radius (trees.hpp).
void apply_ability_effects(core::ecs::World& world, const GameData& data, core::Scalar tick_duration_seconds,
                           EventBuffer* events, core::ecs::Entity caster, const AbilityDef& def,
                           const AbilityNumbers& numbers, const AbilityAim& aim);

// Tries to cast `slot` of `caster`: refused (AbilityFailed, nothing changes), started (a cast point: CastStarted) or
// done at once (AbilityCast). Ok means started or done. Pure function of (world, data, arguments).
// `vision` (null = everything visible): a unit target must be seen by the caster's team. Point and area effects are
// not limited by vision (Dota: a point may lie in the fog, and an area hits units in the fog).
CastResult cast_ability(core::ecs::World& world, const GameData& data, core::Scalar tick_duration_seconds,
                        EventBuffer* events, core::ecs::Entity caster, std::uint32_t slot,
                        core::ecs::Entity target, core::math::Vec3 point, const Vision* vision = nullptr);

// Interrupts `caster`'s cast point, if it is in one (AbilityFailed with Interrupted; nothing was paid). Returns
// whether there was one. Called for a new order of the caster.
bool interrupt_cast(core::ecs::World& world, EventBuffer* events, core::ecs::Entity caster);

// Spends a skill point on `slot` of `hero` if allowed (see AbilityDef: max_level, unlock_level, level_step).
LearnResult learn_ability(core::ecs::World& world, const GameData& data, EventBuffer* events, core::ecs::Entity hero,
                          std::uint32_t slot);

namespace systems {
// Once per tick: regenerate mana, count slot cooldowns down.
void ability_system(core::ecs::World& world, core::Scalar tick_duration_seconds);
// Once per tick, right after the commands: counts cast points down, interrupts the stunned / silenced (from their
// current modifiers), and makes the casts whose cast point ended happen (checked again first). Casters in entity order.
void casting_system(core::ecs::World& world, const GameData& data, core::Scalar tick_duration_seconds,
                    EventBuffer* events, const Vision* vision);
// Once per tick, after integration: moves leaping units along their leap, lands them (early in front of a cell
// `nav` blocks for their size; null = no nav map) and applies the effects around the landing. Leapers in entity order.
void leap_system(core::ecs::World& world, const GameData& data, const nav::NavWorld* nav,
                 core::Scalar tick_duration_seconds, EventBuffer* events);
}  // namespace systems

}  // namespace thalassa::sim
