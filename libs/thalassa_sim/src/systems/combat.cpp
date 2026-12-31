#include "thalassa/sim/systems/combat.hpp"

#include <algorithm>
#include <limits>
#include <vector>

#include "thalassa/core/random.hpp"
#include "thalassa/sim/nav/nav_map.hpp"

#include "thalassa/core/math/vector.hpp"
#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/footprint.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/respawn.hpp"
#include "thalassa/sim/stats.hpp"
#include "thalassa/sim/systems/neutrals.hpp"
#include "thalassa/sim/vision.hpp"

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
    bool missed;                 // an uphill miss: it flies but hits for nothing
};

// Melee release: damage is applied after the query loop, in attacker order,
// for the same reason spawns are deferred (a later attacker in the same tick
// must not see a half-updated world mid-iteration).
struct PendingMelee {
    Entity source;
    Entity target;
    core::Scalar damage;
    bool missed;  // an uphill miss
};

// Rolls an uphill miss (combat.hpp, UphillMiss) for an attack from `from` at `to`; consumes the Rng only when the
// attacker stands lower.
bool rolls_uphill_miss(const World& world, const UphillMiss& uphill, Entity attacker, const Vec3& from, const Vec3& to) {
    if (uphill.map == nullptr || uphill.rng == nullptr || !(uphill.chance > 0.0) || !uphill.map->has_levels() ||
        world.has<components::Flying>(attacker)) {
        return false;
    }
    if (uphill.map->level_at(from) >= uphill.map->level_at(to)) return false;
    return uphill.rng->next_scalar01() < uphill.chance;
}

constexpr std::uint32_t kStateCannotAttack = kStateStunned | kStateDisarmed;

// One tick of basic attacks. attack() runs for every unit that can attack, in world order; what it decides to deal and to
// spawn waits in lists until resolve(), so no attacker sees a world half changed by another one of the same tick.
class AttackTick {
public:
    AttackTick(World& world, const SpatialIndex& spatial_index, core::Scalar dt_seconds, EventBuffer* events,
               const Vision* vision, std::vector<AttackStart>* started, core::Scalar range_buffer,
               const UphillMiss& uphill)
        : world_(world), spatial_index_(spatial_index), dt_seconds_(dt_seconds), events_(events), vision_(vision),
          started_(started), range_buffer_(range_buffer), uphill_(uphill), footprints_(footprint_targets(world)) {}

    void attack(Entity e, const Vec3& pos, std::int32_t team, CombatStats& stats);
    void resolve();

private:
    // The attacking unit, for the length of its attack() call.
    struct Attacker {
        Entity entity;
        Vec3 position;
        std::int32_t team;
        components::Stats now;  // what the unit currently has (stats.hpp)
        CombatStats& stats;
    };

    void swing(const Attacker& self, bool interrupted, bool cannot_attack, bool walking);
    void cancel_swing(const Attacker& self, AttackState& state);
    void release(const Attacker& self, const AttackProfile& profile, AttackState& state);
    [[nodiscard]] Entity start_attack(const Attacker& self);
    void launch(const Attacker& self, Entity target, core::Scalar speed);
    [[nodiscard]] Entity find_target(Entity self, const Vec3& pos, std::int32_t team, core::Scalar range);

    World& world_;
    const SpatialIndex& spatial_index_;
    core::Scalar dt_seconds_;
    EventBuffer* events_;
    const Vision* vision_;
    std::vector<AttackStart>* started_;
    core::Scalar range_buffer_;
    const UphillMiss& uphill_;
    std::vector<FootprintTarget> footprints_;
    std::vector<Entity> candidates_;  // reused by every search
    std::vector<PendingProjectile> projectiles_;
    std::vector<PendingMelee> melee_;
};

// Nearest living enemy within `range`, ties -> lowest Entity::index (fully deterministic even on an exact distance tie,
// see docs/milestone2_combat_design.md).
Entity AttackTick::find_target(Entity self, const Vec3& pos, std::int32_t team, core::Scalar range) {
    // An explicit attack order wins while its target is in range.
    if (world_.has<components::Chase>(self)) {
        const Entity wanted = world_.get<components::Chase>(self).target;
        if (world_.is_alive(wanted) && world_.has<Team>(wanted) && world_.has<Health>(wanted) &&
            world_.has<Position>(wanted) &&
            (world_.get<Team>(wanted).id != team || is_deniable(world_, wanted)) &&
            world_.get<Health>(wanted).current > 0.0 && !is_invulnerable(world_, wanted) &&
            attack_distance(world_, wanted, pos) <= range && can_see(world_, vision_, self, wanted)) {
            return wanted;
        }
    }

    // A neutral creep fights only the unit it is aggroed on (its Chase, above; systems/neutrals.hpp): idle or
    // walking home it attacks nobody, even an enemy standing next to it.
    if (world_.has<components::NeutralAI>(self)) {
        return Entity{};
    }
    // Nor does a hero after a plain move order (Dota's auto-attack setting: components::AutoAttackSuppressed).
    if (world_.has<components::AutoAttackSuppressed>(self)) {
        return Entity{};
    }

    // Units by their center (the spatial index), buildings by their outline (footprint.hpp): a building may come
    // up twice, which changes nothing.
    candidates_.clear();
    spatial_index_.query_radius(pos, range, candidates_);
    add_footprints_in_reach(footprints_, pos, range, candidates_);

    Entity best_target{};
    core::Scalar best_dist = std::numeric_limits<core::Scalar>::max();
    for (const Entity candidate : candidates_) {
        if (candidate == self) {
            continue;
        }
        if (!world_.has<Team>(candidate) || !world_.has<Health>(candidate)) {
            continue;  // not a combat-capable entity (e.g. another projectile)
        }
        if (world_.get<Team>(candidate).id == team) {
            continue;  // not an enemy
        }
        if (world_.get<Health>(candidate).current <= 0.0) {
            continue;  // already dead this tick, about to be removed by death_system
        }
        if (!can_see(world_, vision_, self, candidate)) {
            continue;  // in the fog
        }
        if (is_invulnerable(world_, candidate)) {
            continue;  // a protected tower (buildings.hpp): not worth a swing
        }
        if (is_passive_neutral(world_, candidate)) {
            continue;  // a calm neutral creep is only attacked on an order (systems/neutrals.hpp)
        }

        const core::Scalar dist = attack_distance(world_, candidate, pos);
        if (dist > range) {
            continue;  // out of range (buildings were only filtered by their reach)
        }
        if (dist < best_dist ||
            (dist == best_dist && (!best_target.is_valid() || candidate.index() < best_target.index()))) {
            best_dist = dist;
            best_target = candidate;
        }
    }
    return best_target;
}

void AttackTick::attack(Entity e, const Vec3& pos, std::int32_t team, CombatStats& stats) {
    const Attacker self{e, pos, team, get_stats(world_, e), stats};
    stats.cooldown_remaining_seconds -= dt_seconds_;
    // Stunned or disarmed units can not attack, nor can a unit winding up a cast or in the air (abilities.hpp); a swing
    // in progress is interrupted (no cooldown cost).
    const bool interrupted = world_.has<components::Casting>(e) || world_.has<components::Leap>(e) ||
                             (self.now.state_flags & kStateCannotAttack) != 0;
    // Neither can a unit walking an order (a Destination that is not a chase's leg): Dota's move order walks past
    // enemies and drops the attack it interrupts, and an attack-move stops before it fights (attack_move_system). Once
    // the walk ends the unit is idle and fights what is in range again.
    // Dota: a unit attacks standing. A chaser still walking its last steps into range starts no swing yet (chase_system
    // stops it at kChaseReachFraction of its range); a swing already started goes on.
    const bool walking = world_.has<components::Destination>(e);
    const bool cannot_attack = interrupted || (walking && !world_.has<components::Chase>(e));

    if (world_.has<AttackProfile>(e) && world_.has<AttackState>(e)) {
        swing(self, interrupted, cannot_attack, walking);
        return;
    }
    // Without an AttackProfile: an instant basic projectile.
    if (cannot_attack || walking) return;
    const Entity target = start_attack(self);
    if (target.is_valid()) launch(self, target, kProjectileSpeed);
}

// Windup, release, backswing (units with an AttackProfile).
void AttackTick::swing(const Attacker& self, bool interrupted, bool cannot_attack, bool walking) {
    const AttackProfile& profile = world_.get<AttackProfile>(self.entity);
    AttackState& state = world_.get<AttackState>(self.entity);

    // Backswing (Dota): the unit finishes its swing standing; steering holds the walks systems give it (a chase, an
    // attack-move going on), so walking does not end it. Its time running out, a stun, a disarm, a cast or a leap does;
    // an order already did (apply_commands, end_attack_backswing).
    if (state.phase == AttackState::kBackswing) {
        state.remaining_seconds -= dt_seconds_;
        if (state.remaining_seconds > 0.0 && !interrupted) return;
        state = AttackState{};
    }

    if (cannot_attack) {
        if (state.phase == AttackState::kWindup) cancel_swing(self, state);
        return;
    }

    if (state.phase == AttackState::kWindup) {
        const bool target_ok =
            world_.is_alive(state.target) && world_.has<Health>(state.target) && world_.has<Position>(state.target) &&
            world_.get<Health>(state.target).current > 0.0 &&
            attack_distance(world_, state.target, self.position) <= self.now.attack_range + range_buffer_ &&
            can_see(world_, vision_, self.entity, state.target);
        if (!target_ok) {
            cancel_swing(self, state);
            return;
        }
        state.remaining_seconds -= dt_seconds_;
        if (state.remaining_seconds <= 0.0) release(self, profile, state);
        return;
    }

    // Idle: start a new attack when ready. Its cooldown counts from the start (like Dota's attack rate).
    if (walking) {
        if (self.stats.cooldown_remaining_seconds <= 0.0) self.stats.cooldown_remaining_seconds = 0.0;
        return;
    }
    const Entity target = start_attack(self);
    if (!target.is_valid()) return;
    state.phase = AttackState::kWindup;
    state.target = target;
    state.remaining_seconds = profile.windup_seconds;
    emit(events_, SimEvent::Type::AttackStarted, self.entity, target, self.position, profile.windup_seconds,
         self.now.attack_cooldown_seconds);
    if (state.remaining_seconds <= 0.0) release(self, profile, state);  // zero windup: release in the same tick
}

// An interrupted attack costs no cooldown.
void AttackTick::cancel_swing(const Attacker& self, AttackState& state) {
    emit(events_, SimEvent::Type::AttackCancelled, self.entity, state.target, self.position);
    state.phase = AttackState::kIdle;
    state.target = Entity{};
    state.remaining_seconds = 0.0;
    self.stats.cooldown_remaining_seconds = 0.0;
}

// The attack leaves the unit: melee = deferred direct damage, ranged = deferred projectile.
void AttackTick::release(const Attacker& self, const AttackProfile& profile, AttackState& state) {
    if (profile.kind == AttackProfile::kMelee) {
        const Vec3 target_pos = world_.get<Position>(state.target).value;
        const bool missed = rolls_uphill_miss(world_, uphill_, self.entity, self.position, target_pos);
        melee_.push_back(PendingMelee{self.entity, state.target, self.now.attack_damage, missed});
    } else {
        launch(self, state.target, profile.projectile_speed);
    }
    // Then the backswing, cut to the time left before the next attack may start (a fast attacker is never slowed by it);
    // none: idle at once.
    const core::Scalar backswing =
        std::min(profile.backswing_seconds, std::max(self.stats.cooldown_remaining_seconds, 0.0));
    if (backswing > 0.0) {
        state.phase = AttackState::kBackswing;  // `target` stays: the unit it just hit
        state.remaining_seconds = backswing;
    } else {
        state = AttackState{};
    }
}

// Off cooldown and an enemy in reach: the cooldown starts and the enemy is returned. Else an invalid Entity (the unit
// stays ready).
Entity AttackTick::start_attack(const Attacker& self) {
    if (self.stats.cooldown_remaining_seconds > 0.0) return Entity{};
    self.stats.cooldown_remaining_seconds = 0.0;
    const Entity target = find_target(self.entity, self.position, self.team, self.now.attack_range);
    if (!target.is_valid()) return Entity{};
    self.stats.cooldown_remaining_seconds = self.now.attack_cooldown_seconds;
    if (started_ != nullptr) started_->push_back(AttackStart{self.entity, target});
    return target;
}

void AttackTick::launch(const Attacker& self, Entity target, core::Scalar speed) {
    const Vec3 target_pos = world_.get<Position>(target).value;
    const std::uint32_t owner_player = world_.has<components::Owner>(self.entity)
                                           ? world_.get<components::Owner>(self.entity).player.value()
                                           : 0xFFFFFFFFu;
    const bool missed = rolls_uphill_miss(world_, uphill_, self.entity, self.position, target_pos);
    projectiles_.push_back(PendingProjectile{self.position, (target_pos - self.position).normalized(),
                                             self.now.attack_damage, self.team, speed, self.entity, target, owner_player,
                                             missed});
}

void AttackTick::resolve() {
    // Melee damage, in attacker order. A target already at 0 HP (killed by an earlier attacker this tick) takes none.
    for (const PendingMelee& m : melee_) {
        if (!world_.is_alive(m.target) || !world_.has<Health>(m.target)) continue;
        const core::Scalar dealt =
            m.missed ? 0.0 : apply_damage(world_, make_damage(world_, m.source, m.target, m.damage));
        emit(events_, m.missed ? SimEvent::Type::AttackMissed : SimEvent::Type::MeleeHit, m.source, m.target,
             world_.get<Position>(m.target).value, dealt);
    }
    // Entities are created after the query loop: see docs/milestone2_combat_design.md for why this ordering is a
    // correctness requirement, not a style choice.
    for (const PendingProjectile& p : projectiles_) {
        const Entity projectile = world_.create_entity();
        world_.emplace<Position>(projectile, Position{p.origin});
        world_.emplace<Velocity>(projectile, Velocity{p.direction * p.speed});
        Projectile shot =
            Projectile::make(p.damage, p.owner_team, kProjectileTtlSeconds, p.source, p.target, p.owner_player);
        if (p.missed) shot.flags |= Projectile::kMissed;
        world_.emplace<Projectile>(projectile, shot);
        emit(events_, SimEvent{SimEvent::Type::ProjectileLaunched, 0, p.source, p.target, projectile, p.origin, p.damage});
    }
}

}  // namespace

void combat_system(World& world, const SpatialIndex& spatial_index, core::Scalar dt_seconds, EventBuffer* events,
                   const Vision* vision, std::vector<AttackStart>* started, core::Scalar range_buffer,
                   const UphillMiss& uphill) {
    AttackTick tick(world, spatial_index, dt_seconds, events, vision, started, range_buffer, uphill);
    world.each<Position, Team, CombatStats>([&tick](Entity e, const Position& pos, const Team& team, CombatStats& stats) {
        tick.attack(e, pos.value, team.id, stats);
    });
    tick.resolve();
}

void projectile_system(World& world, core::Scalar dt_seconds, EventBuffer* events) {
    std::vector<Entity> to_destroy;

    world.each<Position, Projectile>([&world, &to_destroy, &events, dt_seconds](Entity e, Position& pos,
                                                                                 Projectile& projectile) {
        // Dota's attack projectiles: they follow their target and hit nobody else (a unit in the way is not hurt). A
        // shot whose target died or left the map (a dead hero) fizzles.
        const Entity target = projectile.target;
        if (!world.is_alive(target) || !world.has<Position>(target) || !world.has<Health>(target) ||
            world.get<Health>(target).current <= 0.0) {
            to_destroy.push_back(e);
            return;
        }

        // Hit when the target (a building by its outline) is within the hit radius, or within this tick's flight
        // (a fast shot never steps over its target).
        const core::Scalar speed = world.has<Velocity>(e) ? world.get<Velocity>(e).value.length() : 0.0;
        if (attack_distance(world, target, pos.value) <= kProjectileHitRadius + speed * dt_seconds) {
            DamageInstance damage;
            damage.source = projectile.source;
            damage.target = target;
            damage.amount = projectile.damage;
            damage.type = static_cast<components::DamageType>(projectile.damage_type);
            damage.source_team = projectile.owner_team;
            damage.source_player = projectile.owner_player;
            const bool missed = (projectile.flags & Projectile::kMissed) != 0;
            const core::Scalar dealt = missed ? 0.0 : apply_damage(world, damage);
            if (events != nullptr) {
                events->emit(SimEvent{SimEvent::Type::ProjectileHit, 0, Entity{}, target, e, pos.value, dealt});
                if (missed) {
                    events->emit(SimEvent{SimEvent::Type::AttackMissed, 0, projectile.source, target, e, pos.value, 0.0});
                }
            }
            to_destroy.push_back(e);
            return;
        }

        projectile.ttl_seconds -= dt_seconds;
        if (projectile.ttl_seconds <= 0.0) {
            to_destroy.push_back(e);
            return;
        }
        // Homing: the next tick's flight heads for where the target is now, at the shot's own speed.
        if (world.has<Velocity>(e)) {
            world.get<Velocity>(e).value = (world.get<Position>(target).value - pos.value).normalized() * speed;
        }
    });

    for (const Entity e : to_destroy) {
        world.destroy_entity(e);
    }
}

void death_system(World& world, EventBuffer* events, std::vector<Kill>* kills,
                  std::vector<std::int32_t>* fallen_ancient_teams) {
    std::vector<Entity> to_destroy;

    // Collected first, destroyed after: each<Health> (a single-component
    // query) iterates ComponentPool<Health>'s live dense arrays directly
    // rather than a snapshot copy (unlike the 2- and 3-component
    // overloads), so destroying an entity mid-callback here would shrink
    // the very array being iterated — see
    // docs/milestone2_combat_design.md.
    world.each<Health>([&world, &to_destroy](Entity e, const Health& health) {
        if (health.current <= 0.0 && !is_awaiting_respawn(world, e)) {  // a dead hero / courier died already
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
        emit(events, SimEvent::Type::UnitDied, kill.killer, e, where, kill.denied ? 1.0 : 0.0);
        if (kills != nullptr && kill.killer.is_valid()) kills->push_back(kill);
        if (fallen_ancient_teams != nullptr && world.has<components::Building>(e) &&
            (world.get<components::Building>(e).flags & kUnitFlagAncient) != 0) {
            fallen_ancient_teams->push_back(kill.victim_team);
        }
        if (world.has<components::HeroRespawn>(e) || world.has<components::Courier>(e)) {
            continue;  // a hero / courier stays: respawn_system takes it off the map until it respawns (respawn.hpp)
        }
        world.destroy_entity(e);
    }
}

}  // namespace thalassa::sim::systems
