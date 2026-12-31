#include "thalassa/sim/trees.hpp"

#include <vector>

#include "thalassa/sim/components.hpp"
#include "thalassa/sim/spatial_index.hpp"

namespace thalassa::sim {

using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;

namespace {

// Units are never wider than this (meters): the spatial query around a regrowing tree reaches them all.
constexpr Scalar kMaxUnitRadius = 2.0;

components::Obstacle footprint_of(const components::Tree& tree) {
    components::Obstacle ob;
    ob.half_x = tree.radius;
    ob.half_y = tree.radius;
    ob.shape = components::Obstacle::kCircle;
    return ob;
}

}  // namespace

bool is_standing_tree(const World& world, Entity e) {
    return world.is_alive(e) && world.has<components::Tree>(e) && world.has<components::Obstacle>(e);
}

bool cut_tree(World& world, Entity tree, std::uint32_t regrow_ticks, EventBuffer* events) {
    if (!is_standing_tree(world, tree)) return false;
    world.remove<components::Obstacle>(tree);
    world.get<components::Tree>(tree).regrow_ticks = regrow_ticks;
    emit(events, SimEvent::Type::TreeCut, Entity{}, tree, world.get<components::Position>(tree).value);
    return true;
}

std::uint32_t cut_trees_around(World& world, const Vec3& center, Scalar radius, std::uint32_t regrow_ticks,
                               EventBuffer* events) {
    std::vector<Entity> in_reach;
    const Scalar reach_sq = radius * radius;
    world.each<components::Tree, components::Obstacle>(
        [&](Entity e, const components::Tree&, const components::Obstacle&) {
            const Vec3 p = world.get<components::Position>(e).value;
            const Scalar dx = p.x - center.x;
            const Scalar dy = p.y - center.y;
            if (dx * dx + dy * dy <= reach_sq) in_reach.push_back(e);
        });
    std::uint32_t cut = 0;
    for (const Entity e : in_reach) cut += cut_tree(world, e, regrow_ticks, events) ? 1u : 0u;
    return cut;
}

namespace systems {

void tree_system(World& world, const SpatialIndex& units, EventBuffer* events) {
    std::vector<Entity> regrown;
    std::vector<Entity> nearby;
    world.each<components::Tree>([&](Entity e, components::Tree& tree) {
        if (world.has<components::Obstacle>(e)) return;  // standing
        if (tree.regrow_ticks > 0) {
            --tree.regrow_ticks;
            return;
        }
        // Due: grow back unless a unit stands in the footprint (Dota waits until the spot is free).
        const Vec3 p = world.get<components::Position>(e).value;
        nearby.clear();
        units.query_radius(p, tree.radius + kMaxUnitRadius, nearby);
        for (const Entity u : nearby) {
            if (!world.is_alive(u) || !world.has<components::Radius>(u)) continue;
            const Vec3 q = world.get<components::Position>(u).value;
            const Scalar reach = tree.radius + world.get<components::Radius>(u).value;
            const Scalar dx = q.x - p.x;
            const Scalar dy = q.y - p.y;
            if (dx * dx + dy * dy < reach * reach) return;  // occupied: try again next tick
        }
        regrown.push_back(e);
    });
    // Added after the pass: each<Tree> iterates the live Tree pool, and emplacing an Obstacle does not touch it, but
    // keeping structural changes out of the callback is the rule (docs/milestone2_combat_design.md).
    for (const Entity e : regrown) {
        world.emplace<components::Obstacle>(e, footprint_of(world.get<components::Tree>(e)));
        emit(events, SimEvent::Type::TreeRegrown, Entity{}, e, world.get<components::Position>(e).value);
    }
}

}  // namespace systems

Entity spawn_tree(World& world, const Vec3& position, Scalar radius) {
    const Entity e = world.create_entity();
    world.emplace<components::Position>(e, components::Position{position});
    components::Tree tree;
    tree.radius = radius;
    world.emplace<components::Tree>(e, tree);
    world.emplace<components::Obstacle>(e, footprint_of(tree));
    return e;
}

}  // namespace thalassa::sim
