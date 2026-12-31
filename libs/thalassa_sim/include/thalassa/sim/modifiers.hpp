#pragma once

#include <cstdint>
#include <map>
#include <string>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/components.hpp"

// Modifiers (architecture step A2): status effects and buffs as data.
//
// A ModifierDef (table entry) says what an effect does; every APPLIED effect is an entity carrying a
// components::Modifier (target, source, ticks left, stacks ...). Systems never know about "poison" or "stun":
//   - stat changes are folded into components::Stats by stats_system (stats.hpp),
//   - state flags (stunned, rooted, silenced, disarmed) become Stats::state_flags; movement and combat check the
//     flags, nothing else,
//   - periodic damage goes through apply_damage(), so a poison kill credits the caster (gold, XP, deny rules).
// Time is in integer ticks, instances are processed in entity order: deterministic, saved in snapshots.
//
// The match's catalog lives in GameData (game_data.hpp), shared and hashed; builtin_catalog() is the default one.
namespace thalassa::sim {

enum StateFlag : std::uint32_t {
    kStateStunned = 1u << 0,   // cannot move, attack or cast
    kStateRooted = 1u << 1,    // cannot move (can attack / cast)
    kStateSilenced = 1u << 2,  // cannot cast (abilities arrive in A4)
    kStateDisarmed = 1u << 3,  // cannot attack
};

enum class Stacking : std::uint8_t {
    Refresh,      // one instance per target and def; re-applying keeps the longer remaining time, new source
    Stack,        // one instance per target and def; each application adds a stack (up to max_stacks) and refreshes
    Independent,  // every application is a separate instance (own timer)
};

// Which dispel removes it: Basic dispel removes Basic; Strong dispel removes Basic and Strong; None = never.
enum class DispelLevel : std::uint8_t { None, Basic, Strong };

struct ModifierDef {
    std::uint32_t id = 0;
    std::string name;
    core::Scalar duration_seconds = 0.0;  // default length (an application may override it)
    Stacking stacking = Stacking::Refresh;
    std::int32_t max_stacks = 1;
    bool debuff = true;  // harmful: what dispelling an enemy buff / a friendly debuff targets
    DispelLevel dispel = DispelLevel::Basic;

    // Stat changes, per stack.
    core::Scalar armor_add = 0.0;
    core::Scalar magic_resist_add = 0.0;
    core::Scalar attack_damage_add = 0.0;
    core::Scalar move_speed_pct = 0.0;    // +0.25 = 25 % faster, -0.3 = 30 % slower (summed over all modifiers)
    core::Scalar attack_speed_pct = 0.0;  // +0.5 = attacks 50 % faster (cooldown / 1.5)
    core::Scalar attack_damage_pct = 0.0;  // of the base attack damage (level included, items and buffs not): +1 = double
    core::Scalar mana_cost_pct = 0.0;      // -0.3 = abilities and items cost 30 % less mana
    core::Scalar cooldown_pct = 0.0;       // -0.3 = cooldowns started meanwhile are 30 % shorter
    std::uint32_t state_flags = 0;

    // Periodic damage (poison), dealt through apply_damage as the modifier's source; scaled by stacks.
    core::Scalar pulse_interval_seconds = 0.0;  // 0 = none
    core::Scalar pulse_damage = 0.0;
    components::DamageType pulse_type = components::DamageType::Magical;

    // Restoration, every tick: fractions of max health / max mana per second. A restoring modifier ends early once both
    // pools are full (Dota's regeneration rune).
    core::Scalar health_regen_pct = 0.0;
    core::Scalar mana_regen_pct = 0.0;
    bool breaks_on_damage = false;  // ends when the unit is damaged, except by lane and neutral creeps
};

class ModifierCatalog {
public:
    void add(const ModifierDef& def) { defs_[def.id] = def; }
    [[nodiscard]] const ModifierDef* find(std::uint32_t id) const {
        const auto it = defs_.find(id);
        return it == defs_.end() ? nullptr : &it->second;
    }
    [[nodiscard]] std::size_t size() const noexcept { return defs_.size(); }
    // All definitions in id order (for hashing and serialization).
    [[nodiscard]] const std::map<std::uint32_t, ModifierDef>& all() const noexcept { return defs_; }

private:
    std::map<std::uint32_t, ModifierDef> defs_;  // ordered: deterministic iteration / hashing
};

// Ids of the built-in modifiers.
inline constexpr std::uint32_t kModPoison = 1;      // 20 magical damage per second for 8 s
inline constexpr std::uint32_t kModSlow = 2;        // -30 % move speed, 4 s
inline constexpr std::uint32_t kModStun = 3;        // stunned, 2 s (strong dispel only)
inline constexpr std::uint32_t kModRoot = 4;        // rooted, 3 s
inline constexpr std::uint32_t kModSilence = 5;     // silenced, 4 s
inline constexpr std::uint32_t kModDisarm = 6;      // disarmed, 4 s
inline constexpr std::uint32_t kModArmorBreak = 7;  // -1 armor per stack, up to 5 stacks, 10 s
inline constexpr std::uint32_t kModHaste = 8;       // buff: +25 % move speed, +30 % attack speed, 6 s
inline constexpr std::uint32_t kModFrenzy = 9;      // buff per stack (up to 3): +25 % attack speed, +8 damage, +8 % move speed
inline constexpr std::uint32_t kModArcaneWard = 10; // buff: +6 armor, +30 % magic resistance, 4 s (the Arcanist's ward)
// The power runes' buffs (runes.hpp, docs/runes.md).
inline constexpr std::uint32_t kModRuneHaste = 11;         // +80 % move speed, 22 s
inline constexpr std::uint32_t kModRuneDoubleDamage = 12;  // +100 % base attack damage, 45 s
inline constexpr std::uint32_t kModRuneRegeneration = 13;  // 6 % health and mana per second, 30 s, broken by damage
inline constexpr std::uint32_t kModRuneArcane = 14;        // -30 % mana costs and cooldowns, 50 s

[[nodiscard]] const ModifierCatalog& builtin_catalog();

struct ModifierApplication {
    core::ecs::Entity target{};
    core::ecs::Entity source{};     // may be invalid (the environment)
    std::uint32_t def = 0;
    core::Scalar duration_seconds = 0.0;  // 0 = the def's default
};

// Applies a modifier according to its stacking rule. Returns the (new or existing) modifier entity, or an invalid
// Entity if the target is gone / has no Health or the def is unknown.
core::ecs::Entity apply_modifier(core::ecs::World& world, const ModifierCatalog& catalog,
                                 const ModifierApplication& application, core::Scalar tick_duration_seconds);

// Removes the harmful modifiers `level` can dispel from `target` (strength Basic: Basic ones; Strong: Basic and
// Strong ones). Returns how many were removed.
std::size_t dispel_debuffs(core::ecs::World& world, const ModifierCatalog& catalog, core::ecs::Entity target,
                           DispelLevel level);

// Removes every modifier on `target` (buffs and debuffs alike: a hero's death purges them). Returns how many.
std::size_t remove_modifiers(core::ecs::World& world, core::ecs::Entity target);

namespace systems {
// Once per tick, after commands: removes modifiers whose target is gone, runs periodic effects (through
// apply_damage) and restoration, counts down and removes expired ones. Modifiers are processed in entity order.
void modifier_system(core::ecs::World& world, const ModifierCatalog& catalog, core::Scalar tick_duration_seconds);
}  // namespace systems

}  // namespace thalassa::sim
