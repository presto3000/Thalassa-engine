#include "thalassa/sim/modifiers.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "thalassa/sim/damage.hpp"

namespace thalassa::sim {

using components::Modifier;
using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;

const ModifierCatalog& builtin_catalog() {
    static const ModifierCatalog catalog = [] {
        ModifierCatalog c;
        ModifierDef d;

        d = {};
        d.id = kModPoison; d.name = "poison"; d.duration_seconds = 8.0; d.stacking = Stacking::Refresh;
        d.pulse_interval_seconds = 1.0; d.pulse_damage = 20.0; d.pulse_type = components::DamageType::Magical;
        c.add(d);

        d = {};
        d.id = kModSlow; d.name = "slow"; d.duration_seconds = 4.0; d.move_speed_pct = -0.3;
        c.add(d);

        d = {};
        d.id = kModStun; d.name = "stun"; d.duration_seconds = 2.0; d.state_flags = kStateStunned;
        d.dispel = DispelLevel::Strong;
        c.add(d);

        d = {};
        d.id = kModRoot; d.name = "root"; d.duration_seconds = 3.0; d.state_flags = kStateRooted;
        c.add(d);

        d = {};
        d.id = kModSilence; d.name = "silence"; d.duration_seconds = 4.0; d.state_flags = kStateSilenced;
        c.add(d);

        d = {};
        d.id = kModDisarm; d.name = "disarm"; d.duration_seconds = 4.0; d.state_flags = kStateDisarmed;
        c.add(d);

        d = {};
        d.id = kModArmorBreak; d.name = "armor break"; d.duration_seconds = 10.0; d.stacking = Stacking::Stack;
        d.max_stacks = 5; d.armor_add = -1.0;
        c.add(d);

        d = {};
        d.id = kModHaste; d.name = "haste"; d.duration_seconds = 6.0; d.debuff = false;
        d.move_speed_pct = 0.25; d.attack_speed_pct = 0.3;
        c.add(d);
        return c;
    }();
    return catalog;
}

namespace {

std::int32_t ticks_for(Scalar seconds, Scalar dt) {
    if (!(seconds > 0.0) || !(dt > 0.0)) return 0;
    const Scalar t = std::ceil(seconds / dt - 1e-9);
    return t < 1.0 ? 1 : static_cast<std::int32_t>(t);
}

// Existing instance of `def` on `target`: the one with the lowest entity index (there is at most one unless Independent).
Entity find_existing(World& world, Entity target, std::uint32_t def) {
    Entity best{};
    world.each<Modifier>([&](Entity e, const Modifier& m) {
        if (m.target == target && m.def == def && (!best.is_valid() || e.index() < best.index())) best = e;
    });
    return best;
}

}  // namespace

Entity apply_modifier(World& world, const ModifierCatalog& catalog, const ModifierApplication& app, Scalar dt) {
    const ModifierDef* def = catalog.find(app.def);
    if (def == nullptr || !world.is_alive(app.target) || !world.has<components::Health>(app.target)) return Entity{};

    const std::int32_t duration = ticks_for(app.duration_seconds > 0.0 ? app.duration_seconds : def->duration_seconds, dt);
    if (duration <= 0) return Entity{};

    std::int32_t source_team = -1;
    std::uint32_t source_player = 0xFFFFFFFFu;
    if (world.is_alive(app.source)) {
        if (world.has<components::Team>(app.source)) source_team = world.get<components::Team>(app.source).id;
        if (world.has<components::Owner>(app.source)) source_player = world.get<components::Owner>(app.source).player.value();
    }

    if (def->stacking != Stacking::Independent) {
        const Entity existing = find_existing(world, app.target, app.def);
        if (existing.is_valid()) {
            Modifier& m = world.get<Modifier>(existing);
            if (def->stacking == Stacking::Stack) {
                m.stacks = std::min(m.stacks + 1, std::max(1, def->max_stacks));
                m.ticks_left = duration;
            } else {
                m.ticks_left = std::max(m.ticks_left, duration);
            }
            m.source = app.source;
            m.source_team = source_team;
            m.source_player = source_player;
            return existing;
        }
    }

    Modifier m;
    m.target = app.target;
    m.source = app.source;
    m.def = app.def;
    m.ticks_left = duration;
    m.stacks = 1;
    m.pulse_interval = ticks_for(def->pulse_interval_seconds, dt);
    m.pulse_ticks_left = m.pulse_interval;
    m.source_team = source_team;
    m.source_player = source_player;
    const Entity e = world.create_entity();
    world.emplace<Modifier>(e, m);
    return e;
}

std::size_t dispel_debuffs(World& world, const ModifierCatalog& catalog, Entity target, DispelLevel level) {
    std::vector<Entity> doomed;
    world.each<Modifier>([&](Entity e, const Modifier& m) {
        if (m.target != target) return;
        const ModifierDef* def = catalog.find(m.def);
        if (def == nullptr || !def->debuff || def->dispel == DispelLevel::None) return;
        if (def->dispel == DispelLevel::Strong && level != DispelLevel::Strong) return;
        doomed.push_back(e);
    });
    for (const Entity e : doomed) world.destroy_entity(e);
    return doomed.size();
}

namespace systems {

void modifier_system(World& world, const ModifierCatalog& catalog) {
    // Entity order, collected first (pulses destroy / change other pools while we work).
    std::vector<Entity> all;
    world.each<Modifier>([&all](Entity e, const Modifier&) { all.push_back(e); });
    std::sort(all.begin(), all.end(), [](Entity a, Entity b) { return a.index() < b.index(); });

    for (const Entity e : all) {
        if (!world.is_alive(e) || !world.has<Modifier>(e)) continue;
        Modifier m = world.get<Modifier>(e);
        const ModifierDef* def = catalog.find(m.def);
        if (def == nullptr || !world.is_alive(m.target)) {
            world.destroy_entity(e);
            continue;
        }

        --m.ticks_left;
        if (m.pulse_interval > 0) {
            --m.pulse_ticks_left;
            if (m.pulse_ticks_left <= 0) {
                m.pulse_ticks_left = m.pulse_interval;
                DamageInstance damage;
                damage.source = m.source;
                damage.target = m.target;
                damage.amount = def->pulse_damage * static_cast<Scalar>(m.stacks);
                damage.type = def->pulse_type;
                damage.source_team = m.source_team;
                damage.source_player = m.source_player;
                (void)apply_damage(world, damage);
            }
        }
        if (m.ticks_left <= 0) {
            world.destroy_entity(e);
        } else {
            world.get<Modifier>(e) = m;
        }
    }
}

}  // namespace systems
}  // namespace thalassa::sim
