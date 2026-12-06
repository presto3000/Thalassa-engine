#include <cmath>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/stats.hpp"

using namespace thalassa;
using Catch::Matchers::WithinAbs;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::SimWorld;
using sim::components::DamageType;
using sim::components::Defense;
using sim::components::Health;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

struct Scene {
    Scene() : world(1) {}
    Entity spawn(Vec3 p, int team, double hp, double damage = 10.0, double range = 3.0, bool ranged = false) {
        Command c = Command::spawn_unit(p, core::PlayerId{static_cast<std::uint32_t>(team + 1)}, team, hp, damage, range, 0.5);
        c = ranged ? c.as_ranged(0.1, 40.0) : c.as_melee(0.1);
        return sim::apply_commands(world.world(), {c}).front();
    }
    void with_defense(Entity e, double armor, double magic_resist) {
        world.world().emplace<Defense>(e, Defense{armor, magic_resist});
    }
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    void run(int ticks) { for (int i = 0; i < ticks; ++i) tick(); }
    double hp(Entity e) const { return world.world().get<Health>(e).current; }
    SimWorld world;
};

}  // namespace

TEST_CASE("damage: Dota armor formula for physical damage", "[damage]") {
    Scene s;
    const Entity u = s.spawn(at(0.0, 0.0), 0, 100.0);
    CHECK(sim::damage_multiplier(s.world.world(), u, DamageType::Physical) == 1.0);  // no Defense: no reduction
    s.with_defense(u, 10.0, 0.0);
    CHECK_THAT(sim::damage_multiplier(s.world.world(), u, DamageType::Physical), WithinAbs(1.0 - 0.6 / 1.6, 1e-12));
    s.world.world().get<Defense>(u).armor = -10.0;  // negative armor amplifies
    CHECK_THAT(sim::damage_multiplier(s.world.world(), u, DamageType::Physical), WithinAbs(1.0 + 0.6 / 1.6, 1e-12));
}

TEST_CASE("damage: magical uses magic resistance, pure ignores both", "[damage]") {
    Scene s;
    const Entity u = s.spawn(at(0.0, 0.0), 0, 1000.0);
    s.with_defense(u, 20.0, 0.25);
    const auto& w = s.world.world();
    CHECK(sim::damage_multiplier(w, u, DamageType::Magical) == 0.75);
    CHECK(sim::damage_multiplier(w, u, DamageType::Pure) == 1.0);

    const Entity src = s.spawn(at(50.0, 0.0), 1, 100.0);
    CHECK(sim::apply_damage(s.world.world(), sim::make_damage(w, src, u, 100.0, DamageType::Magical)) == 75.0);
    CHECK(sim::apply_damage(s.world.world(), sim::make_damage(w, src, u, 100.0, DamageType::Pure)) == 100.0);
    CHECK(s.hp(u) == 825.0);
}

TEST_CASE("damage: apply_damage records the attacker and ignores the gone or the dead", "[damage][kills]") {
    Scene s;
    const Entity victim = s.spawn(at(0.0, 0.0), 0, 100.0);
    const Entity src = s.spawn(at(50.0, 0.0), 1, 100.0);
    CHECK(sim::apply_damage(s.world.world(), sim::make_damage(s.world.world(), src, victim, 30.0)) == 30.0);
    const auto& last = s.world.world().get<sim::components::LastAttacker>(victim);
    CHECK(last.attacker == src);
    CHECK(last.team == 1);
    CHECK(last.player == 2u);

    // an attacker that is already gone can still be credited through the copied team/player
    sim::DamageInstance d;
    d.source = Entity{999, 1};
    d.target = victim;
    d.amount = 10.0;
    d.source_team = 1;
    d.source_player = 2;
    CHECK(sim::apply_damage(s.world.world(), d) == 10.0);
    CHECK(s.hp(victim) == 60.0);

    s.world.world().get<Health>(victim).current = 0.0;
    CHECK(sim::apply_damage(s.world.world(), sim::make_damage(s.world.world(), src, victim, 30.0)) == 0.0);
    CHECK(sim::apply_damage(s.world.world(), sim::make_damage(s.world.world(), src, Entity{777, 1}, 30.0)) == 0.0);

    // damage never heals, whatever the armor says
    const Entity odd = s.spawn(at(5.0, 0.0), 0, 100.0);
    s.with_defense(odd, 0.0, 1.5);  // 150 % magic resistance
    CHECK(sim::apply_damage(s.world.world(), sim::make_damage(s.world.world(), src, odd, 50.0, DamageType::Magical)) == 0.0);
    CHECK(s.hp(odd) == 100.0);
}

TEST_CASE("damage: melee and ranged attacks are reduced by the target's armor", "[damage][combat]") {
    Scene s;
    const Entity knight = s.spawn(at(0.0, 0.0), 0, 1.0e6, 100.0, 3.0, false);
    const Entity archer = s.spawn(at(0.0, 30.0), 0, 1.0e6, 100.0, 20.0, true);
    const Entity tank = s.spawn(at(1.5, 0.0), 1, 10000.0, 0.0);
    const Entity tank2 = s.spawn(at(1.5, 30.0), 1, 10000.0, 0.0);
    s.with_defense(tank, 10.0, 0.0);
    s.with_defense(tank2, 10.0, 0.0);
    s.tick({Command::attack_target(knight, tank, 5.0), Command::attack_target(archer, tank2, 5.0)});
    s.run(30);
    const double expected = 100.0 * (1.0 - 0.6 / 1.6);  // 62.5 per hit
    const double melee_taken = 10000.0 - s.hp(tank);
    const double ranged_taken = 10000.0 - s.hp(tank2);
    REQUIRE(melee_taken > 0.0);
    REQUIRE(ranged_taken > 0.0);
    CHECK_THAT(std::fmod(melee_taken, expected), WithinAbs(0.0, 1e-9));
    CHECK_THAT(std::fmod(ranged_taken, expected), WithinAbs(0.0, 1e-9));
}

TEST_CASE("damage: a magical projectile is cut by magic resistance only", "[damage][combat]") {
    Scene s;
    const Entity target = s.spawn(at(10.0, 0.0), 1, 1000.0, 0.0);
    s.with_defense(target, 50.0, 0.25);  // armor must not matter
    auto& w = s.world.world();
    const Entity shot = w.create_entity();
    w.emplace<sim::components::Position>(shot, sim::components::Position{at(9.9, 0.0)});
    w.emplace<sim::components::Velocity>(shot, sim::components::Velocity{at(1.0, 0.0)});
    w.emplace<sim::components::Projectile>(
        shot, sim::components::Projectile::make(200.0, 0, 3.0, Entity{}, target, 0xFFFFFFFFu, DamageType::Magical));
    s.run(3);
    CHECK(s.hp(target) == 1000.0 - 200.0 * 0.75);
}

TEST_CASE("stats: derived Stats follow the base components every tick", "[stats]") {
    Scene s;
    const Entity u = s.spawn(at(0.0, 0.0), 0, 100.0, 12.0, 7.0);
    s.with_defense(u, 3.0, 0.25);
    s.tick();
    const auto& w = s.world.world();
    REQUIRE(w.has<sim::components::Stats>(u));
    const auto st = w.get<sim::components::Stats>(u);
    CHECK(st.attack_damage == 12.0);
    CHECK(st.attack_range == 7.0);
    CHECK(st.armor == 3.0);
    CHECK(st.magic_resist == 0.25);
    CHECK(st.speed_scale == 1.0);
    s.world.world().get<Defense>(u).armor = 8.0;
    s.tick();
    CHECK(s.world.world().get<sim::components::Stats>(u).armor == 8.0);
    // without the cache (a system run by hand, a fresh spawn) get_stats derives the same values
    const Entity fresh = s.spawn(at(9.0, 9.0), 0, 50.0, 4.0, 2.0);
    CHECK(sim::get_stats(s.world.world(), fresh).attack_damage == 4.0);
}

TEST_CASE("stats: Defense is saved in snapshots and replays; Stats is not state", "[stats][replay]") {
    sim::ReplayRecorder rec(3, 1.0 / 60.0, 30);
    const Entity a = rec.submit(Command::spawn_unit(at(0.0, 0.0), core::PlayerId{1}, 0, 1.0e6, 30.0, 3.0, 0.5).as_melee(0.1)).front();
    const Entity b = rec.submit(Command::spawn_unit(at(1.5, 0.0), core::PlayerId{2}, 1, 500.0, 0.0, 3.0, 0.5)).front();
    rec.sim().world().emplace<Defense>(b, Defense{6.0, 0.25});
    rec.step({Command::attack_target(a, b, 5.0)});
    for (int i = 0; i < 60; ++i) rec.step();

    core::serialization::ByteWriter w;
    sim::save_world(rec.sim(), w);
    SimWorld loaded(3);
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(loaded, r);
    CHECK(sim::world_checksum(loaded) == sim::world_checksum(rec.sim()));
    REQUIRE(loaded.world().has<Defense>(b));
    CHECK(loaded.world().get<Defense>(b).armor == 6.0);
    // the loaded world continues exactly like the original
    for (int i = 0; i < 60; ++i) {
        rec.step();
        loaded.tick(SimTick{loaded.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(loaded) == sim::world_checksum(rec.sim()));
}
