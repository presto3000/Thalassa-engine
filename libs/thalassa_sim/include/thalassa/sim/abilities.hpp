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
};

// Tries to cast `slot` of `caster`. Pure function of (world, data, arguments): same inputs, same result.
CastResult cast_ability(core::ecs::World& world, const GameData& data, core::Scalar tick_duration_seconds,
                        EventBuffer* events, core::ecs::Entity caster, std::uint32_t slot,
                        core::ecs::Entity target, core::math::Vec3 point);

namespace systems {
// Once per tick: regenerate mana, count slot cooldowns down.
void ability_system(core::ecs::World& world, core::Scalar tick_duration_seconds);
}  // namespace systems

}  // namespace thalassa::sim
