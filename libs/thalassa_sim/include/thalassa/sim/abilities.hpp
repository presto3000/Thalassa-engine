#pragma once

#include <cstdint>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/events.hpp"
#include "thalassa/sim/game_data.hpp"

// Casting abilities (architecture step A4).
//
// A CastAbility command names a caster, a slot and an aim (target entity and/or point). The simulation decides
// at execution time whether the cast is legal, so a stale or cheating command simply fails with a CastResult
// (and an AbilityFailed event) and changes nothing. Casting is instant: mana is spent, the slot's cooldown
// starts and the ability's effects (damage, heal, modifier) are applied to every affected unit.
namespace thalassa::sim {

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
};

enum class LearnResult : std::uint8_t {
    Ok = 0,
    NoHero,         // dead, or no Abilities / Experience
    BadSlot,        // slot out of range or empty
    MaxLevel,       // already at AbilityDef::max_level
    NoSkillPoint,
    HeroLevelTooLow,
};

// What an ability costs and does at a given level (1 = base values; each level above adds the per-level fields).
struct AbilityNumbers {
    core::Scalar mana_cost = 0.0;
    core::Scalar cooldown_seconds = 0.0;
    core::Scalar damage = 0.0;
    core::Scalar heal = 0.0;
    core::Scalar modifier_seconds = 0.0;  // 0 = the modifier's own default length
};
[[nodiscard]] AbilityNumbers ability_numbers(const AbilityDef& def, std::uint32_t level);

// Tries to cast `slot` of `caster`. Pure function of (world, data, arguments): same inputs, same result.
CastResult cast_ability(core::ecs::World& world, const GameData& data, core::Scalar tick_duration_seconds,
                        EventBuffer* events, core::ecs::Entity caster, std::uint32_t slot,
                        core::ecs::Entity target, core::math::Vec3 point);

// Spends a skill point on `slot` of `hero` if allowed (see AbilityDef: max_level, unlock_level, level_step).
LearnResult learn_ability(core::ecs::World& world, const GameData& data, EventBuffer* events, core::ecs::Entity hero,
                          std::uint32_t slot);

namespace systems {
// Once per tick: regenerate mana, count slot cooldowns down.
void ability_system(core::ecs::World& world, core::Scalar tick_duration_seconds);
}  // namespace systems

}  // namespace thalassa::sim
