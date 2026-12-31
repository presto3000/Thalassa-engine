#include "thalassa/sim/item_orders.hpp"

#include <span>
#include <vector>

#include "thalassa/sim/components.hpp"
#include "thalassa/sim/courier.hpp"
#include "thalassa/sim/nav/path_planner.hpp"
#include "thalassa/sim/runes.hpp"
#include "thalassa/sim/systems/chase.hpp"
#include "thalassa/sim/systems/movement.hpp"

namespace thalassa::sim {

using components::GroundItem;
using components::ItemOrder;
using components::ItemSlot;
using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;

namespace {

bool on_map(const World& world, Entity e) { return world.is_alive(e) && world.has<components::Position>(e); }

Vec3 position_of(const World& world, Entity e) { return world.get<components::Position>(e).value; }

bool within(const Vec3& a, const Vec3& b, Scalar reach) {  // on the ground: height ignored
    const Scalar dx = a.x - b.x;
    const Scalar dy = a.y - b.y;
    return dx * dx + dy * dy <= reach * reach;
}

core::PlayerId owner_of(const World& world, Entity e) {
    return world.has<components::Owner>(e) ? world.get<components::Owner>(e).player : core::PlayerId{};
}

bool has_room(const GameData& data, std::span<const ItemSlot> slots, std::uint32_t item_id) {
    const ItemDef* def = data.item(item_id);
    return slot_for_item(slots, item_id, def != nullptr && def->charges > 0) < slots.size();
}

// Where the hero walks to: the drop point, the receiver, the item on the ground (the order was checked: they exist).
Vec3 goal_of(const World& world, const ItemOrder& order) {
    return order.kind == ItemOrder::kDrop ? order.point : position_of(world, order.target);
}

std::uint32_t failure_argument(const ItemOrder& order) {
    return order.kind == ItemOrder::kPickUp ? components::kItemSlots : order.slot;
}

ItemResult refuse(EventBuffer* events, const World& world, Entity hero, ItemResult result, std::uint32_t argument) {
    if (events != nullptr) {
        SimEvent ev;
        ev.type = SimEvent::Type::ItemFailed;
        ev.source = hero;
        if (on_map(world, hero)) ev.position = position_of(world, hero);
        ev.value = static_cast<Scalar>(result);
        ev.value2 = static_cast<Scalar>(argument);
        events->emit(ev);
    }
    return result;
}

// The order acts (checked by the caller: check_item_order is Ok and the hero is within reach).
void act(World& world, const GameData& data, Scalar dt, std::uint64_t tick, EventBuffer* events, Entity hero,
         const ItemOrder& order) {
    switch (order.kind) {
        case ItemOrder::kDrop: {
            ItemSlot& held = world.get<components::Inventory>(hero).slots[order.slot];
            GroundItem lying;
            lying.item = held;
            lying.owner = owner_of(world, hero);
            lying.team = world.get<components::Team>(hero).id;
            held = ItemSlot{};
            const Entity e = world.create_entity();
            world.emplace<components::Position>(e, components::Position{order.point});
            world.emplace<GroundItem>(e, lying);
            emit(events, SimEvent::Type::ItemDropped, hero, e, order.point, static_cast<Scalar>(lying.item.item));
            break;
        }
        case ItemOrder::kGive: {
            ItemSlot& held = world.get<components::Inventory>(hero).slots[order.slot];
            const ItemSlot given = held;
            (void)put_item(data, world.get<components::Inventory>(order.target).slots, given);  // room checked
            held = ItemSlot{};
            emit(events, SimEvent::Type::ItemGiven, hero, order.target, position_of(world, hero),
                 static_cast<Scalar>(given.item));
            break;
        }
        case ItemOrder::kPickUp: {
            if (world.has<components::Rune>(order.target)) {
                take_rune(world, data, dt, tick, events, hero, order.target);
                break;
            }
            const GroundItem lying = world.get<GroundItem>(order.target);
            const Vec3 where = position_of(world, order.target);
            const std::size_t slot = put_item(data, world.get<components::Inventory>(hero).slots, lying.item);
            world.destroy_entity(order.target);
            emit(events, SimEvent::Type::ItemPickedUp, hero, Entity{}, where, static_cast<Scalar>(lying.item.item),
                 static_cast<Scalar>(slot));
            break;
        }
        default: break;
    }
}

// Gives `hero` the order: it ends its other orders, then walks unless already within reach (item_order_system acts
// this tick then).
ItemResult start(World& world, const GameData& data, EventBuffer* events, Entity hero, ItemOrder order) {
    const ItemResult checked = check_item_order(world, data, hero, order);
    if (checked != ItemResult::Ok) return refuse(events, world, hero, checked, failure_argument(order));
    if (world.has<components::Chase>(hero)) world.remove<components::Chase>(hero);
    if (world.has<components::AttackMove>(hero)) world.remove<components::AttackMove>(hero);
    systems::stop_walking(world, hero);
    const Vec3 goal = goal_of(world, order);
    if (!within(position_of(world, hero), goal, data.economy().item_reach)) {
        world.emplace<components::Destination>(hero, components::Destination{goal, order.speed, 0.0});  // routed at 2a
    }
    order.ticks_since_plan = 0;
    world.emplace<ItemOrder>(hero, order);
    return ItemResult::Ok;
}

}  // namespace

ItemResult check_item_order(const World& world, const GameData& data, Entity hero, const ItemOrder& order) {
    if (!on_map(world, hero) || !world.has<components::Inventory>(hero) || !world.has<components::Owner>(hero) ||
        !world.has<components::Team>(hero)) {
        return ItemResult::NoHero;
    }
    const core::PlayerId owner = owner_of(world, hero);
    if (order.kind == ItemOrder::kPickUp) {
        if (on_map(world, order.target) && world.has<components::Rune>(order.target)) {
            return can_take_runes(world, hero) ? ItemResult::Ok : ItemResult::NoHero;
        }
        if (!on_map(world, order.target) || !world.has<GroundItem>(order.target)) return ItemResult::BadTarget;
        const GroundItem& lying = world.get<GroundItem>(order.target);
        if (lying.owner != owner) return ItemResult::BadTarget;  // only the owner's units pick it up (for now)
        return has_room(data, world.get<components::Inventory>(hero).slots, lying.item.item) ? ItemResult::Ok
                                                                                              : ItemResult::InventoryFull;
    }
    if (order.kind != ItemOrder::kDrop && order.kind != ItemOrder::kGive) return ItemResult::BadTarget;
    if (order.slot >= components::kItemSlots) return ItemResult::BadSlot;
    const ItemSlot& held = world.get<components::Inventory>(hero).slots[order.slot];
    if (held.item == 0 || held.item != order.item) return ItemResult::EmptySlot;  // emptied or moved since the order
    if (order.kind == ItemOrder::kDrop) return ItemResult::Ok;
    if (order.target == hero || !on_map(world, order.target) || owner_of(world, order.target) != owner) {
        return ItemResult::BadTarget;
    }
    if (!world.has<components::Inventory>(order.target)) return ItemResult::BadTarget;  // carries no items (a creep)
    return has_room(data, world.get<components::Inventory>(order.target).slots, held.item) ? ItemResult::Ok
                                                                                           : ItemResult::InventoryFull;
}

ItemResult order_drop_item(World& world, const GameData& data, EventBuffer* events, Entity hero, std::uint32_t slot,
                           Vec3 point, Scalar speed) {
    ItemOrder order;
    order.kind = ItemOrder::kDrop;
    order.slot = slot;
    order.point = point;
    order.speed = speed;
    if (slot < components::kItemSlots && world.is_alive(hero) && world.has<components::Inventory>(hero)) {
        order.item = world.get<components::Inventory>(hero).slots[slot].item;
    }
    return start(world, data, events, hero, order);
}

ItemResult order_give_item(World& world, const GameData& data, EventBuffer* events, Entity hero, std::uint32_t slot,
                           Entity receiver, Scalar speed) {
    if (world.is_alive(receiver) && world.has<components::Courier>(receiver)) {
        // The courier comes for it; the hero goes on with what it does.
        const ItemResult result = courier_collect(world, data, receiver, hero, slot);
        return result == ItemResult::Ok ? result : refuse(events, world, hero, result, slot);
    }
    ItemOrder order;
    order.kind = ItemOrder::kGive;
    order.slot = slot;
    order.target = receiver;
    order.speed = speed;
    if (slot < components::kItemSlots && world.is_alive(hero) && world.has<components::Inventory>(hero)) {
        order.item = world.get<components::Inventory>(hero).slots[slot].item;
    }
    return start(world, data, events, hero, order);
}

ItemResult order_pick_up_item(World& world, const GameData& data, EventBuffer* events, Entity hero,
                              Entity item_on_ground, Scalar speed) {
    ItemOrder order;
    order.kind = ItemOrder::kPickUp;
    order.target = item_on_ground;
    order.speed = speed;
    return start(world, data, events, hero, order);
}

void cancel_item_order(World& world, Entity unit) {
    if (world.is_alive(unit) && world.has<ItemOrder>(unit)) world.remove<ItemOrder>(unit);
}

namespace systems {

void item_order_system(World& world, const GameData& data, nav::PathPlanner* planner, Scalar dt, std::uint64_t tick,
                       EventBuffer* events) {
    std::vector<Entity> heroes;  // collected first: orders end and entities are created / destroyed below
    world.each<ItemOrder>([&heroes](Entity e, const ItemOrder&) { heroes.push_back(e); });
    const Scalar reach = data.economy().item_reach;

    for (const Entity e : heroes) {
        ItemOrder order = world.get<ItemOrder>(e);
        const ItemResult checked = check_item_order(world, data, e, order);
        if (checked != ItemResult::Ok) {
            world.remove<ItemOrder>(e);
            stop_walking(world, e);
            (void)refuse(events, world, e, checked, failure_argument(order));
            continue;
        }
        const Vec3 goal = goal_of(world, order);
        if (within(position_of(world, e), goal, reach)) {
            world.remove<ItemOrder>(e);
            stop_walking(world, e);
            act(world, data, dt, tick, events, e, order);
            continue;
        }
        // A walk to a point / an item on the ground that ended short of it (blocked, unreachable): the order fails.
        if (order.kind != ItemOrder::kGive && !world.has<components::Destination>(e)) {
            world.remove<ItemOrder>(e);
            (void)refuse(events, world, e, ItemResult::OutOfRange, failure_argument(order));
            continue;
        }
        // Still walking: re-aim at a goal that moved (a receiver walking / flying), at most every few ticks.
        if (order.ticks_since_plan < components::Chase::kMinReplanTicks) ++order.ticks_since_plan;
        const bool aimed = world.has<components::Destination>(e) &&
                           (world.get<components::Destination>(e).target - goal).length() <= kChaseReplanDistance;
        if (!aimed && order.ticks_since_plan >= components::Chase::kMinReplanTicks) {
            if (world.has<components::Path>(e)) world.remove<components::Path>(e);
            world.emplace<components::Destination>(e, components::Destination{goal, order.speed, 0.0});
            if (planner != nullptr) planner->plan(world, e);
            order.ticks_since_plan = 0;
        }
        world.get<ItemOrder>(e) = order;
    }
}

}  // namespace systems

}  // namespace thalassa::sim
