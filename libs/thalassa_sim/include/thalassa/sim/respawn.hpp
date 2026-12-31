#pragma once

#include <cstdint>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/events.hpp"

namespace thalassa::sim {

class GameData;
struct EconomyRules;

// Hero death and respawn (docs/respawn.md; Dota 2 rules). Every unit made from a Hero UnitDef carries
// components::HeroRespawn. death_system reports a dying hero like any unit (UnitDied, a Kill: bounty, XP, scoreboard)
// but does not remove it; respawn_system then, in the same tick:
//   - takes it off the map: Position, movement, orders (Chase, AttackMove, Destination, Path), a cast point or leap in
//     progress and every modifier on it end; a swing in progress is dropped. Without a Position nothing sees, targets,
//     hits or follows it, it lights no vision, gets no shared XP and refuses move orders, casts and shopping. Its
//     health stays 0. Cooldowns keep counting (Dota). HeroDied event with the respawn time, the killer and a deny flag;
//   - counts down EconomyRules::respawn_seconds of the level it died at (Dota's table: 6 s at level 1 ... 100 s from
//     level 25), then puts it back at HeroRespawn::home (where it was spawned: its fountain) with full health and mana
//     and no last attacker (HeroRespawned event). Same entity, level, abilities, items and cheats.
//
// Buyback (Command::BuyBack; Dota 2): a dead hero's player pays buyback_cost and the hero comes back that tick, the same
// way as after the countdown. HeroRespawn::buyback_cooldown_ticks then keeps it from buying back again for
// EconomyRules::buyback_cooldown_seconds (it counts down dead or alive). A refusal changes nothing (BuybackFailed event).
//
// Couriers (components::Courier, courier.hpp) die and respawn the same way, with their own time
// (EconomyRules::courier_respawn_seconds), their items kept, CourierDied / CourierRespawned events, and come back idle.
//
// Order in SimWorld::tick: respawn_system right after death_system (before the match result, bounties and XP).

// Seconds a hero of `level` stays dead: the table's entry for the level (levels past its end use the last entry).
[[nodiscard]] core::Scalar respawn_seconds(const EconomyRules& rules, std::int32_t level);

// A hero that is dead and waiting to respawn (off the map).
[[nodiscard]] bool is_dead_hero(const core::ecs::World& world, core::ecs::Entity entity);

// A unit that died and waits off the map to respawn: a dead hero or a dead courier (death_system leaves it alone).
[[nodiscard]] bool is_awaiting_respawn(const core::ecs::World& world, core::ecs::Entity entity);

// Seconds until `entity` (a dead hero or courier) respawns; 0 for anything else.
[[nodiscard]] core::Scalar respawn_seconds_left(const core::ecs::World& world, core::ecs::Entity entity,
                                                core::Scalar tick_duration_seconds);

enum class BuybackResult : std::uint32_t {
    Ok = 0,
    NotDead,        // not a hero waiting to respawn
    OnCooldown,
    NotEnoughGold,  // also a hero whose player has no wallet
};

// Gold `hero` pays to buy back now: buyback_base_cost + net_worth / buyback_net_worth_divisor (items.hpp net_worth).
[[nodiscard]] std::int32_t buyback_cost(const core::ecs::World& world, const GameData& data, core::ecs::Entity hero);

// Seconds until `hero` may buy back again (0 = now, or not a hero).
[[nodiscard]] core::Scalar buyback_cooldown_left(const core::ecs::World& world, core::ecs::Entity hero,
                                                 core::Scalar tick_duration_seconds);

// Would buy_back succeed right now? (Same rules, no side effects.)
[[nodiscard]] BuybackResult can_buy_back(const core::ecs::World& world, const GameData& data, core::ecs::Entity hero);

// Command::BuyBack (see the file comment): HeroRespawned and HeroBoughtBack, or BuybackFailed.
BuybackResult buy_back(core::ecs::World& world, const GameData& data, core::Scalar tick_duration_seconds,
                       EventBuffer* events, core::ecs::Entity hero);

namespace systems {
void respawn_system(core::ecs::World& world, const GameData& data, core::Scalar tick_duration_seconds,
                    EventBuffer* events = nullptr);
}  // namespace systems

}  // namespace thalassa::sim
