#include "thalassa/sim/damage.hpp"

#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/cheats.hpp"
#include "thalassa/sim/stats.hpp"

namespace thalassa::sim {

using components::DamageType;
using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;

namespace {
constexpr Scalar kArmorFactor = 0.06;

// Damage ends the target's modifiers that break on it (Dota's regeneration rune); creep hits do not. They expire at the
// next modifier_system: nothing is destroyed under a caller's iteration.
void break_modifiers(World& world, const DamageInstance& damage) {
    if (world.is_alive(damage.source) && world.has<components::UnitInfo>(damage.source)) {
        const auto kind = static_cast<components::UnitKind>(world.get<components::UnitInfo>(damage.source).kind);
        if (kind == components::UnitKind::LaneCreep || kind == components::UnitKind::NeutralCreep) return;
    }
    world.each<components::Modifier>([&](Entity, components::Modifier& m) {
        if (m.target == damage.target && (m.flags & components::Modifier::kBreaksOnDamage) != 0) m.ticks_left = 1;
    });
}
}

DamageInstance make_damage(const World& world, Entity source, Entity target, Scalar amount, DamageType type) {
    DamageInstance d;
    d.source = source;
    d.target = target;
    d.amount = amount;
    d.type = type;
    if (world.is_alive(source)) {
        if (world.has<components::Team>(source)) d.source_team = world.get<components::Team>(source).id;
        if (world.has<components::Owner>(source)) d.source_player = world.get<components::Owner>(source).player.value();
    }
    return d;
}

Scalar damage_multiplier(const World& world, Entity target, DamageType type) {
    switch (type) {
        case DamageType::Physical: {
            const Scalar armor = get_stats(world, target).armor;
            const Scalar magnitude = armor < 0.0 ? -armor : armor;
            return 1.0 - (kArmorFactor * armor) / (1.0 + kArmorFactor * magnitude);
        }
        case DamageType::Magical:
            return 1.0 - get_stats(world, target).magic_resist;
        case DamageType::Pure:
            return 1.0;
    }
    return 1.0;
}

Scalar apply_damage(World& world, const DamageInstance& damage) {
    if (!world.is_alive(damage.target) || !world.has<components::Health>(damage.target)) return 0.0;
    components::Health& health = world.get<components::Health>(damage.target);
    if (health.current <= 0.0) return 0.0;
    if ((cheat_flags(world, damage.target) & components::kCheatGodMode) != 0) return 0.0;  // god mode
    if (is_invulnerable(world, damage.target)) return 0.0;  // a protected building (buildings.hpp)

    Scalar dealt = damage.amount * damage_multiplier(world, damage.target, damage.type);
    if (dealt < 0.0) dealt = 0.0;  // damage never heals (healing is its own mechanic)
    health.current -= dealt;
    if (dealt > 0.0) break_modifiers(world, damage);

    components::LastAttacker record;
    record.attacker = damage.source;
    record.team = damage.source_team;
    record.player = damage.source_player;
    if (world.has<components::LastAttacker>(damage.target)) {
        world.get<components::LastAttacker>(damage.target) = record;
    } else {
        world.emplace<components::LastAttacker>(damage.target, record);
    }
    return dealt;
}

}  // namespace thalassa::sim
