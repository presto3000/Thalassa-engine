#include "thalassa/sim/systems/lane_waves.hpp"

#include <algorithm>
#include <vector>

#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/ticks.hpp"

namespace thalassa::sim {

using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;

namespace {

using Scalar = core::Scalar;

constexpr Scalar kWaveSpacing = 1.4;   // meters between creeps of a row
constexpr Scalar kRangedBehind = 2.5;  // meters the ranged row stands behind the melee row

// A creep's order speed: its UnitDef's (def units walk at their def's speed anyway, rule 5).
Scalar move_speed_of(const World& world, const GameData& data, Entity e) {
    const UnitDef* def = world.has<components::UnitInfo>(e) ? data.unit(world.get<components::UnitInfo>(e).def_id) : nullptr;
    return def != nullptr ? def->move_speed : 5.0;
}

// The lane's direction at its spawn point (towards its second point), on the ground; +X for a one-point lane.
Vec3 lane_forward(const components::LaneSpawner& lane) {
    if (lane.point_count < 2) return Vec3{1.0, 0.0, 0.0};
    const Vec3 d = lane.points[1] - lane.points[0];
    const Scalar length = Vec3{d.x, d.y, 0.0}.length();
    return length > 1.0e-9 ? Vec3{d.x / length, d.y / length, 0.0} : Vec3{1.0, 0.0, 0.0};
}

bool is_ranged(const GameData& data, std::uint32_t unit_def) {
    const UnitDef* def = data.unit(unit_def);
    return def != nullptr && def->attack_kind == components::AttackProfile::kRanged;
}

void spawn_wave(World& world, const GameData& data, const CommandContext& context, Entity lane_entity,
                std::vector<Entity>& route_requests) {
    components::LaneSpawner& lane = world.get<components::LaneSpawner>(lane_entity);
    ++lane.waves_sent;
    const WaveDef* wave = data.wave(lane.wave);
    if (wave == nullptr) return;
    const components::LaneSpawner spawner = lane;  // a copy: spawning adds entities (pool storage may move)

    std::uint32_t melee = 0;
    std::uint32_t ranged = 0;
    for (const std::uint32_t unit : wave->units) {
        if (unit != 0) ++(is_ranged(data, unit) ? ranged : melee);
    }
    const Vec3 forward = lane_forward(spawner);
    const Vec3 side{-forward.y, forward.x, 0.0};
    std::vector<Command> spawns;
    std::uint32_t melee_index = 0;
    std::uint32_t ranged_index = 0;
    for (const std::uint32_t unit : wave->units) {
        if (unit == 0) continue;
        const bool back_row = is_ranged(data, unit);
        const std::uint32_t row_size = back_row ? ranged : melee;
        const std::uint32_t index = back_row ? ranged_index++ : melee_index++;
        // Centered across the lane: offsets -(n-1)/2 .. (n-1)/2 spacings.
        const Scalar across = (static_cast<Scalar>(index) - 0.5 * static_cast<Scalar>(row_size - 1)) * kWaveSpacing;
        const Vec3 at = spawner.points[0] + side * across - (back_row ? forward * kRangedBehind : Vec3{0.0, 0.0, 0.0});
        spawns.push_back(Command::spawn_from_def(unit, at, core::PlayerId{}, spawner.team));
    }
    const std::vector<Entity> creeps = apply_commands(world, spawns, &context);
    if (spawner.point_count < 2) return;  // a lane without a way to walk: the wave stands at its spawn

    std::vector<Command> orders;
    orders.reserve(creeps.size());
    for (const Entity creep : creeps) {
        if (!world.is_alive(creep)) continue;
        world.emplace<components::LaneWalk>(creep, components::LaneWalk{lane_entity, 1, 0});
        orders.push_back(Command::attack_move_to(creep, spawner.points[1], move_speed_of(world, data, creep)));
    }
    (void)apply_commands(world, orders, &context);
    for (const Command& order : orders) route_requests.push_back(order.entity);
}

void steer_creeps(World& world, const GameData& data, const CommandContext& context, std::vector<Entity>& route_requests) {
    const Scalar reach = data.economy().lane_waypoint_reach;
    const Scalar reach_sq = reach * reach;
    std::vector<Entity> walkers;
    world.each<components::LaneWalk>([&](Entity e, const components::LaneWalk&) { walkers.push_back(e); });
    std::vector<Command> orders;
    for (const Entity e : walkers) {
        components::LaneWalk& walk = world.get<components::LaneWalk>(e);
        if (!world.is_alive(walk.lane) || !world.has<components::LaneSpawner>(walk.lane)) {
            world.remove<components::LaneWalk>(e);
            continue;
        }
        if (!world.has<components::Position>(e)) continue;
        const components::LaneSpawner& lane = world.get<components::LaneSpawner>(walk.lane);
        if (walk.waypoint >= lane.point_count) continue;
        const Vec3 at = world.get<components::Position>(e).value;
        const Vec3 to = lane.points[walk.waypoint] - at;
        const bool reached = to.x * to.x + to.y * to.y <= reach_sq;
        const bool last = walk.waypoint + 1 >= lane.point_count;
        const bool idle = !world.has<components::AttackMove>(e) && !world.has<components::Chase>(e);
        if (reached) {
            if (last) continue;  // at the end of its lane: it stays and fights whatever comes
            ++walk.waypoint;     // on to the next waypoint, fighting on the way
        } else if (!idle) {
            continue;  // walking (or fighting) towards its waypoint
        }  // else: its walk ended short of the waypoint (the crowd gave up): walk there again
        orders.push_back(Command::attack_move_to(e, lane.points[walk.waypoint], move_speed_of(world, data, e)));
    }
    (void)apply_commands(world, orders, &context);
    for (const Command& order : orders) route_requests.push_back(order.entity);
}

}  // namespace

Entity find_lane(const World& world, std::int32_t team, std::uint32_t lane) {
    Entity found{};
    world.each<components::LaneSpawner>([&](Entity e, const components::LaneSpawner& spawner) {
        if (spawner.team == team && spawner.lane == lane && !found.is_valid()) found = e;
    });
    return found;
}

Entity add_lane_point(World& world, const GameData& data, std::int32_t team, std::uint32_t lane, std::uint32_t wave,
                      const Vec3& point) {
    const Entity found = find_lane(world, team, lane);
    if (found.is_valid()) {
        components::LaneSpawner& spawner = world.get<components::LaneSpawner>(found);
        if (spawner.point_count >= components::kMaxLanePoints) return Entity{};
        spawner.points[spawner.point_count++] = point;
        return found;
    }
    if (data.wave(wave) == nullptr) return Entity{};
    const Entity e = world.create_entity();
    components::LaneSpawner spawner;
    spawner.points[0] = point;
    spawner.point_count = 1;
    spawner.team = team;
    spawner.lane = lane;
    spawner.wave = wave;
    world.emplace<components::LaneSpawner>(e, spawner);
    return e;
}

namespace systems {

void lane_wave_system(World& world, const GameData& data, const CommandContext& context, std::uint64_t tick,
                      std::vector<Entity>& route_requests) {
    const EconomyRules& rules = data.economy();
    const std::uint64_t first = seconds_to_ticks(rules.lane_first_wave_seconds, context.tick_duration_seconds);
    const std::uint64_t interval =
        std::max<std::uint64_t>(1u, seconds_to_ticks(rules.lane_wave_interval_seconds, context.tick_duration_seconds));
    if (!match_result(world).has_value() && tick >= first && (tick - first) % interval == 0) {
        std::vector<Entity> lanes;
        world.each<components::LaneSpawner>([&](Entity e, const components::LaneSpawner&) { lanes.push_back(e); });
        for (const Entity lane : lanes) spawn_wave(world, data, context, lane, route_requests);
    }
    if (tick % kLaneSteerTicks == 0) steer_creeps(world, data, context, route_requests);
}

}  // namespace systems

}  // namespace thalassa::sim
