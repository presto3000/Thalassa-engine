#pragma once

#include <cstdint>
#include <vector>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/events.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/map_def.hpp"
#include "thalassa/sim/placement.hpp"

namespace thalassa::sim::nav {
class PathPlanner;
}  // namespace thalassa::sim::nav

// The Rts rule set's gameplay (docs/rts.md; StarCraft 2 style), run by rules::RtsRules:
//   - Resources: every player holds resources (components::PlayerResources, opened with their first unit). Workers
//     (kUnitFlagWorker) gather them from resource fields (components::ResourceField, one worker per field at a time)
//     and carry each load (components::Cargo) to their player's nearest complete drop-off building (kUnitFlagDropOff):
//     Command::Harvest, components::Harvest, harvest_system.
//   - Production: a complete building trains the units of its UnitDef::produces list one after another
//     (components::Production, queue of kProductionQueue): paid when queued, started once the player has the supply,
//     done after UnitDef::build_seconds; new units walk to the rally point (Command::Train / CancelProduction /
//     SetRally, production_system).
//   - Construction: a worker walks to the site, pays and starts the building, which then builds itself
//     (components::BuildOrder, components::Construction; Command::Build, build_order_system, construction_system).
//   - Supply: units take UnitDef::supply_cost, complete buildings give UnitDef::supply_provided, up to
//     RtsRules::max_supply (supply()).
//   - Victory: a team that lost its last building loses; the last team with buildings wins (components::MatchResult,
//     victory_system).
// Every command is decided when it runs: a refused one changes nothing and emits SimEvent::RtsOrderFailed (value =
// RtsResult, value2 = the UnitDef id or slot it was about).
namespace thalassa::sim::rts {

enum class RtsResult : std::uint8_t {
    Ok = 0,
    NotOwned,            // no such unit / building on the map, or it belongs to no player
    NotAWorker,          // Harvest / Build given to a unit that is no worker
    BadTarget,           // Harvest: no resource field nor own drop-off (with a load); SetRally: no producing building
    CannotProduce,       // the building does not train that unit / the worker does not build that building
    UnderConstruction,   // the building is not finished
    QueueFull,           // kProductionQueue units queued already
    NotEnoughResources,
    NotEnoughSupply,     // the first unit of an empty queue needs supply the player does not have
    Blocked,             // the building does not fit there (terrain, buildings, fields), or units stayed in the way
    BadSlot,             // CancelProduction: no such queue slot, or nothing under construction
    Unreachable,         // the worker could not walk there
};
[[nodiscard]] const char* to_string(RtsResult result) noexcept;

// --- Players ---------------------------------------------------------------------------------------------------------
[[nodiscard]] core::ecs::Entity find_player(const core::ecs::World& world, core::PlayerId player);
// The player's PlayerResources entity, created with RtsRules::start_resources if they have none.
core::ecs::Entity ensure_player(core::ecs::World& world, const GameData& data, core::PlayerId player, std::int32_t team);
[[nodiscard]] std::int32_t resources_of(const core::ecs::World& world, core::PlayerId player, std::uint32_t kind);
[[nodiscard]] bool can_afford(const core::ecs::World& world, core::PlayerId player, const UnitDef& def);

struct Supply {
    std::uint32_t used = 0;  // supply of the player's units, and of the units in production
    std::uint32_t cap = 0;   // supply of their complete buildings, at most RtsRules::max_supply
};
[[nodiscard]] Supply supply(const core::ecs::World& world, const GameData& data, core::PlayerId player);

// --- Buildings and fields --------------------------------------------------------------------------------------------
[[nodiscard]] bool under_construction(const core::ecs::World& world, core::ecs::Entity e);
// A complete building of `player` that takes loads (kUnitFlagDropOff).
[[nodiscard]] bool is_drop_off(const core::ecs::World& world, core::ecs::Entity e, core::PlayerId player);
// The drop-off of `player` whose outline is nearest to `from` (invalid: none).
[[nodiscard]] core::ecs::Entity nearest_drop_off(const core::ecs::World& world, core::PlayerId player,
                                                 const core::math::Vec3& from);
// The resource field nearest to `from` within `radius` (outline distance) that no other worker than `worker` gathers
// from, preferring free ones; `except` is skipped. Invalid: none.
[[nodiscard]] core::ecs::Entity nearest_field(const core::ecs::World& world, const core::math::Vec3& from,
                                              core::Scalar radius, core::ecs::Entity worker, core::ecs::Entity except = {});
// Whether `def` (a building) could be built at `site` now: the placement rules (terrain, buildings, fields), and with
// `units_block` units standing there too.
[[nodiscard]] RtsResult check_build_site(const core::ecs::World& world, const nav::NavMap* map,
                                         const PlacementRules& rules, const UnitDef& def, const core::math::Vec3& site,
                                         bool units_block);

// --- Command appliers (apply_commands; each refusal emits RtsOrderFailed) --------------------------------------------
RtsResult order_harvest(core::ecs::World& world, const GameData& data, EventBuffer* events, core::ecs::Entity worker,
                        core::ecs::Entity target);
RtsResult train(core::ecs::World& world, const GameData& data, EventBuffer* events, core::ecs::Entity building,
                std::uint32_t unit_def);
RtsResult order_build(core::ecs::World& world, const GameData& data, const CommandContext& context,
                      core::ecs::Entity worker, std::uint32_t building_def, const core::math::Vec3& site);
RtsResult cancel_production(core::ecs::World& world, const GameData& data, EventBuffer* events,
                            core::ecs::Entity building, std::uint32_t slot);
RtsResult set_rally(core::ecs::World& world, EventBuffer* events, core::ecs::Entity building,
                    const core::math::Vec3& point, core::ecs::Entity field);
// Command::SpawnResource: the field's entity (invalid: a malformed command).
core::ecs::Entity spawn_field(core::ecs::World& world, const Command& command);
// The unit's harvest and build orders end (another order replaces them). A load it carries stays.
void cancel_orders(core::ecs::World& world, core::ecs::Entity unit);
// A unit made from a UnitDef in an Rts match: its player is opened, a producing building gets its queue.
void on_unit_created(core::ecs::World& world, const GameData& data, core::ecs::Entity unit, const UnitDef& def,
                     const Command& spawn);

// --- Match setup -----------------------------------------------------------------------------------------------------
struct StartingBase {
    core::ecs::Entity building{};
    std::vector<core::ecs::Entity> workers;
};
// A player's start (StarCraft 2): RtsRules::start_building at `position` and RtsRules::start_workers workers in front of
// it, on the side of the nearest resource fields, each sent to harvest (two per field, nearest fields first). Through
// `submit` (SimWorld::submit, or a recorder's), so the setup is ordinary commands.
StartingBase spawn_starting_base(const core::ecs::World& world, const GameData& data, const MapSubmit& submit,
                                 core::PlayerId owner, std::int32_t team, const core::math::Vec3& position);

namespace systems {
// Economy phase: buildings under construction gain health and finish.
void construction_system(core::ecs::World& world, const GameData& data, EventBuffer* events);
// Economy phase: production queues start (supply permitting), count down and spawn their units, which walk to the
// rally point (routed at step 2a: they go into `route_requests`).
void production_system(core::ecs::World& world, const GameData& data, const CommandContext& context,
                       std::vector<core::ecs::Entity>& route_requests);
// After the orders: workers walk, wait, gather, carry and deliver.
void harvest_system(core::ecs::World& world, const GameData& data, nav::PathPlanner* planner, EventBuffer* events,
                    core::Scalar dt);
// After the orders: workers on a build order that reached their site start the building.
void build_order_system(core::ecs::World& world, const GameData& data, const CommandContext& context);
// After the deaths: a team without buildings loses; the match is decided once one team is left.
void victory_system(core::ecs::World& world, std::uint64_t tick, EventBuffer* events);
}  // namespace systems

}  // namespace thalassa::sim::rts
