#include "thalassa/sim/commands.hpp"

#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/economy.hpp"

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/modifiers.hpp"

namespace thalassa::sim {

using core::ecs::Entity;
using core::ecs::World;

namespace {
// Creates the entity for a SpawnObstacle / accepted PlaceBuilding: footprint, and (max_health > 0)
// Owner/Team/Health, and (attack stats) the combat components of a tower.
Entity create_obstacle(World& world, const Command& cmd) {
    const Entity e = world.create_entity();
                world.emplace<components::Position>(e, components::Position{cmd.position});
                components::Obstacle ob;
                ob.half_x = cmd.radius;
                ob.half_y = cmd.half_y > 0.0 ? cmd.half_y : cmd.radius;
                ob.shape = cmd.half_y > 0.0 ? components::Obstacle::kBox : components::Obstacle::kCircle;
                ob.kind = cmd.unit_type;
                world.emplace<components::Obstacle>(e, ob);
                if (cmd.max_health > 0.0) {
                    world.emplace<components::Owner>(e, components::Owner{cmd.owner});
                    world.emplace<components::Team>(e, components::Team{cmd.team});
                    world.emplace<components::Health>(e, components::Health{cmd.max_health, cmd.max_health});
                    if (cmd.attack_range > 0.0 && cmd.attack_damage > 0.0) {
                        world.emplace<components::CombatStats>(
                            e, components::CombatStats{cmd.attack_damage, cmd.attack_range, cmd.attack_cooldown_seconds, 0.0});
                        if (cmd.attack_kind != Command::kNoProfile) {
                            components::AttackProfile profile;
                            profile.kind = cmd.attack_kind;
                            profile.windup_seconds = cmd.attack_windup_seconds;
                            profile.projectile_speed = cmd.projectile_speed;
                            world.emplace<components::AttackProfile>(e, profile);
                            world.emplace<components::AttackState>(e, components::AttackState{});
                        }
                    }
                }
                    return e;
}

Entity create_unit_from_def(World& world, const UnitDef& def, const Command& cmd, const GameData* data) {
    const Entity e = world.create_entity();
    world.emplace<components::Position>(e, components::Position{cmd.position});
    world.emplace<components::Owner>(e, components::Owner{cmd.owner});
    world.emplace<components::Team>(e, components::Team{cmd.team});
    world.emplace<components::Health>(e, components::Health{def.max_health, def.max_health});
    world.emplace<components::CombatStats>(
        e, components::CombatStats{def.attack_damage, def.attack_range, def.attack_cooldown_seconds, 0.0});
    if (def.armor != 0.0 || def.magic_resist != 0.0) {
        world.emplace<components::Defense>(e, components::Defense{def.armor, def.magic_resist});
    }
    if (def.radius > 0.0) world.emplace<components::Radius>(e, components::Radius{def.radius});
    if (def.attack_kind != kNoAttackProfile) {
        components::AttackProfile profile;
        profile.kind = def.attack_kind;
        profile.windup_seconds = def.attack_windup_seconds;
        profile.projectile_speed = def.projectile_speed;
        world.emplace<components::AttackProfile>(e, profile);
        world.emplace<components::AttackState>(e, components::AttackState{});
    }
    world.emplace<components::UnitInfo>(e, components::UnitInfo{def.id, def.kind});
    if (def.max_mana > 0.0) {
        world.emplace<components::Mana>(e, components::Mana{def.max_mana, def.max_mana, def.mana_regen_per_second});
    }
    components::Abilities slots;
    bool any = false;
    for (std::uint32_t i = 0; i < components::kMaxAbilitySlots; ++i) {
        slots.id[i] = def.abilities[i];
        // Only heroes (who have Experience) must learn their abilities; everything else has them at level 1.
        slots.level[i] = (def.abilities[i] != 0 && def.kind != static_cast<std::uint32_t>(components::UnitKind::Hero)) ? 1u : 0u;
        any = any || def.abilities[i] != 0;
    }
    if (any) world.emplace<components::Abilities>(e, slots);
    if (def.kind == static_cast<std::uint32_t>(components::UnitKind::Hero)) {
        world.emplace<components::Experience>(e, components::Experience{});
    }
    // A player's first hero opens their wallet (start gold).
    if (def.kind == static_cast<std::uint32_t>(components::UnitKind::Hero) && cmd.owner.is_valid() && data != nullptr) {
        (void)ensure_wallet(world, cmd.owner, cmd.team, data->economy().start_gold);
    }
    return e;
}
}  // namespace

std::vector<Entity> apply_commands(World& world, const std::vector<Command>& commands,
                                    const CommandContext* context) {
    std::vector<Entity> spawned;

    // Units made from a UnitDef move at the def's speed: the speed in a MoveTo/AttackTarget is only a fallback
    // for legacy units, so a client cannot speed-hack by sending a big number.
    const auto order_speed = [&](Entity e, double requested) {
        if (context != nullptr && context->data != nullptr && world.has<components::UnitInfo>(e)) {
            const UnitDef* def = context->data->unit(world.get<components::UnitInfo>(e).def_id);
            if (def != nullptr) return def->move_speed;
        }
        return requested;
    };

    for (const Command& cmd : commands) {
        switch (cmd.type) {
            case Command::Type::SpawnUnit: {
                // A unit_type that names a GameData definition spawns from it (the explicit stat fields are ignored);
                // unit_type 0 / unknown keeps the explicit-stats behavior (tests, legacy server templates).
                const UnitDef* def = (cmd.unit_type != 0 && context != nullptr && context->data != nullptr)
                                         ? context->data->unit(cmd.unit_type)
                                         : nullptr;
                if (def != nullptr) {
                    spawned.push_back(create_unit_from_def(world, *def, cmd, context->data));
                    break;
                }
                const Entity e = world.create_entity();
                world.emplace<components::Position>(e, components::Position{cmd.position});
                world.emplace<components::Owner>(e, components::Owner{cmd.owner});
                world.emplace<components::Team>(e, components::Team{cmd.team});
                world.emplace<components::Health>(e, components::Health{cmd.max_health, cmd.max_health});
                world.emplace<components::CombatStats>(
                    e, components::CombatStats{cmd.attack_damage, cmd.attack_range, cmd.attack_cooldown_seconds, 0.0});
                if (cmd.radius > 0.0) world.emplace<components::Radius>(e, components::Radius{cmd.radius});
                if (cmd.attack_kind != Command::kNoProfile) {
                    components::AttackProfile profile;
                    profile.kind = cmd.attack_kind;
                    profile.windup_seconds = cmd.attack_windup_seconds;
                    profile.projectile_speed = cmd.projectile_speed;
                    world.emplace<components::AttackProfile>(e, profile);
                    world.emplace<components::AttackState>(e, components::AttackState{});
                }
                spawned.push_back(e);
                break;
            }
            case Command::Type::MoveTo: {
                // Silently ignored if the entity is no longer alive (e.g.
                // it died in an earlier tick than a stale/late-arriving
                // command references) rather than asserting — a command
                // referencing a since-destroyed entity is an expected
                // occurrence once real (possibly-delayed) player input
                // exists, not a programming error, so it shouldn't abort
                // the whole tick's command application.
                if (world.is_alive(cmd.entity)) {
                    // Fixed 0.5-unit arrival radius: Command doesn't carry
                    // a per-order arrival radius yet (kept minimal per
                    // Milestone 2 scope) — add one if/when gameplay needs
                    // per-order precision control.
                    if (world.has<components::Chase>(cmd.entity)) world.remove<components::Chase>(cmd.entity);
                    world.emplace<components::Destination>(cmd.entity,
                                                             components::Destination{cmd.position, order_speed(cmd.entity, cmd.speed), 0.5});
                }
                break;
            }
            case Command::Type::SpawnObstacle: {
                if (!(cmd.radius > 0.0)) break;  // a footprint needs a size
                spawned.push_back(create_obstacle(world, cmd));
                break;
            }
            case Command::Type::PlaceBuilding: {
                components::Obstacle footprint;
                footprint.half_x = cmd.radius;
                footprint.half_y = cmd.half_y > 0.0 ? cmd.half_y : cmd.radius;
                footprint.shape = cmd.half_y > 0.0 ? components::Obstacle::kBox : components::Obstacle::kCircle;
                const nav::NavMap* map = context != nullptr ? context->map : nullptr;
                const PlacementRules rules = context != nullptr ? context->rules : PlacementRules{};
                const PlacementResult verdict = check_placement(world, map, cmd.position, footprint, rules);
                EventBuffer* events = context != nullptr ? context->events : nullptr;
                if (verdict != PlacementResult::Ok) {
                    if (events != nullptr) {
                        events->emit(SimEvent{SimEvent::Type::BuildingRejected, 0, Entity{}, Entity{}, Entity{}, cmd.position,
                                              static_cast<core::Scalar>(verdict), 0.0});
                    }
                    break;
                }
                const Entity e = create_obstacle(world, cmd);
                spawned.push_back(e);
                if (events != nullptr) {
                    events->emit(SimEvent{SimEvent::Type::BuildingPlaced, 0, Entity{}, e, Entity{}, cmd.position,
                                          static_cast<core::Scalar>(cmd.unit_type), 0.0});
                }
                break;
            }
            case Command::Type::ApplyModifier: {
                const core::Scalar dt = context != nullptr ? context->tick_duration_seconds : 1.0 / 60.0;
                (void)apply_modifier(world, context != nullptr && context->data != nullptr ? context->data->modifiers() : builtin_catalog(),
                                     ModifierApplication{cmd.entity, cmd.target, cmd.unit_type,
                                                         cmd.speed > 0.0 && cmd.speed < 1.0e5 ? cmd.speed : 0.0},
                                     dt);
                break;
            }
            case Command::Type::RemoveObstacle: {
                if (world.is_alive(cmd.entity) && world.has<components::Obstacle>(cmd.entity)) {
                    world.destroy_entity(cmd.entity);
                }
                break;
            }
            case Command::Type::CastAbility: {
                if (context != nullptr && context->data != nullptr) {
                    (void)cast_ability(world, *context->data, context->tick_duration_seconds, context->events,
                                       cmd.entity, cmd.unit_type, cmd.target, cmd.position);
                }
                break;
            }
            case Command::Type::LearnAbility: {
                if (context != nullptr && context->data != nullptr) {
                    (void)learn_ability(world, *context->data, context->events, cmd.entity, cmd.unit_type);
                }
                break;
            }
            case Command::Type::AttackTarget: {
                // Ignored unless both are alive, the attacker can fight, and it is not itself.
                if (world.is_alive(cmd.entity) && world.is_alive(cmd.target) && cmd.entity != cmd.target &&
                    world.has<components::CombatStats>(cmd.entity) && world.has<components::Position>(cmd.entity) &&
                    world.has<components::Position>(cmd.target)) {
                    if (world.has<components::Destination>(cmd.entity)) world.remove<components::Destination>(cmd.entity);
                    if (world.has<components::Path>(cmd.entity)) world.remove<components::Path>(cmd.entity);
                    components::Chase chase;
                    chase.target = cmd.target;
                    chase.speed = order_speed(cmd.entity, cmd.speed);
                    world.emplace<components::Chase>(cmd.entity, chase);
                }
                break;
            }
        }
    }

    return spawned;
}

}  // namespace thalassa::sim
