#pragma once

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/events.hpp"

// The one way damage reaches Health (architecture step A1).
//
// Attacks, projectiles and (later) ability hits and poison ticks all call apply_damage(), so reduction by
// armor / magic resistance, kill credit (LastAttacker, see kills.hpp) and future damage modifiers live in
// exactly one place.
//
//   Physical: amount * (1 - 0.06a / (1 + 0.06|a|))   (Dota armor; negative armor amplifies)
//   Magical:  amount * (1 - magic_resist)            (Dota: 25 % base on heroes, set via Defense)
//   Pure:     amount
namespace thalassa::sim {

struct DamageInstance {
    core::ecs::Entity source{};  // may be dead / invalid (a shooter that died in flight, a poison caster)
    core::ecs::Entity target{};
    core::Scalar amount = 0.0;  // before reduction
    components::DamageType type = components::DamageType::Physical;
    // Credit: filled by make_damage() from the source if it is alive; a projectile that outlived its shooter
    // passes the values it copied at launch.
    std::int32_t source_team = -1;
    std::uint32_t source_player = 0xFFFFFFFFu;
};

// A DamageInstance whose team/player are read from `source` now (if it is alive and has them).
[[nodiscard]] DamageInstance make_damage(const core::ecs::World& world, core::ecs::Entity source,
                                         core::ecs::Entity target, core::Scalar amount,
                                         components::DamageType type = components::DamageType::Physical);

// The multiplier armor / magic resistance applies to `type` damage on `target` (1.0 = no reduction).
[[nodiscard]] core::Scalar damage_multiplier(const core::ecs::World& world, core::ecs::Entity target,
                                             components::DamageType type);

// Applies the damage: reduces it, subtracts it from Health, records the attacker. Returns the damage actually
// dealt (0 if the target is gone, has no Health or is already dead). Does NOT remove the unit: death_system does.
core::Scalar apply_damage(core::ecs::World& world, const DamageInstance& damage);

}  // namespace thalassa::sim
