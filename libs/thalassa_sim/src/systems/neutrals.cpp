#include "thalassa/sim/systems/neutrals.hpp"

#include <algorithm>
#include <vector>

#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/spatial_index.hpp"
#include "thalassa/sim/ticks.hpp"
#include "thalassa/sim/nav/path_planner.hpp"
#include "thalassa/sim/systems/movement.hpp"

namespace thalassa::sim {

using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;

namespace {

using Scalar = core::Scalar;

// Whole ticks covering `seconds`, capped below the schedule marker.
std::uint32_t camp_ticks(Scalar seconds, Scalar dt) {
    return std::min(seconds_to_ticks(seconds, dt), components::NeutralCamp::kOnSchedule - 1u);
}

// Where a camp's units appear around its center (meters), in CampDef entry order: fixed offsets, no randomness.
constexpr Scalar kCampOffsets[kMaxCampUnits][2] = {{0.0, 0.0}, {1.2, 0.7}, {-1.2, 0.7}, {0.9, -1.0}, {-0.9, -1.0}};

bool alive_unit(const World& world, Entity e) {
    return world.is_alive(e) && world.has<components::Health>(e) && world.get<components::Health>(e).current > 0.0 &&
           world.has<components::Position>(e);
}

Scalar move_speed_of(const World& world, const GameData& data, Entity e) {
    if (world.has<components::UnitInfo>(e)) {
        const UnitDef* def = data.unit(world.get<components::UnitInfo>(e).def_id);
        if (def != nullptr) return def->move_speed;
    }
    return 5.0;
}

void aggro(World& world, const GameData& data, Entity e, Entity target) {
    systems::stop_walking(world, e);
    components::Chase chase;
    chase.target = target;
    chase.speed = move_speed_of(world, data, e);
    chase.last_seen = world.get<components::Position>(target).value;
    world.emplace<components::Chase>(e, chase);
    components::NeutralAI& ai = world.get<components::NeutralAI>(e);
    ai.state = components::NeutralAI::kAggro;
    ai.target = target;
}

void go_home(World& world, const GameData& data, nav::PathPlanner* planner, Entity e) {
    if (world.has<components::Chase>(e)) world.remove<components::Chase>(e);
    if (world.has<components::Path>(e)) world.remove<components::Path>(e);
    components::NeutralAI& ai = world.get<components::NeutralAI>(e);
    ai.state = components::NeutralAI::kReturning;
    ai.target = Entity{};
    world.emplace<components::Destination>(e, components::Destination{ai.home, move_speed_of(world, data, e), 0.5});
    if (planner != nullptr) planner->plan(world, e);
}

}  // namespace

Entity spawn_camp(World& world, std::uint32_t camp_def, const Vec3& center, Scalar radius, Scalar first_spawn_seconds,
                  Scalar tick_duration_seconds) {
    const Entity e = world.create_entity();
    components::NeutralCamp camp;
    camp.center = center;
    camp.radius = radius;
    camp.def = camp_def;
    camp.ticks_to_spawn = first_spawn_seconds < 0.0 ? components::NeutralCamp::kOnSchedule
                                                    : camp_ticks(first_spawn_seconds, tick_duration_seconds);
    world.emplace<components::NeutralCamp>(e, camp);
    return e;
}

namespace systems {

bool is_passive_neutral(const World& world, Entity entity) {
    return world.has<components::NeutralAI>(entity) &&
           world.get<components::NeutralAI>(entity).state != components::NeutralAI::kAggro;
}

void neutral_camp_system(World& world, const GameData& data, const SpatialIndex& spatial_index,
                         const CommandContext& context, std::uint64_t tick) {
    const Scalar dt = context.tick_duration_seconds;
    const EconomyRules& rules = data.economy();
    const std::uint64_t interval = std::max<std::uint32_t>(1u, camp_ticks(rules.neutral_respawn_seconds, dt));
    const std::uint64_t first = camp_ticks(rules.neutral_first_spawn_seconds, dt);

    std::vector<Entity> camps;
    world.each<components::NeutralCamp>([&](Entity e, const components::NeutralCamp&) { camps.push_back(e); });
    std::vector<Entity> found;  // reused by every area check
    for (const Entity e : camps) {
        components::NeutralCamp camp = world.get<components::NeutralCamp>(e);  // a copy: spawning adds entities
        if (camp.ticks_to_spawn == components::NeutralCamp::kOnSchedule) {
            // The next moment first + k x interval at or after this tick.
            const std::uint64_t wait = tick <= first ? first - tick : (interval - (tick - first) % interval) % interval;
            camp.ticks_to_spawn = static_cast<std::uint32_t>(wait);
        }
        if (camp.ticks_to_spawn != 0) {
            --camp.ticks_to_spawn;
            world.get<components::NeutralCamp>(e) = camp;
            continue;
        }
        camp.ticks_to_spawn = static_cast<std::uint32_t>(interval - 1);
        world.get<components::NeutralCamp>(e) = camp;

        // Dota's spawn box: any living unit inside it (a stack that stayed, a hero, a creep) blocks the spawn; a flyer
        // (a courier passing over) does not stand in it.
        found.clear();
        spatial_index.query_radius(camp.center, camp.radius, found);
        bool occupied = false;
        for (const Entity other : found) {
            occupied = occupied || (alive_unit(world, other) && !world.has<components::Obstacle>(other) &&
                                    !world.has<components::Flying>(other));
        }
        const CampDef* def = data.camp(camp.def);
        if (occupied || def == nullptr) continue;
        std::vector<Command> spawns;
        for (std::uint32_t i = 0; i < kMaxCampUnits; ++i) {
            if (def->units[i] == 0) continue;
            const Vec3 at = camp.center + Vec3{kCampOffsets[i][0], kCampOffsets[i][1], 0.0};
            spawns.push_back(Command::spawn_from_def(def->units[i], at, core::PlayerId{}, components::kNeutralTeam));
        }
        (void)apply_commands(world, spawns, &context);
    }
}

void neutral_ai_system(World& world, const GameData& data, nav::PathPlanner* planner) {
    const EconomyRules& rules = data.economy();
    const Scalar leash_sq = rules.neutral_leash_radius * rules.neutral_leash_radius;
    const Scalar camp_sq = rules.neutral_camp_radius * rules.neutral_camp_radius;
    const Scalar home_sq = kNeutralHomeRadius * kNeutralHomeRadius;

    std::vector<Entity> neutrals;
    world.each<components::NeutralAI>([&](Entity e, const components::NeutralAI&) { neutrals.push_back(e); });

    // 1. Who was hurt since the last tick, and by which living enemy.
    struct Hurt {
        Entity neutral;
        Entity attacker;
    };
    std::vector<Hurt> hurt;
    for (const Entity e : neutrals) {
        if (!world.has<components::Health>(e) || !world.has<components::LastAttacker>(e) || !world.has<components::Team>(e)) {
            continue;
        }
        if (!(world.get<components::Health>(e).current < world.get<components::NeutralAI>(e).seen_health)) continue;
        const Entity attacker = world.get<components::LastAttacker>(e).attacker;
        if (alive_unit(world, attacker) && world.has<components::Team>(attacker) &&
            world.get<components::Team>(attacker).id != world.get<components::Team>(e).id) {
            hurt.push_back(Hurt{e, attacker});
        }
    }
    // The camp of each hurt neutral (itself included) goes after its attacker, unless already after a living target.
    for (const Hurt& h : hurt) {
        const Vec3 home = world.get<components::NeutralAI>(h.neutral).home;
        for (const Entity m : neutrals) {
            const components::NeutralAI& mate = world.get<components::NeutralAI>(m);
            if ((mate.home - home).length_sq() > camp_sq) continue;
            if (mate.state == components::NeutralAI::kAggro && alive_unit(world, mate.target)) continue;
            if (world.has<components::Position>(m)) aggro(world, data, m, h.attacker);
        }
    }

    // 2-3. Leash and the walk home.
    for (const Entity e : neutrals) {
        const components::NeutralAI ai = world.get<components::NeutralAI>(e);
        if (ai.state == components::NeutralAI::kAggro) {
            const bool chasing = world.has<components::Chase>(e) && world.get<components::Chase>(e).target == ai.target;
            const bool in_leash = alive_unit(world, ai.target) &&
                                  (world.get<components::Position>(ai.target).value - ai.home).length_sq() <= leash_sq;
            if (!chasing || !in_leash) go_home(world, data, planner, e);
        } else if (ai.state == components::NeutralAI::kReturning && world.has<components::Position>(e)) {
            if ((world.get<components::Position>(e).value - ai.home).length_sq() <= home_sq) {
                systems::stop_walking(world, e);
                world.get<components::NeutralAI>(e).state = components::NeutralAI::kIdle;
            } else if (!world.has<components::Destination>(e)) {
                go_home(world, data, planner, e);
            }
        }
        if (world.has<components::Health>(e)) {
            world.get<components::NeutralAI>(e).seen_health = world.get<components::Health>(e).current;
        }
    }
}

}  // namespace systems
}  // namespace thalassa::sim
