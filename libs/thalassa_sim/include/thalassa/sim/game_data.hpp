#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "thalassa/core/types.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/rules/rule_set.hpp"

// GameData (architecture step A3): everything that defines WHAT the game is, as immutable data.
//
// Including which game: rule_set() picks the systems and commands the simulation runs (rules/rule_set.hpp; Moba = the
// Dota 2 rules, the built-in data; Rts = StarCraft 2 style rules, GameData::builtin_rts()). Rows a rule set does not
// use are ignored by it (an Rts match has no items; UnitDef's RTS fields mean nothing to the Moba rules).
//
// Units, abilities, items and status effects are rows here, not code: a hero or a creep is a UnitDef,
// poison is a ModifierDef. One GameData is shared by the server, every client and every replay, so they run
// identical rules; hash() identifies it exactly (equal hash <=> same rules) and is what the handshake and
// snapshots compare, like the nav map hash. serialize() makes it a self-contained blob (embedded in replays);
// deserialize() is safe on untrusted bytes.
namespace thalassa::sim {

inline constexpr std::int32_t kNoAttackProfile = -1;  // UnitDef::attack_kind: legacy instant projectile

// What an ability is aimed at, and whom it affects.
enum class AbilityTarget : std::uint32_t {
    None = 0,   // no aim: acts on the caster (radius 0) or around the caster (radius > 0)
    Unit = 1,   // aimed at a unit within cast_range; with radius > 0 it acts around that unit
    Point = 2,  // aimed at a point within cast_range; needs radius > 0 to hit anything
    Tree = 3,   // aimed at a standing tree within cast_range of its footprint: cuts it (trees.hpp; Dota's Quelling Blade)
};

// AbilityDef::flags.
inline constexpr std::uint32_t kAbilityDestroysTrees = 1u << 0;  // cuts every tree within `radius` of the aim center
inline constexpr std::uint32_t kAbilityFlagsAll = kAbilityDestroysTrees;
enum class AbilityAffects : std::uint32_t { Enemies = 0, Allies = 1, Any = 2 };

// An ability, as data (A4). A cast costs mana + starts the cooldown; the effects are applied to every affected unit:
// damage (reduced by the target's defenses via apply_damage), heal, and one modifier (poison, slow, stun ...) with a
// number of stacks. With a cast point the caster first stands still for that long (Dota; interrupted by orders and
// stuns at no cost); a leap ability carries the caster to the aimed point and hits around where it lands. Which unit
// casts it comes from UnitDef::abilities.
struct AbilityDef {
    std::uint32_t id = 0;  // non-zero, unique
    std::string name;
    std::uint32_t target = static_cast<std::uint32_t>(AbilityTarget::Unit);
    std::uint32_t affects = static_cast<std::uint32_t>(AbilityAffects::Enemies);
    core::Scalar mana_cost = 0.0;
    core::Scalar cooldown_seconds = 0.0;
    core::Scalar cast_range = 0.0;  // meters from the caster (ignored for target None)
    core::Scalar radius = 0.0;      // 0 = one unit; > 0 = every affected unit within this distance of the aim center
    core::Scalar damage = 0.0;
    std::uint32_t damage_type = static_cast<std::uint32_t>(components::DamageType::Magical);
    core::Scalar heal = 0.0;
    std::uint32_t modifier = 0;  // ModifierDef id applied to each affected unit (0 = none)
    core::Scalar modifier_seconds = 0.0;  // 0 = the modifier's default length
    std::uint32_t modifier_stacks = 1;    // applications of the modifier per affected unit (> 1: a Stack modifier)
    core::Scalar cast_point_seconds = 0.0;  // Dota's cast point: wind-up before the cast happens (0 = instant)
    core::Scalar leap_speed = 0.0;  // > 0: a leap (target Point) at this speed in m/s; the effects hit at the landing
    std::uint32_t flags = 0;        // kAbility* bits (e.g. kAbilityDestroysTrees: Dota's big area spells clear trees)

    // Levels (E3b). A hero learns level L (1..max_level) with a skill point once its hero level is at least
    // unlock_level + level_step x (L - 1): Dota's basics are 1 / step 2 (levels 1, 3, 5, 7), ultimates 6 / step 6.
    // Each level above the first adds the *_per_level values (cooldown_reduction_per_level subtracts).
    std::uint32_t max_level = 4;
    std::uint32_t unlock_level = 1;
    std::uint32_t level_step = 2;
    core::Scalar mana_per_level = 0.0;
    core::Scalar cooldown_reduction_per_level = 0.0;
    core::Scalar damage_per_level = 0.0;
    core::Scalar heal_per_level = 0.0;
    core::Scalar modifier_seconds_per_level = 0.0;  // only when modifier_seconds > 0
    std::uint32_t modifier_stacks_per_level = 0;    // a stronger buff / debuff per level (Stack modifiers)
};

// Whether two abilities are learned by the same rules (max_level, unlock_level, level_step). A spellbook spell fits a
// slot whose starting spell learns like it (UnitDef::spellbook), so the slot's learned level means the same for both.
[[nodiscard]] inline bool same_level_rules(const AbilityDef& a, const AbilityDef& b) noexcept {
    return a.max_level == b.max_level && a.unlock_level == b.unlock_level && a.level_step == b.level_step;
}

// Cumulative XP needed to REACH levels 2..30 (Dota 2).
[[nodiscard]] inline std::vector<std::int32_t> default_level_xp() {
    return {240,   640,   1160,  1760,  2440,  3200,  4000,  4900,  5900,  7000,  8200,  9500,  10900, 12400, 14000,
            15700, 17500, 19400, 21400, 23600, 26000, 28600, 31400, 34400, 38400, 43400, 49400, 56400, 63900};
}

// Seconds a dead hero waits to respawn, by the level it died at (index 0 = level 1; Dota 2's table, levels 25+ = 100 s).
[[nodiscard]] inline std::vector<core::Scalar> default_respawn_seconds() {
    return {6.0,  8.0,  10.0, 14.0, 16.0, 26.0, 28.0, 30.0, 32.0, 34.0, 36.0, 44.0, 46.0,
            48.0, 50.0, 52.0, 54.0, 65.0, 70.0, 75.0, 80.0, 85.0, 90.0, 95.0, 100.0};
}

// Global economy numbers (Dota 2): starting gold, passive income and experience rules.
struct EconomyRules {
    std::int32_t start_gold = 600;
    std::int32_t income_gold = 1;            // gold per income tick ...
    core::Scalar income_interval_seconds = 2.0 / 3.0;  // ... every 0.67 s = 90 gold per minute
    std::vector<std::int32_t> level_xp = default_level_xp();  // total XP to reach level 2, 3, ... (max level = size + 1)
    core::Scalar xp_share_radius = 15.0;       // meters (Dota 1500 units at 100 units per meter): who shares a kill's XP
    core::Scalar hero_xp_victim_factor = 0.13;  // hero kill XP = xp_bounty + factor x victim's total XP
    // Items (items.hpp). An item moved from the backpack into the inventory works (bonuses, use) only after this
    // delay; selling pays sell_percent of the item's value, or all of it within full_refund_seconds of buying.
    core::Scalar backpack_swap_seconds = 6.0;
    std::int32_t sell_percent = 50;
    core::Scalar full_refund_seconds = 10.0;
    // Map rules (trees.hpp): a cut tree grows back after this long (Dota: 5 minutes), once nobody stands in it.
    core::Scalar tree_regrow_seconds = 300.0;
    // Neutral creeps (systems/neutrals.hpp, docs/neutral_creeps.md). A neutral gives up its target once the target is
    // farther than the leash from the neutral's home; hurting one neutral aggroes every neutral whose home lies
    // within the camp radius of its home (its camp, stacks included). Camps spawn first at neutral_first_spawn_seconds
    // of match time (Dota: 1:00), then every neutral_respawn_seconds (Dota: every minute) if their spawn area is empty.
    core::Scalar neutral_leash_radius = 8.0;
    core::Scalar neutral_camp_radius = 4.0;
    core::Scalar neutral_first_spawn_seconds = 60.0;
    core::Scalar neutral_respawn_seconds = 60.0;
    // Lane creeps (systems/lane_creeps.hpp, docs/lane_creeps.md). A hero attacking an enemy hero draws the aggro of
    // that hero's lane creeps within lane_creep_aggro_radius of the attacker for lane_creep_aggro_seconds (Dota: 500
    // units, 2.3 s); a lane creep chases a hero for lane_creep_give_up_seconds at most and then does not chase it again
    // for as long; it chases nothing farther than lane_creep_leash_radius from where it left its lane.
    core::Scalar lane_creep_aggro_radius = 5.0;
    core::Scalar lane_creep_aggro_seconds = 2.3;
    core::Scalar lane_creep_give_up_seconds = 3.0;
    core::Scalar lane_creep_leash_radius = 8.0;
    // Lane creep waves (systems/lane_waves.hpp, docs/lane_creeps.md): every lane sends its WaveDef at
    // lane_first_wave_seconds of match time and every lane_wave_interval_seconds after (Dota: 0:00, every 30 s); a
    // wave's creep walks on to its lane's next waypoint once within lane_waypoint_reach of the current one.
    core::Scalar lane_first_wave_seconds = 0.0;
    core::Scalar lane_wave_interval_seconds = 30.0;
    core::Scalar lane_waypoint_reach = 5.0;
    // Heroes (respawn.hpp, docs/respawn.md): a dead hero respawns after respawn_seconds[level - 1] (levels past the
    // end use the last entry). At least one entry.
    std::vector<core::Scalar> respawn_seconds = default_respawn_seconds();
    // Kill streaks (kill_streaks.hpp): a hero kill within multi_kill_window_seconds of the killer's previous one
    // continues its multi-kill (Dota: 18 s; double kill, triple kill ... rampage).
    core::Scalar multi_kill_window_seconds = 18.0;
    // Attacks (systems/combat.hpp): a swing that has started goes on while its target stays within the attacker's
    // range plus attack_range_buffer (Dota's attack range buffer, 250 = 2.5 m); further away it is cancelled.
    core::Scalar attack_range_buffer = 2.5;
    // High ground (systems/combat.hpp, docs/fog_of_war.md F1c-2): an attack released from lower terrain (the nav map's
    // terrain levels) at a target on higher terrain misses with this chance (Dota: 25 %): no damage, an AttackMissed
    // event. Rolled with the match Rng at the release; flying attackers and flat maps never miss. 0 = off.
    core::Scalar uphill_miss_chance = 0.25;
    // Couriers (courier.hpp, docs/courier.md). Every player's first hero brings a courier made from courier_unit (a
    // Courier UnitDef; 0 = no couriers; the built-in data: kUnitCourier) at the hero's spawn point; a killed courier
    // respawns there after courier_respawn_seconds; it takes and hands over items within courier_reach of the stash /
    // the hero.
    std::uint32_t courier_unit = 0;
    core::Scalar courier_respawn_seconds = 60.0;
    core::Scalar courier_reach = 2.0;
    // Item orders (item_orders.hpp): a hero drops, gives and picks up items within item_reach of the point / the
    // receiver / the item on the ground (Dota: 150 units).
    core::Scalar item_reach = 1.5;
    // The fountain (fountain.hpp, docs/respawn.md): every tick a unit within fountain_radius of its team's fountain gets
    // back these fractions of its maximum health / mana per second (Dota: 5 % and 6 % within 1200 units).
    core::Scalar fountain_radius = 12.0;
    core::Scalar fountain_health_regen_pct = 0.05;
    core::Scalar fountain_mana_regen_pct = 0.06;
    // Buyback (respawn.hpp; Dota): a dead hero comes back at once for buyback_base_cost gold plus its player's net worth
    // divided by buyback_net_worth_divisor, and not again for buyback_cooldown_seconds.
    std::int32_t buyback_base_cost = 200;
    std::int32_t buyback_net_worth_divisor = 13;
    core::Scalar buyback_cooldown_seconds = 480.0;
};

// Which shops sell an item (ItemDef::shops) and what a shop is (components::Shop::kinds): bit masks.
inline constexpr std::uint32_t kShopBase = 1u << 0;  // the team's base (fountain) shop
inline constexpr std::uint32_t kShopNpc = 1u << 1;   // a neutral shopkeeper on the map, open to every team
inline constexpr std::uint32_t kShopAll = kShopBase | kShopNpc;

// A neutral camp's creeps, as data (systems/neutrals.hpp): the UnitDefs (kind NeutralCreep) it spawns each time, one
// unit per non-zero entry (repeat an id for several), placed around the camp's center in entry order.
inline constexpr std::uint32_t kMaxCampUnits = 5;
struct CampDef {
    std::uint32_t id = 0;  // non-zero, unique
    std::string name;
    std::uint32_t units[kMaxCampUnits] = {0, 0, 0, 0, 0};  // UnitDef ids (0 = empty); at least one
};

// One creep wave of a lane, as data (systems/lane_waves.hpp): the UnitDefs (kind LaneCreep) it spawns, one unit per
// non-zero entry (repeat an id for several). Melee units stand abreast at the lane's first point, ranged ones in a row
// behind them, each row in entry order.
inline constexpr std::uint32_t kMaxWaveUnits = 8;
struct WaveDef {
    std::uint32_t id = 0;  // non-zero, unique
    std::string name;
    std::uint32_t units[kMaxWaveUnits] = {0, 0, 0, 0, 0, 0, 0, 0};  // UnitDef ids (0 = empty); at least one
};

// A rune, as data (runes.hpp, docs/runes.md): what the hero that takes it gets. A power rune is a modifier, a water rune
// restores at once, a bounty rune pays every player of the team.
struct RuneDef {
    std::uint32_t id = 0;  // non-zero, unique
    std::string name;
    std::uint32_t modifier = 0;           // ModifierDef id put on the hero (0 = none)
    core::Scalar modifier_seconds = 0.0;  // 0 = the modifier's default length
    core::Scalar heal = 0.0;
    core::Scalar mana = 0.0;
    std::int32_t team_gold = 0;              // to every player of the hero's team ...
    core::Scalar team_gold_per_minute = 0.0;  // ... plus this much per minute of match time (rounded down)
};

// Kinds of rune spots (components::RuneSpot::kind, RuneSpawnDef::spot_kind).
inline constexpr std::uint32_t kRuneSpotRiver = 1;   // power and water runes
inline constexpr std::uint32_t kRuneSpotBounty = 2;  // bounty runes
inline constexpr std::uint32_t kRuneSpotKinds = 2;

// When which runes appear, as data (systems::rune_system): at first_seconds of match time and every interval_seconds
// after, up to last_seconds. Each time the untaken runes on the spots of `spot_kind` go away and new ones appear.
inline constexpr std::uint32_t kMaxRuneChoices = 8;
struct RuneSpawnDef {
    std::uint32_t id = 0;  // non-zero, unique
    std::string name;
    std::uint32_t spot_kind = kRuneSpotRiver;
    std::uint32_t spots = 0;  // on this many random spots of the kind (0 = on all of them)
    core::Scalar first_seconds = 0.0;
    core::Scalar interval_seconds = 120.0;
    core::Scalar last_seconds = 0.0;  // 0 = until the match ends
    std::uint32_t runes[kMaxRuneChoices] = {0, 0, 0, 0, 0, 0, 0, 0};  // RuneDef ids, one drawn per spot (0 = empty)
};

// An item, as data (items.hpp). Every hero can buy every item for gold at a shop that sells it. While it sits in one
// of the six inventory slots (not the backpack) and is ready, it gives its passive bonuses; an item with an
// `ability` can be used (the AbilityDef's level 1 numbers: mana cost, cooldown, aim, effects). A consumable
// (charges > 0) loses a charge per use and is gone at 0; buying it again adds charges to the slot that holds it.

struct ItemDef {
    std::uint32_t id = 0;  // non-zero, unique
    std::string name;
    std::int32_t cost = 0;  // gold
    std::uint32_t shops = kShopBase;  // kShop* bits: which shops sell it
    // Passive bonuses.
    core::Scalar bonus_damage = 0.0;
    core::Scalar bonus_armor = 0.0;
    core::Scalar bonus_magic_resist = 0.0;  // fraction, added like a modifier's
    core::Scalar bonus_health = 0.0;        // max health (current health keeps its percentage)
    core::Scalar bonus_mana = 0.0;          // max mana (current mana keeps its percentage)
    core::Scalar health_regen = 0.0;        // per second
    core::Scalar mana_regen = 0.0;          // per second
    core::Scalar move_speed_pct = 0.0;      // like ModifierDef::move_speed_pct
    core::Scalar attack_speed_pct = 0.0;    // like ModifierDef::attack_speed_pct
    // Active use.
    std::uint32_t ability = 0;  // AbilityDef id (0 = passive only)
    std::uint32_t charges = 0;  // uses per purchase (0 = not consumed)
};

// The Rts rule set's numbers (rts/rts.hpp, docs/rts.md; StarCraft 2 style, its "faster" game speed in real seconds).
struct RtsRules {
    // A player starts with these resources (rts::ensure_player, with their first unit) ...
    std::int32_t start_resources[components::kResourceKinds] = {50, 0};
    // ... and, in a match set up by rts::spawn_starting_base, start_building (a drop-off building) with start_workers
    // workers of start_worker around it (0 = none).
    std::uint32_t start_building = 0;
    std::uint32_t start_worker = 0;
    std::uint32_t start_workers = 12;
    std::uint32_t max_supply = 200;  // supply a player can have, however many supply buildings they build
    // A worker gathers gather_amount[kind] per trip in gather_seconds, within harvest_reach of the field's outline
    // (beyond its own radius), and delivers within harvest_reach of a drop-off's outline. A worker whose field ran out
    // or is taken looks for another one within field_search_radius.
    std::int32_t gather_amount[components::kResourceKinds] = {5, 4};
    core::Scalar gather_seconds = 2.0;
    core::Scalar harvest_reach = 1.0;
    core::Scalar field_search_radius = 12.0;
    // A worker starts a building within build_reach of the site's outline (beyond its own radius); with units in the
    // way it waits up to build_wait_seconds. A new building starts with construction_start_health of its health; one
    // cancelled while under construction refunds cancel_refund_percent of its cost.
    core::Scalar build_reach = 1.0;
    core::Scalar build_wait_seconds = 5.0;
    core::Scalar construction_start_health = 0.1;
    std::int32_t cancel_refund_percent = 75;
};

// Fog of war (vision.hpp, docs/fog_of_war.md). Dota 2 numbers at 100 units per meter.
struct VisionRules {
    bool enabled = true;        // false: no fog, every team sees everything (also the case without a nav map)
    core::Scalar cell_size = 0.5;  // meters per vision cell (independent of the nav map's cells)
    core::Scalar day_seconds = 300.0;    // Dota: 5 min day, then 5 min night, starting with day
    core::Scalar night_seconds = 300.0;  // 0 = never night
    // Range of entities without a UnitDef (buildings from templates, units spawned with explicit stats).
    // Dota towers: 1900 day / 800 night.
    core::Scalar default_day_range = 19.0;
    core::Scalar default_night_range = 8.0;
    // Fog of war F1c (vision.hpp): standing trees block the sight of ground units (Dota). Flying units see over them.
    bool trees_block_sight = true;
    // Fog of war F1c-2: a ground unit does not see terrain above its own level (the nav map's terrain levels: Dota's
    // high ground); higher ground shadows what lies behind it. Flying units see over it.
    bool high_ground_blocks_sight = true;
};

// UnitDef::flags.
inline constexpr std::uint32_t kUnitFlagAncient = 1u << 0;  // a building whose fall loses the match (buildings.hpp)
// A hero players may pick in a lobby (Dota's hero pool; docs/front_end.md). Heroes only; the simulation ignores it.
inline constexpr std::uint32_t kUnitFlagHeroPool = 1u << 1;
// A unit that flies (components::Flying): straight-line moves over walls, trees and buildings, no crowd separation.
// Not a building, no ground radius.
inline constexpr std::uint32_t kUnitFlagFlying = 1u << 2;
// Rts rule set (rts/rts.hpp): a worker gathers resources and builds the buildings in its `produces` list; a drop-off
// building takes the workers' loads.
inline constexpr std::uint32_t kUnitFlagWorker = 1u << 3;
inline constexpr std::uint32_t kUnitFlagDropOff = 1u << 4;
// A building that is its team's fountain (fountain.hpp): always invulnerable, restores its team's units near it.
inline constexpr std::uint32_t kUnitFlagFountain = 1u << 5;
inline constexpr std::uint32_t kUnitFlagsAll = kUnitFlagAncient | kUnitFlagHeroPool | kUnitFlagFlying | kUnitFlagWorker |
                                               kUnitFlagDropOff | kUnitFlagFountain;

// UnitDef::produces: up to this many entries.
inline constexpr std::uint32_t kMaxProduces = 6;

struct UnitDef {
    std::uint32_t id = 0;  // non-zero, unique; what clients request and UnitInfo::def_id records
    std::uint32_t kind = static_cast<std::uint32_t>(components::UnitKind::Unknown);
    std::string name;
    core::Scalar max_health = 100.0;
    core::Scalar attack_damage = 10.0;
    core::Scalar attack_range = 3.0;
    core::Scalar attack_cooldown_seconds = 1.0;
    core::Scalar armor = 0.0;
    core::Scalar magic_resist = 0.0;  // fraction: 0.25 = 25 %
    core::Scalar radius = 0.0;        // ground radius for pathfinding (0 = a point)
    core::Scalar move_speed = 5.0;    // meters per second (used by orders from A3b on)
    std::int32_t attack_kind = kNoAttackProfile;  // kNoAttackProfile, AttackProfile::kMelee or ::kRanged
    core::Scalar attack_windup_seconds = 0.0;    // Dota's attack point
    core::Scalar attack_backswing_seconds = 0.0;  // Dota's attack backswing (AttackProfile; data v15)
    core::Scalar projectile_speed = 30.0;
    // Gold when this unit dies to an enemy last hit: the killer's player gets a random whole number in
    // [bounty_min, bounty_max]; every player on the killer's team additionally gets `team_bounty` (buildings).
    std::int32_t bounty_min = 0;
    std::int32_t bounty_max = 0;
    std::int32_t team_bounty = 0;
    std::int32_t bounty_per_level = 0;  // heroes: added to the gold bounty per level of the victim (Dota: 8)
    std::int32_t xp_bounty = 0;         // experience shared by the enemy heroes near the death (see economy.hpp)
    // Per-level growth applied to the hero's base stats at every level-up (E3).
    core::Scalar health_per_level = 0.0;
    core::Scalar mana_per_level = 0.0;
    core::Scalar damage_per_level = 0.0;
    core::Scalar armor_per_level = 0.0;
    core::Scalar max_mana = 0.0;  // 0 = no mana pool
    core::Scalar mana_regen_per_second = 0.0;
    std::uint32_t abilities[components::kMaxAbilitySlots] = {0, 0, 0, 0};  // AbilityDef ids per slot (0 = empty)
    // A spellbook hero (spellbook.hpp, docs/arcanist_abilities.md): the spells of its book (AbilityDef ids, 0 = empty;
    // none = an ordinary unit). `abilities` is then its starting loadout: four spells of the book. A spell fits a slot
    // whose starting spell has the same level rules (max_level, unlock_level, level_step): basics go into the basic
    // slots, ultimates into the ultimate's.
    std::uint32_t spellbook[components::kSpellbookSize] = {0, 0, 0, 0, 0, 0, 0, 0};
    // How far the unit sees (meters; vision.hpp). Dota heroes 1800 / 800, lane creeps 750 / 750.
    core::Scalar vision_day = 18.0;
    core::Scalar vision_night = 8.0;
    // How far an attack-moving unit looks for enemies to stop and fight (meters; systems/attack_move.hpp; at least
    // its attack range is used). Dota heroes 800, lane creeps 500.
    core::Scalar acquisition_range = 8.0;
    // A building (buildings.hpp; kind Building, move_speed 0, radius 0): its footprint in meters, a circle of
    // footprint_half_x (footprint_half_y 0) or a box of half extents (footprint_half_x, footprint_half_y). Units made
    // from it are Obstacles (they block paths, attacks reach their outline) and never move. 0 = not a building.
    core::Scalar footprint_half_x = 0.0;
    core::Scalar footprint_half_y = 0.0;
    std::uint32_t flags = 0;  // kUnitFlag* bits
    // Rts rule set (rts/rts.hpp; ignored by the Moba rules): what training / building it costs and takes, the supply
    // it takes (a unit) or gives (a complete building), and what it makes: a building the units it trains, a worker
    // the buildings it builds (UnitDef ids, 0 = empty).
    std::int32_t cost[components::kResourceKinds] = {0, 0};
    core::Scalar build_seconds = 0.0;
    std::uint32_t supply_cost = 0;
    std::uint32_t supply_provided = 0;
    std::uint32_t produces[kMaxProduces] = {0, 0, 0, 0, 0, 0};
};

// Every table of a GameData, as plain rows: what create() checks and tables() gives back. Data like another one with a few
// changes: take its tables(), change them, create().
struct GameDataTables {
    RuleSet rule_set = RuleSet::Moba;
    EconomyRules economy{};
    VisionRules vision{};
    RtsRules rts{};
    std::vector<UnitDef> units{};
    ModifierCatalog modifiers{};
    std::vector<AbilityDef> abilities{};
    std::vector<ItemDef> items{};
    std::vector<CampDef> camps{};
    std::vector<WaveDef> waves{};
    std::vector<RuneDef> runes{};
    std::vector<RuneSpawnDef> rune_spawns{};
};

inline constexpr std::size_t kMaxNameBytes = 256;  // of a row's name

// Checked, immutable game content. game_data.cpp checks it, game_data_serialization.cpp is its byte format,
// game_data_builtin.cpp the built-in rows.
class GameData {
public:
    // Null if invalid: an id is 0 or repeated, a value is negative / not finite, an enum is out of range, a row names
    // another one that does not exist or does not fit.
    [[nodiscard]] static std::shared_ptr<const GameData> create(GameDataTables tables);
    // The same with default rules and no other rows (small test content).
    [[nodiscard]] static std::shared_ptr<const GameData> create(std::vector<UnitDef> units, ModifierCatalog modifiers,
                                                                  std::vector<AbilityDef> abilities = {});
    [[nodiscard]] GameDataTables tables() const;  // a copy, rows in id order

    // The built-in content: the built-in modifiers (poison, slow, ...), the arena units, abilities and items below.
    // Rule set Moba.
    [[nodiscard]] static const std::shared_ptr<const GameData>& builtin();
    // The built-in Rts content (docs/rts.md): workers, two army units, a headquarters, a supply building and barracks
    // (the kRts* ids below), RtsRules for a StarCraft 2 style start. Rule set Rts.
    [[nodiscard]] static const std::shared_ptr<const GameData>& builtin_rts();

    [[nodiscard]] RuleSet rule_set() const noexcept { return rule_set_; }
    [[nodiscard]] const RtsRules& rts() const noexcept { return rts_; }

    [[nodiscard]] const UnitDef* unit(std::uint32_t id) const noexcept {
        const auto it = units_.find(id);
        return it == units_.end() ? nullptr : &it->second;
    }
    [[nodiscard]] const std::map<std::uint32_t, UnitDef>& units() const noexcept { return units_; }
    [[nodiscard]] const AbilityDef* ability(std::uint32_t id) const noexcept {
        const auto it = abilities_.find(id);
        return it == abilities_.end() ? nullptr : &it->second;
    }
    [[nodiscard]] const std::map<std::uint32_t, AbilityDef>& abilities() const noexcept { return abilities_; }
    [[nodiscard]] const ItemDef* item(std::uint32_t id) const noexcept {
        const auto it = items_.find(id);
        return it == items_.end() ? nullptr : &it->second;
    }
    [[nodiscard]] const std::map<std::uint32_t, ItemDef>& items() const noexcept { return items_; }
    [[nodiscard]] const CampDef* camp(std::uint32_t id) const noexcept {
        const auto it = camps_.find(id);
        return it == camps_.end() ? nullptr : &it->second;
    }
    [[nodiscard]] const std::map<std::uint32_t, CampDef>& camps() const noexcept { return camps_; }
    [[nodiscard]] const WaveDef* wave(std::uint32_t id) const noexcept {
        const auto it = waves_.find(id);
        return it == waves_.end() ? nullptr : &it->second;
    }
    [[nodiscard]] const std::map<std::uint32_t, WaveDef>& waves() const noexcept { return waves_; }
    [[nodiscard]] const RuneDef* rune(std::uint32_t id) const noexcept {
        const auto it = runes_.find(id);
        return it == runes_.end() ? nullptr : &it->second;
    }
    [[nodiscard]] const std::map<std::uint32_t, RuneDef>& runes() const noexcept { return runes_; }
    [[nodiscard]] const std::map<std::uint32_t, RuneSpawnDef>& rune_spawns() const noexcept { return rune_spawns_; }
    [[nodiscard]] const ModifierCatalog& modifiers() const noexcept { return modifiers_; }
    [[nodiscard]] const EconomyRules& economy() const noexcept { return economy_; }
    [[nodiscard]] const VisionRules& vision() const noexcept { return vision_; }
    [[nodiscard]] std::uint64_t hash() const noexcept { return hash_; }

    [[nodiscard]] std::vector<std::byte> serialize() const;
    [[nodiscard]] static std::shared_ptr<const GameData> deserialize(std::span<const std::byte> bytes);

private:
    std::map<std::uint32_t, UnitDef> units_;  // ordered: deterministic iteration / hashing
    std::map<std::uint32_t, AbilityDef> abilities_;
    std::map<std::uint32_t, ItemDef> items_;
    std::map<std::uint32_t, CampDef> camps_;
    std::map<std::uint32_t, WaveDef> waves_;
    std::map<std::uint32_t, RuneDef> runes_;
    std::map<std::uint32_t, RuneSpawnDef> rune_spawns_;
    ModifierCatalog modifiers_;
    EconomyRules economy_;
    VisionRules vision_;
    RuleSet rule_set_ = RuleSet::Moba;
    RtsRules rts_;
    std::uint64_t hash_ = 0;
};

// The UnitDef ids of the hero pool (kUnitFlagHeroPool), ascending: what a lobby offers and accepts as a pick.
[[nodiscard]] std::vector<std::uint32_t> hero_pool(const GameData& data);

// Ids of the built-in arena units.
inline constexpr std::uint32_t kUnitFootman = 101;  // melee, 140 HP
inline constexpr std::uint32_t kUnitArcher = 102;   // ranged, 90 HP
inline constexpr std::uint32_t kUnitScout = 103;    // legacy instant shooter, 100 HP
inline constexpr std::uint32_t kUnitMeleeCreep = 104;   // lane creep, 550 HP, bounty 34-39 gold, 57 XP
inline constexpr std::uint32_t kUnitRangedCreep = 105;  // lane creep, 300 HP, bounty 43-52 gold, 69 XP
inline constexpr std::uint32_t kUnitWizard = 106;       // ranged caster hero, 110 HP, 6 m attack (docs/wizard_abilities.md)
inline constexpr std::uint32_t kUnitAssassin = 107;     // melee agility hero, 120 HP, fast attacks (docs/assassin_abilities.md)
inline constexpr std::uint32_t kUnitArcanist = 108;     // spellbook caster hero: 8 spells, 4 in its loadout (docs/arcanist_abilities.md)
inline constexpr std::uint32_t kUnitCourier = 110;      // the flying courier every player gets (docs/courier.md)
// Dota 2 map buildings (docs/dota_map.md): towers per tier and the ancient. Ranged towers, 7 m range (Dota 700).
inline constexpr std::uint32_t kUnitTowerTier1 = 120;  // 1800 HP, 12 armor
inline constexpr std::uint32_t kUnitTowerTier2 = 121;  // 2500 HP, 16 armor
inline constexpr std::uint32_t kUnitTowerTier3 = 122;  // 2500 HP, 16 armor
inline constexpr std::uint32_t kUnitTowerTier4 = 123;  // 2600 HP, 21 armor (the two towers in front of the ancient)
inline constexpr std::uint32_t kUnitAncient = 124;     // 4500 HP, no attack; its fall loses the match
inline constexpr std::uint32_t kUnitFountain = 125;    // invulnerable; heals its team, shoots enemies within 12 m
// Neutral creeps (kind NeutralCreep; spawned on components::kNeutralTeam, hostile to every team; docs/neutral_creeps.md).
inline constexpr std::uint32_t kUnitWasp = 130;           // small camp: melee stinger, 300 HP, 18-22 gold, 40 XP
inline constexpr std::uint32_t kUnitSmallDinosaur = 131;  // medium camp: melee biter, 650 HP, 30-36 gold, 62 XP

// Ids of the built-in Rts units (GameData::builtin_rts(), docs/rts.md; StarCraft 2 style numbers, original names).
inline constexpr std::uint32_t kRtsWorker = 1001;        // gathers crystals, builds; 50 crystals, 1 supply
inline constexpr std::uint32_t kRtsTrooper = 1002;       // ranged infantry, 5 m; 50 crystals, 1 supply
inline constexpr std::uint32_t kRtsBrute = 1003;         // armored melee infantry; 100 crystals, 2 supply
inline constexpr std::uint32_t kRtsHeadquarters = 1101;  // drop-off, trains workers, gives 15 supply; 400 crystals
inline constexpr std::uint32_t kRtsHabitat = 1102;       // gives 8 supply; 100 crystals
inline constexpr std::uint32_t kRtsBarracks = 1103;      // trains troopers and brutes; 150 crystals

// Ids of the built-in neutral camps (CampDef).
inline constexpr std::uint32_t kCampWasps = 401;           // small camp: three wasps
inline constexpr std::uint32_t kCampSmallDinosaurs = 402;  // medium camp: two small dinosaurs

// Ids of the built-in lane waves (WaveDef).
inline constexpr std::uint32_t kWaveLane = 501;  // Dota's early wave: three melee creeps and a ranged one

// Ids of the built-in runes (RuneDef) and their schedule (RuneSpawnDef); docs/runes.md.
inline constexpr std::uint32_t kRuneHaste = 601;
inline constexpr std::uint32_t kRuneDoubleDamage = 602;
inline constexpr std::uint32_t kRuneRegeneration = 603;
inline constexpr std::uint32_t kRuneArcane = 604;
inline constexpr std::uint32_t kRuneBounty = 610;  // 36 gold + 1.8 per minute to every player of the team
inline constexpr std::uint32_t kRuneWater = 611;   // 40 health, 80 mana
inline constexpr std::uint32_t kRuneSpawnBounty = 651;  // every bounty spot, 0:00 and every 4 min
inline constexpr std::uint32_t kRuneSpawnWater = 652;   // every river spot, 2:00 and 4:00
inline constexpr std::uint32_t kRuneSpawnPower = 653;   // one random river spot, 6:00 and every 2 min

// Ids of the built-in abilities.
inline constexpr std::uint32_t kAbilityFireBolt = 201;   // unit target, 60 magical damage, 25 mana, 4 s
inline constexpr std::uint32_t kAbilityFrostNova = 202;  // point target, 6 m radius, 40 magical damage + slow
inline constexpr std::uint32_t kAbilityWarCry = 203;     // no target, 8 m around the caster, allies get haste
inline constexpr std::uint32_t kAbilityPoisonDart = 204; // unit target, applies poison
inline constexpr std::uint32_t kAbilityHammer = 205;     // unit target, 2 s stun + 50 physical damage
inline constexpr std::uint32_t kAbilityMeteor = 206;     // ultimate: point, 8 m radius, 150 magical damage; hero level 6 / 12 / 18
inline constexpr std::uint32_t kAbilityHasteCharm = 207;   // item active: haste on the user, 6 s
inline constexpr std::uint32_t kAbilityStunRod = 208;      // item active: unit target 6 m, 1.5 s stun
inline constexpr std::uint32_t kAbilityHealingDraft = 209; // item active: heals the user 250
// The Beast's kit (UnitDef 101, drawn by the SciFi Beast06 model; each matches one of its animations).
inline constexpr std::uint32_t kAbilitySavageRoar = 210;   // Q, Rage: 6 m around, magical damage + slow
inline constexpr std::uint32_t kAbilityRendingFury = 211;  // W, Attack5 combo: melee target, physical damage + stun
inline constexpr std::uint32_t kAbilityPounce = 212;       // E, Jump: leap up to 8 m, damage + root around the landing
inline constexpr std::uint32_t kAbilityPrimalFrenzy = 213; // R (ultimate), Attack4: frenzy on itself, 1-3 stacks
// The Wizard's kit (UnitDef 106, drawn by the Elves Wizard model; docs/wizard_abilities.md).
inline constexpr std::uint32_t kAbilityLightningStrike = 214;  // Q: unit target 8 m, magical damage + mini-stun
inline constexpr std::uint32_t kAbilityGlacialBurst = 215;     // W: point 9 m, 3.5 m radius, magical damage + slow
inline constexpr std::uint32_t kAbilityBlink = 216;            // E: a leap of up to 10 m at 500 m/s that hits nothing
inline constexpr std::uint32_t kAbilityArcaneCataclysm = 217;  // R (ultimate): point 10 m, 4.5 m radius, damage + stun
// The Assassin's kit (UnitDef 107, drawn by the Assassin model; docs/assassin_abilities.md).
inline constexpr std::uint32_t kAbilityShadowLeap = 218;    // Q: leap up to 7 m, physical damage 2 m around the landing
inline constexpr std::uint32_t kAbilityVenomFlurry = 219;   // W: melee target, physical damage + poison
inline constexpr std::uint32_t kAbilitySmokeBomb = 220;     // E: point 7 m, 3 m radius, magical damage + silence
inline constexpr std::uint32_t kAbilityAssassinate = 221;   // R (ultimate): melee target, pure damage
inline constexpr std::uint32_t kAbilityChopTree = 222;      // item active (Quelling Blade): cut a tree 3.5 m away, 4 s
// The Arcanist's spellbook (UnitDef 108, docs/arcanist_abilities.md): six basics for Q / W / E, two ultimates for R.
inline constexpr std::uint32_t kAbilityArcaneMissile = 223;  // unit 9 m, magical damage (starting Q)
inline constexpr std::uint32_t kAbilityFrostNovaArc = 224;   // 4 m around the caster, magical damage + slow (starting W)
inline constexpr std::uint32_t kAbilityArcaneSeal = 225;     // point 9 m, 2.5 m radius, magical damage + silence (starting E)
inline constexpr std::uint32_t kAbilityArcaneWard = 226;     // on itself: heal + armor / magic resistance buff
inline constexpr std::uint32_t kAbilityThunderbolt = 227;    // unit 7 m, magical damage + stun
inline constexpr std::uint32_t kAbilityIcicle = 228;         // point 10 m, 1.5 m radius, magical damage + root
inline constexpr std::uint32_t kAbilityBlizzard = 229;       // ultimate: point 10 m, 5.5 m radius, damage + long slow
inline constexpr std::uint32_t kAbilityStarfall = 230;       // ultimate: point 10 m, 4 m radius, damage + stun (starting R)

// Ids of the built-in items (Dota-like prices; see game_data_builtin.cpp for the numbers).
inline constexpr std::uint32_t kItemHealingPotion = 301;  // consumable: heal 250 (base and NPC shops)
inline constexpr std::uint32_t kItemShortBlade = 302;     // +10 damage
inline constexpr std::uint32_t kItemChainVest = 303;      // +4 armor
inline constexpr std::uint32_t kItemSpellCloak = 304;     // +15 % magic resistance
inline constexpr std::uint32_t kItemVitalityGem = 305;    // +250 max health
inline constexpr std::uint32_t kItemEnergyGem = 306;      // +250 max mana
inline constexpr std::uint32_t kItemRegenRing = 307;      // +2 health per second
inline constexpr std::uint32_t kItemQuickGloves = 308;    // +20 % attack speed
inline constexpr std::uint32_t kItemSwiftBoots = 309;     // +15 % move speed
inline constexpr std::uint32_t kItemHasteCharm = 310;     // active haste (NPC shop only)
inline constexpr std::uint32_t kItemStunRod = 311;        // +6 damage, active stun (NPC shop only)
inline constexpr std::uint32_t kItemQuellingBlade = 312;  // active: cut a tree (Dota's Quelling Blade), 100 gold

}  // namespace thalassa::sim
