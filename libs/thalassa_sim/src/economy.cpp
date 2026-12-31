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
        // Scoreboard counters first: they do not depend on there being a bounty.
        const bool hero_victim = k.victim_kind == static_cast<std::uint32_t>(components::UnitKind::Hero);
        const bool courier_victim = k.victim_kind == static_cast<std::uint32_t>(components::UnitKind::Courier);
        if (hero_victim && k.victim_player.is_valid()) {
            const Entity vw = find_wallet(world, k.victim_player);
            if (vw.is_valid()) ++world.get<components::Wallet>(vw).deaths;
        }
        if (k.killer_team >= 0 && k.killer_player.is_valid()) {
            const Entity kw = find_wallet(world, k.killer_player);
            if (kw.is_valid()) {
                components::Wallet& w = world.get<components::Wallet>(kw);
                if (k.denied) ++w.denies;
                else if (hero_victim) ++w.hero_kills;
                else if (!courier_victim) ++w.last_hits;  // a courier kill is no last hit (Dota)
            }
        }
        if (k.denied || k.victim_def == 0 || k.killer_team < 0 || k.killer_team == k.victim_team) continue;
        const UnitDef* def = data.unit(k.victim_def);
        if (def == nullptr) continue;

        // Last hit: only a wallet owner (a hero's player) can earn it.
        if (def->bounty_max > 0 && find_wallet(world, k.killer_player).is_valid()) {
            const auto span = static_cast<std::uint32_t>(def->bounty_max - def->bounty_min);
            const std::int32_t gold = def->bounty_min + static_cast<std::int32_t>(rng.next_range(0, span)) +
                                      def->bounty_per_level * k.victim_level;
            grant_gold(world, k.killer_player, gold);
            if (events != nullptr) {
                events->emit(SimEvent{SimEvent::Type::GoldEarned, 0, k.killer, core::ecs::Entity{}, core::ecs::Entity{},
                                      k.position, static_cast<core::Scalar>(gold),
                                      static_cast<core::Scalar>(k.killer_player.value())});
            }
        }
        // Team share (buildings, couriers): every wallet on the killer's team, in entity order.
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

void experience_system(World& world, const GameData& data, const std::vector<Kill>& kills, EventBuffer* events) {
    const EconomyRules& rules = data.economy();
    for (const Kill& k : kills) {
        // A neutral victim (kNeutralTeam) is no hero's ally: every hero in range qualifies below.
        if (k.victim_def == 0) continue;
        const UnitDef* def = data.unit(k.victim_def);
        if (def == nullptr) continue;
        const bool hero_victim = k.victim_kind == static_cast<std::uint32_t>(components::UnitKind::Hero);

        auto total = static_cast<std::int64_t>(def->xp_bounty);
        if (hero_victim) total += static_cast<std::int64_t>(std::floor(rules.hero_xp_victim_factor * k.victim_xp));
        if (k.denied) total = hero_victim ? 0 : total / 2;
        if (total <= 0) continue;

        // Recipients, in entity order: living enemy heroes in range, plus the killer's hero wherever it is.
        std::vector<Entity> heroes;
        world.each<components::Experience>([&](Entity e, const components::Experience&) {
            if (!world.has<components::Team>(e) || !world.has<components::Position>(e) || !world.has<components::Health>(e)) return;
            if (world.get<components::Team>(e).id == k.victim_team || world.get<components::Health>(e).current <= 0.0) return;
            const bool is_killer = e == k.killer;
            const core::math::Vec3 d = world.get<components::Position>(e).value - k.position;
            if (is_killer || d.length_sq() <= rules.xp_share_radius * rules.xp_share_radius) heroes.push_back(e);
        });
        if (heroes.empty()) continue;  // nobody close: the XP is lost
        const auto share = static_cast<std::int32_t>(total / static_cast<std::int64_t>(heroes.size()));
        for (const Entity h : heroes) {
            (void)grant_xp(world, data, h, share, events);
        }
    }
}

}  // namespace systems

std::int32_t grant_xp(World& world, const GameData& data, Entity hero, std::int32_t amount, EventBuffer* events) {
    if (amount <= 0 || !world.is_alive(hero) || !world.has<components::Experience>(hero)) return 0;
    components::Experience& xp = world.get<components::Experience>(hero);
    const auto& table = data.economy().level_xp;
    const auto max_level = static_cast<std::int32_t>(table.size()) + 1;
    if (xp.level >= max_level) return 0;
    xp.xp += amount;
    if (events != nullptr) {
        events->emit(SimEvent{SimEvent::Type::XpGained, 0, Entity{}, hero, Entity{},
                              world.has<components::Position>(hero) ? world.get<components::Position>(hero).value
                                                                      : core::math::Vec3{0.0, 0.0, 0.0},
                              static_cast<core::Scalar>(amount), 0.0});
    }

    const UnitDef* def = world.has<components::UnitInfo>(hero) ? data.unit(world.get<components::UnitInfo>(hero).def_id) : nullptr;
    std::int32_t gained = 0;
    while (xp.level < max_level && xp.xp >= table[static_cast<std::size_t>(xp.level - 1)]) {
        ++xp.level;
        ++xp.skill_points;
        ++gained;
        if (def != nullptr) {
            if (world.has<components::Health>(hero)) {
                components::Health& h = world.get<components::Health>(hero);
                h.max += def->health_per_level;
                h.current += def->health_per_level;
            }
            if (world.has<components::Mana>(hero)) {
                components::Mana& m = world.get<components::Mana>(hero);
                m.max += def->mana_per_level;
                m.current += def->mana_per_level;
            }
            if (world.has<components::CombatStats>(hero)) world.get<components::CombatStats>(hero).attack_damage += def->damage_per_level;
            if (def->armor_per_level != 0.0) {
                if (!world.has<components::Defense>(hero)) world.emplace<components::Defense>(hero, components::Defense{});
                world.get<components::Defense>(hero).armor += def->armor_per_level;
            }
        }
        if (events != nullptr) {
            events->emit(SimEvent{SimEvent::Type::LevelUp, 0, Entity{}, hero, Entity{}, core::math::Vec3{0.0, 0.0, 0.0},
                                  static_cast<core::Scalar>(xp.level), 0.0});
        }
    }
    return gained;
}

}  // namespace thalassa::sim
