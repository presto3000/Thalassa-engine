#include "thalassa/sim/courier.hpp"

#include <vector>

#include "thalassa/core/math/vector.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/systems/movement.hpp"

namespace thalassa::sim {

using components::Courier;
using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;

namespace {

bool carries_items(const Courier& courier) {
    for (const components::ItemSlot& slot : courier.slots) {
        if (slot.item != 0) return true;
    }
    return false;
}

bool stash_has_items(const components::Stash* stash) {
    if (stash == nullptr) return false;
    for (const components::ItemSlot& slot : stash->slots) {
        if (slot.item != 0) return true;
    }
    return false;
}

core::PlayerId owner_of(const World& world, Entity e) {
    return world.has<components::Owner>(e) ? world.get<components::Owner>(e).player : core::PlayerId{};
}

// The player's hero, if it stands on the map (alive: a dead hero has no Position).
Entity hero_on_map(const World& world, core::PlayerId player) {
    const Entity hero = player.is_valid() ? hero_of(world, player) : Entity{};
    return hero.is_valid() && world.has<components::Position>(hero) ? hero : Entity{};
}

bool within(const Vec3& a, const Vec3& b, Scalar reach) {  // on the ground: height ignored
    const Scalar dx = a.x - b.x;
    const Scalar dy = a.y - b.y;
    return dx * dx + dy * dy <= reach * reach;
}

Scalar move_speed_of(const World& world, const GameData& data, Entity e) {
    const UnitDef* def = world.has<components::UnitInfo>(e) ? data.unit(world.get<components::UnitInfo>(e).def_id) : nullptr;
    return def != nullptr ? def->move_speed : 0.0;
}

// Flies the courier toward `target` (a straight line: flyers are never routed). Arrival radius 0, like a move order.
void fly_to(World& world, const GameData& data, Entity courier, const Vec3& target) {
    world.emplace<components::Destination>(courier,
                                           components::Destination{target, move_speed_of(world, data, courier), 0.0});
}

CourierResult refuse(EventBuffer* events, const World& world, Entity courier, CourierResult result, std::uint32_t order) {
    const Vec3 where = world.is_alive(courier) && world.has<components::Position>(courier)
                           ? world.get<components::Position>(courier).value
                           : Vec3{0.0, 0.0, 0.0};
    emit(events, SimEvent::Type::CourierFailed, courier, Entity{}, where, static_cast<Scalar>(result),
         static_cast<Scalar>(order));
    return result;
}

}  // namespace

CourierResult courier_order(World& world, const GameData& data, EventBuffer* events, Entity courier,
                            std::uint32_t order) {
    if (!world.is_alive(courier) || !world.has<Courier>(courier) || !world.has<components::Position>(courier) ||
        world.get<Courier>(courier).dead != 0) {
        return refuse(events, world, courier, CourierResult::NoCourier, order);
    }
    if (order > kCourierReturn) return refuse(events, world, courier, CourierResult::BadOrder, order);
    Courier& c = world.get<Courier>(courier);
    for (std::uint32_t& item : c.collect) item = 0;  // a new order drops a collection
    if (order == kCourierReturn) {
        c.state = Courier::kReturning;
        c.hero = Entity{};
        systems::stop_walking(world, courier);
        fly_to(world, data, courier, c.home);
        return CourierResult::Ok;
    }
    const core::PlayerId player = owner_of(world, courier);
    const bool from_stash = stash_has_items(stash_of(world, player));
    if (!from_stash && !carries_items(c)) {
        return refuse(events, world, courier, CourierResult::NothingToDeliver, order);
    }
    const Entity hero = hero_on_map(world, player);
    if (!hero.is_valid()) return refuse(events, world, courier, CourierResult::NoHero, order);
    c.state = from_stash ? Courier::kToStash : Courier::kToHero;
    c.hero = hero;
    systems::stop_walking(world, courier);  // courier_system gives it the first leg this tick
    return CourierResult::Ok;
}

void cancel_courier_order(World& world, Entity courier) {
    if (!world.is_alive(courier) || !world.has<Courier>(courier)) return;
    Courier& c = world.get<Courier>(courier);
    c.state = Courier::kIdle;
    c.hero = Entity{};
    for (std::uint32_t& item : c.collect) item = 0;
}

ItemResult courier_collect(World& world, const GameData& data, Entity courier, Entity hero, std::uint32_t slot) {
    if (!world.is_alive(hero) || !world.has<components::Inventory>(hero) || !world.has<components::Position>(hero)) {
        return ItemResult::NoHero;
    }
    if (slot >= components::kItemSlots) return ItemResult::BadSlot;
    const components::ItemSlot& held = world.get<components::Inventory>(hero).slots[slot];
    if (held.item == 0) return ItemResult::EmptySlot;
    if (!world.is_alive(courier) || !world.has<Courier>(courier) || !world.has<components::Position>(courier) ||
        world.get<Courier>(courier).dead != 0 || owner_of(world, courier) != owner_of(world, hero)) {
        return ItemResult::BadTarget;
    }
    Courier& c = world.get<Courier>(courier);
    if (c.state != Courier::kCollect || c.hero != hero) {
        for (std::uint32_t& item : c.collect) item = 0;  // a collection from another hero / after a delivery: anew
    }
    // Room for what it carries plus everything it was given (a copy filled as the courier would fill it).
    components::ItemSlot room[components::kCourierSlots];
    for (std::uint32_t i = 0; i < components::kCourierSlots; ++i) room[i] = c.slots[i];
    const components::Inventory& inventory = world.get<components::Inventory>(hero);
    for (std::uint32_t s = 0; s < components::kItemSlots; ++s) {
        const bool given = s == slot || (c.collect[s] != 0 && inventory.slots[s].item == c.collect[s]);
        if (given && put_item(data, room, inventory.slots[s]) == components::kCourierSlots) return ItemResult::InventoryFull;
    }
    c.collect[slot] = held.item;
    c.hero = hero;
    if (c.state != Courier::kCollect) {
        c.state = Courier::kCollect;
        systems::stop_walking(world, courier);  // courier_system aims it at the hero this tick
    }
    return ItemResult::Ok;
}

namespace systems {

void courier_system(World& world, const GameData& data, EventBuffer* events) {
    const Scalar reach = data.economy().courier_reach;
    std::vector<Entity> couriers;  // collected first: Destinations are added and removed below
    world.each<Courier>([&couriers](Entity e, const Courier& c) {
        if (c.dead == 0 && c.state != Courier::kIdle) couriers.push_back(e);
    });

    for (const Entity e : couriers) {
        if (!world.has<components::Position>(e)) continue;
        const Vec3 at = world.get<components::Position>(e).value;
        Courier c = world.get<Courier>(e);  // a copy: written back at the end

        if (c.state == Courier::kToStash) {
            if (within(at, c.home, reach)) {
                components::Stash* stash = stash_of(world, owner_of(world, e));
                if (stash != nullptr) (void)transfer_items(data, stash->slots, c.slots);
                c.state = carries_items(c) ? Courier::kToHero : Courier::kReturning;
            } else {
                fly_to(world, data, e, c.home);
            }
        }
        if (c.state == Courier::kToHero) {
            const bool hero_here = world.is_alive(c.hero) && world.has<components::Position>(c.hero) &&
                                   world.has<components::Inventory>(c.hero);
            if (!hero_here) {
                c.state = Courier::kReturning;  // the hero died: home with the items
            } else {
                const Vec3 hero_at = world.get<components::Position>(c.hero).value;
                if (within(at, hero_at, reach)) {
                    const std::uint32_t handed = transfer_items(data, c.slots, world.get<components::Inventory>(c.hero).slots);
                    emit(events, SimEvent::Type::ItemsDelivered, e, c.hero, hero_at, static_cast<Scalar>(handed), 0.0);
                    c.state = Courier::kReturning;  // what did not fit flies home again
                } else {
                    fly_to(world, data, e, hero_at);  // after the hero, wherever it walks
                }
            }
        }
        if (c.state == Courier::kCollect) {
            const bool hero_here = world.is_alive(c.hero) && world.has<components::Position>(c.hero) &&
                                   world.has<components::Inventory>(c.hero);
            if (!hero_here) {
                c.state = Courier::kReturning;  // the hero died: nothing to take
            } else {
                const Vec3 hero_at = world.get<components::Position>(c.hero).value;
                if (within(at, hero_at, reach)) {
                    // Takes what is still where it was given (moved / used since: left with the hero).
                    components::Inventory& inventory = world.get<components::Inventory>(c.hero);
                    for (std::uint32_t s = 0; s < components::kItemSlots; ++s) {
                        components::ItemSlot& held = inventory.slots[s];
                        if (c.collect[s] == 0 || held.item != c.collect[s]) continue;
                        if (put_item(data, c.slots, held) == components::kCourierSlots) continue;  // no room left
                        emit(events, SimEvent::Type::ItemGiven, c.hero, e, hero_at, static_cast<Scalar>(held.item), 0.0);
                        held = components::ItemSlot{};
                    }
                    c.state = Courier::kReturning;
                } else {
                    fly_to(world, data, e, hero_at);  // after the hero, wherever it walks
                }
            }
            if (c.state != Courier::kCollect) {
                for (std::uint32_t& item : c.collect) item = 0;
            }
        }
        if (c.state == Courier::kReturning) {
            c.hero = Entity{};
            if (within(at, c.home, 0.0)) {  // home (a flight lands exactly on its target)
                c.state = Courier::kIdle;
                stop_walking(world, e);
            } else {
                fly_to(world, data, e, c.home);
            }
        }
        world.get<Courier>(e) = c;
    }
}

}  // namespace systems

}  // namespace thalassa::sim
