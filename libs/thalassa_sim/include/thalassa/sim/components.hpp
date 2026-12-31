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
//
// A unit walking a Destination without a Chase never swings (Dota: a move order walks past enemies; combat_system).
struct Destination {
    core::math::Vec3 target{0.0, 0.0, 0.0};
    core::Scalar speed = 5.0;            // units/second
    core::Scalar arrival_radius = 0.1;   // arrived within this distance: stops where it stands (no snap onto target)
};
static_assert(sizeof(Destination) == 24 + 8 + 8, "Destination must have no implicit padding");

// An attack-move order (Command::attack_move_to; systems/attack_move.hpp): walk to `goal`, stop to fight the enemies
// that come within the unit's acquisition range, then walk on. The current leg is a Destination (kWalking) or a
// Chase (kFighting); the order ends at the goal.
struct AttackMove {
    static constexpr std::uint32_t kWalking = 0;
    static constexpr std::uint32_t kFighting = 1;

    core::math::Vec3 goal{0.0, 0.0, 0.0};
    core::Scalar speed = 5.0;  // units/second, walking and chasing
    std::uint32_t phase = kWalking;
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(AttackMove) == 24 + 8 + 4 + 4, "AttackMove must have no implicit padding");

// Dota's auto-attack after a move order (its default "Standard" auto-attack setting; docs/chase_and_group_moves.md): a
// hero sent somewhere with a plain move order picks no targets of its own when the walk ends (it arrived, or a crowd
// stopped it), even with enemies in range. An attack order, an attack-move or a cast ends this, as does a respawn.
// Only a hero gets it (apply_commands); combat_system reads it.
struct AutoAttackSuppressed {
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(AutoAttackSuppressed) == 4, "AutoAttackSuppressed must have no implicit padding");

// --- Combat components (Milestone 2) ------------------------------------

// Which side an entity fights for. Deliberately a plain integer id, not an
// enum — the engine doesn't care how many teams exist or what they mean
// (2-team MOBA-style, N-team free-for-all, etc.); that's gameplay-content
// configuration, not something thalassa_sim hardcodes.
struct Team {
    std::int32_t id = 0;
};
// The team of neutral creeps (UnitKind::NeutralCreep, docs/neutral_creeps.md): an enemy of every team (any other id
// is), never deniable (a deny needs the killer on the victim's team), its XP shared by the heroes of every team near
// the death (economy.hpp). Negative like the other "no side" values (Shop::team, Wallet::team).
inline constexpr std::int32_t kNeutralTeam = -1;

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

// A deterministic attack projectile (Dota's): it homes on `target` and hits
// only it (systems::projectile_system turns its Velocity toward the target
// every tick; integration_system moves it), fizzles when the target dies,
// and expires after `ttl_seconds`. It carries the damage, team and player of
// the attack that fired it, copied, so it still deals damage (and credits
// the kill) if its firer died in flight.
struct Projectile {
    static constexpr std::uint32_t kMissed = 1u;

    core::Scalar damage = 0.0;
    std::int32_t owner_team = 0;
    std::uint32_t owner_player = 0xFFFFFFFFu;  // PlayerId value of the shooter (copied: the shooter may die in flight)
    core::Scalar ttl_seconds = 3.0;
    std::uint32_t damage_type = 0;  // DamageType
    std::uint32_t flags = 0;        // kMissed: an uphill miss (systems/combat.hpp): it flies and hits for nothing
    core::ecs::Entity source{};  // who fired it (kill credit)
    core::ecs::Entity target{};  // who it was fired at: the only unit it can hit (an ally too: a deny shot)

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
    core::Scalar mana_cost_scale = 1.0;  // multiplies what abilities and items cost ...
    core::Scalar cooldown_scale = 1.0;   // ... and the cooldown they start
    std::uint32_t state_flags = 0;   // StateFlag bits from active modifiers (stunned, rooted, ...), see modifiers.hpp
    std::uint32_t reserved_ = 0;
};

// What a unit IS in game terms: which UnitDef (GameData) it was created from and its kind (hero, creep, ...).
// Rules key off `kind` (deny threshold, bounties, XP); presentation maps `def_id` to a mesh. Absent on units that
// were spawned with explicit stats (tests, legacy commands).
enum class UnitKind : std::uint32_t {
    Unknown = 0,
    Hero = 1,
    LaneCreep = 2,
    NeutralCreep = 3,
    Building = 4,
    Summon = 5,
    Courier = 6,  // a player's courier (courier.hpp): carries items from the stash to the hero; never attacks
    RtsUnit = 7,  // a unit of the Rts rule set (docs/rts.md): a worker (kUnitFlagWorker) or an army unit
};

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

// A spellbook hero's book (spellbook.hpp, docs/arcanist_abilities.md): more spells than slots (UnitDef::spellbook, by
// book index); the loadout picks which four are in the Abilities slots. While a spell is out of its slot its cooldown
// is kept here and keeps counting down, so a swap never resets one. `pending` is a loadout chosen away from the base
// (a packed Command::set_loadout value); it is applied once the hero stands in its base or is dead.
inline constexpr std::uint32_t kSpellbookSize = 8;
inline constexpr std::uint32_t kNoPendingLoadout = 0xFFFFFFFFu;
struct Spellbook {
    std::uint32_t cooldown_ticks[kSpellbookSize] = {0, 0, 0, 0, 0, 0, 0, 0};  // by book index (the slotted ones: stale)
    std::uint32_t pending = kNoPendingLoadout;
    std::uint32_t reserved_ = 0;  // explicit padding
};
static_assert(sizeof(Spellbook) == 4 * kSpellbookSize + 8, "Spellbook must have no implicit padding");

// A player's gold and scoreboard counters (E2/E4). One entity per player that has a hero, created when the player's
// first hero spawns. `team` is copied at creation so team bounties can find the allied wallets. `earned` is the
// lifetime gold total. The counters are updated by bounty_system when kills are settled: `hero_kills` (enemy heroes
// this player last-hit), `deaths` (this player's heroes that died), `last_hits` (enemy non-hero units last-hit) and
// `denies` (own-team units denied). The kill streak (kill_streaks.hpp, Dota's killing spree / multi-kill) is updated by
// kill_streak_system: `kill_streak` (enemy heroes killed since this player's hero last died), `multi_kill` (kills in
// the current chain, each within EconomyRules::multi_kill_window_seconds of the one before; 0 = no chain) and
// `last_hero_kill_tick` (the tick of the chain's last kill).
struct Wallet {
    std::uint32_t player = 0xFFFFFFFFu;
    std::int32_t team = -1;
    std::int32_t gold = 0;
    std::uint32_t earned = 0;
    std::uint32_t hero_kills = 0;
    std::uint32_t deaths = 0;
    std::uint32_t last_hits = 0;
    std::uint32_t denies = 0;
    std::uint32_t kill_streak = 0;
    std::uint32_t multi_kill = 0;
    std::uint64_t last_hero_kill_tick = 0;
};
static_assert(sizeof(Wallet) == 48, "Wallet must have no implicit padding");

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

// A hero's death and respawn (respawn.hpp, docs/respawn.md; Dota 2 rules), on every unit made from a Hero UnitDef. A
// dying hero is not removed: it leaves the map (no Position: nothing sees, targets or hits it; its orders and status
// effects end) for EconomyRules::respawn_seconds of its level, then comes back at `home` with full health and mana.
// The entity, its level, abilities, items and cheats stay the same.
struct HeroRespawn {
    core::math::Vec3 home{0.0, 0.0, 0.0};  // where it comes back: where it was spawned (its fountain)
    std::uint32_t ticks_left = 0;          // while dead: ticks until it respawns
    std::uint32_t dead = 0;                // 1 while dead (off the map), 0 alive
    std::uint32_t buyback_cooldown_ticks = 0;  // until it may buy back again (respawn.hpp); counts down dead or alive
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(HeroRespawn) == 24 + 4 * 4, "HeroRespawn must have no implicit padding");

// A cast in its cast point (abilities.hpp; Dota's "cast point"): the caster stands and winds the ability up for
// `ticks_left` more ticks, then the cast happens (cost paid, effects applied) if it is still legal. A new order, a stun
// or a silence interrupts it at no cost. Created by cast_ability for abilities with a cast point; removed by
// casting_system or the interruption.
struct Casting {
    core::ecs::Entity target{};
    core::math::Vec3 point{0.0, 0.0, 0.0};
    std::uint32_t slot = 0;
    std::uint32_t ticks_left = 0;
};
static_assert(sizeof(Casting) == 8 + 24 + 4 + 4, "Casting must have no implicit padding");

// A leap in flight (AbilityDef::leap_speed, e.g. the Beast's Pounce): the unit moves in a straight line from `from` to
// `to` over `ticks_total` ticks, ignoring orders, then lands and the ability's effects hit around the landing point
// (`ability` at `level`). It lands early, where it is, when the next step would enter a blocked nav cell.
struct Leap {
    core::math::Vec3 from{0.0, 0.0, 0.0};
    core::math::Vec3 to{0.0, 0.0, 0.0};
    std::uint32_t ability = 0;
    std::uint32_t level = 1;
    std::uint32_t ticks_total = 1;
    std::uint32_t ticks_done = 0;
};
static_assert(sizeof(Leap) == 24 + 24 + 4 * 4, "Leap must have no implicit padding");

// Cheats on a unit (sandbox, tests, admin tools), set by the server-issued Command::SetCheats like Dota's demo mode
// toggles. Simulation state like any other, so a match with cheats still replays exactly; a unit without the component
// has none. Read through cheat_flags() (cheats.hpp).
inline constexpr std::uint32_t kCheatGodMode = 1u << 0;     // takes no damage (apply_damage), so it never dies
inline constexpr std::uint32_t kCheatFreeSpells = 1u << 1;  // abilities and item actives cost no mana, start no cooldown
inline constexpr std::uint32_t kCheatAll = kCheatGodMode | kCheatFreeSpells;

struct Cheats {
    std::uint32_t flags = 0;      // kCheat* bits
    std::uint32_t reserved_ = 0;  // explicit padding
};
static_assert(sizeof(Cheats) == 8, "Cheats must have no implicit padding");

// A hero's items (items.hpp; Dota 2 layout): slots 0-5 are the inventory, whose items give their bonuses and can be
// used; slots 6-8 the backpack, whose items do nothing. An item moved from the backpack into the inventory first
// waits `ready_ticks` (EconomyRules::backpack_swap_seconds). Created with every hero made from a UnitDef.
inline constexpr std::uint32_t kInventorySlots = 6;
inline constexpr std::uint32_t kBackpackSlots = 3;
inline constexpr std::uint32_t kItemSlots = kInventorySlots + kBackpackSlots;

struct ItemSlot {
    std::uint32_t item = 0;            // ItemDef id (0 = empty)
    std::uint32_t charges = 0;         // uses left of a consumable (0 for other items)
    std::uint32_t cooldown_ticks = 0;  // until it can be used again (counts down in the backpack too)
    std::uint32_t ready_ticks = 0;     // backpack -> inventory delay: no bonuses, no use until 0
    std::uint32_t refund_ticks = 0;    // sells for its full value until 0 (EconomyRules::full_refund_seconds)
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(ItemSlot) == 24, "ItemSlot must have no implicit padding");

struct Inventory {
    ItemSlot slots[kItemSlots];
    // The item bonuses to max health / max mana currently added to Health.max / Mana.max (item_system keeps them in
    // step with the items, so a level-up's growth and the items' bonuses add up).
    core::Scalar applied_health = 0.0;
    core::Scalar applied_mana = 0.0;
};
static_assert(sizeof(Inventory) == 24 * kItemSlots + 16, "Inventory must have no implicit padding");

// A player's stash (items.hpp; Dota 2): items bought away from a shop wait here, at the base, on the player's wallet
// entity (created with the wallet when the player's first hero spawns). They give nothing. The hero takes them when it
// stands at its team's base shop; the courier (courier.hpp) carries them to the hero.
inline constexpr std::uint32_t kStashSlots = 6;
struct Stash {
    ItemSlot slots[kStashSlots];
};
static_assert(sizeof(Stash) == 24 * kStashSlots, "Stash must have no implicit padding");

// A unit that flies (UnitDef kUnitFlagFlying; the courier): its move orders go in a straight line over walls, trees
// and buildings (never routed on the nav map), and it takes no part in crowd separation. Units can still attack it.
struct Flying {
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(Flying) == 4, "Flying must have no implicit padding");

// A unit that walks through other units (StarCraft 2's workers while they gather): crowd_system neither pushes it nor
// lets it push others. Set and cleared by the rule that needs it (rts/rts.hpp: a harvest order).
struct Phasing {
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(Phasing) == 4, "Phasing must have no implicit padding");

// A player's courier (courier.hpp, docs/courier.md; Dota 2 rules), on every unit made from a Courier UnitDef. It
// carries up to kCourierSlots items (they give nothing while carried). A delivery order flies it to the stash (its
// home: the fountain it was spawned at), it takes the stash's items, flies to `hero` and hands over what fits, then
// flies home. Given items by its hero (item_orders.hpp), it flies to `hero`, takes the items of the slots in `collect`
// and flies home. Killed, it leaves the map with its items for EconomyRules::courier_respawn_seconds and comes back home.
inline constexpr std::uint32_t kCourierSlots = 6;
struct Courier {
    static constexpr std::uint32_t kIdle = 0;
    static constexpr std::uint32_t kToStash = 1;    // flying home to take the stash's items
    static constexpr std::uint32_t kToHero = 2;     // flying after `hero` to hand the items over
    static constexpr std::uint32_t kReturning = 3;  // flying home
    static constexpr std::uint32_t kCollect = 4;    // flying to `hero` to take the items it was given

    core::math::Vec3 home{0.0, 0.0, 0.0};  // where it was spawned (the stash) and where it respawns
    core::ecs::Entity hero{};              // kToHero: the hero it delivers to; kCollect: the hero it takes items from
    ItemSlot slots[kCourierSlots];
    std::uint32_t state = kIdle;
    std::uint32_t dead = 0;        // 1 while dead (off the map)
    std::uint32_t ticks_left = 0;  // while dead: ticks until it respawns
    // kCollect: per slot of `hero` (0-8) the ItemDef it was given from there (0 = none); an item moved away since is
    // not taken.
    std::uint32_t collect[kItemSlots] = {};
};
static_assert(sizeof(Courier) == 24 + 8 + 24 * kCourierSlots + 4 * 3 + 4 * kItemSlots, "Courier must have no implicit padding");

// An item lying on the ground (item_orders.hpp, docs/shop.md; Dota 2): dropped by a hero, picked up again by a unit of
// its owner. An entity with a Position and this; no Team / Owner / Health component: it is no unit (never attacked,
// gives no vision, not on the minimap). The item keeps its charges, cooldown and refund window.
struct GroundItem {
    ItemSlot item;
    core::PlayerId owner{};  // the player whose hero dropped it: only that player's units pick it up
    std::int32_t team = -1;
};
static_assert(sizeof(GroundItem) == 24 + 4 + 4, "GroundItem must have no implicit padding");

// A hero's item order (item_orders.hpp; Dota 2): walk until within EconomyRules::item_reach of the goal, then drop the
// item of `slot` at `point`, give it to `target`, or pick up the GroundItem `target`. Ended by any other order.
struct ItemOrder {
    static constexpr std::uint32_t kDrop = 0;
    static constexpr std::uint32_t kGive = 1;
    static constexpr std::uint32_t kPickUp = 2;

    core::math::Vec3 point{0.0, 0.0, 0.0};  // kDrop: where the item lands
    core::ecs::Entity target{};             // kGive: the receiver; kPickUp: the item on the ground
    core::Scalar speed = 0.0;               // walking speed (the hero's UnitDef move speed)
    std::uint32_t kind = kDrop;
    std::uint32_t slot = 0;                 // kDrop / kGive: the hero's slot 0-8 ...
    std::uint32_t item = 0;                 // ... holding this ItemDef when the order was given (moved away: refused)
    std::uint32_t ticks_since_plan = 0;     // the walk is re-planned toward a moving goal at most every few ticks
};
static_assert(sizeof(ItemOrder) == 24 + 8 + 8 + 4 * 4, "ItemOrder must have no implicit padding");

// A shop (items.hpp): heroes within `radius` of its Position buy the items it sells (ItemDef::shops & kinds) and
// sell items back. A base shop serves one team, an NPC shopkeeper everyone (team -1). Not a unit: no Health, no
// Team component (it is never attacked and gives no vision). Created by Command::SpawnShop (server / map setup).
struct Shop {
    core::Scalar radius = 7.0;  // meters on the ground (Dota's shop range ~720 units)
    std::int32_t team = -1;     // -1 = every team
    std::uint32_t kinds = 0;    // kShop* bits (game_data.hpp)
};
static_assert(sizeof(Shop) == 16, "Shop must have no implicit padding");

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
    std::uint32_t flags = 0;  // k* bits below, copied from the def (apply_damage has no catalog)

    static constexpr std::uint32_t kBreaksOnDamage = 1u << 0;  // ModifierDef::breaks_on_damage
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
// the moment damage/projectile is released. backswing_seconds is Dota's
// "attack backswing": after the release the attacker keeps standing (it
// finishes the swing) unless an order cancels it (AttackState::kBackswing,
// systems/combat.hpp). CombatStats::attack_cooldown_seconds still counts
// from the START of the attack; the backswing is cut to what fits in it
// (cooldown - windup), so a fast attacker is never slowed by it.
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
    core::Scalar backswing_seconds = 0.0;  // snapshot v29
};
static_assert(sizeof(AttackProfile) == 32, "AttackProfile must have no implicit padding");

// Per-attacker runtime state of the windup/release flow (exists on units that
// have an AttackProfile). Phase Idle -> Windup (target locked, timer running)
// -> release -> Backswing (standing, timer running; `target` = the unit just
// hit, possibly dead by now) -> Idle. `remaining_seconds` is the running
// phase's timer. Presentation can read it at any time (e.g. to resume an
// animation after a seek) in addition to listening for SimEvents.
struct AttackState {
    static constexpr std::int32_t kIdle = 0;
    static constexpr std::int32_t kWindup = 1;
    static constexpr std::int32_t kBackswing = 2;  // snapshot v29

    core::ecs::Entity target{};
    std::int32_t phase = kIdle;
    std::int32_t reserved_ = 0;
    core::Scalar remaining_seconds = 0.0;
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
    std::uint32_t kind = 0;  // free for game code (0 = generic; server building templates: the template id).
                             // Trees are marked by components::Tree, map buildings by components::Building.
};
static_assert(sizeof(Obstacle) == 8 + 8 + 4 + 4, "Obstacle must have no implicit padding");

// The footprint commands and UnitDefs describe with two numbers: half_y 0 = a circle of radius half_x, else a box.
[[nodiscard]] constexpr Obstacle make_footprint(core::Scalar half_x, core::Scalar half_y) noexcept {
    Obstacle footprint;
    footprint.half_x = half_x;
    footprint.half_y = half_y > 0.0 ? half_y : half_x;
    footprint.shape = half_y > 0.0 ? Obstacle::kBox : Obstacle::kCircle;
    return footprint;
}

// A tree (trees.hpp; Dota 2 rules): it blocks movement like any Obstacle but has no health and cannot be attacked.
// Abilities and items cut it (AbilityTarget::Tree, AbilityDef::kAbilityDestroysTrees): the Obstacle component is
// removed (the space opens, the entity stays so the tree keeps its identity), and after
// EconomyRules::tree_regrow_seconds the tree grows back where it stood, once no unit stands in its footprint.
// Created by Command::SpawnTree (map setup). Standing <=> the entity also has an Obstacle.
struct Tree {
    core::Scalar radius = 0.6;       // footprint (meters), kept while the tree is cut
    std::uint32_t regrow_ticks = 0;  // cut: ticks until it may grow back (0 = due); standing: 0
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(Tree) == 16, "Tree must have no implicit padding");

// A map building made from a UnitDef with a footprint (buildings.hpp): towers, the ancient. Its footprint is the
// entity's Obstacle; this component holds what makes it a Dota building:
//   - protection (Dota's tower tiers): while the protectors are standing the building is invulnerable (takes no
//     damage, is never a target). kWhileAnyAlive: a tier-2 tower behind its tier-1, the ancient behind the tier-4
//     towers; kWhileAllAlive: the tier-4 towers until any tier-3 tower falls. Set by Command::ProtectBuilding.
//   - flags (UnitDef::flags): kUnitFlagAncient = losing it loses the match (components::MatchResult);
//     kUnitFlagFountain = a team's fountain: never vulnerable, restores its team's units (fountain.hpp).
struct Building {
    static constexpr std::uint32_t kMaxProtectors = 4;
    static constexpr std::uint32_t kWhileAnyAlive = 0;
    static constexpr std::uint32_t kWhileAllAlive = 1;

    core::ecs::Entity protectors[kMaxProtectors] = {};
    std::uint32_t protector_count = 0;
    std::uint32_t protection_rule = kWhileAnyAlive;
    std::uint32_t flags = 0;  // UnitDef::flags at spawn
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(Building) == 8 * Building::kMaxProtectors + 16, "Building must have no implicit padding");

// The decided match (buildings.hpp): created once, on its own entity, the tick a team's ancient falls. Never removed.
struct MatchResult {
    std::int32_t winner_team = -1;  // the team that still has an ancient (-1: none or several)
    std::int32_t loser_team = -1;   // the team whose ancient fell
    std::uint64_t decided_tick = 0;  // the tick (SimWorld::ticks_simulated before it ran) the ancient fell on
};
static_assert(sizeof(MatchResult) == 16, "MatchResult must have no implicit padding");

// An attack order (Command::AttackTarget): pursue `target` until it is within the unit's attack
// range, fight it, and pursue again if it moves away. Cleared when the target dies/disappears
// or the unit gets a MoveTo. chase_system (systems/chase.hpp) turns it into Destinations/Paths.
// When the target walks into the fog the order becomes a walk to `last_seen` (fog of war F1b).
struct Chase {
    static constexpr std::uint32_t kMinReplanTicks = 10;  // never replan more often than this
    core::ecs::Entity target{};
    core::Scalar speed = 5.0;
    std::uint32_t ticks_since_plan = kMinReplanTicks;  // starts "due": the first plan happens at once
    std::uint32_t reserved_ = 0;
    core::math::Vec3 last_seen{0.0, 0.0, 0.0};  // the target's position the last time the chaser's team saw it
};
static_assert(sizeof(Chase) == 8 + 8 + 4 + 4 + 24, "Chase must have no implicit padding");

// A neutral creep's behavior (systems/neutrals.hpp, docs/neutral_creeps.md; Dota 2 rules), on every unit made from a
// NeutralCreep UnitDef. Idle at `home` it attacks nobody; hurt by an enemy, it and its camp mates go after the
// attacker (a Chase); a target that dies, hides in the fog or leaves the leash around home sends it walking back.
struct NeutralAI {
    static constexpr std::uint32_t kIdle = 0;       // at home: fights nobody
    static constexpr std::uint32_t kAggro = 1;      // after `target` (with a Chase on it)
    static constexpr std::uint32_t kReturning = 2;  // walking home (a Destination): fights nobody, can be aggroed again

    core::math::Vec3 home{0.0, 0.0, 0.0};  // where it spawned
    core::ecs::Entity target{};            // kAggro: the unit it is after
    core::Scalar seen_health = 0.0;        // its health when neutral_ai_system last looked: a drop = it was hurt
    std::uint32_t state = kIdle;
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(NeutralAI) == 24 + 8 + 8 + 4 + 4, "NeutralAI must have no implicit padding");

// A lane creep's target rules (systems/lane_creeps.hpp, docs/lane_creeps.md; Dota 2 rules), on every unit made from a
// LaneCreep UnitDef. They act while the creep walks its lane on an attack-move: a hero that attacks an enemy hero
// draws the aggro of that hero's creeps nearby for a while; a hero is chased for a limited time only, and nothing is
// chased farther than the leash from where the creep left its lane (it walks back instead of following a hero away).
struct LaneCreepAI {
    core::math::Vec3 anchor{0.0, 0.0, 0.0};  // where it left its lane walk (follows it while it walks): the leash's center
    core::ecs::Entity aggro_target{};         // the hero that drew its aggro (while aggro_ticks > 0)
    core::ecs::Entity given_up{};             // the last target it gave up: not chased again while given_up_ticks > 0
    core::ecs::Entity chased{};               // the target chase_ticks counts for
    std::uint32_t aggro_ticks = 0;            // ticks of aggro left
    std::uint32_t chase_ticks = 0;            // ticks it has been after `chased` (a hero is given up after a while)
    std::uint32_t given_up_ticks = 0;         // ticks left before `given_up` may be chased again
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(LaneCreepAI) == 24 + 8 + 8 + 8 + 4 + 4 + 4 + 4, "LaneCreepAI must have no implicit padding");

// A neutral camp (systems/neutrals.hpp; Dota 2 rules), on its own entity, made by Command::SpawnCamp (map setup).
// When `ticks_to_spawn` runs out it spawns its CampDef's creeps around `center` (on components::kNeutralTeam) if no
// living unit stands within `radius` (Dota's spawn box: a pulled or stacked set that walked out lets a new one come),
// then counts EconomyRules::neutral_respawn_seconds again.
struct NeutralCamp {
    static constexpr std::uint32_t kOnSchedule = 0xFFFFFFFFu;  // ticks_to_spawn: not counted yet, wait for the schedule

    core::math::Vec3 center{0.0, 0.0, 0.0};
    core::Scalar radius = 3.0;          // meters: the spawn area that must be empty
    std::uint32_t def = 0;              // CampDef id (game_data.hpp)
    std::uint32_t ticks_to_spawn = 0;   // 0 = due this tick; kOnSchedule = the next Dota spawn moment
};
static_assert(sizeof(NeutralCamp) == 24 + 8 + 4 + 4, "NeutralCamp must have no implicit padding");

// A lane (systems/lane_waves.hpp; Dota 2 rules), on its own entity, made by Command::AddLanePoint (map setup): the
// waypoints its creeps walk from their base to the enemy's, and the wave it sends on the schedule of the rules
// (EconomyRules::lane_first_wave_seconds / lane_wave_interval_seconds). Keyed by (team, lane): further AddLanePoint
// commands of the same key append waypoints.
inline constexpr std::uint32_t kMaxLanePoints = 12;
struct LaneSpawner {
    core::math::Vec3 points[kMaxLanePoints]{};  // waypoints, the first one where the waves spawn
    std::int32_t team = 0;                     // whose creeps walk it
    std::uint32_t lane = 0;                    // the lane's number within its team (the AddLanePoint key)
    std::uint32_t wave = 0;                    // WaveDef id (game_data.hpp)
    std::uint32_t point_count = 0;             // 1 .. kMaxLanePoints
    std::uint32_t waves_sent = 0;              // waves spawned so far
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(LaneSpawner) == 24 * kMaxLanePoints + 6 * 4, "LaneSpawner must have no implicit padding");

// A creep of a lane's wave (systems/lane_waves.hpp): the lane it walks and the waypoint it walks to now. Only units
// spawned by a lane carry it; a lane creep spawned any other way is left to the usual rules.
struct LaneWalk {
    core::ecs::Entity lane{};   // the LaneSpawner entity
    std::uint32_t waypoint = 1;  // index into its points: the one its attack-move goes to
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(LaneWalk) == 8 + 4 + 4, "LaneWalk must have no implicit padding");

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

// --- RTS (docs/rts.md; the Rts rule set, rts/rts.hpp) ------------------------------------------------------------------

// Resource kinds: 0 = crystals (the main resource, gathered from crystal fields), 1 = gas (no field on the prototype's
// maps yet). UnitDef::cost and PlayerResources::amount are indexed by kind.
inline constexpr std::uint32_t kResourceKinds = 2;

// A player of an Rts match: the resources they hold and have gathered. On its own entity, created with the player's
// first unit (rts::ensure_player) with RtsRules::start_resources. Supply is not stored: it is counted from the player's
// units and buildings (rts::supply).
struct PlayerResources {
    std::uint32_t player = 0xFFFFFFFFu;  // PlayerId value
    std::int32_t team = -1;
    std::int32_t amount[kResourceKinds] = {0, 0};     // held now
    std::uint32_t gathered[kResourceKinds] = {0, 0};  // brought to a drop-off so far (statistics)
};
static_assert(sizeof(PlayerResources) == 4 + 4 + 4 * kResourceKinds * 2, "PlayerResources must have no implicit padding");

// A resource field (a crystal field): a footprint (the entity's Obstacle) holding `amount` of resource `kind`. No unit:
// no Health, Team or Owner (it is never attacked and gives no vision). One worker gathers from it at a time (`worker`;
// StarCraft 2); emptied, it is removed. Created by Command::SpawnResource (map setup).
struct ResourceField {
    std::uint32_t kind = 0;
    std::int32_t amount = 0;
    core::ecs::Entity worker{};  // the worker gathering from it now (invalid, dead or gone elsewhere: free)
};
static_assert(sizeof(ResourceField) == 4 + 4 + 8, "ResourceField must have no implicit padding");

// A worker's harvest order (Command::Harvest; rts/rts.hpp): walk to `field`, gather for RtsRules::gather_seconds, carry
// the load (Cargo) to the nearest drop-off of its player, deliver it, walk back, again and again. Ended by any other
// order. The worker walks through other units meanwhile (Phasing).
struct Harvest {
    static constexpr std::uint32_t kToField = 0;    // walking to the field
    static constexpr std::uint32_t kWaiting = 1;    // at the field, another worker gathers there: waits its turn
    static constexpr std::uint32_t kGathering = 2;  // gathering (ticks_left)
    static constexpr std::uint32_t kToDropOff = 3;  // carrying the load to `drop_off`

    core::ecs::Entity field{};
    core::ecs::Entity drop_off{};
    core::Scalar speed = 0.0;      // walking speed (the worker's UnitDef move speed)
    std::uint32_t state = kToField;
    std::uint32_t ticks_left = 0;  // kGathering: until the load is gathered; walking: until a stopped walk is retried
    std::uint32_t attempts = 0;    // walks retried without reaching the goal (the order ends after a few)
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(Harvest) == 8 + 8 + 8 + 4 * 4, "Harvest must have no implicit padding");

// The load a worker carries (rts/rts.hpp), delivered at a drop-off. Kept when the harvest order ends (StarCraft 2: an
// order elsewhere does not drop it); a new harvest order delivers it first.
struct Cargo {
    std::uint32_t kind = 0;
    std::int32_t amount = 0;
};
static_assert(sizeof(Cargo) == 8, "Cargo must have no implicit padding");

// A building's production queue (Command::Train; rts/rts.hpp), on every building whose UnitDef produces units.
// queue[0] is in production: once its player has the supply for it, it starts (`started`) and is done after its
// UnitDef::build_seconds; the next one follows. Paid when queued, refunded when cancelled. New units walk to the rally
// point (or harvest the rally field).
inline constexpr std::uint32_t kProductionQueue = 5;
struct Production {
    std::uint32_t queue[kProductionQueue] = {0, 0, 0, 0, 0};  // UnitDef ids; the first `count` are used
    std::uint32_t count = 0;
    std::uint32_t ticks_left = 0;  // queue[0] once started: ticks until it is done
    std::uint32_t started = 0;     // 1: queue[0] took its supply and is in production
    std::uint32_t has_rally = 0;   // 1: new units walk to `rally` (or harvest `rally_target`)
    std::uint32_t reserved_ = 0;
    core::math::Vec3 rally{0.0, 0.0, 0.0};
    core::ecs::Entity rally_target{};  // a resource field: new workers harvest it (else invalid)
};
static_assert(sizeof(Production) == 4 * kProductionQueue + 5 * 4 + 24 + 8, "Production must have no implicit padding");

// A building under construction (rts/rts.hpp; StarCraft 2's Protoss style: once a worker started it, it builds itself).
// It starts with RtsRules::construction_start_health of its health and gains the rest over its UnitDef::build_seconds;
// meanwhile it produces nothing, gives no supply and takes no deliveries. Cancelled, part of its cost is refunded.
struct Construction {
    std::uint32_t ticks_done = 0;
    std::uint32_t ticks_total = 1;
};
static_assert(sizeof(Construction) == 8, "Construction must have no implicit padding");

// A worker's build order (Command::Build; rts/rts.hpp): walk within RtsRules::build_reach of the site's outline, then
// pay and start building `def` there. Units in the way: it waits up to RtsRules::build_wait_seconds. Ended by any other
// order.
struct BuildOrder {
    core::math::Vec3 site{0.0, 0.0, 0.0};
    core::Scalar speed = 0.0;
    std::uint32_t def = 0;           // the building's UnitDef id
    std::uint32_t ticks_waited = 0;  // at the site with units in the way
};
static_assert(sizeof(BuildOrder) == 24 + 8 + 4 + 4, "BuildOrder must have no implicit padding");

// A rune lying on the map (runes.hpp, docs/runes.md; Dota 2). An entity with a Position and this; no Team / Health: it is
// no unit. Any hero takes it with Command::PickUpItem.
struct Rune {
    std::uint32_t def = 0;  // RuneDef id (game_data.hpp)
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(Rune) == 8, "Rune must have no implicit padding");

// A place where runes appear, on its own entity (no Position: nothing is drawn for it), made by Command::SpawnRuneSpot
// (map setup). The RuneSpawnDefs of its kind put runes on it.
struct RuneSpot {
    core::math::Vec3 position{0.0, 0.0, 0.0};
    core::ecs::Entity rune{};  // the last rune that appeared here (may be taken since)
    std::uint32_t kind = 0;    // kRuneSpot* (game_data.hpp)
    std::uint32_t reserved_ = 0;
};
static_assert(sizeof(RuneSpot) == 24 + 8 + 4 + 4, "RuneSpot must have no implicit padding");

}  // namespace thalassa::sim::components
