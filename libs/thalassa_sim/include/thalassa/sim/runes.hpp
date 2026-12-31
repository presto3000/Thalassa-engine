#pragma once

#include <cstdint>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/random.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/events.hpp"

// Runes (docs/runes.md; Dota 2 rules). What a rune gives is a RuneDef, when runes appear a RuneSpawnDef (GameData); where,
// the map's rune spots (components::RuneSpot, Command::SpawnRuneSpot). A rune on the map is an entity with a Position and
// components::Rune. A hero of any team takes it with a pick-up order (Command::PickUpItem, item_orders.hpp): it walks
// within EconomyRules::item_reach, then the first one there gets it.
namespace thalassa::sim {

class GameData;

// Command::SpawnRuneSpot / SpawnRune (apply_commands checks the kind / the RuneDef).
core::ecs::Entity spawn_rune_spot(core::ecs::World& world, std::uint32_t spot_kind, const core::math::Vec3& position);
core::ecs::Entity spawn_rune(core::ecs::World& world, EventBuffer* events, std::uint32_t rune_def,
                             const core::math::Vec3& position);

// Heroes on the map only (no creeps, couriers).
[[nodiscard]] bool can_take_runes(const core::ecs::World& world, core::ecs::Entity unit);

// `hero` gets what `rune` gives and the rune is gone (the item order checked both and the distance).
void take_rune(core::ecs::World& world, const GameData& data, core::Scalar tick_duration_seconds, std::uint64_t tick,
               EventBuffer* events, core::ecs::Entity hero, core::ecs::Entity rune);

namespace systems {
// Every tick, for each RuneSpawnDef (id order) due at `tick`: the untaken runes of its spot kind go away, new ones appear.
// The schedule is a function of the tick alone, so there is no timer to save; the match Rng is drawn from only when there
// is something to choose.
void rune_system(core::ecs::World& world, const GameData& data, core::Rng& rng, core::Scalar tick_duration_seconds,
                 std::uint64_t tick, EventBuffer* events);
}  // namespace systems

}  // namespace thalassa::sim
