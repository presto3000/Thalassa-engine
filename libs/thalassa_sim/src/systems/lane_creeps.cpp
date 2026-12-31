#include "thalassa/sim/systems/lane_creeps.hpp"

#include <vector>

#include "thalassa/core/math/vector.hpp"
#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/footprint.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/stats.hpp"
#include "thalassa/sim/systems/attack_move.hpp"
#include "thalassa/sim/ticks.hpp"
#include "thalassa/sim/vision.hpp"
#include "thalassa/sim/systems/movement.hpp"

namespace thalassa::sim::systems {

using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;
using components::AttackMove;
using components::Chase;
using components::LaneCreepAI;

namespace {

bool is_hero(const World& world, Entity e) {
    return world.has<components::UnitInfo>(e) &&
           world.get<components::UnitInfo>(e).kind == static_cast<std::uint32_t>(components::UnitKind::Hero);
}

// `target` is something `self` may fight now: alive, on another team, seen by its team, not protected.
bool fightable(const World& world, const Vision* vision, Entity self, Entity target) {
    return world.is_alive(target) && world.has<components::Position>(target) && world.has<components::Health>(target) &&
           world.get<components::Health>(target).current > 0.0 && world.has<components::Team>(target) &&
           world.get<components::Team>(target).id != world.get<components::Team>(self).id &&
           can_see(world, vision, self, target) && !is_invulnerable(world, target);
}

// Ends the chase (and its walk): attack_move_system picks the next target or walks on along the lane this tick.
void drop_chase(World& world, Entity e) {
    if (world.has<Chase>(e)) world.remove<Chase>(e);
    stop_walking(world, e);
}

void chase(World& world, Entity e, Entity target) {
    stop_walking(world, e);
    AttackMove& order = world.get<AttackMove>(e);
    order.phase = AttackMove::kFighting;
    Chase c;
    c.target = target;
    c.speed = order.speed;
    c.last_seen = world.get<components::Position>(target).value;
    world.emplace<Chase>(e, c);
}

// `target` stands farther than the leash from where the creep left its lane (attack distance: a building's outline).
bool past_leash(const World& world, const GameData& data, const LaneCreepAI& ai, Entity target) {
    return world.has<components::Position>(target) &&
           attack_distance(world, target, ai.anchor) > data.economy().lane_creep_leash_radius;
}

// A lane creep these rules act on: walking its lane on an attack-move, able to fight.
bool on_lane(const World& world, Entity e) {
    return world.has<AttackMove>(e) && world.has<components::Position>(e) && world.has<components::Team>(e) &&
           world.has<components::CombatStats>(e);
}

}  // namespace

int lane_creep_target_class(const World& world, const GameData& data, Entity self, Entity candidate) {
    if (!world.has<LaneCreepAI>(self)) return 0;
    const LaneCreepAI& ai = world.get<LaneCreepAI>(self);
    if (past_leash(world, data, ai, candidate)) return kNotAcquirable;  // it would lead the creep away from its lane
    if (ai.given_up_ticks > 0 && candidate == ai.given_up && world.has<components::Position>(self) &&
        attack_distance(world, candidate, world.get<components::Position>(self).value) > get_stats(world, self).attack_range) {
        return kNotAcquirable;  // given up: hit only if it stands within reach
    }
    if (world.has<components::Building>(candidate)) return 3;
    if (world.has<components::Courier>(candidate)) return 2;
    if (is_hero(world, candidate)) return 1;
    return 0;
}

void draw_lane_creep_aggro(World& world, const GameData& data, const Vision* vision, Entity attacker, Entity target,
                           core::Scalar tick_duration_seconds) {
    if (!is_hero(world, attacker) || !world.is_alive(target) || !world.has<components::Team>(attacker) ||
        !world.has<components::Team>(target) || !world.has<components::Position>(attacker)) {
        return;
    }
    const std::int32_t attacker_team = world.get<components::Team>(attacker).id;
    const std::int32_t target_team = world.get<components::Team>(target).id;

    std::vector<Entity> creeps;
    world.each<LaneCreepAI>([&creeps](Entity e, LaneCreepAI&) { creeps.push_back(e); });

    if (target_team == attacker_team) {
        // A deny attempt: the creeps aggroed on this hero lose interest (Dota's de-aggro).
        for (const Entity e : creeps) {
            LaneCreepAI& ai = world.get<LaneCreepAI>(e);
            if (ai.aggro_ticks > 0 && ai.aggro_target == attacker) {
                ai.aggro_ticks = 0;
                ai.aggro_target = Entity{};
                if (world.has<Chase>(e) && world.get<Chase>(e).target == attacker && world.has<AttackMove>(e)) {
                    drop_chase(world, e);
                }
            }
        }
        return;
    }
    if (!is_hero(world, target)) return;

    const EconomyRules& rules = data.economy();
    const std::uint32_t ticks = seconds_to_ticks(rules.lane_creep_aggro_seconds, tick_duration_seconds);
    const core::Scalar radius_sq = rules.lane_creep_aggro_radius * rules.lane_creep_aggro_radius;
    const Vec3 at = world.get<components::Position>(attacker).value;
    for (const Entity e : creeps) {
        if (!on_lane(world, e) || world.get<components::Team>(e).id != target_team) continue;
        if ((world.get<components::Position>(e).value - at).length_sq() > radius_sq) continue;
        if (!fightable(world, vision, e, attacker)) continue;
        LaneCreepAI& ai = world.get<LaneCreepAI>(e);
        ai.aggro_target = attacker;
        ai.aggro_ticks = ticks;
    }
}

void lane_creep_system(World& world, const GameData& data, const Vision* vision, core::Scalar tick_duration_seconds) {
    std::vector<Entity> creeps;
    world.each<LaneCreepAI>([&creeps](Entity e, LaneCreepAI&) { creeps.push_back(e); });
    const std::uint32_t give_up_ticks = seconds_to_ticks(data.economy().lane_creep_give_up_seconds, tick_duration_seconds);

    for (const Entity e : creeps) {
        LaneCreepAI ai = world.get<LaneCreepAI>(e);
        // 1. Timers; a walking creep's leash follows it.
        if (ai.given_up_ticks > 0 && --ai.given_up_ticks == 0) ai.given_up = Entity{};
        bool aggro_ended = false;
        if (ai.aggro_ticks > 0 && --ai.aggro_ticks == 0) aggro_ended = true;

        if (!on_lane(world, e)) {
            ai.aggro_ticks = 0;
            ai.aggro_target = Entity{};
            ai.chased = Entity{};
            ai.chase_ticks = 0;
            world.get<LaneCreepAI>(e) = ai;
            continue;
        }
        if (world.get<AttackMove>(e).phase == AttackMove::kWalking) ai.anchor = world.get<components::Position>(e).value;

        // 2. Hero aggro.
        if (ai.aggro_ticks > 0 && !fightable(world, vision, e, ai.aggro_target)) {
            ai.aggro_ticks = 0;  // dead, hidden or protected: the aggro is over
            aggro_ended = true;
        }
        if (ai.aggro_ticks > 0) {
            if (!world.has<Chase>(e) || world.get<Chase>(e).target != ai.aggro_target) chase(world, e, ai.aggro_target);
            world.get<LaneCreepAI>(e) = ai;
            continue;
        }
        if (aggro_ended) {
            // The hero that pulled it is let go like a chase given up: the creep walks back instead of picking it again.
            if (world.has<Chase>(e) && world.get<Chase>(e).target == ai.aggro_target) drop_chase(world, e);
            ai.given_up = ai.aggro_target;
            ai.given_up_ticks = give_up_ticks;
            ai.aggro_target = Entity{};
        }

        // 3. Giving up a chase: too far, past the leash, or a hero chased for long enough.
        const Entity target = world.has<Chase>(e) ? world.get<Chase>(e).target : Entity{};
        if (target != ai.chased) {
            ai.chased = target;
            ai.chase_ticks = 0;
        }
        if (target.is_valid() && world.is_alive(target) && world.has<components::Position>(target)) {
            ++ai.chase_ticks;
            const core::Scalar distance = attack_distance(world, target, world.get<components::Position>(e).value);
            const bool hero_too_long = is_hero(world, target) && ai.chase_ticks >= give_up_ticks;
            if (distance > acquisition_range(world, data, e) || past_leash(world, data, ai, target) || hero_too_long) {
                drop_chase(world, e);
                ai.given_up = target;
                ai.given_up_ticks = give_up_ticks;
                ai.chased = Entity{};
                ai.chase_ticks = 0;
            }
        }
        world.get<LaneCreepAI>(e) = ai;
    }
}

}  // namespace thalassa::sim::systems
