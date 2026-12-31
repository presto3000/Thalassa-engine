#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/modifiers.hpp"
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
    CHECK(board[0].hero == a);  // a dead hero keeps its entity while it waits to respawn (respawn.hpp)
    CHECK(board[0].hero_dead);
    CHECK(board[0].respawn_seconds > 0.0);
    CHECK_FALSE(board[2].hero_dead);
    CHECK(board[2].respawn_seconds == 0.0);
    CHECK(board[0].gold_earned > 0);
}

TEST_CASE("view: unit panel of a creep - pools and stats, no abilities, items or level", "[view][unit]") {
    Match m;
    const Entity creep = m.spawn(sim::kUnitMeleeCreep, at(0, 0), 1, 9);
    m.tick();
    const sim::UnitStatus u = sim::unit_status(m.world.world(), *m.world.game_data(), creep, 1.0 / 60.0);
    REQUIRE(u.valid);
    const sim::UnitDef* def = m.world.game_data()->unit(sim::kUnitMeleeCreep);
    REQUIRE(def != nullptr);
    CHECK(u.max_health == def->max_health);
    CHECK(u.health == u.max_health);
    CHECK(u.max_mana == 0.0);
    CHECK(u.attack_damage == def->attack_damage);
    CHECK(u.armor == def->armor);
    CHECK(u.move_speed == def->move_speed);
    CHECK(u.level == 0);
    CHECK_FALSE(u.has_abilities);
    CHECK_FALSE(u.has_inventory);

    m.kill(m.spawn(sim::kUnitFootman, at(5, 0), 0, 1), creep);
    CHECK_FALSE(sim::unit_status(m.world.world(), *m.world.game_data(), creep, 1.0 / 60.0).valid);
}

TEST_CASE("view: unit panel of a hero - aim, items, regeneration and speed; the player view agrees", "[view][unit]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    (void)m.world.submit(Command::spawn_shop(at(0, 0), sim::kShopAll, 7.0, -1));
    sim::grant_gold(m.world.world(), PlayerId{1}, 5000);
    REQUIRE(sim::learn_ability(m.world.world(), *m.world.game_data(), nullptr, hero, 0) == sim::LearnResult::Ok);
    m.tick({Command::buy_item(hero, sim::kItemStunRod), Command::buy_item(hero, sim::kItemRegenRing),
            Command::buy_item(hero, sim::kItemSwiftBoots)});
    m.tick();  // the stats pass sees the boots

    const sim::GameData& data = *m.world.game_data();
    const sim::UnitStatus u = sim::unit_status(m.world.world(), data, hero, 1.0 / 60.0);
    REQUIRE(u.valid);
    REQUIRE(u.has_abilities);
    REQUIRE(u.has_inventory);
    CHECK(u.level == 1);
    CHECK(u.abilities[0].ability_id == sim::kAbilitySavageRoar);
    CHECK(u.abilities[0].target == static_cast<std::uint32_t>(sim::AbilityTarget::None));
    CHECK(u.abilities[2].target == static_cast<std::uint32_t>(sim::AbilityTarget::Point));
    CHECK(u.abilities[0].castable);
    const sim::AbilityDef* roar = data.ability(sim::kAbilitySavageRoar);
    REQUIRE(roar != nullptr);
    CHECK(u.abilities[0].cooldown_seconds == sim::ability_numbers(*roar, 1).cooldown_seconds);
    CHECK(u.abilities[0].cooldown_seconds > 0.0);

    CHECK(u.items[0].item_id == sim::kItemStunRod);
    CHECK(u.items[0].cooldown_seconds > 0.0);
    CHECK(u.items[0].ready_seconds == data.economy().backpack_swap_seconds);
    CHECK(u.items[0].has_active);
    CHECK(u.items[0].target == static_cast<std::uint32_t>(sim::AbilityTarget::Unit));
    CHECK(u.items[0].usable);
    CHECK(u.items[1].item_id == sim::kItemRegenRing);
    CHECK_FALSE(u.items[1].has_active);
    CHECK_FALSE(u.items[1].usable);
    CHECK(u.health_regen == 2.0);
    const sim::UnitDef* def = data.unit(sim::kUnitFootman);
    REQUIRE(def != nullptr);
    CHECK(u.mana_regen == def->mana_regen_per_second);
    CHECK(u.move_speed > def->move_speed * 1.14);
    CHECK(u.move_speed < def->move_speed * 1.16);

    // The player view is built from the same panel.
    const sim::PlayerStatus p = m.view(1);
    CHECK(p.health == u.health);
    CHECK(p.mana == u.mana);
    CHECK(p.level == u.level);
    CHECK(p.skill_points == u.skill_points);
    for (std::uint32_t i = 0; i < comp::kMaxAbilitySlots; ++i) {
        CHECK(p.abilities[i].ability_id == u.abilities[i].ability_id);
        CHECK(p.abilities[i].castable == u.abilities[i].castable);
        CHECK(p.abilities[i].target == u.abilities[i].target);
    }
    for (std::uint32_t i = 0; i < comp::kItemSlots; ++i) {
        CHECK(p.items[i].item_id == u.items[i].item_id);
        CHECK(p.items[i].usable == u.items[i].usable);
    }
}

TEST_CASE("view: a stunned unit can cast nothing, use no item and does not move", "[view][unit]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    (void)m.world.submit(Command::spawn_shop(at(0, 0), sim::kShopAll, 7.0, -1));
    sim::grant_gold(m.world.world(), PlayerId{1}, 5000);
    REQUIRE(sim::learn_ability(m.world.world(), *m.world.game_data(), nullptr, hero, 0) == sim::LearnResult::Ok);
    m.tick({Command::buy_item(hero, sim::kItemStunRod)});
    m.tick({Command::apply_modifier(hero, sim::kModStun)});
    const sim::UnitStatus u = sim::unit_status(m.world.world(), *m.world.game_data(), hero, 1.0 / 60.0);
    CHECK_FALSE(u.abilities[0].castable);
    CHECK_FALSE(u.items[0].usable);
    CHECK(u.move_speed == 0.0);
}
