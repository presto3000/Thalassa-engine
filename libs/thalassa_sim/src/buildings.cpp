#include "thalassa/sim/buildings.hpp"

#include "thalassa/sim/game_data.hpp"

namespace thalassa::sim {

using core::ecs::Entity;
using core::ecs::World;

bool is_invulnerable(const World& world, Entity e) {
    if (!world.has<components::Building>(e)) return false;
    const components::Building& b = world.get<components::Building>(e);
    if ((b.flags & kUnitFlagFountain) != 0) return true;
    if (b.protector_count == 0) return false;
    std::uint32_t standing = 0;
    for (std::uint32_t i = 0; i < b.protector_count; ++i) {
        if (world.is_alive(b.protectors[i])) ++standing;
    }
    return b.protection_rule == components::Building::kWhileAllAlive ? standing == b.protector_count : standing > 0;
}

bool protect_building(World& world, Entity building, Entity protector, std::uint32_t rule) {
    if (rule > components::Building::kWhileAllAlive) return false;
    if (!world.is_alive(building) || !world.has<components::Building>(building)) return false;
    if (!world.is_alive(protector) || protector == building || !world.has<components::Health>(protector)) return false;
    components::Building& b = world.get<components::Building>(building);
    bool listed = false;
    for (std::uint32_t i = 0; i < b.protector_count; ++i) listed = listed || b.protectors[i] == protector;
    if (!listed) {
        if (b.protector_count >= components::Building::kMaxProtectors) return false;
        b.protectors[b.protector_count++] = protector;
    }
    b.protection_rule = rule;
    return true;
}

std::optional<components::MatchResult> match_result(const World& world) {
    std::optional<components::MatchResult> out;
    world.each<components::MatchResult>([&](Entity, const components::MatchResult& r) {
        if (!out) out = r;
    });
    return out;
}

namespace systems {

void match_system(World& world, const std::vector<std::int32_t>& fallen_ancient_teams, std::uint64_t tick,
                  EventBuffer* events) {
    if (fallen_ancient_teams.empty() || match_result(world)) return;
    components::MatchResult result;
    result.loser_team = fallen_ancient_teams.front();
    result.decided_tick = tick;
    // The winner: the one team that still has a standing ancient (two teams in Dota). Several or none: no winner.
    std::int32_t winner = -1;
    bool several = false;
    world.each<components::Building>([&](Entity e, const components::Building& b) {
        if ((b.flags & kUnitFlagAncient) == 0 || !world.has<components::Team>(e)) return;
        const std::int32_t team = world.get<components::Team>(e).id;
        if (team == result.loser_team) return;
        if (winner >= 0 && team != winner) several = true;
        winner = team;
    });
    result.winner_team = several ? -1 : winner;
    const Entity e = world.create_entity();
    world.emplace<components::MatchResult>(e, result);
    if (events != nullptr) {
        SimEvent ev;
        ev.type = SimEvent::Type::MatchEnded;
        ev.value = static_cast<core::Scalar>(result.winner_team);
        ev.value2 = static_cast<core::Scalar>(result.loser_team);
        events->emit(ev);
    }
}

}  // namespace systems

}  // namespace thalassa::sim
