#pragma once

#include <cstdint>
#include <vector>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"

// Read-only views of a player's state for HUDs and scoreboards (economy step E4).
//
// Everything here is computed from the world on demand and is NOT state: it never feeds back into the simulation.
// Clients run the same deterministic world as the server, so a client can build these from its own predicted
// world (instant feedback for the local player) or its confirmed world (exactly what the server has finalized).
// Note for competitive play: in lockstep every client holds the full world, so enemy gold/XP is technically
// readable; a fog-of-war / interest-management layer would be needed to hide it.
namespace thalassa::sim {

struct AbilityStatus {
    std::uint32_t ability_id = 0;  // 0 = empty slot
    std::uint32_t level = 0;       // learned level (0 = not learned)
    std::uint32_t max_level = 0;
    core::Scalar cooldown_remaining_seconds = 0.0;
    core::Scalar mana_cost = 0.0;  // at the learned level (level 1 numbers when not learned)
    bool learnable = false;        // a skill point could be spent on it right now
    bool castable = false;         // learned, off cooldown, enough mana, not stunned / silenced
};

struct PlayerStatus {
    core::PlayerId player{};
    std::int32_t team = -1;
    bool has_wallet = false;
    std::int32_t gold = 0;
    std::uint32_t gold_earned = 0;
    // Scoreboard counters (from the wallet, see components::Wallet).
    std::uint32_t hero_kills = 0;
    std::uint32_t deaths = 0;
    std::uint32_t last_hits = 0;
    std::uint32_t denies = 0;
    core::ecs::Entity hero{};  // the player's hero entity (invalid if none / dead)
    std::int32_t level = 0;
    std::int32_t xp = 0;
    std::int32_t xp_level_start = 0;  // total XP at which the current level began
    std::int32_t xp_next_level = 0;   // total XP needed for the next level (0 at max level)
    std::int32_t skill_points = 0;
    core::Scalar health = 0.0;
    core::Scalar max_health = 0.0;
    core::Scalar mana = 0.0;
    core::Scalar max_mana = 0.0;
    AbilityStatus abilities[components::kMaxAbilitySlots];
};

// The first hero (an entity with Experience) owned by `player`; invalid if none.
[[nodiscard]] core::ecs::Entity hero_of(const core::ecs::World& world, core::PlayerId player);

// Would learn_ability() succeed for `slot` right now? (Same rules, no side effects.)
[[nodiscard]] bool can_learn_ability(const core::ecs::World& world, const GameData& data, core::ecs::Entity hero,
                                     std::uint32_t slot);

// One player's status. A player without a wallet or hero gets the default (zeros) with `player` set.
[[nodiscard]] PlayerStatus player_status(const core::ecs::World& world, const GameData& data, core::PlayerId player,
                                         core::Scalar tick_duration_seconds);

// Every wallet owner, ordered by player id: a scoreboard. `hero` is invalid for a player whose hero died (no respawn yet).
[[nodiscard]] std::vector<PlayerStatus> all_player_status(const core::ecs::World& world, const GameData& data,
                                                          core::Scalar tick_duration_seconds);

}  // namespace thalassa::sim
