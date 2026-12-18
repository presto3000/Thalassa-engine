#pragma once

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/modifiers.hpp"

// Derived stats (architecture step A1).
//
// Base components hold what a unit IS (CombatStats: attack damage/range/cooldown; Defense: armor, magic
// resistance); components::Stats holds what it CURRENTLY has. Today the two are equal; step A2 inserts
// the unit's active modifiers (slows, armor auras, ...) into derive_stats() and nothing else has to change,
// because every system reads Stats, never the base values.
namespace thalassa::sim {

// The unit's current stats computed from its base components right now.
[[nodiscard]] components::Stats derive_stats(const core::ecs::World& world, core::ecs::Entity e,
                                             const ModifierCatalog* catalog = nullptr);

// The cached Stats for this tick if stats_system has produced one, otherwise derive_stats(). Always valid.
[[nodiscard]] components::Stats get_stats(const core::ecs::World& world, core::ecs::Entity e);

// Move speed multiplier (1.0 for a unit without Stats).
[[nodiscard]] core::Scalar speed_scale(const core::ecs::World& world, core::ecs::Entity e);

namespace systems {
// Refreshes components::Stats for every damageable / fighting unit. Runs once per tick, after commands.
void stats_system(core::ecs::World& world, const ModifierCatalog* catalog = nullptr);
}  // namespace systems

}  // namespace thalassa::sim
