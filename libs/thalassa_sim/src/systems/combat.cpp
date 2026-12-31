#include "thalassa/sim/systems/combat.hpp"

#include <limits>
#include <vector>

#include "thalassa/core/math/vector.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/footprint.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/stats.hpp"

namespace thalassa::sim::systems {

using core::math::Vec3;
using core::ecs::Entity;
using core::ecs::World;
using components::AttackProfile;
using components::AttackState;
using components::CombatStats;
using components::Health;
using components::Position;
using components::Projectile;
using components::Team;
using components::Velocity;

namespace {

// Projectile flight speed and lifetime are fixed constants for Milestone 2
// rather than per-unit configuration — every unit's basic attack fires the
// same kind of projectile. Making these per-CombatStats fields is a small,
// natural extension once gameplay needs different projectile types
// (revisit alongside a real ability system — see
// docs/milestone2_combat_design.md).
constexpr core::Scalar kProjectileSpeed = 40.0;       // units/second
constexpr core::Scalar kProjectileTtlSeconds = 3.0;   // auto-expire if it never hits
constexpr core::Scalar kProjectileHitRadius = 1.0;    // units

// Deferred spawn request — see docs/milestone2_combat_design.md ("Why
// entity creation/destruction never happens mid-each<...>-callback") for
// why combat_system builds a list of these instead of calling
// world.create_entity() from inside its each<Position, Team, CombatStats>
// callback.
struct PendingProjectile {
    Vec3 origin;
    Vec3 direction;
    core::Scalar damage;
    std::int32_t owner_team;
    core::Scalar speed;
    Entity source;
    Entity target;
    std::uint32_t owner_player;  // shooter's player, copied at launch
};

// Melee release: damage is applied after the query loop, in attacker order,
// for the same reason spawns are deferred (a later attacker in the same tick
// must not see a half-updated world mid-iteration).
struct PendingMelee {
    Entity source;
    Entity target;
    core::Scalar damage;
};

}  // namespace

void combat_system(World& world, const SpatialIndex& spatial_index, core::Scalar dt_seconds, EventBuffer* events) {
    std::vector<PendingProjectile> pending;
    std::vector<PendingMelee> pending_melee;

    // Nearest living enemy within attack_range, ties -> lowest Entity::index
    // (fully deterministic even on an exact distance tie — see
    // docs/milestone2_combat_design.md).
    auto find_target = [&world, &spatial_index](Entity self, const Position& pos, const Team& team,
                                                const components::Stats& stats) {
        // An explicit attack order wins while its target is in range.
        if (world.has<components::Chase>(self)) {
            const Entity wanted = world.get<components::Chase>(self).target;
            if (world.is_alive(wanted) && world.has<Team>(wanted) && world.has<Health>(wanted) &&
                world.has<Position>(wanted) &&
                (world.get<Team>(wanted).id != team.id || is_deniable(world, wanted)) &&
                world.get<Health>(wanted).current > 0.0 &&
                attack_distance(world, wanted, pos.value) <= stats.attack_range) {
                return wanted;
            }
        }

        std::vector<Entity> candidates;
        spatial_index.query_radius(pos.value, stats.attack_range, candidates);

        Entity best_target{};
        core::Scalar best_dist_sq = std::numeric_limits<core::Scalar>::max();
        for (const Entity candidate : candidates) {
            if (candidate == self) {
                continue;
            }
            if (!world.has<Team>(candidate) || !world.has<Health>(candidate)) {
                continue;  // not a combat-capable entity (e.g. another projectile)
            }
            if (world.get<Team>(candidate).id == team.id) {
                continue;  // not an enemy
            }
            if (world.get<Health>(candidate).current <= 0.0) {
                continue;  // already dead this tick, about to be removed by death_system
            }

            const core::Scalar dist_sq = (world.get<Position>(candidate).value - pos.value).length_sq();
            if (dist_sq < best_dist_sq ||
                (dist_sq == best_dist_sq && (!best_target.is_valid() || candidate.index() < best_target.index()))) {
                best_dist_sq = dist_sq;
                best_target = candidate;
            }
        }
        return best_target;
    };

    world.each<Position, Team, CombatStats>([&](Entity e, Position& pos, Team& team, CombatStats& stats) {
        const components::Stats eff = get_stats(world, e);  // what the unit currently has (see stats.hpp)
        const std::uint32_t owner_player =
            world.has<components::Owner>(e) ? world.get<components::Owner>(e).player.value() : 0xFFFFFFFFu;
        stats.cooldown_remaining_seconds -= dt_seconds;
        // Stunned or disarmed units can not attack; a swing in progress is interrupted (no cooldown cost).
        const bool cannot_attack = (eff.state_flags & (kStateStunned | kStateDisarmed)) != 0;

        // ---- Windup/release flow (heroes with an AttackProfile) ----------
        if (world.has<AttackProfile>(e) && world.has<AttackState>(e)) {
            const AttackProfile& profile = world.get<AttackProfile>(e);
            AttackState& state = world.get<AttackState>(e);

            if (cannot_attack) {
                if (state.phase == AttackState::kWindup) {
                    if (events != nullptr) {
                        events->emit(SimEvent{SimEvent::Type::AttackCancelled, 0, e, state.target, Entity{}, pos.value, 0.0});
                    }
                    state.phase = AttackState::kIdle;
                    state.target = Entity{};
                    state.windup_remaining_seconds = 0.0;
                    stats.cooldown_remaining_seconds = 0.0;
                }
                return;
            }

            // Releases the attack at the current tick: melee = deferred
            // direct damage, ranged = deferred projectile.
            auto release = [&]() {
                const Vec3 target_pos = world.get<Position>(state.target).value;
                if (profile.kind == AttackProfile::kMelee) {
                    pending_melee.push_back(PendingMelee{e, state.target, eff.attack_damage});
                } else {
                    pending.push_back(PendingProjectile{pos.value, (target_pos - pos.value).normalized(),
                                                        eff.attack_damage, team.id, profile.projectile_speed, e,
                                                        state.target, owner_player});
                }
                state.phase = AttackState::kIdle;
                state.target = Entity{};
                state.windup_remaining_seconds = 0.0;
            };

            if (state.phase == AttackState::kWindup) {
                const bool target_ok =
                    world.is_alive(state.target) && world.has<Health>(state.target) &&
                    world.has<Position>(state.target) && world.get<Health>(state.target).current > 0.0 &&
                    attack_distance(world, state.target, pos.value) <= eff.attack_range;
                if (!target_ok) {
                    if (events != nullptr) {
                        events->emit(SimEvent{SimEvent::Type::AttackCancelled, 0, e, state.target, Entity{}, pos.value, 0.0});
                    }
                    state.phase = AttackState::kIdle;
                    state.target = Entity{};
                    state.windup_remaining_seconds = 0.0;
                    stats.cooldown_remaining_seconds = 0.0;  // interrupted attack costs no cooldown
                    return;
                }
                state.windup_remaining_seconds -= dt_seconds;
                if (state.windup_remaining_seconds <= 0.0) {
                    release();
                }
                return;
            }

            // Idle: start a new attack when ready.
            if (stats.cooldown_remaining_seconds > 0.0) {
                return;
            }
            stats.cooldown_remaining_seconds = 0.0;

            const Entity target = find_target(e, pos, team, eff);
            if (!target.is_valid()) {
                return;
            }
            // Cooldown counts from the START of the attack (like Dota's attack
            // rate), so backswing = cooldown - windup needs no simulation.
            stats.cooldown_remaining_seconds = eff.attack_cooldown_seconds;
            state.phase = AttackState::kWindup;
            state.target = target;
            state.windup_remaining_seconds = profile.windup_seconds;
            if (events != nullptr) {
                events->emit(SimEvent{SimEvent::Type::AttackStarted, 0, e, target, Entity{}, pos.value,
                                      profile.windup_seconds, eff.attack_cooldown_seconds});
            }
            if (state.windup_remaining_seconds <= 0.0) {
                release();  // zero windup: release in the same tick
            }
            return;
        }

        // ---- Legacy flow (no AttackProfile): instant basic projectile ----
        if (cannot_attack) {
            return;
        }
        if (stats.cooldown_remaining_seconds > 0.0) {
            return;
        }
        stats.cooldown_remaining_seconds = 0.0;

        const Entity best_target = find_target(e, pos, team, eff);
        if (!best_target.is_valid()) {
            return;  // no target in range: stay ready to fire next tick, don't reset cooldown
        }

        stats.cooldown_remaining_seconds = eff.attack_cooldown_seconds;

        const Vec3 target_pos = world.get<Position>(best_target).value;
        const Vec3 direction = (target_pos - pos.value).normalized();
        pending.push_back(
            PendingProjectile{pos.value, direction, eff.attack_damage, team.id, kProjectileSpeed, e, best_target, owner_player});
    });

    // Melee damage, in attacker order. A target already at 0 HP (killed by an
    // earlier attacker this tick) is skipped, deterministically.
    for (const PendingMelee& m : pending_melee) {
        if (!world.is_alive(m.target) || !world.has<Health>(m.target)) {
            continue;
        }
        const core::Scalar dealt = apply_damage(world, make_damage(world, m.source, m.target, m.damage));
        if (events != nullptr) {
            events->emit(SimEvent{SimEvent::Type::MeleeHit, 0, m.source, m.target, Entity{},
                                  world.get<Position>(m.target).value, dealt});
        }
    }

    // Spawning happens strictly after the query loop above completes — see
    // docs/milestone2_combat_design.md for why this ordering is a
    // correctness requirement, not a style choice.
    for (const PendingProjectile& p : pending) {
        const Entity projectile = world.create_entity();
        world.emplace<Position>(projectile, Position{p.origin});
        world.emplace<Velocity>(projectile, Velocity{p.direction * p.speed});
        world.emplace<Projectile>(projectile, Projectile::make(p.damage, p.owner_team, kProjectileTtlSeconds, p.source, p.target,
                                                                       p.owner_player));
        if (events != nullptr) {
            events->emit(SimEvent{SimEvent::Type::ProjectileLaunched, 0, p.source, p.target, projectile, p.origin,
                                  p.damage});
        }
    }
}

void projectile_collision_system(World& world, const SpatialIndex& spatial_index, core::Scalar dt_seconds,
                                 EventBuffer* events) {
    std::vector<Entity> to_destroy;

    world.each<Position, Projectile>(
        [&world, &spatial_index, &to_destroy, &events, dt_seconds](Entity e, Position& pos, Projectile& projectile) {
            std::vector<Entity> candidates;
            spatial_index.query_radius(pos.value, kProjectileHitRadius, candidates);

            Entity hit{};
            for (const Entity candidate : candidates) {
                if (candidate == e) {
                    continue;
                }
                if (!world.has<Team>(candidate) || !world.has<Health>(candidate)) {
                    continue;
                }
                if (world.get<Team>(candidate).id == projectile.owner_team && candidate != projectile.target) {
                    continue;  // friendly, unless this shot was aimed at it (a deny)
                }
                if (world.get<Health>(candidate).current <= 0.0) {
                    continue;
                }
                hit = candidate;
                break;  // first match in deterministic grid-traversal order
            }

            if (hit.is_valid()) {
                DamageInstance damage;
                damage.source = projectile.source;
                damage.target = hit;
                damage.amount = projectile.damage;
                damage.type = static_cast<components::DamageType>(projectile.damage_type);
                damage.source_team = projectile.owner_team;
                damage.source_player = projectile.owner_player;
                const core::Scalar dealt = apply_damage(world, damage);
                if (events != nullptr) {
                    events->emit(SimEvent{SimEvent::Type::ProjectileHit, 0, Entity{}, hit, e, pos.value, dealt});
                }
                to_destroy.push_back(e);
                return;
            }

            projectile.ttl_seconds -= dt_seconds;
            if (projectile.ttl_seconds <= 0.0) {
                to_destroy.push_back(e);
            }
        });

    for (const Entity e : to_destroy) {
        world.destroy_entity(e);
    }
}

void death_system(World& world, EventBuffer* events, std::vector<Kill>* kills) {
    std::vector<Entity> to_destroy;

    // Collected first, destroyed after: each<Health> (a single-component
    // query) iterates ComponentPool<Health>'s live dense arrays directly
    // rather than a snapshot copy (unlike the 2- and 3-component
    // overloads), so destroying an entity mid-callback here would shrink
    // the very array being iterated — see
    // docs/milestone2_combat_design.md.
    world.each<Health>([&to_destroy](Entity e, const Health& health) {
        if (health.current <= 0.0) {
            to_destroy.push_back(e);
        }
    });

    for (const Entity e : to_destroy) {
        const Vec3 where = world.has<Position>(e) ? world.get<Position>(e).value : Vec3{0.0, 0.0, 0.0};
        Kill kill;
        kill.victim = e;
        kill.victim_team = world.has<Team>(e) ? world.get<Team>(e).id : -1;
        kill.position = where;
        if (world.has<components::UnitInfo>(e)) {
            kill.victim_def = world.get<components::UnitInfo>(e).def_id;
            kill.victim_kind = world.get<components::UnitInfo>(e).kind;
        }
        if (world.has<components::Owner>(e)) kill.victim_player = world.get<components::Owner>(e).player;
        if (world.has<components::Experience>(e)) {
            kill.victim_level = world.get<components::Experience>(e).level;
            kill.victim_xp = world.get<components::Experience>(e).xp;
        }
        if (world.has<components::LastAttacker>(e)) {
            const components::LastAttacker& last = world.get<components::LastAttacker>(e);
            kill.killer = last.attacker;
            kill.killer_team = last.team;
            kill.killer_player = core::PlayerId{last.player};
            kill.denied = kill.victim_team >= 0 && last.team == kill.victim_team;
        }
        if (events != nullptr) {
            events->emit(SimEvent{SimEvent::Type::UnitDied, 0, kill.killer, e, Entity{}, where,
                                  kill.denied ? 1.0 : 0.0});
        }
        if (kills != nullptr && kill.killer.is_valid()) kills->push_back(kill);
        world.destroy_entity(e);
    }
}

}  // namespace thalassa::sim::systems
