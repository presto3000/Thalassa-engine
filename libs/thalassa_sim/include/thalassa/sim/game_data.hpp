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

// GameData (architecture step A3): everything that defines WHAT the game is, as immutable data.
//
// Units, status effects (and later abilities, items) are rows here, not code: a hero or a creep is a UnitDef,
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
};
enum class AbilityAffects : std::uint32_t { Enemies = 0, Allies = 1, Any = 2 };

// An ability, as data (A4). Casting is instant (no cast point yet) and costs mana + starts the cooldown; the effects
// are applied to every affected unit: damage (reduced by the target's defenses via apply_damage), heal, and one
// modifier (poison, slow, stun ...). Which unit casts it comes from UnitDef::abilities.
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
};

// Cumulative XP needed to REACH levels 2..30 (Dota 2).
[[nodiscard]] inline std::vector<std::int32_t> default_level_xp() {
    return {240,   640,   1160,  1760,  2440,  3200,  4000,  4900,  5900,  7000,  8200,  9500,  10900, 12400, 14000,
            15700, 17500, 19400, 21400, 23600, 26000, 28600, 31400, 34400, 38400, 43400, 49400, 56400, 63900};
}

// Global economy numbers (Dota 2): starting gold, passive income and experience rules.
struct EconomyRules {
    std::int32_t start_gold = 600;
    std::int32_t income_gold = 1;            // gold per income tick ...
    core::Scalar income_interval_seconds = 2.0 / 3.0;  // ... every 0.67 s = 90 gold per minute
    std::vector<std::int32_t> level_xp = default_level_xp();  // total XP to reach level 2, 3, ... (max level = size + 1)
    core::Scalar xp_share_radius = 15.0;       // meters (Dota 1500 units at 100 units per meter): who shares a kill's XP
    core::Scalar hero_xp_victim_factor = 0.13;  // hero kill XP = xp_bounty + factor x victim's total XP
};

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
    core::Scalar attack_windup_seconds = 0.0;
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
};

class GameData {
public:
    // Null if invalid: an id is 0 or repeated, a value is negative / not finite, an enum is out of range.
    [[nodiscard]] static std::shared_ptr<const GameData> create(std::vector<UnitDef> units, ModifierCatalog modifiers,
                                                                  std::vector<AbilityDef> abilities = {},
                                                                  EconomyRules economy = {});

    // The built-in content: the built-in modifiers (poison, slow, ...) and the arena units below.
    [[nodiscard]] static const std::shared_ptr<const GameData>& builtin();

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
    [[nodiscard]] const ModifierCatalog& modifiers() const noexcept { return modifiers_; }
    [[nodiscard]] const EconomyRules& economy() const noexcept { return economy_; }
    [[nodiscard]] std::uint64_t hash() const noexcept { return hash_; }

    [[nodiscard]] std::vector<std::byte> serialize() const;
    [[nodiscard]] static std::shared_ptr<const GameData> deserialize(std::span<const std::byte> bytes);

private:
    std::map<std::uint32_t, UnitDef> units_;  // ordered: deterministic iteration / hashing
    std::map<std::uint32_t, AbilityDef> abilities_;
    ModifierCatalog modifiers_;
    EconomyRules economy_;
    std::uint64_t hash_ = 0;
};

// Ids of the built-in arena units.
inline constexpr std::uint32_t kUnitFootman = 101;  // melee, 140 HP
inline constexpr std::uint32_t kUnitArcher = 102;   // ranged, 90 HP
inline constexpr std::uint32_t kUnitScout = 103;    // legacy instant shooter, 100 HP
inline constexpr std::uint32_t kUnitMeleeCreep = 104;   // lane creep, 550 HP, bounty 34-39 gold, 57 XP
inline constexpr std::uint32_t kUnitRangedCreep = 105;  // lane creep, 300 HP, bounty 43-52 gold, 69 XP

// Ids of the built-in abilities.
inline constexpr std::uint32_t kAbilityFireBolt = 201;   // unit target, 60 magical damage, 25 mana, 4 s
inline constexpr std::uint32_t kAbilityFrostNova = 202;  // point target, 6 m radius, 40 magical damage + slow
inline constexpr std::uint32_t kAbilityWarCry = 203;     // no target, 8 m around the caster, allies get haste
inline constexpr std::uint32_t kAbilityPoisonDart = 204; // unit target, applies poison
inline constexpr std::uint32_t kAbilityHammer = 205;     // unit target, 2 s stun + 50 physical damage
inline constexpr std::uint32_t kAbilityMeteor = 206;     // ultimate: point, 8 m radius, 150 magical damage; hero level 6 / 12 / 18

}  // namespace thalassa::sim
