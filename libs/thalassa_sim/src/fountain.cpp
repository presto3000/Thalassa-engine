#include "thalassa/sim/fountain.hpp"

#include <algorithm>
#include <vector>

#include "thalassa/core/math/vector.hpp"
#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"

namespace thalassa::sim {

using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;

namespace {

struct Fountain {
    Vec3 position{0.0, 0.0, 0.0};
    std::int32_t team = -1;
};

std::vector<Fountain> fountains(const World& world) {
    std::vector<Fountain> out;
    world.each<components::Building>([&](Entity e, const components::Building& b) {
        if ((b.flags & kUnitFlagFountain) == 0 || !world.has<components::Team>(e) || !world.has<components::Position>(e)) return;
        out.push_back({world.get<components::Position>(e).value, world.get<components::Team>(e).id});
    });
    return out;
}

bool restored_by_any(const World& world, const std::vector<Fountain>& all, Scalar radius, Entity unit) {
    if (!world.has<components::Position>(unit) || !world.has<components::Team>(unit) || is_building(world, unit)) return false;
    const Vec3 at = world.get<components::Position>(unit).value;
    const std::int32_t team = world.get<components::Team>(unit).id;
    return std::any_of(all.begin(), all.end(), [&](const Fountain& f) {
        const Scalar dx = f.position.x - at.x;
        const Scalar dy = f.position.y - at.y;
        return f.team == team && dx * dx + dy * dy <= radius * radius;
    });
}

}  // namespace

bool at_fountain(const World& world, const GameData& data, Entity unit) {
    return world.is_alive(unit) && restored_by_any(world, fountains(world), data.economy().fountain_radius, unit);
}

namespace systems {

void fountain_system(World& world, const GameData& data, Scalar tick_duration_seconds) {
    const std::vector<Fountain> all = fountains(world);
    if (all.empty()) return;
    const EconomyRules& rules = data.economy();
    world.each<components::Health>([&](Entity e, components::Health& health) {
        if (health.current <= 0.0 || !restored_by_any(world, all, rules.fountain_radius, e)) return;
        health.current =
            std::min(health.max, health.current + health.max * rules.fountain_health_regen_pct * tick_duration_seconds);
        if (world.has<components::Mana>(e)) {
            components::Mana& mana = world.get<components::Mana>(e);
            mana.current =
                std::min(mana.max, mana.current + mana.max * rules.fountain_mana_regen_pct * tick_duration_seconds);
        }
    });
}

}  // namespace systems

}  // namespace thalassa::sim
