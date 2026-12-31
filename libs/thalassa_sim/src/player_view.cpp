#include "thalassa/sim/player_view.hpp"

#include <algorithm>

#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/stats.hpp"

namespace thalassa::sim {

using core::ecs::Entity;
using core::ecs::World;

Entity hero_of(const World& world, core::PlayerId player) {
    Entity found{};
    world.each<components::Experience>([&](Entity e, const components::Experience&) {
        if (found.is_valid()) return;
        if (world.has<components::Owner>(e) && world.get<components::Owner>(e).player == player) found = e;
    });
    return found;
}

bool can_learn_ability(const World& world, const GameData& data, Entity hero, std::uint32_t slot) {
    if (!world.is_alive(hero) || !world.has<components::Abilities>(hero) || !world.has<components::Experience>(hero)) {
        return false;
    }
    if (slot >= components::kMaxAbilitySlots) return false;
    const components::Abilities& slots = world.get<components::Abilities>(hero);
    const components::Experience& xp = world.get<components::Experience>(hero);
    const AbilityDef* def = slots.id[slot] != 0 ? data.ability(slots.id[slot]) : nullptr;
    if (def == nullptr || slots.level[slot] >= def->max_level || xp.skill_points <= 0) return false;
    const std::uint64_t needed = def->unlock_level + static_cast<std::uint64_t>(def->level_step) * slots.level[slot];
    return static_cast<std::uint64_t>(xp.level) >= needed;
}

PlayerStatus player_status(const World& world, const GameData& data, core::PlayerId player, core::Scalar dt) {
    PlayerStatus s;
    s.player = player;
    const Entity wallet = find_wallet(world, player);
    if (wallet.is_valid()) {
        const components::Wallet& w = world.get<components::Wallet>(wallet);
        s.has_wallet = true;
        s.team = w.team;
        s.gold = w.gold;
        s.gold_earned = w.earned;
        s.hero_kills = w.hero_kills;
        s.deaths = w.deaths;
        s.last_hits = w.last_hits;
        s.denies = w.denies;
    }

    const Entity hero = hero_of(world, player);
    if (!hero.is_valid()) return s;
    s.hero = hero;
    if (world.has<components::Team>(hero)) s.team = world.get<components::Team>(hero).id;
    if (world.has<components::Health>(hero)) {
        s.health = world.get<components::Health>(hero).current;
        s.max_health = world.get<components::Health>(hero).max;
    }
    if (world.has<components::Mana>(hero)) {
        s.mana = world.get<components::Mana>(hero).current;
        s.max_mana = world.get<components::Mana>(hero).max;
    }

    const components::Experience& xp = world.get<components::Experience>(hero);
    const auto& table = data.economy().level_xp;
    s.level = xp.level;
    s.xp = xp.xp;
    s.skill_points = xp.skill_points;
    s.xp_level_start = xp.level >= 2 ? table[static_cast<std::size_t>(xp.level - 2)] : 0;
    s.xp_next_level = static_cast<std::size_t>(xp.level - 1) < table.size() ? table[static_cast<std::size_t>(xp.level - 1)] : 0;

    if (world.has<components::Abilities>(hero)) {
        const components::Abilities& slots = world.get<components::Abilities>(hero);
        const std::uint32_t disabled = get_stats(world, hero).state_flags & (kStateStunned | kStateSilenced);
        for (std::uint32_t i = 0; i < components::kMaxAbilitySlots; ++i) {
            AbilityStatus& a = s.abilities[i];
            a.ability_id = slots.id[i];
            const AbilityDef* def = a.ability_id != 0 ? data.ability(a.ability_id) : nullptr;
            if (def == nullptr) continue;
            a.level = slots.level[i];
            a.max_level = def->max_level;
            a.cooldown_remaining_seconds = static_cast<core::Scalar>(slots.cooldown_ticks[i]) * dt;
            a.mana_cost = ability_numbers(*def, a.level > 0 ? a.level : 1).mana_cost;
            a.learnable = can_learn_ability(world, data, hero, i);
            a.castable = a.level > 0 && slots.cooldown_ticks[i] == 0 && s.mana >= a.mana_cost && disabled == 0;
        }
    }
    return s;
}

std::vector<PlayerStatus> all_player_status(const World& world, const GameData& data, core::Scalar dt) {
    std::vector<core::PlayerId> players;
    world.each<components::Wallet>([&](Entity, const components::Wallet& w) { players.push_back(core::PlayerId{w.player}); });
    std::sort(players.begin(), players.end(),
              [](core::PlayerId a, core::PlayerId b) { return a.value() < b.value(); });
    std::vector<PlayerStatus> out;
    out.reserve(players.size());
    for (const core::PlayerId p : players) out.push_back(player_status(world, data, p, dt));
    return out;
}

}  // namespace thalassa::sim
