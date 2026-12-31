#pragma once

#include <cstdint>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/sim/events.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/items.hpp"

// Dropping, giving and picking up items (Dota 2 rules; docs/shop.md).
//
//   - Command::drop_item / give_item / pick_up_item give a hero on the map an item order (components::ItemOrder): it
//     walks (routed on the nav map, re-aimed at a moving receiver) until it is within EconomyRules::item_reach of the
//     goal, then acts in item_order_system. Any move or attack order, another item order or its death ends it.
//   - Drop: the item in slot 0-8 becomes an item on the ground (components::GroundItem) at the point, keeping its
//     charges, cooldown and refund window.
//   - Give: to another hero of the same player (it walks there; inventory first, then backpack; a consumable joins its
//     stack). To the player's courier the hero does not walk: the courier comes and takes it (courier_collect). Allies
//     of other players: not yet (Dota lets allies carry items they cannot use, which needs an owner per item).
//   - Pick up: an item on the ground dropped by the hero's owner, into the hero's slots; or a rune, by any hero
//     (runes.hpp: it needs no slot and acts at once).
// Everything is checked when the order is given and again when it acts; a refused order changes nothing and emits
// ItemFailed (value = ItemResult, value2 = the slot; for a pick-up the slot is kItemSlots). Successes emit ItemDropped,
// ItemGiven, ItemPickedUp.
namespace thalassa::sim {

namespace nav { class PathPlanner; }

// Would the order act now if `hero` stood at its goal? (Ok, or why not: NoHero, BadSlot, EmptySlot, BadTarget,
// InventoryFull for a receiver / hero without room.) Distance is not checked.
[[nodiscard]] ItemResult check_item_order(const core::ecs::World& world, const GameData& data, core::ecs::Entity hero,
                                          const components::ItemOrder& order);

// The orders behind the commands: checked now, then the hero walks (or acts this tick when already within reach).
// `speed` is the walking speed (the command applier passes the hero's UnitDef move speed).
ItemResult order_drop_item(core::ecs::World& world, const GameData& data, EventBuffer* events, core::ecs::Entity hero,
                           std::uint32_t slot, core::math::Vec3 point, core::Scalar speed);
ItemResult order_give_item(core::ecs::World& world, const GameData& data, EventBuffer* events, core::ecs::Entity hero,
                           std::uint32_t slot, core::ecs::Entity receiver, core::Scalar speed);
ItemResult order_pick_up_item(core::ecs::World& world, const GameData& data, EventBuffer* events,
                              core::ecs::Entity hero, core::ecs::Entity item_on_ground, core::Scalar speed);

// Ends `unit`'s item order (no event): another order replaced it. Its walk is left to the new order.
void cancel_item_order(core::ecs::World& world, core::ecs::Entity unit);

namespace systems {
// Tick step 3 (with chase_system): every hero with an ItemOrder acts once within reach of its goal, else keeps
// walking (re-planned toward a moving goal at most every Chase::kMinReplanTicks ticks); a goal that became invalid
// ends the order with ItemFailed.
void item_order_system(core::ecs::World& world, const GameData& data, nav::PathPlanner* planner,
                       core::Scalar tick_duration_seconds, std::uint64_t tick, EventBuffer* events);
}  // namespace systems

}  // namespace thalassa::sim
