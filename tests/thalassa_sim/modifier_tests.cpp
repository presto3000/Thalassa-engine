#include <cmath>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/modifiers.hpp"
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
using sim::Kill;
using sim::SimWorld;
using sim::components::Defense;
using sim::components::Health;
using sim::components::Modifier;
using sim::components::Position;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }
constexpr double kDt = 1.0 / 60.0;

struct Scene {
    Scene() : world(1) { world.set_events_enabled(true); }
    Entity spawn(Vec3 p, int team, double hp, double damage = 10.0, double range = 3.0, bool melee = true) {
        Command c = Command::spawn_unit(p, core::PlayerId{static_cast<std::uint32_t>(team + 1)}, team, hp, damage, range, 1.0);
        c = melee ? c.as_melee(0.1) : c.as_ranged(0.1, 40.0);
        return sim::apply_commands(world.world(), {c}).front();
    }
    void tick(const std::vector<Command>& cmds = {}) {
        world.tick(SimTick{world.ticks_simulated()}, cmds);
        for (const Kill& k : world.last_tick_kills()) kills.push_back(k);
    }
    void run(int ticks) { for (int i = 0; i < ticks; ++i) tick(); }
    double hp(Entity e) const { return world.world().get<Health>(e).current; }
    Vec3 pos(Entity e) const { return world.world().get<Position>(e).value; }
    std::size_t modifier_count() const {
        std::size_t n = 0;
        world.world().each<Modifier>([&](Entity, const Modifier&) { ++n; });
        return n;
    }
    sim::components::Stats stats(Entity e) const { return sim::get_stats(world.world(), e); }
    SimWorld world;
    std::vector<Kill> kills;
};

}  // namespace

TEST_CASE("modifiers: poison pulses magical damage once a second and expires", "[modifiers]") {
    Scene s;
    const Entity victim = s.spawn(at(0.0, 0.0), 1, 1000.0);
    s.world.world().emplace<Defense>(victim, Defense{30.0, 0.25});  // armor must not matter
    s.tick({Command::apply_modifier(victim, sim::kModPoison)});
    CHECK(s.modifier_count() == 1);
    s.run(60 * 8 - 2);  // the applying tick already counts: 479 ticks so far
    CHECK_THAT(s.hp(victim), WithinAbs(1000.0 - 7 * 15.0, 1e-9));  // 7 pulses of 20 * 0.75 so far
    s.tick();
    CHECK_THAT(s.hp(victim), WithinAbs(1000.0 - 8 * 15.0, 1e-9));  // the 8th pulse lands on the last tick
    CHECK(s.modifier_count() == 0);
    s.run(120);
    CHECK_THAT(s.hp(victim), WithinAbs(1000.0 - 8 * 15.0, 1e-9));  // and nothing more
}

TEST_CASE("modifiers: a poison kill credits the caster even after the caster is gone", "[modifiers][kills]") {
    Scene s;
    const Entity caster = s.spawn(at(0.0, 0.0), 0, 100.0);
    const Entity victim = s.spawn(at(40.0, 0.0), 1, 25.0);
    s.tick({Command::apply_modifier(victim, sim::kModPoison, caster)});
    s.world.world().destroy_entity(caster);
    s.run(60 * 3);
    REQUIRE(s.kills.size() == 1);
    CHECK(s.kills[0].victim == victim);
    CHECK(s.kills[0].killer == caster);
    CHECK(s.kills[0].killer_team == 0);
    CHECK(s.kills[0].killer_player == core::PlayerId{1});
    CHECK_FALSE(s.kills[0].denied);
    CHECK(s.modifier_count() == 0);  // the dead target's modifier is cleaned up
}

TEST_CASE("modifiers: a poison on your own low-health unit is a deny", "[modifiers][kills]") {
    Scene s;
    const Entity caster = s.spawn(at(0.0, 0.0), 0, 100.0);
    const Entity ally = s.spawn(at(5.0, 0.0), 0, 100.0);
    s.world.world().get<Health>(ally).current = 20.0;
    s.tick({Command::apply_modifier(ally, sim::kModPoison, caster)});
    s.run(120);
    REQUIRE(s.kills.size() == 1);
    CHECK(s.kills[0].denied);
}

TEST_CASE("modifiers: refresh keeps one instance and the longer time", "[modifiers]") {
    Scene s;
    const Entity u = s.spawn(at(0.0, 0.0), 1, 1000.0);
    s.tick({Command::apply_modifier(u, sim::kModSlow)});          // 4 s
    s.run(60 * 3);
    s.tick({Command::apply_modifier(u, sim::kModSlow)});          // another 4 s from now
    CHECK(s.modifier_count() == 1);
    s.run(60 * 3);
    CHECK(s.stats(u).speed_scale < 1.0);  // would have expired at 4 s without the refresh
    s.run(60 * 2);
    CHECK(s.stats(u).speed_scale == 1.0);
    CHECK(s.modifier_count() == 0);
    // a shorter re-application never shortens it
    s.tick({Command::apply_modifier(u, sim::kModSlow, {}, 10.0)});
    s.tick({Command::apply_modifier(u, sim::kModSlow, {}, 1.0)});
    s.run(60 * 5);
    CHECK(s.stats(u).speed_scale < 1.0);
}

TEST_CASE("modifiers: stacking effects add per stack up to the cap", "[modifiers]") {
    Scene s;
    const Entity u = s.spawn(at(0.0, 0.0), 1, 1000.0);
    s.world.world().emplace<Defense>(u, Defense{10.0, 0.0});
    for (int i = 0; i < 3; ++i) s.tick({Command::apply_modifier(u, sim::kModArmorBreak)});
    CHECK(s.modifier_count() == 1);
    CHECK(s.stats(u).armor == 7.0);
    for (int i = 0; i < 9; ++i) s.tick({Command::apply_modifier(u, sim::kModArmorBreak)});
    CHECK(s.stats(u).armor == 5.0);  // capped at 5 stacks
    // and the lower armor really lets more physical damage through
    CHECK_THAT(sim::damage_multiplier(s.world.world(), u, sim::components::DamageType::Physical),
               WithinAbs(1.0 - 0.3 / 1.3, 1e-12));
}

TEST_CASE("modifiers: independent instances keep their own timers", "[modifiers]") {
    sim::ModifierCatalog catalog;
    sim::ModifierDef d;
    d.id = 77; d.name = "bleed"; d.duration_seconds = 2.0; d.stacking = sim::Stacking::Independent;
    d.pulse_interval_seconds = 1.0; d.pulse_damage = 10.0; d.pulse_type = sim::components::DamageType::Pure;
    catalog.add(d);

    Scene s;
    const Entity u = s.spawn(at(0.0, 0.0), 1, 1000.0);
    const Entity a = sim::apply_modifier(s.world.world(), catalog, {u, {}, 77, 0.0}, kDt);
    const Entity b = sim::apply_modifier(s.world.world(), catalog, {u, {}, 77, 4.0}, kDt);
    CHECK(a != b);
    CHECK(s.modifier_count() == 2);
    for (int i = 0; i < 60 * 5; ++i) sim::systems::modifier_system(s.world.world(), catalog, 1.0 / 60.0);
    CHECK(s.modifier_count() == 0);
    CHECK(s.hp(u) == 1000.0 - 2 * 10.0 - 4 * 10.0);  // 2 pulses + 4 pulses
    // unknown def / dead target are refused
    CHECK_FALSE(sim::apply_modifier(s.world.world(), catalog, {u, {}, 12345, 0.0}, kDt).is_valid());
    CHECK_FALSE(sim::apply_modifier(s.world.world(), catalog, {Entity{99, 1}, {}, 77, 0.0}, kDt).is_valid());
}

TEST_CASE("modifiers: slow and haste scale move speed, stun and root stop it", "[modifiers][movement]") {
    auto travelled = [](std::uint32_t modifier) {
        Scene s;
        const Entity u = s.spawn(at(0.0, 0.0), 0, 1.0e6);
        if (modifier != 0) s.tick({Command::apply_modifier(u, modifier, {}, 30.0)});
        s.tick({Command::move_to(u, at(1000.0, 0.0), 6.0)});
        const double x0 = s.pos(u).x;
        s.run(60);
        return s.pos(u).x - x0;
    };
    const double normal = travelled(0);
    CHECK_THAT(normal, WithinAbs(6.0, 0.2));
    CHECK_THAT(travelled(sim::kModSlow) / normal, WithinAbs(0.7, 0.03));
    CHECK_THAT(travelled(sim::kModHaste) / normal, WithinAbs(1.25, 0.03));
    CHECK(travelled(sim::kModStun) == 0.0);
    CHECK(travelled(sim::kModRoot) == 0.0);
    CHECK(travelled(sim::kModDisarm) > 5.0);  // disarmed units still walk
}

TEST_CASE("modifiers: slow and haste together are summed, not multiplied", "[modifiers]") {
    Scene s;
    const Entity u = s.spawn(at(0.0, 0.0), 0, 1000.0);
    s.tick({Command::apply_modifier(u, sim::kModSlow), Command::apply_modifier(u, sim::kModHaste)});
    CHECK_THAT(s.stats(u).speed_scale, WithinAbs(0.95, 1e-12));
}

TEST_CASE("modifiers: a stunned unit stops, resumes when the stun ends", "[modifiers][movement]") {
    Scene s;
    const Entity u = s.spawn(at(0.0, 0.0), 0, 1.0e6);
    s.tick({Command::move_to(u, at(100.0, 0.0), 6.0)});
    s.run(60);
    const double before = s.pos(u).x;
    s.tick({Command::apply_modifier(u, sim::kModStun)});  // 2 s
    const double stunned_at = s.pos(u).x;
    s.run(60);
    CHECK(s.pos(u).x == stunned_at);
    s.run(70);  // stun over
    CHECK(s.pos(u).x > stunned_at + 1.0);
    CHECK(before > 5.0);
}

TEST_CASE("modifiers: stun and disarm stop attacks and cancel a swing, root does not", "[modifiers][combat]") {
    auto damage_after = [](std::uint32_t modifier) {
        Scene s;
        const Entity attacker = s.spawn(at(0.0, 0.0), 0, 1.0e6, 20.0, 3.0, true);
        const Entity victim = s.spawn(at(1.5, 0.0), 1, 1.0e6, 0.0);
        s.tick({Command::apply_modifier(attacker, modifier, {}, 30.0)});
        s.tick({Command::attack_target(attacker, victim, 5.0)});
        s.run(120);
        return 1.0e6 - s.hp(victim);
    };
    CHECK(damage_after(sim::kModStun) == 0.0);
    CHECK(damage_after(sim::kModDisarm) == 0.0);
    CHECK(damage_after(sim::kModRoot) > 0.0);
    CHECK(damage_after(sim::kModSilence) > 0.0);

    // a swing in progress is interrupted
    Scene s;
    const Entity attacker = s.spawn(at(0.0, 0.0), 0, 1.0e6, 20.0, 3.0, true);
    const Entity victim = s.spawn(at(1.5, 0.0), 1, 1.0e6, 0.0);
    s.world.world().get<sim::components::AttackProfile>(attacker).windup_seconds = 0.5;
    s.tick({Command::attack_target(attacker, victim, 5.0)});
    s.run(10);  // windup running
    (void)s.world.drain_events();
    s.tick({Command::apply_modifier(attacker, sim::kModStun)});
    bool cancelled = false;
    for (const auto& e : s.world.drain_events()) cancelled |= e.type == sim::SimEvent::Type::AttackCancelled;
    CHECK(cancelled);
    s.run(60 * 2 - 1);
    CHECK(s.hp(victim) == 1.0e6);  // nothing landed while stunned
    s.run(120);
    CHECK(s.hp(victim) < 1.0e6);   // and it fights again afterwards
}

TEST_CASE("modifiers: haste shortens the attack cooldown", "[modifiers][stats]") {
    Scene s;
    const Entity u = s.spawn(at(0.0, 0.0), 0, 1000.0);
    CHECK(s.stats(u).attack_cooldown_seconds == 1.0);
    s.tick({Command::apply_modifier(u, sim::kModHaste)});
    CHECK_THAT(s.stats(u).attack_cooldown_seconds, WithinAbs(1.0 / 1.3, 1e-12));
}

TEST_CASE("modifiers: dispel removes only what its level allows, never buffs", "[modifiers][dispel]") {
    Scene s;
    const Entity u = s.spawn(at(0.0, 0.0), 0, 1000.0);
    s.tick({Command::apply_modifier(u, sim::kModSlow), Command::apply_modifier(u, sim::kModStun),
            Command::apply_modifier(u, sim::kModHaste), Command::apply_modifier(u, sim::kModPoison)});
    REQUIRE(s.modifier_count() == 4);
    CHECK(sim::dispel_debuffs(s.world.world(), sim::builtin_catalog(), u, sim::DispelLevel::Basic) == 2);  // slow, poison
    CHECK(s.modifier_count() == 2);
    CHECK(sim::dispel_debuffs(s.world.world(), sim::builtin_catalog(), u, sim::DispelLevel::Strong) == 1);  // stun
    CHECK(s.modifier_count() == 1);  // haste stays
    s.tick();
    CHECK(s.stats(u).state_flags == 0);
    CHECK(s.stats(u).speed_scale > 1.0);
}

TEST_CASE("modifiers: effects vanish with their target", "[modifiers]") {
    Scene s;
    const Entity u = s.spawn(at(0.0, 0.0), 0, 1000.0);
    s.tick({Command::apply_modifier(u, sim::kModSlow), Command::apply_modifier(u, sim::kModPoison)});
    s.world.world().destroy_entity(u);
    s.tick();
    CHECK(s.modifier_count() == 0);
}

TEST_CASE("modifiers: replays and snapshots with effects are bit-exact", "[modifiers][replay]") {
    sim::ReplayRecorder rec(4, 1.0 / 60.0, 30);
    const Entity a = rec.submit(Command::spawn_unit(at(0.0, 0.0), core::PlayerId{1}, 0, 1.0e6, 30.0, 15.0, 0.5).as_ranged(0.1, 40.0)).front();
    const Entity b = rec.submit(Command::spawn_unit(at(10.0, 0.0), core::PlayerId{2}, 1, 800.0, 8.0, 3.0, 0.5).as_melee(0.1)).front();
    rec.step({Command::attack_target(a, b, 5.0), Command::move_to(b, at(40.0, 10.0), 6.0)});
    rec.step({Command::apply_modifier(b, sim::kModPoison, a), Command::apply_modifier(b, sim::kModSlow, a)});
    for (int i = 0; i < 100; ++i) rec.step();
    rec.step({Command::apply_modifier(b, sim::kModStun, a), Command::apply_modifier(a, sim::kModHaste)});
    for (int i = 0; i < 200; ++i) rec.step();
    const sim::ReplayRecording recording = rec.finish();
    sim::ReplayPlayer player(recording);
    while (player.step_tick()) {}
    CHECK_FALSE(player.desynced());
    CHECK(player.final_checksum_matches());

    // snapshot in the middle of an effect
    sim::ReplayRecorder rec2(4, 1.0 / 60.0, 30);
    const Entity c = rec2.submit(Command::spawn_unit(at(0.0, 0.0), core::PlayerId{1}, 0, 1.0e6, 30.0, 3.0, 0.5).as_melee(0.1)).front();
    const Entity d = rec2.submit(Command::spawn_unit(at(1.5, 0.0), core::PlayerId{2}, 1, 5000.0, 8.0, 3.0, 0.5).as_melee(0.1)).front();
    rec2.step({Command::attack_target(c, d, 5.0), Command::apply_modifier(d, sim::kModPoison, c)});
    for (int i = 0; i < 90; ++i) rec2.step();
    core::serialization::ByteWriter w;
    sim::save_world(rec2.sim(), w);
    SimWorld loaded(4);
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(loaded, r);
    CHECK(sim::world_checksum(loaded) == sim::world_checksum(rec2.sim()));
    for (int i = 0; i < 400; ++i) {
        rec2.step();
        loaded.tick(SimTick{loaded.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(loaded) == sim::world_checksum(rec2.sim()));
}
