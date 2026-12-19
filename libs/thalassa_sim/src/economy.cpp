#include "thalassa/sim/economy.hpp"

#include <cmath>

namespace thalassa::sim {

using core::ecs::Entity;
using core::ecs::World;

Entity find_wallet(const World& world, core::PlayerId player) {
    Entity found{};
    world.each<components::Wallet>([&](Entity e, const components::Wallet& w) {
        if (!found.is_valid() && w.player == player.value()) found = e;
    });
    return found;
}

Entity ensure_wallet(World& world, core::PlayerId player, std::int32_t team, std::int32_t start_gold) {
    const Entity existing = find_wallet(world, player);
    if (existing.is_valid()) return existing;
    const Entity e = world.create_entity();
    components::Wallet w;
    w.player = player.value();
    w.team = team;
    w.gold = start_gold;
    world.emplace<components::Wallet>(e, w);
    return e;
}

std::int32_t gold_of(const World& world, core::PlayerId player) {
    const Entity e = find_wallet(world, player);
    return e.is_valid() ? world.get<components::Wallet>(e).gold : 0;
}

bool spend_gold(World& world, core::PlayerId player, std::int32_t amount) {
    if (amount <= 0) return false;
    const Entity e = find_wallet(world, player);
    if (!e.is_valid()) return false;
    components::Wallet& w = world.get<components::Wallet>(e);
    if (w.gold < amount) return false;
    w.gold -= amount;
    return true;
}

void grant_gold(World& world, core::PlayerId player, std::int32_t amount) {
    if (amount <= 0) return;
    const Entity e = find_wallet(world, player);
    if (!e.is_valid()) return;
    components::Wallet& w = world.get<components::Wallet>(e);
    w.gold += amount;
    w.earned += static_cast<std::uint32_t>(amount);
}

namespace systems {

void income_system(World& world, const GameData& data, std::uint64_t tick, core::Scalar dt) {
    const EconomyRules& rules = data.economy();
    const auto interval = static_cast<std::uint64_t>(std::llround(rules.income_interval_seconds / dt));
    if (interval == 0 || tick == 0 || tick % interval != 0 || rules.income_gold <= 0) return;
    world.each<components::Wallet>([&](Entity, components::Wallet& w) {
        w.gold += rules.income_gold;
        w.earned += static_cast<std::uint32_t>(rules.income_gold);
    });
}

void bounty_system(World& world, const GameData& data, core::Rng& rng, const std::vector<Kill>& kills,
                   EventBuffer* events) {
    for (const Kill& k : kills) {
        if (k.denied || k.victim_def == 0 || k.killer_team < 0 || k.killer_team == k.victim_team) continue;
        const UnitDef* def = data.unit(k.victim_def);
        if (def == nullptr) continue;

        // Last hit: only a wallet owner (a hero's player) can earn it.
        if (def->bounty_max > 0 && find_wallet(world, k.killer_player).is_valid()) {
            const auto span = static_cast<std::uint32_t>(def->bounty_max - def->bounty_min);
            const std::int32_t gold = def->bounty_min + static_cast<std::int32_t>(rng.next_range(0, span));
            grant_gold(world, k.killer_player, gold);
            if (events != nullptr) {
                events->emit(SimEvent{SimEvent::Type::GoldEarned, 0, k.killer, core::ecs::Entity{}, core::ecs::Entity{},
                                      k.position, static_cast<core::Scalar>(gold),
                                      static_cast<core::Scalar>(k.killer_player.value())});
            }
        }
        // Team share (buildings): every wallet on the killer's team, in entity order.
        if (def->team_bounty > 0) {
            std::vector<std::uint32_t> players;
            world.each<components::Wallet>([&](Entity, const components::Wallet& w) {
                if (w.team == k.killer_team) players.push_back(w.player);
            });
            for (const std::uint32_t p : players) {
                grant_gold(world, core::PlayerId{p}, def->team_bounty);
                if (events != nullptr) {
                    events->emit(SimEvent{SimEvent::Type::GoldEarned, 0, core::ecs::Entity{}, core::ecs::Entity{},
                                          core::ecs::Entity{}, k.position, static_cast<core::Scalar>(def->team_bounty),
                                          static_cast<core::Scalar>(p)});
                }
            }
        }
    }
}

}  // namespace systems

}  // namespace thalassa::sim
