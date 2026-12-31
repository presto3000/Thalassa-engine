#pragma once

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"

// Derived stats (architecture step A1).
//
// Base components hold what a unit IS (CombatStats: attack damage/range/cooldown; Defense: armor, magic
// resistance); components::Stats holds what it CURRENTLY has: the base plus its active modifiers (slows, armor
// breaks, hastes ...) and the bonuses of its ready inventory items (items.hpp). Every system reads Stats, never the
// base values. Max health / mana are not here: items change Health.max / Mana.max directly (item_system).
namespace thalassa::sim {

// The unit's current stats computed from its base components, modifiers and items right now (data: the match's
// GameData; null = GameData::builtin()).
[[nodiscard]] components::Stats derive_stats(const core::ecs::World& world, core::ecs::Entity e,
                                             const GameData* data = nullptr);

// The cached Stats for this tick if stats_system has produced one, otherwise derive_stats(). Always valid.
[[nodiscard]] components::Stats get_stats(const core::ecs::World& world, core::ecs::Entity e);

// Move speed multiplier (1.0 for a unit without Stats).
[[nodiscard]] core::Scalar speed_scale(const core::ecs::World& world, core::ecs::Entity e);

namespace systems {
// Refreshes components::Stats for every damageable / fighting unit. Runs once per tick, after commands.
void stats_system(core::ecs::World& world, const GameData* data = nullptr);
}  // namespace systems

}  // namespace thalassa::sim
