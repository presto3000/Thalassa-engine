#include "thalassa/sim/abilities.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/stats.hpp"

namespace thalassa::sim {

using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;

namespace {

Scalar distance(const Vec3& a, const Vec3& b) {
    const Scalar dx = a.x - b.x;
    const Scalar dy = a.y - b.y;
    const Scalar dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool team_matches(AbilityAffects affects, std::int32_t caster_team, std::int32_t unit_team) {
    switch (affects) {
        case AbilityAffects::Enemies: return unit_team != caster_team;
        case AbilityAffects::Allies: return unit_team == caster_team;
        case AbilityAffects::Any: return true;
    }
    return false;
}

void fail(EventBuffer* events, Entity caster, CastResult result, std::uint32_t slot) {
    if (events == nullptr) return;
    SimEvent ev;
    ev.type = SimEvent::Type::AbilityFailed;
    ev.source = caster;
    ev.value = static_cast<Scalar>(result);
    ev.value2 = static_cast<Scalar>(slot);
    events->emit(ev);
}

}  // namespace

CastResult cast_ability(World& world, const GameData& data, Scalar dt, EventBuffer* events, Entity caster,
                        std::uint32_t slot, Entity target, Vec3 point) {
    const auto refuse = [&](CastResult r) {
        fail(events, caster, r, slot);
        return r;
    };

    if (!world.is_alive(caster) || !world.has<components::Abilities>(caster) ||
        !world.has<components::Position>(caster) || !world.has<components::Team>(caster)) {
        return refuse(CastResult::NoCaster);
    }
    if (slot >= components::kMaxAbilitySlots) return refuse(CastResult::BadSlot);
    components::Abilities& slots = world.get<components::Abilities>(caster);
    const AbilityDef* def = slots.id[slot] != 0 ? data.ability(slots.id[slot]) : nullptr;
    if (def == nullptr) return refuse(CastResult::BadSlot);

    if ((get_stats(world, caster).state_flags & (kStateStunned | kStateSilenced)) != 0) {
        return refuse(CastResult::Disabled);
    }
    if (slots.cooldown_ticks[slot] > 0) return refuse(CastResult::OnCooldown);
    if (def->mana_cost > 0.0) {
        if (!world.has<components::Mana>(caster) || world.get<components::Mana>(caster).current < def->mana_cost) {
            return refuse(CastResult::NotEnoughMana);
        }
    }

    const Vec3 caster_pos = world.get<components::Position>(caster).value;
    const std::int32_t caster_team = world.get<components::Team>(caster).id;
    const auto kind = static_cast<AbilityTarget>(def->target);
    const auto affects = static_cast<AbilityAffects>(def->affects);

    // Resolve the aim: the center effects spread from, and (single target) the unit hit.
    Vec3 center = caster_pos;
    Entity single = caster;  // None with radius 0 acts on the caster itself
    if (kind == AbilityTarget::Unit) {
        if (!world.is_alive(target) || !world.has<components::Position>(target) ||
            !world.has<components::Health>(target) || !world.has<components::Team>(target)) {
            return refuse(CastResult::BadTarget);
        }
        if (!team_matches(affects, caster_team, world.get<components::Team>(target).id)) {
            return refuse(CastResult::BadTarget);
        }
        center = world.get<components::Position>(target).value;
        single = target;
        if (distance(caster_pos, center) > def->cast_range) return refuse(CastResult::OutOfRange);
    } else if (kind == AbilityTarget::Point) {
        if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
            return refuse(CastResult::BadTarget);
        }
        center = point;
        if (distance(caster_pos, center) > def->cast_range) return refuse(CastResult::OutOfRange);
    }

    // Who is hit: the one unit, or everything affected within the radius (world order = deterministic).
    std::vector<Entity> hit;
    if (def->radius > 0.0) {
        world.each<components::Health>([&](Entity e, const components::Health&) {
            if (!world.has<components::Position>(e) || !world.has<components::Team>(e)) return;
            if (!team_matches(affects, caster_team, world.get<components::Team>(e).id)) return;
            if (distance(world.get<components::Position>(e).value, center) <= def->radius) hit.push_back(e);
        });
    } else if (kind != AbilityTarget::Point) {
        hit.push_back(single);
    }

    // The cast happens: pay, start the cooldown, apply the effects.
    if (def->mana_cost > 0.0) world.get<components::Mana>(caster).current -= def->mana_cost;
    slots.cooldown_ticks[slot] = static_cast<std::uint32_t>(std::ceil(def->cooldown_seconds / dt - 1.0e-9));

    for (const Entity e : hit) {
        if (!world.is_alive(e)) continue;
        if (def->damage > 0.0) {
            (void)apply_damage(world, make_damage(world, caster, e, def->damage,
                                                  static_cast<components::DamageType>(def->damage_type)));
        }
        if (def->heal > 0.0 && world.is_alive(e) && world.has<components::Health>(e)) {
            components::Health& h = world.get<components::Health>(e);
            if (h.current > 0.0) h.current = std::min(h.max, h.current + def->heal);
        }
        if (def->modifier != 0 && world.is_alive(e)) {
            (void)apply_modifier(world, data.modifiers(),
                                 ModifierApplication{e, caster, def->modifier, def->modifier_seconds}, dt);
        }
    }

    if (events != nullptr) {
        SimEvent ev;
        ev.type = SimEvent::Type::AbilityCast;
        ev.source = caster;
        ev.target = kind == AbilityTarget::Unit ? target : Entity{};
        ev.position = center;
        ev.value = static_cast<Scalar>(def->id);
        events->emit(ev);
    }
    return CastResult::Ok;
}

namespace systems {

void ability_system(World& world, Scalar dt) {
    world.each<components::Mana>([&](Entity, components::Mana& m) {
        if (m.current < m.max) m.current = std::min(m.max, m.current + m.regen_per_second * dt);
    });
    world.each<components::Abilities>([&](Entity, components::Abilities& a) {
        for (std::uint32_t& c : a.cooldown_ticks) {
            if (c > 0) --c;
        }
    });
}

}  // namespace systems

}  // namespace thalassa::sim
