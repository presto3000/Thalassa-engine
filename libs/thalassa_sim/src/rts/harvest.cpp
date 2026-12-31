#include <algorithm>
#include <vector>

#include "rts_internal.hpp"
#include "thalassa/sim/nav/path_planner.hpp"
#include "thalassa/sim/systems/movement.hpp"
#include "thalassa/sim/ticks.hpp"

// Harvesting (rts.hpp; StarCraft 2): Command::Harvest -> components::Harvest -> harvest_system.
namespace thalassa::sim::rts {

using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;
using namespace detail;

namespace {

constexpr std::uint32_t kRetryTicks = 30;   // a walk that stopped short of its goal is tried again after this
constexpr std::uint32_t kMaxAttempts = 5;   // ... this many times, then the order ends (Unreachable)

// The goal of the walk the order is on: the field or the drop-off (invalid: none to walk to).
Entity goal_of(const components::Harvest& order) {
    return order.state == components::Harvest::kToDropOff ? order.drop_off : order.field;
}

// Delivers the worker's load to its player.
void deliver(World& world, EventBuffer* events, Entity worker, Entity drop_off) {
    if (!world.has<components::Cargo>(worker)) return;
    const components::Cargo load = world.get<components::Cargo>(worker);
    world.remove<components::Cargo>(worker);
    const Entity player = find_player(world, owner_of(world, worker));
    if (!player.is_valid() || load.kind >= components::kResourceKinds || load.amount <= 0) return;
    components::PlayerResources& held = world.get<components::PlayerResources>(player);
    held.amount[load.kind] += load.amount;
    held.gathered[load.kind] += static_cast<std::uint32_t>(load.amount);
    emit(events, SimEvent::Type::ResourcesDelivered, worker, drop_off, position_of(world, worker),
         static_cast<Scalar>(load.amount), static_cast<Scalar>(load.kind));
}

// The load is gathered: the field gives what it has left (and is gone once empty).
void finish_gathering(World& world, const GameData& data, EventBuffer* events, Entity worker, Entity field_entity) {
    components::ResourceField& field = world.get<components::ResourceField>(field_entity);
    const std::int32_t take = std::min(data.rts().gather_amount[field.kind], field.amount);
    field.amount -= take;
    field.worker = Entity{};
    world.emplace<components::Cargo>(worker, components::Cargo{field.kind, take});
    if (field.amount <= 0) {
        emit(events, SimEvent::Type::ResourceDepleted, Entity{}, field_entity, position_of(world, field_entity), 0.0, 0.0);
        world.destroy_entity(field_entity);  // its space opens at the next obstacle sync
    }
}

}  // namespace

namespace detail {

bool field_taken(const World& world, Entity field, Entity worker) {
    if (!world.is_alive(field) || !world.has<components::ResourceField>(field)) return false;
    const Entity other = world.get<components::ResourceField>(field).worker;
    if (!other.is_valid() || other == worker || !world.is_alive(other) || !world.has<components::Harvest>(other)) {
        return false;
    }
    const components::Harvest& order = world.get<components::Harvest>(other);
    return order.field == field && order.state == components::Harvest::kGathering;
}

void end_harvest(World& world, Entity worker) {
    if (world.has<components::Harvest>(worker)) {
        const components::Harvest& order = world.get<components::Harvest>(worker);
        if (order.state == components::Harvest::kGathering && world.is_alive(order.field) &&
            world.has<components::ResourceField>(order.field) &&
            world.get<components::ResourceField>(order.field).worker == worker) {
            world.get<components::ResourceField>(order.field).worker = Entity{};
        }
        world.remove<components::Harvest>(worker);
    }
    if (world.has<components::Phasing>(worker)) world.remove<components::Phasing>(worker);
}

void walk_to(World& world, nav::PathPlanner* planner, Entity unit, const Vec3& goal, Scalar speed) {
    if (world.has<components::Path>(unit)) world.remove<components::Path>(unit);
    world.emplace<components::Destination>(unit, components::Destination{goal, speed, 0.0});
    if (planner != nullptr && !world.has<components::Flying>(unit)) planner->plan(world, unit);
}

}  // namespace detail

RtsResult order_harvest(World& world, const GameData& data, EventBuffer* events, Entity worker, Entity target) {
    if (!on_map(world, worker) || !owner_of(world, worker).is_valid()) {
        return refuse(events, world, worker, RtsResult::NotOwned, 0);
    }
    if (!is_worker(world, data, worker)) return refuse(events, world, worker, RtsResult::NotAWorker, 0);
    const core::PlayerId player = owner_of(world, worker);
    const bool field = on_map(world, target) && world.has<components::ResourceField>(target);
    const bool drop_off = is_drop_off(world, target, player);
    const bool carrying = world.has<components::Cargo>(worker);
    if (!field && !(drop_off && carrying)) return refuse(events, world, worker, RtsResult::BadTarget, 0);

    end_other_orders(world, worker);
    components::Harvest order;
    order.speed = def_of(world, data, worker)->move_speed;
    order.field = field ? target : Entity{};
    // StarCraft 2: a worker that carries a load delivers it first.
    order.state = carrying ? components::Harvest::kToDropOff : components::Harvest::kToField;
    if (order.state == components::Harvest::kToDropOff) {
        order.drop_off = drop_off ? target : nearest_drop_off(world, player, position_of(world, worker));
    }
    world.emplace<components::Harvest>(worker, order);
    if (!world.has<components::Phasing>(worker)) world.emplace<components::Phasing>(worker, components::Phasing{});
    const Entity goal = goal_of(order);
    if (on_map(world, goal)) {  // routed at step 2a of the tick
        world.emplace<components::Destination>(worker,
                                               components::Destination{position_of(world, goal), order.speed, 0.0});
    }
    return RtsResult::Ok;
}

namespace systems {

void harvest_system(World& world, const GameData& data, nav::PathPlanner* planner, EventBuffer* events, Scalar dt) {
    const RtsRules& rules = data.rts();
    const std::uint32_t gather_ticks = std::max(1u, seconds_to_ticks(rules.gather_seconds, dt));
    std::vector<Entity> workers;  // collected first: fields are emptied and removed below
    world.each<components::Harvest>([&workers](Entity e, const components::Harvest&) { workers.push_back(e); });

    for (const Entity e : workers) {
        if (!on_map(world, e) || !world.has<components::Harvest>(e)) continue;
        components::Harvest order = world.get<components::Harvest>(e);
        const core::PlayerId player = owner_of(world, e);
        const Vec3 at = position_of(world, e);
        const Scalar reach = radius_of(world, e) + rules.harvest_reach;

        // The goal of the current leg disappeared (a field ran out, a drop-off fell): pick the nearest other one.
        if (order.state != components::Harvest::kToDropOff &&
            (!on_map(world, order.field) || !world.has<components::ResourceField>(order.field))) {
            order.field = nearest_field(world, at, rules.field_search_radius, e);
            if (!order.field.is_valid()) {  // nothing left nearby: the order ends
                end_harvest(world, e);
                sim::systems::stop_walking(world, e);
                continue;
            }
            order.state = components::Harvest::kToField;
            order.attempts = 0;
            walk_to(world, planner, e, position_of(world, order.field), order.speed);
        }
        if (order.state == components::Harvest::kToDropOff && !is_drop_off(world, order.drop_off, player)) {
            order.drop_off = nearest_drop_off(world, player, at);
            order.attempts = 0;
            if (order.drop_off.is_valid()) {
                walk_to(world, planner, e, position_of(world, order.drop_off), order.speed);
            } else {
                sim::systems::stop_walking(world, e);  // no drop-off: it waits with its load
            }
        }

        switch (order.state) {
            case components::Harvest::kGathering: {
                if (order.ticks_left > 0) --order.ticks_left;
                if (order.ticks_left > 0) break;
                finish_gathering(world, data, events, e, order.field);
                order.state = components::Harvest::kToDropOff;
                order.attempts = 0;
                order.drop_off = nearest_drop_off(world, player, at);
                if (order.drop_off.is_valid()) walk_to(world, planner, e, position_of(world, order.drop_off), order.speed);
                break;
            }
            case components::Harvest::kToField:
            case components::Harvest::kWaiting:
            case components::Harvest::kToDropOff: {
                const Entity goal = goal_of(order);
                if (!goal.is_valid()) break;  // waiting for a drop-off
                if (outline_distance(world, goal, at) <= reach) {
                    sim::systems::stop_walking(world, e);
                    order.attempts = 0;
                    order.ticks_left = 0;
                    if (order.state == components::Harvest::kToDropOff) {
                        deliver(world, events, e, goal);
                        if (!on_map(world, order.field) || !world.has<components::ResourceField>(order.field)) {
                            order.field = nearest_field(world, at, rules.field_search_radius, e);
                        }
                        if (!order.field.is_valid()) {
                            end_harvest(world, e);
                            continue;
                        }
                        order.state = components::Harvest::kToField;
                        walk_to(world, planner, e, position_of(world, order.field), order.speed);
                    } else if (field_taken(world, order.field, e)) {
                        // StarCraft 2: another worker gathers here; take a free field nearby, else wait for this one.
                        const Entity other = nearest_field(world, at, rules.field_search_radius, e, order.field);
                        if (other.is_valid() && !field_taken(world, other, e)) {
                            order.field = other;
                            order.state = components::Harvest::kToField;
                            walk_to(world, planner, e, position_of(world, other), order.speed);
                        } else {
                            order.state = components::Harvest::kWaiting;
                        }
                    } else {
                        world.get<components::ResourceField>(order.field).worker = e;
                        order.state = components::Harvest::kGathering;
                        order.ticks_left = gather_ticks;
                    }
                    break;
                }
                if (world.has<components::Destination>(e)) break;  // still walking
                // The walk stopped short of the goal (blocked, crowded): try again a few times, then give up.
                if (order.state == components::Harvest::kWaiting) order.state = components::Harvest::kToField;
                if (order.ticks_left > 0) {
                    --order.ticks_left;
                } else if (order.attempts >= kMaxAttempts) {
                    end_harvest(world, e);
                    (void)refuse(events, world, e, RtsResult::Unreachable, 0);
                    continue;
                } else {
                    ++order.attempts;
                    order.ticks_left = kRetryTicks;
                    walk_to(world, planner, e, position_of(world, goal), order.speed);
                }
                break;
            }
            default: break;
        }
        if (world.has<components::Harvest>(e)) world.get<components::Harvest>(e) = order;
    }
}

}  // namespace systems

}  // namespace thalassa::sim::rts
