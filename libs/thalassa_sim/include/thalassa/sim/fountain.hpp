#pragma once

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/types.hpp"

namespace thalassa::sim {

class GameData;

// A team's fountain (docs/respawn.md; Dota 2 rules): a map building made from a UnitDef flagged kUnitFlagFountain, behind
// the point where the team's heroes start. Nothing can target or hurt it (buildings.hpp is_invulnerable), it attacks
// enemies in its range like any tower (its row in the GameData), and every living unit of its team within
// EconomyRules::fountain_radius (buildings excepted) gets back a fraction of its maximum health and mana per second.
// Several fountains in reach restore like one.

// Whether a fountain restores `unit` where it stands now.
[[nodiscard]] bool at_fountain(const core::ecs::World& world, const GameData& data, core::ecs::Entity unit);

namespace systems {
// Restores the units at their fountains for one tick. A unit at 0 health is dying: nothing brings it back.
void fountain_system(core::ecs::World& world, const GameData& data, core::Scalar tick_duration_seconds);
}  // namespace systems

}  // namespace thalassa::sim
