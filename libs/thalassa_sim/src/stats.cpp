#include "thalassa/sim/stats.hpp"

#include <vector>

namespace thalassa::sim {

using components::CombatStats;
using components::Defense;
using components::Stats;
using core::ecs::Entity;
using core::ecs::World;

Stats derive_stats(const World& world, Entity e) {
    Stats s;
    if (world.has<CombatStats>(e)) {
        const CombatStats& c = world.get<CombatStats>(e);
        s.attack_damage = c.attack_damage;
        s.attack_range = c.attack_range;
        s.attack_cooldown_seconds = c.attack_cooldown_seconds;
    }
    if (world.has<Defense>(e)) {
        const Defense& d = world.get<Defense>(e);
        s.armor = d.armor;
        s.magic_resist = d.magic_resist;
    }
    // A2: fold the unit's modifiers in here (additive first, then multiplicative, in entity order).
    return s;
}

Stats get_stats(const World& world, Entity e) {
    if (world.has<Stats>(e)) return world.get<Stats>(e);
    return derive_stats(world, e);
}

core::Scalar speed_scale(const World& world, Entity e) {
    return world.has<Stats>(e) ? world.get<Stats>(e).speed_scale : 1.0;
}

namespace systems {

void stats_system(World& world) {
    // Collected first: emplacing into the Stats pool while iterating another pool is not allowed.
    std::vector<Entity> units;
    world.each<components::Health>([&units](Entity e, const components::Health&) { units.push_back(e); });
    for (const Entity e : units) {
        const Stats fresh = derive_stats(world, e);
        if (world.has<Stats>(e)) {
            world.get<Stats>(e) = fresh;
        } else {
            world.emplace<Stats>(e, fresh);
        }
    }
}

}  // namespace systems
}  // namespace thalassa::sim
