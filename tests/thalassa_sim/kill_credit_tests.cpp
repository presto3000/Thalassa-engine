#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/kills.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"

using namespace thalassa;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::Kill;
using sim::SimWorld;
using sim::components::Health;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

struct Scene {
    Scene() : world(1) { world.set_events_enabled(true); }
    // team t belongs to player t + 1
    Entity spawn(Vec3 p, int team, double hp, double damage = 10.0, double range = 3.0, bool ranged = false) {
        Command c = Command::spawn_unit(p, core::PlayerId{static_cast<std::uint32_t>(team + 1)}, team, hp, damage, range, 0.5);
        c = ranged ? c.as_ranged(0.1, 40.0) : c.as_melee(0.1);
        return sim::apply_commands(world.world(), {c}).front();
    }
    void tick(const std::vector<Command>& cmds = {}) {
        world.tick(SimTick{world.ticks_simulated()}, cmds);
        for (const Kill& k : world.last_tick_kills()) kills.push_back(k);
    }
    void run(int ticks) { for (int i = 0; i < ticks; ++i) tick(); }
    double hp(Entity e) const { return world.world().is_alive(e) ? world.world().get<Health>(e).current : 0.0; }
    SimWorld world;
    std::vector<Kill> kills;
};

}  // namespace

TEST_CASE("kill credit: a melee last hit credits the attacker, its team and player", "[kills]") {
    Scene s;
    const Entity killer = s.spawn(at(0.0, 0.0), 0, 1.0e6, 50.0);
    const Entity victim = s.spawn(at(1.5, 0.0), 1, 30.0, 0.0);
    s.tick({Command::attack_target(killer, victim, 5.0)});
    s.run(60);
    REQUIRE(s.kills.size() == 1);
    CHECK(s.kills[0].victim == victim);
    CHECK(s.kills[0].killer == killer);
    CHECK(s.kills[0].killer_team == 0);
    CHECK(s.kills[0].killer_player == core::PlayerId{1});
    CHECK(s.kills[0].victim_team == 1);
    CHECK_FALSE(s.kills[0].denied);
    bool saw_event = false;
    for (const auto& e : s.world.drain_events()) {
        if (e.type == sim::SimEvent::Type::UnitDied && e.target == victim) {
            saw_event = true;
            CHECK(e.source == killer);
            CHECK(e.value == 0.0);
        }
    }
    CHECK(saw_event);
}

TEST_CASE("kill credit: the last hit wins, not the first", "[kills]") {
    Scene s;
    const Entity first = s.spawn(at(0.0, 0.0), 0, 1.0e6, 10.0);
    const Entity second = s.spawn(at(0.0, 12.0), 2, 1.0e6, 500.0);  // team 2 (a third party), out of auto-aggro range
    const Entity victim = s.spawn(at(1.5, 1.0), 1, 150.0, 0.0);
    s.tick({Command::attack_target(first, victim, 5.0)});
    s.run(20);
    REQUIRE(s.world.world().is_alive(victim));
    REQUIRE(s.hp(victim) < 150.0);
    s.tick({Command::attack_target(second, victim, 5.0)});
    s.run(60 * 5);
    REQUIRE(s.kills.size() == 1);
    CHECK(s.kills[0].killer == second);
    CHECK(s.kills[0].killer_player == core::PlayerId{3});
}

TEST_CASE("kill credit: a projectile credits its shooter even after the shooter is gone", "[kills]") {
    Scene s;
    const Entity archer = s.spawn(at(0.0, 0.0), 0, 1.0e6, 100.0, 20.0, true);
    const Entity victim = s.spawn(at(15.0, 0.0), 1, 30.0, 0.0);
    s.tick({Command::attack_target(archer, victim, 5.0)});
    // wait for the shot to be in the air, then remove the archer
    bool launched = false;
    for (int i = 0; i < 120 && !launched; ++i) {
        s.tick();
        for (const auto& e : s.world.drain_events()) launched |= e.type == sim::SimEvent::Type::ProjectileLaunched;
    }
    REQUIRE(launched);
    s.world.world().destroy_entity(archer);
    s.run(60);
    REQUIRE(s.kills.size() == 1);
    CHECK(s.kills[0].killer == archer);
    CHECK(s.kills[0].killer_team == 0);
    CHECK(s.kills[0].killer_player == core::PlayerId{1});
}

TEST_CASE("deny: an ally below half health can be killed by its own side, and it is flagged", "[kills][deny]") {
    Scene s;
    const Entity hitter = s.spawn(at(0.0, 0.0), 0, 1.0e6, 50.0);
    const Entity ally = s.spawn(at(1.5, 0.0), 0, 100.0, 0.0);
    s.world.world().get<Health>(ally).current = 40.0;  // 40% < 50%
    s.tick({Command::attack_target(hitter, ally, 5.0)});
    s.run(60);
    REQUIRE(s.kills.size() == 1);
    CHECK(s.kills[0].denied);
    CHECK(s.kills[0].killer == hitter);
    CHECK(s.kills[0].victim == ally);
}

TEST_CASE("deny: a healthy ally can not be attacked, the order is dropped", "[kills][deny]") {
    Scene s;
    const Entity hitter = s.spawn(at(0.0, 0.0), 0, 1.0e6, 50.0);
    const Entity ally = s.spawn(at(1.5, 0.0), 0, 100.0, 0.0);  // 100% health
    s.tick({Command::attack_target(hitter, ally, 5.0)});
    s.run(60);
    CHECK(s.hp(ally) == 100.0);
    CHECK(s.kills.empty());
    CHECK_FALSE(s.world.world().has<sim::components::Chase>(hitter));
}

TEST_CASE("deny: a ranged shot at a low ally hits it (shots normally pass friends)", "[kills][deny]") {
    Scene s;
    const Entity archer = s.spawn(at(0.0, 0.0), 0, 1.0e6, 100.0, 20.0, true);
    const Entity bystander = s.spawn(at(7.0, 0.0), 0, 100.0, 0.0);  // healthy friend on the firing line
    const Entity ally = s.spawn(at(15.0, 0.0), 0, 100.0, 0.0);
    s.world.world().get<Health>(ally).current = 30.0;
    s.tick({Command::attack_target(archer, ally, 5.0)});
    s.run(120);
    REQUIRE(s.kills.size() == 1);
    CHECK(s.kills[0].denied);
    CHECK(s.hp(bystander) == 100.0);
}

TEST_CASE("kill credit: snapshots and replays carry it, runs stay bit-exact", "[kills][replay]") {
    sim::ReplayRecorder rec(9, 1.0 / 60.0, 30);
    const Entity a = rec.submit(Command::spawn_unit(at(0.0, 0.0), core::PlayerId{1}, 0, 1.0e6, 20.0, 15.0, 0.5).as_ranged(0.1, 40.0)).front();
    const Entity b = rec.submit(Command::spawn_unit(at(10.0, 0.0), core::PlayerId{2}, 1, 200.0, 5.0, 3.0, 0.5).as_melee(0.1)).front();
    rec.step({Command::attack_target(a, b, 5.0)});
    for (int i = 0; i < 90; ++i) rec.step();
    const sim::ReplayRecording recording = rec.finish();
    sim::ReplayPlayer player(recording);
    while (player.step_tick()) {}
    CHECK_FALSE(player.desynced());
    CHECK(player.final_checksum_matches());

    core::serialization::ByteWriter w;
    sim::save_world(rec.sim(), w);
    SimWorld loaded(1);
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(loaded, r);
    CHECK(sim::world_checksum(loaded) == sim::world_checksum(rec.sim()));
}
