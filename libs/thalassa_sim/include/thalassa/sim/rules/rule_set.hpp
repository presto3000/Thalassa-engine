#pragma once

#include <cstdint>

// Which game a match plays (docs/rule_sets.md). The simulation core (world, movement, navigation, combat, status
// effects, abilities, fog of war, commands, snapshots and replays) is shared; a rule set adds the systems, commands
// and components of one game on top of it:
//   Moba - Dota 2 rules: heroes, items and shops, the courier, lane creeps and waves, neutral camps, bounties and
//          experience, respawn, kill streaks, the ancient deciding the match.
//   Rts  - StarCraft 2 style rules: player resources gathered by workers, production queues, timed construction,
//          supply, a team losing with its last building (thalassa/sim/rts/).
// The rule set is part of the GameData (GameData::rule_set), so it is hashed, embedded in replays and checked in the
// network handshake with the rest of the rules.
namespace thalassa::sim {

enum class RuleSet : std::uint32_t {
    Moba = 0,
    Rts = 1,
};
inline constexpr std::uint32_t kRuleSetCount = 2;

[[nodiscard]] constexpr bool valid_rule_set(std::uint32_t value) noexcept { return value < kRuleSetCount; }

[[nodiscard]] constexpr const char* to_string(RuleSet rule_set) noexcept {
    switch (rule_set) {
        case RuleSet::Moba: return "moba";
        case RuleSet::Rts: return "rts";
    }
    return "unknown";
}

}  // namespace thalassa::sim
