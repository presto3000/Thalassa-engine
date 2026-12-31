#pragma once

#include <cstdint>
#include <vector>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/random.hpp"
#include "thalassa/sim/events.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/kills.hpp"

// Gold (economy step E2, Dota 2 rules; numbers live in GameData: EconomyRules + UnitDef bounties).
//
//   - Every player with a hero has a Wallet (entity with components::Wallet), created with start gold (600) when the
//     player's first hero spawns.
//   - Passive income: income_gold every income_interval (1 gold / 0.67 s = 90 GPM) for every wallet.
//   - Bounty: when a unit made from a UnitDef dies to an ENEMY last hit, the killer's player gets a random whole
//     number in [bounty_min, bounty_max] and each player on the killer's team gets team_bounty (buildings, the
//     courier). A deny pays nothing. A courier kill counts as no last hit.
//     The random roll uses the match Rng in kill order, so it is deterministic and replays exactly.
//   - Nothing but a wallet owner can earn: kills by creeps / the environment pay no one.
//   - Hero gold bounty = bounty_min..max + bounty_per_level x victim level (Dota: 125 + 8 x level).
//
// Experience (E3): a dying unit's XP (UnitDef::xp_bounty; for a hero victim also hero_xp_victim_factor x its total
// XP) is split evenly (rounded down) among the living enemy heroes of the victim within xp_share_radius of the
// death, plus the killing hero (credited by the last hit, wherever it stands). A denied lane creep gives half,
// a denied hero nothing. If nobody qualifies the XP is lost. Levels come from the cumulative EconomyRules::level_xp.
// A neutral creep (components::kNeutralTeam) is everybody's enemy: the heroes of every team near it share its XP.
namespace thalassa::sim {

// The wallet entity of `player` (invalid if none).
[[nodiscard]] core::ecs::Entity find_wallet(const core::ecs::World& world, core::PlayerId player);
// Creates the wallet if the player has none. Returns it either way.
core::ecs::Entity ensure_wallet(core::ecs::World& world, core::PlayerId player, std::int32_t team,
                                std::int32_t start_gold);
// Current gold (0 for a player without a wallet).
[[nodiscard]] std::int32_t gold_of(const core::ecs::World& world, core::PlayerId player);
// Pays `amount` (> 0) if the player has it; false and no change otherwise. The gold sink for shops (later).
[[nodiscard]] bool spend_gold(core::ecs::World& world, core::PlayerId player, std::int32_t amount);
// Adds gold (and `earned`). No-op for a player without a wallet.
void grant_gold(core::ecs::World& world, core::PlayerId player, std::int32_t amount);

// Adds experience to a hero and applies every level-up it earns (growth to Health.max / CombatStats / Defense /
// Mana.max, +1 skill point per level, LevelUp event). Returns the number of levels gained. No-op (0) for a unit
// without Experience, at max level, or for amount <= 0.
std::int32_t grant_xp(core::ecs::World& world, const GameData& data, core::ecs::Entity hero, std::int32_t amount,
                      EventBuffer* events);

namespace systems {
// Shares the experience of this tick's kills (after bounty_system).
void experience_system(core::ecs::World& world, const GameData& data, const std::vector<Kill>& kills,
                       EventBuffer* events);
// Passive income, once per tick (`tick` = number of ticks completed once this one finishes).
void income_system(core::ecs::World& world, const GameData& data, std::uint64_t tick, core::Scalar tick_duration_seconds);
// Pays the bounties of this tick's kills.
void bounty_system(core::ecs::World& world, const GameData& data, core::Rng& rng, const std::vector<Kill>& kills,
                   EventBuffer* events);
}  // namespace systems

}  // namespace thalassa::sim
