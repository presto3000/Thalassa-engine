#pragma once

#include <cstdint>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/events.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/rts/rts.hpp"

namespace thalassa::sim::nav {
class PathPlanner;
}  // namespace thalassa::sim::nav

// Helpers shared by the Rts rule set's sources (rts.cpp, harvest.cpp, construction.cpp, production.cpp). Private to
// thalassa_sim.
namespace thalassa::sim::rts::detail {

[[nodiscard]] bool on_map(const core::ecs::World& world, core::ecs::Entity e);
[[nodiscard]] core::math::Vec3 position_of(const core::ecs::World& world, core::ecs::Entity e);
[[nodiscard]] core::PlayerId owner_of(const core::ecs::World& world, core::ecs::Entity e);
[[nodiscard]] const UnitDef* def_of(const core::ecs::World& world, const GameData& data, core::ecs::Entity e);
[[nodiscard]] bool is_worker(const core::ecs::World& world, const GameData& data, core::ecs::Entity e);
// Whether `maker`'s produces list names `made`.
[[nodiscard]] bool lists(const UnitDef& maker, std::uint32_t made);
[[nodiscard]] core::Scalar radius_of(const core::ecs::World& world, core::ecs::Entity e);
[[nodiscard]] components::Obstacle footprint_of(const UnitDef& def);
// From `from` to the target's footprint outline (a building, a field) or center (a unit).
[[nodiscard]] core::Scalar outline_distance(const core::ecs::World& world, core::ecs::Entity target,
                                            const core::math::Vec3& from);

RtsResult refuse(EventBuffer* events, const core::ecs::World& world, core::ecs::Entity who, RtsResult result,
                 std::uint32_t about);
// The player pays def's cost (false, nothing paid: they cannot afford it) / gets percent of it back.
bool pay(core::ecs::World& world, core::PlayerId player, const UnitDef& def);
void refund(core::ecs::World& world, core::PlayerId player, const UnitDef& def, std::int32_t percent);

// Another order starts: attacks, attack-moves, harvest / build orders and the walk end.
void end_other_orders(core::ecs::World& world, core::ecs::Entity unit);

// Harvesting (harvest.cpp): whether a worker other than `worker` gathers from `field` now; the end of a harvest order
// (its field claim released, Phasing off).
[[nodiscard]] bool field_taken(const core::ecs::World& world, core::ecs::Entity field, core::ecs::Entity worker);
void end_harvest(core::ecs::World& world, core::ecs::Entity worker);

// Walks `unit` toward `goal` at `speed` now (planned at once when there is a planner; the routing step of the tick
// has run).
void walk_to(core::ecs::World& world, nav::PathPlanner* planner, core::ecs::Entity unit, const core::math::Vec3& goal,
             core::Scalar speed);

}  // namespace thalassa::sim::rts::detail
