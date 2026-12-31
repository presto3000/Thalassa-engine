#pragma once

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/types.hpp"
#include <vector>

#include "thalassa/sim/components.hpp"
#include "thalassa/sim/events.hpp"
#include "thalassa/sim/kills.hpp"
#include "thalassa/sim/spatial_index.hpp"

// Combat systems for Milestone 2. Run in this fixed order, after movement
// has been resolved for the tick (see SimWorld::tick):
//
//   1. combat_system: for every entity with (Position, Team, CombatStats),
//      ticks its cooldown down; if ready and an enemy is within
//      attack_range (found via the spatial index, nearest-wins, ties
//      broken by lowest Entity::index — see
//      docs/milestone2_combat_design.md), spawns a Projectile entity
//      aimed at it and resets the cooldown.
//   2. projectile_system: for every entity with (Position, Projectile):
//      Dota's attack projectile, homing on Projectile::target and hitting
//      nobody else. When the target (a building by its outline) is within
//      the hit radius plus this tick's flight, applies damage and destroys
//      the projectile; a target that died or left the map makes it fizzle;
//      otherwise it ages by dt (destroyed when its ttl runs out) and its
//      Velocity is turned toward the target's current position.
//   3. death_system: destroys every entity whose Health.current <= 0 (a hero stays for respawn_system: respawn.hpp).
//
// combat_system takes the SpatialIndex by const reference rather than
// rebuilding its own — SimWorld::tick() rebuilds it once, right after
// movement, and every system that needs "who's near whom" this tick reads
// that same snapshot. projectile_system needs none: a projectile only
// looks at its own target.

namespace thalassa::core {
class Rng;
}
namespace thalassa::sim {
class Vision;
namespace nav {
class NavMap;
}
}

namespace thalassa::sim::systems {

// `events` (optional, may be null) receives presentation notifications — see
// thalassa/sim/events.hpp. Passing it never changes simulation results.
//
// Units WITHOUT an AttackProfile attack exactly as in Milestone 2. Units WITH
// one (and an AttackState) use the windup/release flow: pick a target when
// the cooldown is ready -> AttackStarted -> after windup_seconds, release:
// Melee applies damage directly (MeleeHit), Ranged launches a projectile with
// the hero's own speed (ProjectileLaunched). The windup is cancelled
// (AttackCancelled, cooldown refunded) if the locked target dies or gets
// further than attack_range + `range_buffer` (Dota's attack range buffer,
// EconomyRules::attack_range_buffer) before release. After the release the
// attacker finishes its swing standing (AttackState::kBackswing, Dota's
// backswing: AttackProfile::backswing_seconds, cut to cooldown - windup):
// it walks nowhere on its own (steering holds it, attack_backswing_holds),
// and the backswing ends when its time is up, on a stun / disarm / cast /
// leap, or at once on an order (MoveTo, AttackTarget, CastAbility:
// end_attack_backswing from apply_commands).
//
// `vision` (optional, fog of war): a unit attacks only enemies its team sees (auto-acquire and
// attack orders alike), and a windup is cancelled when its target disappears into the fog.
// Projectiles already launched still fly and hit. Null = every target visible.
// An attack that started this tick (a windup began, or a unit without an AttackProfile fired).
struct AttackStart {
    core::ecs::Entity attacker;
    core::ecs::Entity target;
};

// `started` (optional) receives every attack that started this tick, in attacker order: rules that react to an attack
// (lane creep aggro, systems/lane_creeps.hpp) read it after the system. Unlike `events`, it is simulation input.
// Uphill misses (high ground, Dota): an attack released from a lower terrain level of `map` than its target's misses
// with `chance` (EconomyRules::uphill_miss_chance), rolled with `rng` (the match Rng) at the release, in attacker order.
// A miss deals no damage: a melee miss sends AttackMissed instead of MeleeHit, a ranged miss flies
// (Projectile::kMissed) and sends ProjectileHit with value 0 and AttackMissed when it arrives. Flying attackers, flat
// maps, a null map / rng and chance 0 never miss (no roll: the Rng is untouched).
struct UphillMiss {
    const nav::NavMap* map = nullptr;
    core::Scalar chance = 0.0;
    core::Rng* rng = nullptr;
};

void combat_system(core::ecs::World& world, const SpatialIndex& spatial_index, core::Scalar dt_seconds,
                   EventBuffer* events = nullptr, const Vision* vision = nullptr,
                   std::vector<AttackStart>* started = nullptr, core::Scalar range_buffer = 0.0,
                   const UphillMiss& uphill = {});

// Whether `e` is finishing an attack (AttackState::kBackswing): it stands; walks it was given by a system (a chase,
// an attack-move going on, a lane walk) wait for the end of the backswing.
[[nodiscard]] inline bool attack_backswing_holds(const core::ecs::World& world, core::ecs::Entity e) {
    return world.has<components::AttackState>(e) &&
           world.get<components::AttackState>(e).phase == components::AttackState::kBackswing;
}

// An order cancels the backswing (Dota's animation cancel): the unit is free at once. No effect in any other phase.
inline void end_attack_backswing(core::ecs::World& world, core::ecs::Entity e) {
    if (attack_backswing_holds(world, e)) {
        world.get<components::AttackState>(e) = components::AttackState{};
    }
}
void projectile_system(core::ecs::World& world, core::Scalar dt_seconds, EventBuffer* events = nullptr);
// Removes everything at 0 HP, except heroes (components::HeroRespawn) and couriers (components::Courier): they are
// reported the same way (UnitDied, a Kill) and left to respawn_system, which takes them off the map until they
// respawn. If `kills` is given, appends one Kill per death that was credited to somebody
// (see kills.hpp), in a deterministic order, for the economy to settle.
// `fallen_ancient_teams` (optional) receives the team of every dying ancient (buildings.hpp), in death order.
void death_system(core::ecs::World& world, EventBuffer* events = nullptr, std::vector<Kill>* kills = nullptr,
                  std::vector<std::int32_t>* fallen_ancient_teams = nullptr);

}  // namespace thalassa::sim::systems
