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
};

class GameData {
public:
    // Null if invalid: an id is 0 or repeated, a value is negative / not finite, an enum is out of range.
    [[nodiscard]] static std::shared_ptr<const GameData> create(std::vector<UnitDef> units, ModifierCatalog modifiers);

    // The built-in content: the built-in modifiers (poison, slow, ...) and the arena units below.
    [[nodiscard]] static const std::shared_ptr<const GameData>& builtin();

    [[nodiscard]] const UnitDef* unit(std::uint32_t id) const noexcept {
        const auto it = units_.find(id);
        return it == units_.end() ? nullptr : &it->second;
    }
    [[nodiscard]] const std::map<std::uint32_t, UnitDef>& units() const noexcept { return units_; }
    [[nodiscard]] const ModifierCatalog& modifiers() const noexcept { return modifiers_; }
    [[nodiscard]] std::uint64_t hash() const noexcept { return hash_; }

    [[nodiscard]] std::vector<std::byte> serialize() const;
    [[nodiscard]] static std::shared_ptr<const GameData> deserialize(std::span<const std::byte> bytes);

private:
    std::map<std::uint32_t, UnitDef> units_;  // ordered: deterministic iteration / hashing
    ModifierCatalog modifiers_;
    std::uint64_t hash_ = 0;
};

// Ids of the built-in arena units.
inline constexpr std::uint32_t kUnitFootman = 101;  // melee, 140 HP
inline constexpr std::uint32_t kUnitArcher = 102;   // ranged, 90 HP
inline constexpr std::uint32_t kUnitScout = 103;    // legacy instant shooter, 100 HP

}  // namespace thalassa::sim
