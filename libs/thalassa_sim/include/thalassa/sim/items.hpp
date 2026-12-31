#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/events.hpp"
#include "thalassa/sim/game_data.hpp"

// Items, inventory and shops (Dota 2 rules; docs/items.md).
//
//   - Items are GameData rows (ItemDef): price, which shops sell them, passive bonuses, an optional active (an
//     AbilityDef used at level 1) and charges for consumables. Every hero can buy every item.
//   - A hero (UnitKind::Hero from a UnitDef) has components::Inventory: 6 inventory slots, whose items give their
//     bonuses and can be used, and 3 backpack slots, whose items do nothing. An item moved from the backpack into the
//     inventory works only after EconomyRules::backpack_swap_seconds (6 s); cooldowns keep running in the backpack.
//   - Shops are entities with components::Shop (Command::SpawnShop): the team's base shop and neutral NPC shopkeepers.
//     A hero buys within a shop's radius, from a shop that serves its team and sells the item; the item goes to the
//     first free inventory slot, else the first free backpack slot, else the player's stash. A consumable stacks onto
//     the slot that already holds it. Away from such a shop a hero still buys what the base shop sells: it goes to the
//     stash (components::Stash, Dota's), which the hero empties into its free slots standing at its base shop and the
//     courier carries to it (courier.hpp). A hero waiting to respawn buys into the stash too. Selling pays sell_percent
//     of the value (all of it within full_refund_seconds of buying, a window that keeps running in the stash and on the
//     courier); a consumable's value follows its charges left. The hero's own slots sell at any shop that serves its
//     team, the stash's from anywhere, also while dead (Dota).
//   - Gold comes from the owner's wallet (economy.hpp); sold gold goes back to it without counting as earned.
// Every operation is decided by the simulation when its command runs: a refused one changes nothing and emits
// ItemFailed. No drops, giving to allies or recipes yet (docs/items.md).
namespace thalassa::sim {

class Vision;  // vision.hpp

enum class ItemResult : std::uint8_t {
    Ok = 0,
    NoHero,         // not a unit with an Inventory, an owner and a team (or, to use / move / sell its own slots, dead)
    UnknownItem,    // no such ItemDef
    NoShop,         // no shop in range serves the hero's team and sells the item (selling: any shop of the team)
    NotEnoughGold,
    InventoryFull,  // all nine slots hold other items
    BadSlot,        // slot out of range, or moving an item onto itself
    EmptySlot,
    InBackpack,     // backpack items cannot be used
    NotReady,       // still waiting after the move from the backpack
    NotUsable,      // a passive item
    OnCooldown,
    NotEnoughMana,
    Disabled,       // stunned (Dota: items work while silenced)
    BadTarget,
    OutOfRange,
    NotVisible,
    StashFull,      // bought away from a shop (or with all nine slots full): the stash has no room either
};

// Item slot numbers beyond the hero's own: from kStashSlotBase on stash slot (slot - kStashSlotBase). buy_item's
// destination (ItemBought value2) and sell_item's slot use them.
inline constexpr std::uint32_t kStashSlotBase = components::kItemSlots;

// The passive bonuses a unit gets from its ready inventory items (zero for a unit without an Inventory).
struct ItemBonuses {
    core::Scalar damage = 0.0;
    core::Scalar armor = 0.0;
    core::Scalar magic_resist = 0.0;
    core::Scalar health = 0.0;
    core::Scalar mana = 0.0;
    core::Scalar health_regen = 0.0;
    core::Scalar mana_regen = 0.0;
    core::Scalar move_speed_pct = 0.0;
    core::Scalar attack_speed_pct = 0.0;
};
[[nodiscard]] ItemBonuses item_bonuses(const core::ecs::World& world, const GameData& data, core::ecs::Entity unit);

// Does slot `slot` of `inventory` give its bonuses / can it be used? (an inventory slot, holding a ready item)
[[nodiscard]] bool item_active(const components::Inventory& inventory, std::uint32_t slot);

// The slot of `slots` an item would go to: a consumable (`stacks`) joins the slot that already holds it, anything else
// takes the first free slot; slots.size() if none fits.
[[nodiscard]] std::size_t slot_for_item(std::span<const components::ItemSlot> slots, std::uint32_t item_id, bool stacks);
// Puts `item` into `to` (a consumable joins the slot that holds it, anything else takes the first free slot); returns the
// slot it went to, to.size() when there is no room (nothing changed).
std::size_t put_item(const GameData& data, std::span<components::ItemSlot> to, const components::ItemSlot& item);
// Moves the items of `from` into `to`, in slot order, as far as they fit (a consumable's charges join the slot of `to`
// that holds it); what does not fit stays. Returns how many items moved. The carriers of items (stash, courier, hero)
// hand them over with this.
std::uint32_t transfer_items(const GameData& data, std::span<components::ItemSlot> from,
                             std::span<components::ItemSlot> to);
// The stash of `player` (on its wallet entity); null if the player has none.
[[nodiscard]] components::Stash* stash_of(core::ecs::World& world, core::PlayerId player);
[[nodiscard]] const components::Stash* stash_of(const core::ecs::World& world, core::PlayerId player);

// The kShop* bits of the shops whose range `hero` stands in and that serve its team (0 if none).
[[nodiscard]] std::uint32_t shops_in_range(const core::ecs::World& world, core::ecs::Entity hero);

// Would buy_item succeed right now? Same rules, no side effects; `slot_out` (optional) gets the slot it would use
// (from kStashSlotBase on: the stash).
[[nodiscard]] ItemResult can_buy_item(const core::ecs::World& world, const GameData& data, core::ecs::Entity hero,
                                      std::uint32_t item_id, std::uint32_t* slot_out = nullptr);
// Gold that selling the item in `slot` pays now: sell_percent of its price (all of it within full_refund_seconds of
// buying); a consumable's value follows its charges left. 0 for an empty slot.
[[nodiscard]] std::int32_t sell_value(const GameData& data, const components::ItemSlot& slot);
// Dota's net worth of `hero`'s player: its gold plus the full price of the items (a consumable: of its charges left) in
// the hero's slots, the stash and the courier. Items on the ground or with another hero do not count.
[[nodiscard]] std::int64_t net_worth(const core::ecs::World& world, const GameData& data, core::ecs::Entity hero);
// The same for slot `slot` of `hero`: 0-8 its inventory and backpack, from kStashSlotBase on its owner's stash (0 for
// an empty slot or a unit without an Inventory).
[[nodiscard]] std::int32_t sell_value(const core::ecs::World& world, const GameData& data, core::ecs::Entity hero,
                                      std::uint32_t slot);

// The operations behind the item commands. Each emits ItemBought / ItemSold / ItemUsed on success and ItemFailed
// (value = ItemResult, value2 = the item id for a purchase, the slot otherwise) when refused.
ItemResult buy_item(core::ecs::World& world, const GameData& data, core::Scalar tick_duration_seconds,
                    EventBuffer* events, core::ecs::Entity hero, std::uint32_t item_id);
// `slot`: 0-8 the hero's own slots (at a shop), from kStashSlotBase on its owner's stash (anywhere, also while dead).
ItemResult sell_item(core::ecs::World& world, const GameData& data, EventBuffer* events, core::ecs::Entity hero,
                     std::uint32_t slot);
// Swaps slots `from` and `to` (either may be empty, not both); an item entering the inventory from the backpack
// waits backpack_swap_seconds. Allowed anywhere, also while stunned (Dota).
ItemResult move_item(core::ecs::World& world, const GameData& data, core::Scalar tick_duration_seconds,
                     EventBuffer* events, core::ecs::Entity hero, std::uint32_t from, std::uint32_t to);
// Uses the active item in inventory slot `slot`, aimed like its ability (target unit and/or point).
ItemResult use_item(core::ecs::World& world, const GameData& data, core::Scalar tick_duration_seconds,
                    EventBuffer* events, core::ecs::Entity hero, std::uint32_t slot, core::ecs::Entity target,
                    core::math::Vec3 point, const Vision* vision = nullptr);

namespace systems {
// Once per tick, after commands and before stats_system: a hero at its team's base shop takes its stash's items into
// its free slots; counts item cooldowns / backpack delays / refund windows (also in stashes and on couriers) down,
// keeps Health.max / Mana.max in step with the items' bonuses (the current values keep their percentage) and applies
// the items' health / mana regeneration.
void item_system(core::ecs::World& world, const GameData& data, core::Scalar tick_duration_seconds);
}  // namespace systems

}  // namespace thalassa::sim
