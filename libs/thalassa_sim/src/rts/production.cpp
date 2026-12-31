#include <algorithm>
#include <cmath>
#include <vector>

#include "rts_internal.hpp"
#include "thalassa/core/math/strictfp.hpp"
#include "thalassa/sim/ticks.hpp"

// Production (rts.hpp; StarCraft 2): Command::Train -> components::Production -> production_system.
namespace thalassa::sim::rts {

using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;
using namespace detail;

namespace {

// Where a new unit appears: just outside the building's outline, on the side of the rally point ("south" without one).
Vec3 exit_point(const World& world, Entity building, const UnitDef& made, const components::Production& production) {
    const Vec3 center = position_of(world, building);
    Vec3 direction{0.0, -1.0, 0.0};
    if (production.has_rally != 0) {
        const Scalar dx = production.rally.x - center.x;
        const Scalar dy = production.rally.y - center.y;
        const Scalar length = core::math::strictfp::sqrt(dx * dx + dy * dy);
        if (length > 1.0e-6) direction = Vec3{dx / length, dy / length, 0.0};
    }
    Scalar to_edge = 0.0;
    if (world.has<components::Obstacle>(building)) {
        const components::Obstacle& ob = world.get<components::Obstacle>(building);
        if (ob.shape == components::Obstacle::kBox) {
            const Scalar tx = std::fabs(direction.x) > 1.0e-9 ? ob.half_x / std::fabs(direction.x) : 1.0e9;
            const Scalar ty = std::fabs(direction.y) > 1.0e-9 ? ob.half_y / std::fabs(direction.y) : 1.0e9;
            to_edge = std::min(tx, ty);
        } else {
            to_edge = ob.half_x;
        }
    }
    return center + direction * (to_edge + made.radius + 0.3);
}

}  // namespace

namespace systems {

void production_system(World& world, const GameData& data, const CommandContext& context,
                       std::vector<Entity>& route_requests) {
    const Scalar dt = context.tick_duration_seconds;
    std::vector<Entity> buildings;  // collected first: units are created below
    world.each<components::Production>([&buildings](Entity e, const components::Production&) { buildings.push_back(e); });

    for (const Entity b : buildings) {
        if (!on_map(world, b) || world.has<components::Construction>(b)) continue;
        components::Production production = world.get<components::Production>(b);
        if (production.count == 0) continue;
        const UnitDef* made = data.unit(production.queue[0]);  // checked by train()
        const core::PlayerId player = owner_of(world, b);
        if (made == nullptr) continue;
        if (production.started == 0) {
            const Supply have = supply(world, data, player);
            if (have.used + made->supply_cost > have.cap) continue;  // waits for supply (StarCraft 2)
            production.started = 1;
            production.ticks_left = std::max(1u, seconds_to_ticks(made->build_seconds, dt));
        }
        --production.ticks_left;
        if (production.ticks_left > 0) {
            world.get<components::Production>(b) = production;
            continue;
        }
        // Done: the next one in the queue follows (it takes its supply when it starts).
        const Vec3 exit = exit_point(world, b, *made, production);
        for (std::uint32_t i = 0; i + 1 < production.count; ++i) production.queue[i] = production.queue[i + 1];
        production.queue[--production.count] = 0;
        production.started = 0;
        world.get<components::Production>(b) = production;

        const std::int32_t team = world.has<components::Team>(b) ? world.get<components::Team>(b).id : -1;
        const std::vector<Entity> spawned =
            apply_commands(world, {Command::spawn_from_def(made->id, exit, player, team)}, &context);
        if (spawned.empty()) continue;
        const Entity unit = spawned.front();
        emit(context.events, SimEvent::Type::UnitTrained, b, unit, exit, static_cast<Scalar>(made->id), 0.0);
        if (production.has_rally == 0) continue;
        const bool to_field = on_map(world, production.rally_target) &&
                              world.has<components::ResourceField>(production.rally_target) &&
                              is_worker(world, data, unit);
        if (to_field) {
            if (order_harvest(world, data, context.events, unit, production.rally_target) == RtsResult::Ok) {
                route_requests.push_back(unit);
            }
        } else {
            (void)apply_commands(world, {Command::move_to(unit, production.rally, made->move_speed)}, &context);
            route_requests.push_back(unit);
        }
    }
}

}  // namespace systems

}  // namespace thalassa::sim::rts
