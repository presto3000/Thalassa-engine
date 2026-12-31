#include "thalassa/sim/stats.hpp"

#include <algorithm>
#include <map>
#include <vector>

#include "thalassa/sim/items.hpp"
#include "thalassa/sim/modifiers.hpp"

namespace thalassa::sim {

using components::CombatStats;
using components::Defense;
using components::Modifier;
using components::Stats;
using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;

namespace {

// Base stats + the given modifiers (entities, already in entity order) + the unit's items.
Stats derive_with(const World& world, Entity e, const std::vector<Entity>& modifiers, const GameData& data) {
    const ModifierCatalog& catalog = data.modifiers();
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

    const ItemBonuses items = item_bonuses(world, data, e);
    s.attack_damage += items.damage;
    s.armor += items.armor;
    s.magic_resist += items.magic_resist;
    Scalar move_pct = items.move_speed_pct;
    Scalar attack_speed_pct = items.attack_speed_pct;
    const Scalar base_damage = world.has<CombatStats>(e) ? world.get<CombatStats>(e).attack_damage : 0.0;
    Scalar mana_cost_pct = 0.0;
    Scalar cooldown_pct = 0.0;
    for (const Entity me : modifiers) {
        const Modifier& m = world.get<Modifier>(me);
        const ModifierDef* def = catalog.find(m.def);
        if (def == nullptr) continue;
        const Scalar k = static_cast<Scalar>(m.stacks);
        s.armor += def->armor_add * k;
        s.magic_resist += def->magic_resist_add * k;
        s.attack_damage += (def->attack_damage_add + base_damage * def->attack_damage_pct) * k;
        mana_cost_pct += def->mana_cost_pct * k;
        cooldown_pct += def->cooldown_pct * k;
        move_pct += def->move_speed_pct * k;
        attack_speed_pct += def->attack_speed_pct * k;
        s.state_flags |= def->state_flags;
    }

    if (s.attack_damage < 0.0) s.attack_damage = 0.0;
    s.speed_scale = std::max(0.0, 1.0 + move_pct);
    s.mana_cost_scale = std::max(0.0, 1.0 + mana_cost_pct);
    s.cooldown_scale = std::max(0.0, 1.0 + cooldown_pct);
    if ((s.state_flags & (kStateStunned | kStateRooted)) != 0) s.speed_scale = 0.0;
    if (attack_speed_pct != 0.0) {
        const Scalar factor = std::clamp(1.0 + attack_speed_pct, 0.2, 7.0);  // Dota's attack speed bounds
        s.attack_cooldown_seconds /= factor;
    }
    return s;
}

std::vector<Entity> modifiers_of(const World& world, Entity target) {
    std::vector<Entity> list;
    world.each<Modifier>([&](Entity me, const Modifier& m) { if (m.target == target) list.push_back(me); });
    std::sort(list.begin(), list.end(), [](Entity a, Entity b) { return a.index() < b.index(); });
    return list;
}

}  // namespace

Stats derive_stats(const World& world, Entity e, const GameData* data) {
    return derive_with(world, e, modifiers_of(world, e), data != nullptr ? *data : *GameData::builtin());
}

Stats get_stats(const World& world, Entity e) {
    if (world.has<Stats>(e)) return world.get<Stats>(e);
    return derive_stats(world, e);
}

core::Scalar speed_scale(const World& world, Entity e) {
    return world.has<Stats>(e) ? world.get<Stats>(e).speed_scale : 1.0;
}

namespace systems {

void stats_system(World& world, const GameData* data) {
    const GameData& defs = data != nullptr ? *data : *GameData::builtin();
    // Modifiers grouped by target in one pass (instead of one scan per unit), each list in entity order.
    std::map<std::uint64_t, std::vector<Entity>> by_target;
    std::vector<Entity> all;
    world.each<Modifier>([&all](Entity me, const Modifier&) { all.push_back(me); });
    std::sort(all.begin(), all.end(), [](Entity a, Entity b) { return a.index() < b.index(); });
    for (const Entity me : all) {
        const Entity t = world.get<Modifier>(me).target;
        by_target[(static_cast<std::uint64_t>(t.index()) << 32) | t.generation()].push_back(me);
    }

    // Collected first: emplacing into the Stats pool while iterating another pool is not allowed.
    std::vector<Entity> units;
    world.each<components::Health>([&units](Entity e, const components::Health&) { units.push_back(e); });
    static const std::vector<Entity> kNone;
    for (const Entity e : units) {
        const auto it = by_target.find((static_cast<std::uint64_t>(e.index()) << 32) | e.generation());
        const Stats fresh = derive_with(world, e, it == by_target.end() ? kNone : it->second, defs);
        if (world.has<Stats>(e)) {
            world.get<Stats>(e) = fresh;
        } else {
            world.emplace<Stats>(e, fresh);
        }
    }
}

}  // namespace systems
}  // namespace thalassa::sim
