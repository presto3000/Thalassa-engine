#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/events.hpp"

// Dota 2 map buildings (docs/dota_map.md).
//
// A building is a unit made from a UnitDef with a footprint (UnitDef::footprint_half_x > 0): it has Health, Team,
// stats and possibly an attack like any unit, plus an Obstacle (it blocks paths; attacks reach its outline) and a
// components::Building. It never moves (move and attack orders for it are ignored) and abilities never affect it
// (Dota: spells do not hit buildings), so only attacks bring it down.
//
// Protection (Dota's tower tiers): a building with protectors (Command::ProtectBuilding) is invulnerable while they
// stand: it takes no damage, attack orders on it are refused and nobody acquires it as a target. A tier-2 tower is
// protected by the tier-1 tower of its lane, the tier-4 towers by all tier-3 towers (kWhileAllAlive: vulnerable once
// any falls), the ancient by both tier-4 towers. A fountain (kUnitFlagFountain, fountain.hpp) is always invulnerable.
//
// The match: when a building flagged kUnitFlagAncient dies, the match is decided (components::MatchResult on its own
// entity, a MatchEnded event): its team loses, the one team that still has an ancient wins. The simulation keeps
// running afterwards; what a host does with a decided match (end it, show the result) is its choice.
namespace thalassa::sim {

// Anything with a footprint and health: map buildings and obstacles spawned with health (legacy towers, player
// buildings). Trees have no health and are never "buildings".
[[nodiscard]] inline bool is_building(const core::ecs::World& world, core::ecs::Entity e) {
    return world.has<components::Obstacle>(e) && world.has<components::Health>(e);
}

// Whether `e` is protected right now (see the file comment). False for anything without a Building component.
[[nodiscard]] bool is_invulnerable(const core::ecs::World& world, core::ecs::Entity e);

// Adds `protector` to `building`'s protectors and sets the rule for all of them. Refused (false, nothing changes)
// unless `building` is a living map building, `protector` a living entity with Health other than it, the rule known
// and a protector slot free. Adding a protector already listed only updates the rule.
bool protect_building(core::ecs::World& world, core::ecs::Entity building, core::ecs::Entity protector,
                      std::uint32_t rule);

// The decided match, if any.
[[nodiscard]] std::optional<components::MatchResult> match_result(const core::ecs::World& world);

namespace systems {
// Right after death_system: `fallen_ancient_teams` are the teams whose ancient died this tick (in death order). The
// first decides the match (once): MatchResult + MatchEnded event. `tick` = SimWorld::ticks_simulated before the tick.
void match_system(core::ecs::World& world, const std::vector<std::int32_t>& fallen_ancient_teams, std::uint64_t tick,
                  EventBuffer* events);
}  // namespace systems

}  // namespace thalassa::sim
