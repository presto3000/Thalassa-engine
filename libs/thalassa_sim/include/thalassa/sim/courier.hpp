#pragma once

#include <cstdint>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/events.hpp"
#include "thalassa/sim/items.hpp"

// The courier (docs/courier.md; Dota 2 rules). Every player's first hero brings one (EconomyRules::courier_unit, spawned
// at the hero's spawn point: the fountain, where the player's stash is). It is a unit of kind Courier with
// components::Courier and components::Flying: it flies in a straight line over walls and trees, never attacks, and any
// unit can attack it when it comes into range (creeps, towers and heroes pick it like any enemy).
//
//   - Orders (Command::courier_order, the owner only): kCourierDeliver flies it home to take the stash's items (as far
//     as its kCourierSlots have room; straight to the hero if the stash is empty and it carries something), then after
//     the player's hero; within EconomyRules::courier_reach it hands over what fits into the hero's slots (inventory,
//     then backpack; consumables stack) and flies home. kCourierReturn flies it home. A move order ends a delivery.
//     A delivery whose hero dies flies home with the items.
//   - Given items (Command::give_item from its hero; courier_collect): it flies to the hero (re-aimed every tick),
//     takes the given items within courier_reach and flies home with them. The hero goes on with what it was doing.
//   - Killed: a Kill like any unit (UnitDef::team_bounty pays every player of the killer's team), then it leaves the map
//     with its items for EconomyRules::courier_respawn_seconds and comes back home, idle (respawn.hpp).
// courier_system (tick step 1g, after the commands) runs the deliveries: it gives the courier its Destination (flyers
// are never routed on the nav map) and hands the items over when it is within reach.
namespace thalassa::sim {

class GameData;

inline constexpr std::uint32_t kCourierDeliver = 0;
inline constexpr std::uint32_t kCourierReturn = 1;

enum class CourierResult : std::uint8_t {
    Ok = 0,
    NoCourier,         // not a living courier, or dead (off the map)
    BadOrder,          // not kCourierDeliver / kCourierReturn
    NothingToDeliver,  // the stash is empty and it carries nothing
    NoHero,            // its player has no hero on the map (dead or none)
};

// The operation behind Command::CourierOrder. Refused orders change nothing and emit CourierFailed (value =
// CourierResult, value2 = the order).
CourierResult courier_order(core::ecs::World& world, const GameData& data, EventBuffer* events,
                            core::ecs::Entity courier, std::uint32_t order);

// Ends a delivery or a collection (a move order given to the courier): it becomes idle where it is.
void cancel_courier_order(core::ecs::World& world, core::ecs::Entity courier);

// `hero` gives the item in its slot `slot` (0-8) to `courier`: the courier comes for it (Courier::kCollect; several
// slots can be given to one trip). Checked now (the same player's courier, alive; the item; room among the courier's
// slots for what it carries and was given) and again when it takes the item. Returns why not; the caller emits the
// refusal. Leaves the hero's own orders alone.
ItemResult courier_collect(core::ecs::World& world, const GameData& data, core::ecs::Entity courier,
                           core::ecs::Entity hero, std::uint32_t slot);

namespace systems {
void courier_system(core::ecs::World& world, const GameData& data, EventBuffer* events = nullptr);
}  // namespace systems

}  // namespace thalassa::sim
