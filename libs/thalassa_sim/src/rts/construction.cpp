#include <algorithm>
#include <vector>

#include "rts_internal.hpp"
#include "thalassa/sim/footprint.hpp"
#include "thalassa/sim/systems/movement.hpp"
#include "thalassa/sim/ticks.hpp"

// Construction (rts.hpp; StarCraft 2, Protoss style): Command::Build -> components::BuildOrder -> build_order_system
// starts the building (components::Construction) -> construction_system finishes it.
namespace thalassa::sim::rts {

using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;
using namespace detail;

RtsResult order_build(World& world, const GameData& data, const CommandContext& context, Entity worker,
                      std::uint32_t building_def, const Vec3& site) {
    EventBuffer* events = context.events;
    if (!on_map(world, worker) || !owner_of(world, worker).is_valid()) {
        return refuse(events, world, worker, RtsResult::NotOwned, building_def);
    }
    if (!is_worker(world, data, worker)) return refuse(events, world, worker, RtsResult::NotAWorker, building_def);
    const UnitDef* builder = def_of(world, data, worker);
    const UnitDef* building = data.unit(building_def);
    if (building == nullptr || !lists(*builder, building_def) || !(building->footprint_half_x > 0.0)) {
        return refuse(events, world, worker, RtsResult::CannotProduce, building_def);
    }
    if (!can_afford(world, owner_of(world, worker), *building)) {
        return refuse(events, world, worker, RtsResult::NotEnoughResources, building_def);
    }
    // Units standing on the site do not refuse the order: they may walk away before the worker arrives.
    if (check_build_site(world, context.map, context.rules, *building, site, false) != RtsResult::Ok) {
        return refuse(events, world, worker, RtsResult::Blocked, building_def);
    }
    end_other_orders(world, worker);
    components::BuildOrder order;
    order.site = site;
    order.speed = builder->move_speed;
    order.def = building_def;
    world.emplace<components::BuildOrder>(worker, order);
    const Scalar reach = radius_of(world, worker) + data.rts().build_reach;
    if (distance_to_footprint(site, footprint_of(*building), position_of(world, worker)) > reach) {
        world.emplace<components::Destination>(worker, components::Destination{site, order.speed, 0.0});  // routed at 2a
    }
    return RtsResult::Ok;
}

namespace systems {

void build_order_system(World& world, const GameData& data, const CommandContext& context) {
    const RtsRules& rules = data.rts();
    const Scalar dt = context.tick_duration_seconds;
    const std::uint32_t wait_ticks = seconds_to_ticks(rules.build_wait_seconds, dt);
    std::vector<Entity> workers;  // collected first: buildings are created below
    world.each<components::BuildOrder>([&workers](Entity e, const components::BuildOrder&) { workers.push_back(e); });

    for (const Entity e : workers) {
        if (!on_map(world, e) || !world.has<components::BuildOrder>(e)) continue;
        components::BuildOrder order = world.get<components::BuildOrder>(e);
        const UnitDef* def = data.unit(order.def);  // checked by order_build
        const Scalar reach = radius_of(world, e) + rules.build_reach;
        if (def == nullptr) {
            world.remove<components::BuildOrder>(e);
            continue;
        }
        if (distance_to_footprint(order.site, footprint_of(*def), position_of(world, e)) > reach) {
            if (!world.has<components::Destination>(e)) {  // the walk ended short of the site
                world.remove<components::BuildOrder>(e);
                (void)refuse(context.events, world, e, RtsResult::Unreachable, order.def);
            }
            continue;
        }
        sim::systems::stop_walking(world, e);
        const core::PlayerId player = owner_of(world, e);
        if (!can_afford(world, player, *def)) {
            world.remove<components::BuildOrder>(e);
            (void)refuse(context.events, world, e, RtsResult::NotEnoughResources, order.def);
            continue;
        }
        if (check_build_site(world, context.map, context.rules, *def, order.site, true) != RtsResult::Ok) {
            // Only units in the way: wait for them a little.
            const bool only_units = check_build_site(world, context.map, context.rules, *def, order.site, false) ==
                                    RtsResult::Ok;
            if (only_units && order.ticks_waited < wait_ticks) {
                ++order.ticks_waited;
                world.get<components::BuildOrder>(e) = order;
                continue;
            }
            world.remove<components::BuildOrder>(e);
            (void)refuse(context.events, world, e, RtsResult::Blocked, order.def);
            continue;
        }
        world.remove<components::BuildOrder>(e);
        (void)pay(world, player, *def);
        const std::int32_t team = world.has<components::Team>(e) ? world.get<components::Team>(e).id : -1;
        const std::vector<Entity> made =
            apply_commands(world, {Command::spawn_from_def(def->id, order.site, player, team)}, &context);
        if (made.empty()) continue;
        const Entity building = made.front();
        components::Construction construction;
        construction.ticks_total = std::max(1u, seconds_to_ticks(def->build_seconds, dt));
        world.emplace<components::Construction>(building, construction);
        components::Health& health = world.get<components::Health>(building);
        health.current = health.max * rules.construction_start_health;
        emit(context.events, SimEvent::Type::ConstructionStarted, e, building, order.site, static_cast<Scalar>(def->id),
             0.0);
    }
}

void construction_system(World& world, const GameData& data, EventBuffer* events) {
    const Scalar start = data.rts().construction_start_health;
    std::vector<Entity> sites;
    world.each<components::Construction>([&sites](Entity e, const components::Construction&) { sites.push_back(e); });
    for (const Entity e : sites) {
        components::Construction& construction = world.get<components::Construction>(e);
        ++construction.ticks_done;
        if (world.has<components::Health>(e)) {  // the rest of its health comes evenly over the build time
            components::Health& health = world.get<components::Health>(e);
            const Scalar growth = health.max * (1.0 - start) / static_cast<Scalar>(construction.ticks_total);
            health.current = std::min(health.max, health.current + growth);
        }
        if (construction.ticks_done < construction.ticks_total) continue;
        world.remove<components::Construction>(e);
        const UnitDef* def = def_of(world, data, e);
        emit(events, SimEvent::Type::ConstructionCompleted, Entity{}, e,
             world.has<components::Position>(e) ? position_of(world, e) : Vec3{0.0, 0.0, 0.0},
             def != nullptr ? static_cast<Scalar>(def->id) : 0.0, 0.0);
    }
}

}  // namespace systems

}  // namespace thalassa::sim::rts
