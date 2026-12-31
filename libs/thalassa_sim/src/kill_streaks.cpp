#include "thalassa/sim/kill_streaks.hpp"

#include "thalassa/sim/components.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/ticks.hpp"

namespace thalassa::sim::systems {

using core::ecs::Entity;
using core::ecs::World;

void kill_streak_system(World& world, const GameData& data, const std::vector<Kill>& kills, std::uint64_t tick,
                        core::Scalar tick_duration_seconds, EventBuffer* events) {
    if (kills.empty()) return;
    const std::uint64_t window = seconds_to_ticks(data.economy().multi_kill_window_seconds, tick_duration_seconds);
    bool first_blood_taken = false;
    world.each<components::Wallet>([&](Entity, const components::Wallet& w) { first_blood_taken |= w.hero_kills > 0; });

    const auto emit = [events](SimEvent::Type type, const Kill& k, core::Scalar value, core::Scalar value2) {
        if (events != nullptr) events->emit(SimEvent{type, 0, k.killer, k.victim, Entity{}, k.position, value, value2});
    };
    for (const Kill& k : kills) {
        if (k.victim_kind != static_cast<std::uint32_t>(components::UnitKind::Hero)) continue;

        // The victim's player loses its streak and chain, whoever killed it.
        std::uint32_t ended = 0;
        if (k.victim_player.is_valid()) {
            const Entity vw = find_wallet(world, k.victim_player);
            if (vw.is_valid()) {
                components::Wallet& victim = world.get<components::Wallet>(vw);
                ended = victim.kill_streak;
                victim.kill_streak = 0;
                victim.multi_kill = 0;
            }
        }

        // The killer's player scores (the scoreboard's hero kill rule, bounty_system).
        const Entity kw = !k.denied && k.killer_team >= 0 && k.killer_player.is_valid()
                              ? find_wallet(world, k.killer_player)
                              : Entity{};
        if (kw.is_valid()) {
            components::Wallet& killer = world.get<components::Wallet>(kw);
            const bool chained = killer.multi_kill > 0 && tick - killer.last_hero_kill_tick <= window;
            killer.multi_kill = chained ? killer.multi_kill + 1 : 1;
            killer.last_hero_kill_tick = tick;
            ++killer.kill_streak;
            if (!first_blood_taken) {
                first_blood_taken = true;
                emit(SimEvent::Type::FirstBlood, k, 0.0, 0.0);
            }
            emit(SimEvent::Type::HeroKilled, k, static_cast<core::Scalar>(killer.kill_streak),
                 static_cast<core::Scalar>(killer.multi_kill));
        }
        if (ended > 0) emit(SimEvent::Type::StreakEnded, k, static_cast<core::Scalar>(ended), 0.0);
    }
}

}  // namespace thalassa::sim::systems
