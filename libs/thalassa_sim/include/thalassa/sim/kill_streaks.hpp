#pragma once

#include <cstdint>
#include <vector>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/events.hpp"
#include "thalassa/sim/kills.hpp"

// Kill streaks (Dota 2 rules; docs/kill_streaks.md): the numbers behind the announcer ("FIRST BLOOD", "DOUBLE KILL",
// "KILLING SPREE" ... "RAMPAGE", a streak "SHUT DOWN"). Kept per player in components::Wallet, so they are match state:
// snapshots, replays and every network client see the same streaks.
//
//   - A hero kill counts when an enemy player (one with a wallet) lands the last hit on a hero: the same rule as the
//     scoreboard's Wallet::hero_kills. Denies, creeps, towers and neutrals score nothing.
//   - Kill streak: the killer player's hero kills since its hero last died (Wallet::kill_streak).
//   - Multi-kill: a kill within EconomyRules::multi_kill_window_seconds of the player's previous one (Dota: 18 s)
//     continues the chain (Wallet::multi_kill: 2 = double kill ...); a later one starts a new chain at 1. Several kills
//     in one tick chain up in death order.
//   - A hero's death (any credited death: heroes, creeps, towers, neutrals, a deny) ends its player's streak and chain.
//     Deaths nobody is credited for are not reported by death_system and end nothing (they also count no death on the
//     scoreboard).
//   - First blood: the match's first hero kill (no wallet has a hero kill yet).
//
// Events per kill, after its UnitDied: FirstBlood (if it is), HeroKilled (streak and multi-kill count), StreakEnded
// (if the victim was on a streak). Which numbers earn which announcement is the presentation's choice (names only; no
// gold depends on streaks yet).
//
// Order in SimWorld::tick: kill_streak_system after death_system / respawn_system and before bounty_system, which
// counts the scoreboard's hero kills (first blood reads them as they were before this tick).
namespace thalassa::sim {

class GameData;

namespace systems {
// `tick` = the tick being simulated (the one the events are stamped with).
void kill_streak_system(core::ecs::World& world, const GameData& data, const std::vector<Kill>& kills,
                        std::uint64_t tick, core::Scalar tick_duration_seconds, EventBuffer* events = nullptr);
}  // namespace systems

}  // namespace thalassa::sim
