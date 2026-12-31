// The fountain (docs/respawn.md; fountain.hpp): restores its own team near it, is never hurt or targeted, and shoots
// enemies who walk into its range; the numbers are GameData.

#include <cstdint>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/fountain.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/respawn.hpp"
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
    SimWorld world{1};
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) world.tick(SimTick{world.ticks_simulated()}, {});
    }
    Entity spawn(std::uint32_t def, Vec3 p, int team, std::uint32_t player) {
        const sim::CommandContext ctx = world.command_context();
        return sim::apply_commands(world.world(), {Command::spawn_from_def(def, p, PlayerId{player}, team)}, &ctx).at(0);
    }
    comp::Health& health(Entity e) { return world.world().get<comp::Health>(e); }
    comp::Mana& mana(Entity e) { return world.world().get<comp::Mana>(e); }
};

bool near(double a, double b) { return a - b < 1e-6 && b - a < 1e-6; }

}  // namespace

TEST_CASE("fountain: restores 5 % health and 6 % mana per second to its team within 12 m", "[fountain]") {
    Match m;
    (void)m.spawn(sim::kUnitFountain, at(0, 0), 0, 0);
    const Entity inside = m.spawn(sim::kUnitWizard, at(8, 0), 0, 1);
    const Entity outside = m.spawn(sim::kUnitWizard, at(14, 0), 0, 2);
    const Entity control = m.spawn(sim::kUnitWizard, at(100, 0), 0, 3);
    for (const Entity e : {inside, outside, control}) {
        m.health(e).current = 10.0;
        m.mana(e).current = 10.0;
    }
    m.run(60);
    CHECK(near(m.health(inside).current, 10.0 + 0.05 * m.health(inside).max));
    CHECK(near(m.mana(inside).current - m.mana(control).current, 0.06 * m.mana(inside).max));
    CHECK(m.health(outside).current == m.health(control).current);
    CHECK(m.mana(outside).current == m.mana(control).current);

    const sim::GameData& data = *m.world.game_data();
    CHECK(sim::at_fountain(m.world.world(), data, inside));
    CHECK_FALSE(sim::at_fountain(m.world.world(), data, outside));
    const auto shown = [&](Entity e) { return sim::unit_status(m.world.world(), data, e, 1.0 / 60.0).health_regen; };
    CHECK(near(shown(inside) - shown(outside), 0.05 * m.health(inside).max));  // the panel shows it

    m.run(60 * 25);
    CHECK(m.health(inside).current == m.health(inside).max);  // full, never more
    CHECK(m.mana(inside).current == m.mana(inside).max);
}

TEST_CASE("fountain: nothing hurts it and nobody may attack it", "[fountain]") {
    Match m;
    const Entity fountain = m.spawn(sim::kUnitFountain, at(0, 0), 0, 0);
    const Entity enemy = m.spawn(sim::kUnitFootman, at(30, 0), 1, 2);
    auto& w = m.world.world();
    CHECK(sim::is_invulnerable(w, fountain));
    CHECK(sim::apply_damage(w, sim::make_damage(w, enemy, fountain, 1.0e6, comp::DamageType::Pure)) == 0.0);
    CHECK(m.health(fountain).current == m.health(fountain).max);
    (void)m.world.submit(Command::attack_target(enemy, fountain, 6.0));
    m.run(2);
    CHECK_FALSE(w.has<comp::Chase>(enemy));
}

TEST_CASE("fountain: an enemy hero in its range is shot dead and gets nothing back; one outside is left alone", "[fountain]") {
    Match m;
    (void)m.spawn(sim::kUnitFountain, at(0, 0), 0, 0);
    const Entity diver = m.spawn(sim::kUnitFootman, at(9, 0), 1, 2);
    const Entity careful = m.spawn(sim::kUnitFootman, at(20, 0), 1, 3);
    CHECK_FALSE(sim::at_fountain(m.world.world(), *m.world.game_data(), diver));
    m.run(3 * 60);
    CHECK(sim::is_dead_hero(m.world.world(), diver));
    CHECK(m.health(careful).current == m.health(careful).max);
}

TEST_CASE("fountain: GameData checks the flag and the rules", "[fountain][gamedata]") {
    const sim::GameDataTables base = sim::GameData::builtin()->tables();
    const auto with = [&base](auto change) {
        sim::GameDataTables tables = base;
        change(tables);
        return sim::GameData::create(std::move(tables));
    };
    const auto changed = with([](sim::GameDataTables& t) { t.economy.fountain_radius = 7.0; });
    REQUIRE(changed != nullptr);
    const auto read = sim::GameData::deserialize(changed->serialize());
    REQUIRE(read != nullptr);
    CHECK(read->economy().fountain_radius == 7.0);
    CHECK(with([](sim::GameDataTables& t) { t.economy.fountain_health_regen_pct = 1.5; }) == nullptr);
    CHECK(with([](sim::GameDataTables& t) { t.economy.fountain_mana_regen_pct = -0.1; }) == nullptr);
    CHECK(with([](sim::GameDataTables& t) {  // a fountain is a building
              for (sim::UnitDef& u : t.units) {
                  if (u.id == sim::kUnitFootman) u.flags |= sim::kUnitFlagFountain;
              }
          }) == nullptr);
    CHECK(with([](sim::GameDataTables& t) {  // and never the ancient: that one must be able to fall
              for (sim::UnitDef& u : t.units) {
                  if (u.id == sim::kUnitAncient) u.flags |= sim::kUnitFlagFountain;
              }
          }) == nullptr);
}
