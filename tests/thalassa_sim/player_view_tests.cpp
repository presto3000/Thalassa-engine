#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/sim_world.hpp"

using namespace thalassa;
using core::PlayerId;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::SimWorld;
namespace comp = sim::components;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

struct Match {
    Match() : world(1) {}
    SimWorld world;
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    Entity spawn(std::uint32_t def, Vec3 p, int team, std::uint32_t player) {
        const sim::CommandContext ctx = world.command_context();
        return sim::apply_commands(world.world(), {Command::spawn_from_def(def, p, PlayerId{player}, team)}, &ctx).at(0);
    }
    void kill(Entity killer, Entity victim) {
        (void)sim::apply_damage(world.world(), sim::make_damage(world.world(), killer, victim, 1.0e6, comp::DamageType::Pure));
        tick();
    }
    sim::PlayerStatus view(std::uint32_t p) {
        return sim::player_status(world.world(), *world.game_data(), PlayerId{p}, 1.0 / 60.0);
    }
};

}  // namespace

TEST_CASE("view: a player without a hero has no view", "[view]") {
    Match m;
    CHECK_FALSE(m.view(5).hero.is_valid());
    CHECK_FALSE(m.view(5).has_wallet);
    (void)m.spawn(sim::kUnitMeleeCreep, at(0, 0), 0, 5);
    CHECK_FALSE(m.view(5).hero.is_valid());
    CHECK_FALSE(m.view(5).has_wallet);
}

TEST_CASE("view: hero state, XP bar and ability slots", "[view]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitArcher, at(0, 0), 0, 1);
    auto v = m.view(1);
    REQUIRE(v.hero.is_valid());
    CHECK(v.hero == hero);
    CHECK(v.gold == 600);
    CHECK(v.level == 1);
    CHECK(v.xp == 0);
    CHECK(v.xp_level_start == 0);
    CHECK(v.xp_next_level == 240);
    CHECK(v.skill_points == 1);
    CHECK(v.max_health == 90.0);
    CHECK(v.mana == 150.0);
    CHECK(v.abilities[0].ability_id == sim::kAbilityFireBolt);
    CHECK(v.abilities[0].level == 0);
    CHECK_FALSE(v.abilities[0].castable);
    CHECK(v.abilities[0].learnable);
    CHECK_FALSE(v.abilities[3].learnable);  // the ultimate needs hero level 6
    CHECK(v.abilities[3].ability_id == sim::kAbilityMeteor);

    REQUIRE(sim::learn_ability(m.world.world(), *m.world.game_data(), nullptr, hero, 0) == sim::LearnResult::Ok);
    v = m.view(1);
    CHECK(v.skill_points == 0);
    CHECK(v.abilities[0].level == 1);
    CHECK(v.abilities[0].castable);
    CHECK_FALSE(v.abilities[1].learnable);  // no skill point left

    // Casting starts the cooldown and spends mana.
    const Entity foe = m.spawn(sim::kUnitFootman, at(8, 0), 1, 2);
    m.tick({Command::cast_ability(hero, 0, foe)});
    v = m.view(1);
    CHECK_FALSE(v.abilities[0].castable);
    CHECK(v.abilities[0].cooldown_remaining_seconds > 3.9);
    CHECK(v.mana < 150.0 - 24.0);

    // XP bar: 300 XP = level 2 (240) and 60 into the next stretch.
    (void)sim::grant_xp(m.world.world(), *m.world.game_data(), hero, 300, nullptr);
    v = m.view(1);
    CHECK(v.level == 2);
    CHECK(v.xp_level_start == 240);
    CHECK(v.xp_next_level == 640);
    CHECK(v.xp == 300);
}

TEST_CASE("view: silence makes spells not ready", "[view]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitArcher, at(0, 0), 0, 1);
    REQUIRE(sim::learn_ability(m.world.world(), *m.world.game_data(), nullptr, hero, 0) == sim::LearnResult::Ok);
    CHECK(m.view(1).abilities[0].castable);
    m.tick({Command::apply_modifier(hero, sim::kModSilence)});
    CHECK_FALSE(m.view(1).abilities[0].castable);
}

TEST_CASE("view: scoreboard counts kills, deaths, last hits and denies; ordered by player", "[view][scoreboard]") {
    Match m;
    const Entity b = m.spawn(sim::kUnitArcher, at(50, 0), 1, 2);   // spawned first on purpose: order is by player id
    const Entity a = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    const Entity buddy = m.spawn(sim::kUnitFootman, at(1, 1), 0, 3);

    m.kill(a, m.spawn(sim::kUnitMeleeCreep, at(5, 0), 1, 9));   // last hit
    m.kill(a, m.spawn(sim::kUnitRangedCreep, at(5, 0), 1, 9));  // last hit
    m.kill(a, m.spawn(sim::kUnitMeleeCreep, at(5, 0), 0, 9));   // deny
    m.kill(a, b);                                                // hero kill; b dies
    m.kill(buddy, a);                                            // a is denied by... buddy kills own teammate: deny, a dies

    const auto board = sim::all_player_status(m.world.world(), *m.world.game_data(), 1.0 / 60.0);
    REQUIRE(board.size() == 3);
    CHECK(board[0].player.value() == 1);
    CHECK(board[1].player.value() == 2);
    CHECK(board[2].player.value() == 3);
    CHECK(board[0].last_hits == 2);
    CHECK(board[0].denies == 1);
    CHECK(board[0].hero_kills == 1);
    CHECK(board[0].deaths == 1);
    CHECK(board[1].deaths == 1);
    CHECK(board[2].denies == 1);
    CHECK_FALSE(board[0].hero.is_valid());  // dead heroes are removed (respawn comes later)
    CHECK(board[0].gold_earned > 0);
}
