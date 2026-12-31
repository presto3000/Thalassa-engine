// Dota's auto-attack after a move order (components::AutoAttackSuppressed; docs/chase_and_group_moves.md): a hero sent
// somewhere with a plain move order does not attack on its own when the walk ends, even next to enemies; an attack
// order, an attack-move or a cast turns auto-attack back on. Other units keep attacking what is in range.

#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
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
    void order(const Command& command) { (void)world.submit(command); }
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) world.tick(SimTick{world.ticks_simulated()}, {});
    }
    Entity spawn(std::uint32_t def, Vec3 p, int team, std::uint32_t player) {
        const sim::CommandContext ctx = world.command_context();
        return sim::apply_commands(world.world(), {Command::spawn_from_def(def, p, PlayerId{player}, team)}, &ctx).at(0);
    }
    double health(Entity e) { return world.world().get<comp::Health>(e).current; }
    double max_health(Entity e) { return world.world().get<comp::Health>(e).max; }
    bool suppressed(Entity e) { return world.world().has<comp::AutoAttackSuppressed>(e); }
};

}  // namespace

TEST_CASE("auto-attack: a hero moved next to an enemy creep does not attack it on its own", "[autoattack]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    const Entity creep = m.spawn(sim::kUnitMeleeCreep, at(4, 0), 1, 9);
    CHECK_FALSE(m.suppressed(hero));  // a fresh hero fights what comes near

    m.order(Command::move_to(hero, at(2, 0), 6.0));  // stops 2 m from the creep: within its 2.5 m attack range
    CHECK(m.suppressed(hero));
    m.run(3 * 60);
    CHECK(m.health(creep) == m.max_health(creep));  // standing in range, it never swung
    CHECK(m.health(hero) < m.max_health(hero));    // the creep hits it all the same

    m.order(Command::attack_move_to(hero, at(2, 0), 6.0));  // Dota's A-click: fight again
    CHECK_FALSE(m.suppressed(hero));
    m.run(2 * 60);
    CHECK(m.health(creep) < m.max_health(creep));
}

TEST_CASE("auto-attack: an attack order or a cast turns it back on, the next move order off again", "[autoattack]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    const Entity creep = m.spawn(sim::kUnitMeleeCreep, at(2, 0), 1, 9);
    m.order(Command::move_to(hero, at(0, 1), 6.0));
    REQUIRE(m.suppressed(hero));
    m.order(Command::attack_target(hero, creep, 6.0));
    CHECK_FALSE(m.suppressed(hero));
    m.order(Command::move_to(hero, at(0, 0), 6.0));
    CHECK(m.suppressed(hero));

    m.order(Command::cast_ability(hero, 0));  // not learned yet: refused, changes nothing
    CHECK(m.suppressed(hero));
    m.order(Command::learn_ability(hero, 0));  // the Beast's Q (savage roar, no target)
    m.order(Command::cast_ability(hero, 0));
    CHECK_FALSE(m.suppressed(hero));  // Dota: auto-attack after spells
}

TEST_CASE("auto-attack: only heroes stop attacking after a move order", "[autoattack]") {
    Match m;
    const Entity mover = m.spawn(sim::kUnitMeleeCreep, at(0, 0), 0, 1);
    const Entity enemy = m.spawn(sim::kUnitMeleeCreep, at(4, 0), 1, 9);
    m.order(Command::move_to(mover, at(2, 0), 5.5));
    CHECK_FALSE(m.suppressed(mover));
    m.run(3 * 60);
    CHECK(m.health(enemy) < m.max_health(enemy));
}
