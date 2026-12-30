#pragma once

#include <cstdint>
#include <cstring>

#include "thalassa/core/ecs/entity.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/types.hpp"

// Plain-data (trivially copyable) components for Milestone 1's movement
// slice. Trivial copyability is load-bearing, not incidental: it's what
// lets ComponentPool<T>::serialize()/deserialize() (see component_pool.hpp)
// use a raw memcpy of the dense array instead of per-field logic, which is
// both faster and removes an entire category of serialization bugs (a
// field silently missing from hand-written (de)serialization code).

namespace thalassa::sim::components {

// World-space position. Deliberately just a position, no orientation —
// Milestone 1 has no facing-dependent gameplay yet (that arrives with
// abilities/attacks in Milestone 2); adding Transform's rotation now would
// be speculative complexity.
// Dota damage types (see damage.hpp): Physical is reduced by armor, Magical by magic resistance, Pure by nothing.
enum class DamageType : std::uint32_t { Physical = 0, Magical = 1, Pure = 2 };

struct Position {
    core::math::Vec3 value{0.0, 0.0, 0.0};
};

// Current per-tick velocity, in units/second. Written by the movement
// systems below (steering_system sets its direction/magnitude,
// integration_system consumes it); also readable by future systems that
// want current heading (e.g. presentation-layer interpolation, or a future
// facing/orientation system) without recomputing it from position deltas.
struct Velocity {
    core::math::Vec3 value{0.0, 0.0, 0.0};
};

// Presence of this component means "this entity wants to move toward
// `target`". steering_system removes it once the entity arrives (see
// movement.cpp), which is why it's a separate addable/removable component
// rather than an "is_active" bool living inside a permanent component —
// that keeps `each<Position, Destination>` queries automatically limited
// to only the entities currently traveling, no extra branch needed.
struct Destination {
    core::math::Vec3 target{0.0, 0.0, 0.0};
    core::Scalar speed = 5.0;            // units/second
    core::Scalar arrival_radius = 0.1;   // stop considering "arrived" within this distance
};

// --- Combat components (Milestone 2) ------------------------------------

// Which side an entity fights for. Deliberately a plain integer id, not an
// enum — the engine doesn't care how many teams exist or what they mean
// (2-team MOBA-style, N-team free-for-all, etc.); that's gameplay-content
// configuration, not something thalassa_sim hardcodes.
struct Team {
    std::int32_t id = 0;
};

// Which player (if any) owns/controls this entity. Separate from Team
// (multiple players can share a team) and currently just carried data —
// no system reads it yet in Milestone 2 — but it's the hook Milestone 3's
// "which client's input am I" and player-scoped commands attach to, so
// it's established now rather than retrofitted later.
struct Owner {
    core::PlayerId player{};
};

struct Health {
    core::Scalar current = 100.0;
    core::Scalar max = 100.0;
};

// A basic ranged "ability": attack_range/attack_damage/attack_cooldown_seconds
// are fixed configuration (set at spawn), cooldown_remaining_seconds is the
// only field combat_system mutates per tick. This is intentionally the
// simplest possible cooldown/cast framework per the milestone spec ("simple
// ability/skill framework") — one implicit ability per unit, auto-cast at
// the nearest enemy in range, no player-directed targeting or multiple
// abilities yet. See docs/milestone2_combat_design.md for why auto-cast
// rather than a full ability-selection system.
struct CombatStats {
    core::Scalar attack_damage = 10.0;
    core::Scalar attack_range = 15.0;
    core::Scalar attack_cooldown_seconds = 1.0;
    core::Scalar cooldown_remaining_seconds = 0.0;
};

// A deterministic ballistic projectile: straight-line travel (reuses
// Position+Velocity and integration_system — no separate projectile
// motion code needed), a fixed lifetime, and the damage/team it carries
// from the attack that spawned it. `owner_team` (not the owning Entity) is
// what collision checks against, so a projectile still deals damage
// correctly even if its firer died in the same tick it fired.
struct Projectile {
    core::Scalar damage = 0.0;
    std::int32_t owner_team = 0;
    std::uint32_t owner_player = 0xFFFFFFFFu;  // PlayerId value of the shooter (copied: the shooter may die in flight)
    core::Scalar ttl_seconds = 3.0;
    std::uint32_t damage_type = 0;  // DamageType
    std::uint32_t reserved_ = 0;    // explicit padding
    core::ecs::Entity source{};  // who fired it (kill credit)
    core::ecs::Entity target{};  // who it was aimed at: the only ALLIED unit it may hit (a deny shot)

    [[nodiscard]] static Projectile make(core::Scalar dmg, std::int32_t team, core::Scalar ttl,
                                         core::ecs::Entity from = {}, core::ecs::Entity at = {},
                                         std::uint32_t player = 0xFFFFFFFFu,
                                         DamageType type = DamageType::Physical) noexcept {
        Projectile p;
        p.damage = dmg;
        p.owner_team = team;
        p.ttl_seconds = ttl;
        p.owner_player = player;
        p.damage_type = static_cast<std::uint32_t>(type);
        p.source = from;
        p.target = at;
        return p;
    }
};
static_assert(sizeof(Projectile) == 8 + 4 + 4 + 8 + 4 + 4 + 8 + 8, "Projectile must have no implicit padding");

// BASE defensive stats of a unit (optional: absent = armor 0, magic resistance 0). Armor follows Dota's
// formula (physical multiplier = 1 - 0.06a / (1 + 0.06|a|), so negative armor amplifies); magic_resist is a
// fraction (0.25 = 25 % less magical damage, can go negative). What systems actually use is Stats (below).
struct Defense {
    core::Scalar armor = 0.0;
    core::Scalar magic_resist = 0.0;
};
static_assert(sizeof(Defense) == 16, "Defense must have no implicit padding");

// DERIVED stats, recomputed from the base components (CombatStats, Defense, and later the unit's modifiers) at
// the start of every tick by stats_system. NOT saved in snapshots (it is a pure function of saved state), so
// never write to it; change the base or add a modifier. Systems read it through get_stats() (stats.hpp).
struct Stats {
    core::Scalar attack_damage = 0.0;
    core::Scalar attack_range = 0.0;
    core::Scalar attack_cooldown_seconds = 0.0;
    core::Scalar armor = 0.0;
    core::Scalar magic_resist = 0.0;
    core::Scalar speed_scale = 1.0;  // multiplies the speed of every move order (slows/hastes; 0 when stunned/rooted)
    std::uint32_t state_flags = 0;   // StateFlag bits from active modifiers (stunned, rooted, ...), see modifiers.hpp
    std::uint32_t reserved_ = 0;
};

// What a unit IS in game terms: which UnitDef (GameData) it was created from and its kind (hero, creep, ...).
// Rules key off `kind` (deny threshold, bounties, XP); presentation maps `def_id` to a mesh. Absent on units that
// were spawned with explicit stats (tests, legacy commands).
enum class UnitKind : std::uint32_t { Unknown = 0, Hero = 1, LaneCreep = 2, NeutralCreep = 3, Building = 4, Summon = 5 };

struct UnitInfo {
    std::uint32_t def_id = 0;
    std::uint32_t kind = 0;  // UnitKind
};
static_assert(sizeof(UnitInfo) == 8, "UnitInfo must have no implicit padding");

// Mana pool (A4). Present on units whose UnitDef has max_mana > 0. Regenerates every tick (ability_system).
struct Mana {
    core::Scalar current = 0.0;
    core::Scalar max = 0.0;
    core::Scalar regen_per_second = 0.0;
};
static_assert(sizeof(Mana) == 24, "Mana must have no implicit padding");

// The abilities a unit can cast: AbilityDef ids (GameData) per slot (0 = empty) and the ticks left before each slot
// can be cast again. Present on units whose UnitDef lists at least one ability.
inline constexpr std::uint32_t kMaxAbilitySlots = 4;
struct Abilities {
    std::uint32_t id[kMaxAbilitySlots] = {0, 0, 0, 0};
    std::uint32_t cooldown_ticks[kMaxAbilitySlots] = {0, 0, 0, 0};
    // Learned level per slot (0 = not learned, cannot be cast). Heroes start at 0 and spend skill points
    // (LearnAbility); units without Experience start with every slot at level 1.
    std::uint32_t level[kMaxAbilitySlots] = {0, 0, 0, 0};
};
static_assert(sizeof(Abilities) == 48, "Abilities must have no implicit padding");

// A player's gold and scoreboard counters (E2/E4). One entity per player that has a hero, created when the player's
// first hero spawns. `team` is copied at creation so team bounties can find the allied wallets. `earned` is the
// lifetime gold total. The counters are updated by bounty_system when kills are settled: `hero_kills` (enemy heroes
// this player last-hit), `deaths` (this player's heroes that died), `last_hits` (enemy non-hero units last-hit) and
// `denies` (own-team units denied).
struct Wallet {
    std::uint32_t player = 0xFFFFFFFFu;
    std::int32_t team = -1;
    std::int32_t gold = 0;
    std::uint32_t earned = 0;
    std::uint32_t hero_kills = 0;
    std::uint32_t deaths = 0;
    std::uint32_t last_hits = 0;
    std::uint32_t denies = 0;
};
static_assert(sizeof(Wallet) == 32, "Wallet must have no implicit padding");

// Experience and level of a hero (E3). Created with the hero (level 1, one skill point); changed only by
// grant_xp (economy.hpp). Level-up growth is applied to the base components (Health.max, CombatStats, Defense,
// Mana.max) when it happens, so no other system needs to know about levels. `skill_points` are spent on
// abilities (Command::LearnAbility, see learn_ability in abilities.hpp).
struct Experience {
    std::int32_t xp = 0;
    std::int32_t level = 1;
    std::int32_t skill_points = 1;
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(Experience) == 16, "Experience must have no implicit padding");

// One active effect on a unit (poison, slow, stun, buff ...). Every effect instance is its own entity (no
// Position, just this), so it is saved in snapshots, ordered deterministically and found by ordinary queries.
// What the effect DOES comes from the data table entry `def` (ModifierDef in modifiers.hpp); this struct holds
// only the per-instance state. `source_team` / `source_player` are copied at application so credit for a poison
// kill survives the caster dying.
struct Modifier {
    core::ecs::Entity target{};
    core::ecs::Entity source{};
    std::uint32_t def = 0;
    std::int32_t ticks_left = 0;
    std::int32_t stacks = 1;
    std::int32_t pulse_ticks_left = 0;  // ticks until the next periodic effect (0 = the def has none)
    std::int32_t pulse_interval = 0;    // ticks between periodic effects, in ticks
    std::int32_t source_team = -1;
    std::uint32_t source_player = 0xFFFFFFFFu;
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(Modifier) == 8 + 8 + 4 * 8, "Modifier must have no implicit padding");

// Who dealt the damage that is (about to be) killing this entity, copied when the damage lands so the credit
// survives the attacker dying. Absent until the entity has been damaged. See kills.hpp.
struct LastAttacker {
    core::ecs::Entity attacker{};
    std::int32_t team = -1;
    std::uint32_t player = 0xFFFFFFFFu;  // PlayerId value; 0xFFFFFFFF = none
};
static_assert(sizeof(LastAttacker) == 8 + 4 + 4, "LastAttacker must have no implicit padding");

// How a unit's basic attack is delivered. OPTIONAL component: a unit WITHOUT
// AttackProfile keeps the Milestone 2 behaviour (instantly fires a basic
// projectile as soon as its cooldown allows). A unit WITH one uses the
// windup/release attack flow below, which is what animations key off.
//
//   Melee  : at the end of the windup, damage is applied to the target
//            directly. No projectile entity exists. Needs a short
//            attack_range (CombatStats), e.g. 2 m.
//   Ranged : at the end of the windup a Projectile is launched at the
//            target. projectile_speed (units/s) is per hero.
//
// windup_seconds is Dota's "attack point": time from starting the swing to
// the moment damage/projectile is released. The rest of the attack
// (backswing) needs no simulation: CombatStats::attack_cooldown_seconds
// counts from the START of the attack, so Unreal can derive
// backswing = attack_cooldown_seconds - windup_seconds for the animation.
//
// kind is an int32 (0 = Melee, 1 = Ranged), not an enum, and `reserved_` is
// explicit, so the struct has no implicit padding (raw-byte snapshots must
// be deterministic).
struct AttackProfile {
    static constexpr std::int32_t kMelee = 0;
    static constexpr std::int32_t kRanged = 1;

    std::int32_t kind = kRanged;
    std::int32_t reserved_ = 0;
    core::Scalar windup_seconds = 0.0;
    core::Scalar projectile_speed = 40.0;  // Ranged only
};
static_assert(sizeof(AttackProfile) == 24, "AttackProfile must have no implicit padding");

// Per-attacker runtime state of the windup/release flow (exists on units that
// have an AttackProfile). Phase Idle -> Windup (target locked, timer running)
// -> release -> Idle. Presentation can read it at any time (e.g. to resume an
// animation after a seek) in addition to listening for SimEvents.
struct AttackState {
    static constexpr std::int32_t kIdle = 0;
    static constexpr std::int32_t kWindup = 1;

    core::ecs::Entity target{};
    std::int32_t phase = kIdle;
    std::int32_t reserved_ = 0;
    core::Scalar windup_remaining_seconds = 0.0;
};
static_assert(sizeof(AttackState) == 24, "AttackState must have no implicit padding");

// --- Navigation components (pathfinding step 3) -----------------------------

// How big an entity is on the ground, in meters (a circle). Used to pick which inflated
// copy of the nav map the entity is routed on, so wide units do not plan through gaps they
// cannot fit. Absent = a point (radius 0). Also the size of the unit-vs-unit separation circle (systems/crowd.hpp): only entities with a Radius > 0 take part.
struct Radius {
    core::Scalar value = 0.0;
};
static_assert(sizeof(Radius) == 8, "Radius must have no implicit padding");

// A solid thing on the ground that units cannot walk through and that can appear or disappear
// while the match runs: a building, a tower, a tree (see nav/nav_world.hpp). The footprint is
// centered on the entity's Position: a circle (half_x = radius) or an axis-aligned box
// (half_x, half_y). Obstacles never move; to change one, remove it and create another.
// Destroying the entity (death, RemoveObstacle) opens the space again.
struct Obstacle {
    static constexpr std::uint32_t kCircle = 0;
    static constexpr std::uint32_t kBox = 1;
    core::Scalar half_x = 0.5;  // circle: radius
    core::Scalar half_y = 0.5;  // box only
    std::uint32_t shape = kCircle;
    std::uint32_t kind = 0;  // free for game code (0 = generic; e.g. 1 = tree, 2 = building)
};
static_assert(sizeof(Obstacle) == 8 + 8 + 4 + 4, "Obstacle must have no implicit padding");

// An attack order (Command::AttackTarget): pursue `target` until it is within the unit's attack
// range, fight it, and pursue again if it moves away. Cleared when the target dies/disappears
// or the unit gets a MoveTo. chase_system (systems/chase.hpp) turns it into Destinations/Paths.
struct Chase {
    static constexpr std::uint32_t kMinReplanTicks = 10;  // never replan more often than this
    core::ecs::Entity target{};
    core::Scalar speed = 5.0;
    std::uint32_t ticks_since_plan = kMinReplanTicks;  // starts "due": the first plan happens at once
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(Chase) == 8 + 8 + 4 + 4, "Chase must have no implicit padding");

// Stall detection for ordered units with a Radius (see systems/crowd.hpp). Every window of
// kWindowTicks ticks the unit must have moved a fair share of what its speed allows, or the
// window counts as stalled; enough stalled windows end the order (the unit "gives up" and rests
// where it is). Created and removed by crowd_system, never by commands.
struct MoveProgress {
    static constexpr std::uint32_t kWindowTicks = 30;
    core::math::Vec3 anchor{0.0, 0.0, 0.0};  // where the unit was when this window started
    std::uint32_t ticks_in_window = 0;
    std::uint32_t stalled_windows = 0;       // consecutive stalled windows so far
};
static_assert(sizeof(MoveProgress) == 24 + 4 + 4, "MoveProgress must have no implicit padding");

// The route an entity is following: waypoints from the nav planner (smoothed, in order).
// Exists only while the entity has a Destination and a nav map is set; steering_system
// consumes it. Fixed capacity so it stays a plain, snapshot-friendly struct; when a route
// is longer than kMaxWaypoints the stored part is followed first and the planner is asked
// again from where the unit stands (flag kTruncated).
struct Path {
    static constexpr std::uint16_t kMaxWaypoints = 16;
    static constexpr std::uint32_t kPartial = 1;    // goal unreachable: the route ends at the closest reachable point
    static constexpr std::uint32_t kTruncated = 2;  // more waypoints existed than fit: replan when these run out

    std::uint16_t count = 0;  // valid entries in points
    std::uint16_t next = 0;   // index of the waypoint being walked toward
    std::uint32_t flags = 0;
    core::math::Vec3 points[kMaxWaypoints];
};
static_assert(sizeof(Path) == 8 + 24 * Path::kMaxWaypoints, "Path must have no implicit padding");

}  // namespace thalassa::sim::components
