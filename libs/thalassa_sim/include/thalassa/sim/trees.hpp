#pragma once

#include <cstdint>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/events.hpp"

// Trees, Dota 2 rules (docs/dota_map.md). A tree is an entity with Position + components::Tree, and an Obstacle
// while it stands: it blocks movement (the nav working grids, nav/nav_world.hpp) but has no health, so it is never
// attacked or hit by projectiles and abilities. It is cut by
//   - an ability / item aimed at it (AbilityTarget::Tree, e.g. Quelling Blade's "chop tree"),
//   - an area ability with kAbilityDestroysTrees (every tree within its radius of the aim center).
// A cut tree loses its Obstacle (the space opens on the next obstacle sync; the entity keeps its identity) and grows
// back after EconomyRules::tree_regrow_seconds, as soon as no unit (an entity with Radius) stands in its footprint.
namespace thalassa::sim {

class SpatialIndex;  // spatial_index.hpp

// A standing tree at `position` (Command::SpawnTree; apply_commands checks the radius).
core::ecs::Entity spawn_tree(core::ecs::World& world, const core::math::Vec3& position, core::Scalar radius);

// Whether `e` is a tree that stands (can be cut, blocks movement).
[[nodiscard]] bool is_standing_tree(const core::ecs::World& world, core::ecs::Entity e);

// Cuts `tree` (TreeCut event); it may grow back in `regrow_ticks`. False (nothing changes) if it is not a standing tree.
bool cut_tree(core::ecs::World& world, core::ecs::Entity tree, std::uint32_t regrow_ticks, EventBuffer* events);

// Cuts every standing tree whose center lies within `radius` of `center` (world order). Returns how many.
std::uint32_t cut_trees_around(core::ecs::World& world, const core::math::Vec3& center, core::Scalar radius,
                               std::uint32_t regrow_ticks, EventBuffer* events);

namespace systems {
// Once per tick, before the obstacle sync: cut trees count down; a due tree grows back (TreeRegrown event) unless a
// unit stands in its footprint (it then retries every tick). `units` = the spatial index of the end of the last tick
// (trees are not in it).
void tree_system(core::ecs::World& world, const SpatialIndex& units, EventBuffer* events);
}  // namespace systems

}  // namespace thalassa::sim
