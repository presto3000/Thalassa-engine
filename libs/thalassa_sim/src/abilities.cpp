#include "thalassa/sim/abilities.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/cheats.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/footprint.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/nav/nav_world.hpp"
#include "thalassa/sim/stats.hpp"
#include "thalassa/sim/ticks.hpp"
#include "thalassa/sim/trees.hpp"
#include "thalassa/sim/vision.hpp"
#include "thalassa/sim/systems/movement.hpp"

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

// Every unit `def` affects within its radius of `center` (world order = deterministic). Never a building.
void gather_affected(const World& world, const AbilityDef& def, std::int32_t caster_team, const Vec3& center,
                     std::vector<Entity>& out) {
    const auto affects = static_cast<AbilityAffects>(def.affects);
    world.each<components::Health>([&](Entity e, const components::Health&) {
        if (!world.has<components::Position>(e) || !world.has<components::Team>(e) || is_building(world, e)) return;
        if (!team_matches(affects, caster_team, world.get<components::Team>(e).id)) return;
        if (distance(world.get<components::Position>(e).value, center) <= def.radius) out.push_back(e);
    });
}

// A slot ready to be cast: the ability and its numbers at the learned level.
struct CastPlan {
    const AbilityDef* def = nullptr;
    std::uint32_t level = 0;
    AbilityNumbers numbers{};
};

// The caster's state flags now: its modifiers as they are (Stats may be from before this tick's commands).
std::uint32_t current_flags(const World& world, const GameData& data, Entity caster) {
    return derive_stats(world, caster, &data).state_flags;
}

// Every check of a cast except its aim: caster, slot, learned, stun / silence, cooldown, mana.
CastResult check_caster(const World& world, const GameData& data, Entity caster, std::uint32_t slot, CastPlan& plan) {
    if (!world.is_alive(caster) || !world.has<components::Abilities>(caster) ||
        !world.has<components::Position>(caster) || !world.has<components::Team>(caster)) {
        return CastResult::NoCaster;
    }
    if (slot >= components::kMaxAbilitySlots) return CastResult::BadSlot;
    const components::Abilities& slots = world.get<components::Abilities>(caster);
    plan.def = slots.id[slot] != 0 ? data.ability(slots.id[slot]) : nullptr;
    if (plan.def == nullptr) return CastResult::BadSlot;
    plan.level = slots.level[slot];
    if (plan.level == 0) return CastResult::NotLearned;
    const components::Stats stats = derive_stats(world, caster, &data);  // now: Stats may be from before this tick
    plan.numbers = ability_numbers(*plan.def, plan.level, stats);
    if ((stats.state_flags & (kStateStunned | kStateSilenced)) != 0) return CastResult::Disabled;
    if ((cheat_flags(world, caster) & components::kCheatFreeSpells) != 0) {
        plan.numbers.mana_cost = 0.0;  // free spells: nothing to pay, no cooldown to start or wait for
        plan.numbers.cooldown_seconds = 0.0;
        return CastResult::Ok;
    }
    if (slots.cooldown_ticks[slot] > 0) return CastResult::OnCooldown;
    if (plan.numbers.mana_cost > 0.0 &&
        (!world.has<components::Mana>(caster) || world.get<components::Mana>(caster).current < plan.numbers.mana_cost)) {
        return CastResult::NotEnoughMana;
    }
    return CastResult::Ok;
}

// A caster stands to cast (Dota): its move / attack / attack-move orders end.
void stop_orders(World& world, Entity caster) {
    systems::stop_walking(world, caster);
    if (world.has<components::Chase>(caster)) world.remove<components::Chase>(caster);
    if (world.has<components::AttackMove>(caster)) world.remove<components::AttackMove>(caster);
}

// The cast happens: pay, start the cooldown, then the effects (or the leap's take-off).
void perform_cast(World& world, const GameData& data, Scalar dt, EventBuffer* events, Entity caster,
                  std::uint32_t slot, const CastPlan& plan, Entity target, const AbilityAim& aim) {
    const AbilityDef& def = *plan.def;
    if (plan.numbers.mana_cost > 0.0) world.get<components::Mana>(caster).current -= plan.numbers.mana_cost;
    world.get<components::Abilities>(caster).cooldown_ticks[slot] = seconds_to_ticks(plan.numbers.cooldown_seconds, dt);
    const Entity aimed_unit = aimed_entity(def, target);

    if (def.leap_speed > 0.0) {
        // Take-off toward the aimed point, at most cast_range away (the cast range buffer only lets the cast happen).
        components::Leap leap;
        leap.from = world.get<components::Position>(caster).value;
        const Scalar length = distance(leap.from, aim.center);
        const Scalar reach = std::min(length, def.cast_range);
        leap.to = length > 0.0 ? leap.from + (aim.center - leap.from) * (reach / length) : leap.from;
        leap.ability = def.id;
        leap.level = plan.level;
        leap.ticks_total = std::max(1u, seconds_to_ticks(reach / def.leap_speed, dt));
        stop_orders(world, caster);
        world.emplace<components::Leap>(caster, leap);
        emit(events, SimEvent::Type::AbilityCast, caster, aimed_unit, leap.to, def.id);
        return;
    }
    apply_ability_effects(world, data, dt, events, caster, def, plan.numbers, aim);
    emit(events, SimEvent::Type::AbilityCast, caster, aimed_unit, aim.center, def.id);
}

// Moves `position` toward `next` (one tick of a leap) unless a wall / building is in the way: the segment is sampled
// every half nav cell for the leaper's size, and the leaper stops at the last free sample. Returns false when it was
// stopped. A fast leap (a blink moves metres per tick) neither stops short of a wall nor passes through a thin one.
bool advance_leap(const nav::NavWorld* nav, const World& world, Entity e, Vec3& position, const Vec3& next) {
    if (nav == nullptr) {
        position = next;
        return true;
    }
    const Scalar radius = world.has<components::Radius>(e) ? world.get<components::Radius>(e).value : 0.0;
    const nav::NavGrid& grid = nav->grid(nav->map().class_for_radius(radius));
    const Vec3 from = position;
    const Scalar step = grid.cell_size() * 0.5;
    const auto samples = static_cast<std::uint32_t>(std::max(1.0, std::ceil(distance(from, next) / step)));
    for (std::uint32_t i = 1; i <= samples; ++i) {
        // The last sample is `next` itself (from + delta * 1 need not round to it).
        const Vec3 sample = i == samples ? next
                                         : from + (next - from) * (static_cast<Scalar>(i) / static_cast<Scalar>(samples));
        const auto cell = grid.to_cell(sample);
        if (!cell || grid.blocked(*cell)) return false;
        position = sample;
    }
    return true;
}

}  // namespace

Entity aimed_entity(const AbilityDef& def, Entity target) {
    const auto kind = static_cast<AbilityTarget>(def.target);
    return kind == AbilityTarget::Unit || kind == AbilityTarget::Tree ? target : Entity{};
}

AbilityNumbers ability_numbers(const AbilityDef& def, std::uint32_t level) {
    const auto up = static_cast<Scalar>(level > 0 ? level - 1 : 0);
    AbilityNumbers n;
    n.mana_cost = def.mana_cost + up * def.mana_per_level;
    n.cooldown_seconds = std::max(0.0, def.cooldown_seconds - up * def.cooldown_reduction_per_level);
    n.damage = def.damage + up * def.damage_per_level;
    n.heal = def.heal + up * def.heal_per_level;
    n.modifier_seconds = def.modifier_seconds > 0.0 ? def.modifier_seconds + up * def.modifier_seconds_per_level : 0.0;
    n.modifier_stacks = def.modifier_stacks + (level > 0 ? level - 1 : 0) * def.modifier_stacks_per_level;
    return n;
}

AbilityNumbers ability_numbers(const AbilityDef& def, std::uint32_t level, const components::Stats& caster) {
    AbilityNumbers n = ability_numbers(def, level);
    n.mana_cost *= caster.mana_cost_scale;
    n.cooldown_seconds *= caster.cooldown_scale;
    return n;
}

CastResult resolve_ability_aim(const World& world, const AbilityDef& def, Entity caster, Entity target, Vec3 point,
                               const Vision* vision, AbilityAim& out, Scalar range_bonus) {
    const Vec3 caster_pos = world.get<components::Position>(caster).value;
    const std::int32_t caster_team = world.get<components::Team>(caster).id;
    const auto kind = static_cast<AbilityTarget>(def.target);
    const Scalar range = def.cast_range + range_bonus;

    // The center effects spread from, and (single target) the unit hit.
    Vec3 center = caster_pos;
    Entity single = caster;  // None with radius 0 acts on the caster itself
    if (kind == AbilityTarget::Unit) {
        if (!world.is_alive(target) || !world.has<components::Position>(target) ||
            !world.has<components::Health>(target) || !world.has<components::Team>(target) || is_building(world, target)) {
            return CastResult::BadTarget;
        }
        if (!team_matches(static_cast<AbilityAffects>(def.affects), caster_team, world.get<components::Team>(target).id)) {
            return CastResult::BadTarget;
        }
        if (!can_see(world, vision, caster, target)) return CastResult::NotVisible;
        center = world.get<components::Position>(target).value;
        single = target;
        if (distance(caster_pos, center) > range) return CastResult::OutOfRange;
    } else if (kind == AbilityTarget::Point) {
        if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) return CastResult::BadTarget;
        center = point;
        if (distance(caster_pos, center) > range) return CastResult::OutOfRange;
    } else if (kind == AbilityTarget::Tree) {
        // Trees are always seen (Dota draws them in the fog too); the reach counts to the trunk's outline.
        if (!is_standing_tree(world, target)) return CastResult::BadTarget;
        if (attack_distance(world, target, caster_pos) > range) return CastResult::OutOfRange;
        out.center = world.get<components::Position>(target).value;
        out.hit.clear();
        out.tree = target;
        return CastResult::Ok;
    }

    out.center = center;
    out.hit.clear();
    out.tree = Entity{};
    if (def.leap_speed > 0.0) return CastResult::Ok;  // a leap hits where it lands (leap_system)
    if (def.radius > 0.0) {
        gather_affected(world, def, caster_team, center, out.hit);
    } else if (kind != AbilityTarget::Point) {
        out.hit.push_back(single);
    }
    return CastResult::Ok;
}

void apply_ability_effects(World& world, const GameData& data, Scalar dt, EventBuffer* events, Entity caster,
                           const AbilityDef& def, const AbilityNumbers& numbers, const AbilityAim& aim) {
    const std::uint32_t regrow_ticks = seconds_to_ticks(data.economy().tree_regrow_seconds, dt);
    if (aim.tree.is_valid()) (void)cut_tree(world, aim.tree, regrow_ticks, events);
    if ((def.flags & kAbilityDestroysTrees) != 0) {
        (void)cut_trees_around(world, aim.center, def.radius, regrow_ticks, events);
    }
    for (const Entity e : aim.hit) {
        if (!world.is_alive(e)) continue;
        if (numbers.damage > 0.0) {
            (void)apply_damage(world, make_damage(world, caster, e, numbers.damage,
                                                  static_cast<components::DamageType>(def.damage_type)));
        }
        if (numbers.heal > 0.0 && world.is_alive(e) && world.has<components::Health>(e)) {
            components::Health& h = world.get<components::Health>(e);
            if (h.current > 0.0) h.current = std::min(h.max, h.current + numbers.heal);
        }
        // One application per stack: a Stack modifier gains a stack each time (GameData checks the stacking).
        for (std::uint32_t stack = 0; def.modifier != 0 && stack < numbers.modifier_stacks && world.is_alive(e); ++stack) {
            (void)apply_modifier(world, data.modifiers(),
                                 ModifierApplication{e, caster, def.modifier, numbers.modifier_seconds}, dt);
        }
    }
}

CastResult cast_ability(World& world, const GameData& data, Scalar dt, EventBuffer* events, Entity caster,
                        std::uint32_t slot, Entity target, Vec3 point, const Vision* vision) {
    CastPlan plan;
    CastResult result = check_caster(world, data, caster, slot, plan);
    AbilityAim aim;
    if (result == CastResult::Ok) result = resolve_ability_aim(world, *plan.def, caster, target, point, vision, aim);
    if (result != CastResult::Ok) {
        fail(events, caster, result, slot);
        return result;
    }

    (void)interrupt_cast(world, events, caster);  // a new cast replaces one still winding up
    if (plan.def->cast_point_seconds > 0.0) {
        stop_orders(world, caster);
        components::Casting casting;
        casting.target = target;
        casting.point = point;
        casting.slot = slot;
        // casting_system counts down from this tick on: the cast happens cast_point_seconds after this tick.
        casting.ticks_left = seconds_to_ticks(plan.def->cast_point_seconds, dt) + 1;
        world.emplace<components::Casting>(caster, casting);
        emit(events, SimEvent::Type::CastStarted, caster, aimed_entity(*plan.def, target), aim.center, plan.def->id,
             plan.def->cast_point_seconds);
        return CastResult::Ok;
    }
    perform_cast(world, data, dt, events, caster, slot, plan, target, aim);
    return CastResult::Ok;
}

bool interrupt_cast(World& world, EventBuffer* events, Entity caster) {
    if (!world.is_alive(caster) || !world.has<components::Casting>(caster)) return false;
    const std::uint32_t slot = world.get<components::Casting>(caster).slot;
    world.remove<components::Casting>(caster);
    fail(events, caster, CastResult::Interrupted, slot);
    return true;
}

std::uint64_t required_hero_level(const AbilityDef& def, std::uint32_t level) {
    return def.unlock_level + static_cast<std::uint64_t>(def.level_step) * (level > 0 ? level - 1 : 0);
}

LearnResult learn_ability(World& world, const GameData& data, EventBuffer* events, Entity hero, std::uint32_t slot) {
    if (!world.is_alive(hero) || !world.has<components::Abilities>(hero) || !world.has<components::Experience>(hero)) {
        return LearnResult::NoHero;
    }
    if (slot >= components::kMaxAbilitySlots) return LearnResult::BadSlot;
    components::Abilities& slots = world.get<components::Abilities>(hero);
    components::Experience& xp = world.get<components::Experience>(hero);
    const AbilityDef* def = slots.id[slot] != 0 ? data.ability(slots.id[slot]) : nullptr;
    if (def == nullptr) return LearnResult::BadSlot;
    if (slots.level[slot] >= def->max_level) return LearnResult::MaxLevel;
    if (xp.skill_points <= 0) return LearnResult::NoSkillPoint;
    if (static_cast<std::uint64_t>(xp.level) < required_hero_level(*def, slots.level[slot] + 1)) {
        return LearnResult::HeroLevelTooLow;
    }

    ++slots.level[slot];
    --xp.skill_points;
    if (events != nullptr) {
        SimEvent ev;
        ev.type = SimEvent::Type::AbilityLearned;
        ev.source = hero;
        ev.value = static_cast<Scalar>(def->id);
        ev.value2 = static_cast<Scalar>(slots.level[slot]);
        events->emit(ev);
    }
    return LearnResult::Ok;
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

void casting_system(World& world, const GameData& data, Scalar dt, EventBuffer* events, const Vision* vision) {
    // Collected first: a cast removes its Casting and may add a Leap or modifiers.
    std::vector<Entity> casters;
    world.each<components::Casting>([&casters](Entity e, const components::Casting&) { casters.push_back(e); });
    std::sort(casters.begin(), casters.end(), [](Entity a, Entity b) { return a.index() < b.index(); });
    for (const Entity e : casters) {
        if ((current_flags(world, data, e) & (kStateStunned | kStateSilenced)) != 0) {
            (void)interrupt_cast(world, events, e);
            continue;
        }
        components::Casting& casting = world.get<components::Casting>(e);
        if (casting.ticks_left > 1) {
            --casting.ticks_left;
            continue;
        }
        const components::Casting done = casting;
        world.remove<components::Casting>(e);
        // Checked again: mana, cooldown and the target may have changed during the wind-up.
        CastPlan plan;
        CastResult result = check_caster(world, data, e, done.slot, plan);
        AbilityAim aim;
        if (result == CastResult::Ok) {
            result = resolve_ability_aim(world, *plan.def, e, done.target, done.point, vision, aim, kCastRangeBuffer);
        }
        if (result != CastResult::Ok) {
            fail(events, e, result, done.slot);
            continue;
        }
        perform_cast(world, data, dt, events, e, done.slot, plan, done.target, aim);
    }
}

void leap_system(World& world, const GameData& data, const nav::NavWorld* nav, Scalar dt, EventBuffer* events) {
    std::vector<Entity> leapers;
    world.each<components::Leap>([&leapers](Entity e, const components::Leap&) { leapers.push_back(e); });
    std::sort(leapers.begin(), leapers.end(), [](Entity a, Entity b) { return a.index() < b.index(); });
    for (const Entity e : leapers) {
        if (!world.has<components::Position>(e)) {
            world.remove<components::Leap>(e);
            continue;
        }
        components::Leap& leap = world.get<components::Leap>(e);
        Vec3& position = world.get<components::Position>(e).value;
        ++leap.ticks_done;
        const Scalar progress = static_cast<Scalar>(leap.ticks_done) / static_cast<Scalar>(leap.ticks_total);
        const Vec3 next = leap.from + (leap.to - leap.from) * progress;
        const bool blocked = !advance_leap(nav, world, e, position, next);  // lands in front of a wall / building
        const bool landed = blocked || leap.ticks_done >= leap.ticks_total;
        if (world.has<components::Velocity>(e)) {
            const Scalar seconds = static_cast<Scalar>(leap.ticks_total) * dt;
            world.get<components::Velocity>(e).value = landed ? Vec3{0.0, 0.0, 0.0} : (leap.to - leap.from) * (1.0 / seconds);
        }
        if (!landed) continue;

        const components::Leap flown = leap;
        const Vec3 landing = position;
        world.remove<components::Leap>(e);
        const AbilityDef* def = data.ability(flown.ability);
        if (def == nullptr || !world.has<components::Team>(e)) continue;
        AbilityAim aim;
        aim.center = landing;
        if (def->radius > 0.0) gather_affected(world, *def, world.get<components::Team>(e).id, landing, aim.hit);
        apply_ability_effects(world, data, dt, events, e, *def, ability_numbers(*def, flown.level), aim);
        emit(events, SimEvent::Type::AbilityImpact, e, Entity{}, landing, def->id);
    }
}

}  // namespace systems

}  // namespace thalassa::sim
