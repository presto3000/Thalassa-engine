#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "test_game_data.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"

using thalassa::core::SimTick;
using thalassa::core::ecs::Entity;
using thalassa::sim::Command;
using thalassa::sim::ReplayPlayer;
using thalassa::sim::ReplayRecorder;
using thalassa::sim::SimEvent;
using thalassa::sim::SimWorld;
using thalassa::sim::apply_commands;
using thalassa::sim::components::AttackMove;
using thalassa::sim::components::AttackState;
using thalassa::sim::components::Chase;
using thalassa::sim::components::Destination;
using thalassa::sim::components::CombatStats;
using thalassa::sim::components::Health;
using thalassa::sim::components::Position;
using thalassa::sim::components::Projectile;
using Type = SimEvent::Type;

namespace {

Entity spawn(SimWorld& w, const Command& c) { return apply_commands(w.world(), {c})[0]; }

std::size_t projectile_count(SimWorld& w) {
    std::size_t n = 0;
    w.world().each<Projectile>([&n](Entity, const Projectile&) { ++n; });
    return n;
}

void run(SimWorld& w, std::uint64_t ticks, std::vector<SimEvent>* out = nullptr) {
    for (std::uint64_t i = 0; i < ticks; ++i) {
        w.tick(SimTick{w.ticks_simulated()});
        if (out != nullptr) {
            auto ev = w.drain_events();
            out->insert(out->end(), ev.begin(), ev.end());
        }
    }
}

const SimEvent* find(const std::vector<SimEvent>& ev, Type t) {
    for (const auto& e : ev) if (e.type == t) return &e;
    return nullptr;
}

bool same(const SimEvent& a, const SimEvent& b) {
    return a.type == b.type && a.tick == b.tick && a.source == b.source && a.target == b.target &&
           a.projectile == b.projectile && a.position == b.position && a.value == b.value && a.value2 == b.value2;
}

}  // namespace

TEST_CASE("events are off by default and cost nothing", "[attack]") {
    SimWorld w(1);
    spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 5, 1.0).as_melee(0.2));
    spawn(w, Command::spawn_unit({1, 0, 0}, {}, 1, 100, 0, 0, 1.0));
    run(w, 60);
    REQUIRE(w.drain_events().empty());
}

TEST_CASE("melee: damage lands after the windup, with no projectile entity", "[attack]") {
    SimWorld w(1);
    w.set_events_enabled(true);
    const Entity hero = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 20, 2.0, 1.0).as_melee(0.25));
    const Entity dummy = spawn(w, Command::spawn_unit({1.5, 0, 0}, {}, 1, 100, 0, 0, 1.0));

    std::vector<SimEvent> ev;
    run(w, 10, &ev);  // 10 ticks = 0.167 s < windup 0.25 s
    REQUIRE(w.world().get<Health>(dummy).current == 100.0);
    REQUIRE(w.world().get<AttackState>(hero).phase == AttackState::kWindup);
    const SimEvent* started = find(ev, Type::AttackStarted);
    REQUIRE(started != nullptr);
    REQUIRE(started->value == 0.25);   // windup: when to release
    REQUIRE(started->value2 == 1.0);   // whole swing (cooldown): backswing = value2 - value
    REQUIRE(find(ev, Type::MeleeHit) == nullptr);

    run(w, 10, &ev);  // 20 ticks total > 15
    REQUIRE(w.world().get<Health>(dummy).current == 80.0);
    const SimEvent* hit = find(ev, Type::MeleeHit);
    REQUIRE(hit != nullptr);
    REQUIRE(hit->source == hero);
    REQUIRE(hit->target == dummy);
    REQUIRE(hit->value == 20.0);
    REQUIRE(hit->tick >= 14);
    REQUIRE(hit->tick <= 16);
    REQUIRE(projectile_count(w) == 0);
    REQUIRE(find(ev, Type::ProjectileLaunched) == nullptr);
}

TEST_CASE("melee: cooldown counts from attack start, so hits repeat every cooldown", "[attack]") {
    SimWorld w(1);
    w.set_events_enabled(true);
    spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 2.0, 0.5).as_melee(0.1));  // 30-tick cooldown
    const Entity dummy = spawn(w, Command::spawn_unit({1, 0, 0}, {}, 1, 1000, 0, 0, 1.0));
    run(w, 95);  // starts at ticks 0, 30, 60, 90 -> 4 swings, 3 or 4 landed by tick 95
    const double hp = w.world().get<Health>(dummy).current;
    REQUIRE((hp == 970.0 || hp == 960.0));
}

TEST_CASE("ranged: projectile is released after the windup at the hero's own speed", "[attack]") {
    SimWorld w(1);
    w.set_events_enabled(true);
    const Entity hero =
        spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 15, 30.0, 1.0).as_ranged(0.3, 20.0));
    const Entity dummy = spawn(w, Command::spawn_unit({20, 0, 0}, {}, 1, 100, 0, 0, 1.0));

    std::vector<SimEvent> ev;
    run(w, 10, &ev);
    REQUIRE(projectile_count(w) == 0);  // still winding up
    REQUIRE(find(ev, Type::AttackStarted) != nullptr);

    run(w, 15, &ev);  // windup (0.3 s = 18 ticks) done
    const SimEvent* launched = find(ev, Type::ProjectileLaunched);
    REQUIRE(launched != nullptr);
    REQUIRE(launched->source == hero);
    REQUIRE(launched->target == dummy);
    REQUIRE(launched->value == 15.0);
    // Copy before running on: run() appends to `ev`, which may reallocate and leave `launched` dangling
    // (the MSVC debug heap poisons freed memory, so this failed there while GCC happened to pass).
    const Entity launched_projectile = launched->projectile;

    // 20 units at 20 u/s = 1 s of flight.
    run(w, 90, &ev);
    REQUIRE(w.world().get<Health>(dummy).current == 85.0);
    const SimEvent* hit = find(ev, Type::ProjectileHit);
    REQUIRE(hit != nullptr);
    REQUIRE(hit->target == dummy);
    REQUIRE(hit->projectile == launched_projectile);
}

TEST_CASE("windup is cancelled (and cooldown refunded) when the target leaves range", "[attack]") {
    SimWorld w(1);
    w.set_events_enabled(true);
    const Entity hero = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 2.0, 5.0).as_melee(0.5));
    const Entity dummy = spawn(w, Command::spawn_unit({1, 0, 0}, {}, 1, 100, 0, 0, 1.0));

    std::vector<SimEvent> ev;
    run(w, 5, &ev);
    REQUIRE(w.world().get<AttackState>(hero).phase == AttackState::kWindup);

    w.world().get<Position>(dummy).value = {50, 0, 0};  // runs away mid-windup
    run(w, 2, &ev);
    REQUIRE(find(ev, Type::AttackCancelled) != nullptr);
    REQUIRE(w.world().get<AttackState>(hero).phase == AttackState::kIdle);
    REQUIRE(w.world().get<CombatStats>(hero).cooldown_remaining_seconds == 0.0);
    REQUIRE(w.world().get<Health>(dummy).current == 100.0);

    // Comes back: the hero starts a fresh attack immediately (cooldown refunded).
    w.world().get<Position>(dummy).value = {1, 0, 0};
    ev.clear();
    run(w, 2, &ev);
    REQUIRE(find(ev, Type::AttackStarted) != nullptr);
}

TEST_CASE("a move order walks past enemies and fights again once it ends", "[attack][move]") {
    SimWorld w(1);
    w.set_events_enabled(true);
    const Entity walker = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 2.0, 1.0).as_melee(0.1));
    const Entity enemy = spawn(w, Command::spawn_unit({10, 0.5, 0}, {}, 1, 100, 0, 0, 1.0));

    // Passes within 0.5 m of the enemy (attack range 2 m) on the way to x = 20.
    std::vector<SimEvent> ev;
    w.tick(SimTick{w.ticks_simulated()}, {Command::move_to(walker, {20, 0, 0}, 5.0)});
    run(w, 300, &ev);
    REQUIRE(w.world().get<Position>(walker).value.x == 20.0);
    REQUIRE(find(ev, Type::AttackStarted) == nullptr);
    REQUIRE(w.world().get<Health>(enemy).current == 100.0);

    // Ordered next to it: the order ends there, and the idle walker attacks on its own.
    ev.clear();
    w.tick(SimTick{w.ticks_simulated()}, {Command::move_to(walker, {11, 0.5, 0}, 5.0)});
    run(w, 200, &ev);
    const SimEvent* started = find(ev, Type::AttackStarted);
    REQUIRE(started != nullptr);
    REQUIRE(started->source == walker);
    REQUIRE(w.world().get<Health>(enemy).current < 100.0);
}

TEST_CASE("a move order drops the swing in progress (no damage, no cooldown cost)", "[attack][move]") {
    SimWorld w(1);
    w.set_events_enabled(true);
    const Entity hero = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 2.0, 5.0).as_melee(0.5));
    const Entity dummy = spawn(w, Command::spawn_unit({1, 0, 0}, {}, 1, 100, 0, 0, 1.0));
    std::vector<SimEvent> ev;
    run(w, 5, &ev);
    REQUIRE(w.world().get<AttackState>(hero).phase == AttackState::kWindup);

    // Still in range of the target, but ordered to walk: the attack is dropped.
    ev.clear();
    w.tick(SimTick{w.ticks_simulated()}, {Command::move_to(hero, {0, 3, 0}, 5.0)});
    run(w, 60, &ev);
    REQUIRE(find(ev, Type::AttackCancelled) != nullptr);
    REQUIRE(find(ev, Type::MeleeHit) == nullptr);
    REQUIRE(w.world().get<Health>(dummy).current == 100.0);
}

TEST_CASE("an attack-move stops to fight the enemy it meets, then walks on to its goal", "[attack][move]") {
    SimWorld w(1);
    w.set_events_enabled(true);
    const Entity walker = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 2.0, 0.5).as_melee(0.1));
    const Entity enemy = spawn(w, Command::spawn_unit({10, 0.5, 0}, {}, 1, 30, 0, 0, 1.0));
    w.tick(SimTick{w.ticks_simulated()}, {Command::attack_move_to(walker, {20, 0, 0}, 5.0)});
    REQUIRE(w.world().has<AttackMove>(walker));

    // Every swing is made standing: no hit lands while the walker has a walk of its own.
    bool hit_while_walking = false;
    bool fought = false;
    for (int i = 0; i < 600 && w.world().has<AttackMove>(walker); ++i) {
        w.tick(SimTick{w.ticks_simulated()});
        for (const SimEvent& e : w.drain_events()) {
            if (e.type == Type::AttackStarted && e.source == walker) {
                fought = true;
                hit_while_walking |= w.world().has<Destination>(walker);  // a chase's last steps count too
            }
        }
    }
    REQUIRE(fought);
    REQUIRE_FALSE(hit_while_walking);
    REQUIRE_FALSE(w.world().is_alive(enemy));
    REQUIRE_FALSE(w.world().has<AttackMove>(walker));  // the order ended at its goal
    REQUIRE(w.world().get<Position>(walker).value.x == 20.0);
}

TEST_CASE("an attack-move acquires enemies within its UnitDef's acquisition range", "[attack][move]") {
    // A footman (acquisition 8 m, attack range 2.5 m) walks past an enemy 6 m to its side: it turns to fight it.
    SimWorld w(1);
    REQUIRE(thalassa::sim::GameData::builtin()->unit(thalassa::sim::kUnitFootman)->acquisition_range == 8.0);
    const auto spawned = w.submit(Command::spawn_from_def(thalassa::sim::kUnitFootman, {0, 0, 0}, thalassa::core::PlayerId{1}, 0));
    const auto enemies = w.submit(Command::spawn_from_def(thalassa::sim::kUnitMeleeCreep, {10, 6, 0}, thalassa::core::PlayerId{2}, 1));
    REQUIRE(spawned.size() == 1);
    REQUIRE(enemies.size() == 1);
    const Entity footman = spawned[0];
    const Entity creep = enemies[0];
    run(w, 1);  // the spatial index knows both
    (void)w.submit(Command::attack_move_to(footman, {20, 0, 0}, 0.0));
    bool chased = false;
    for (int i = 0; i < 120 && !chased; ++i) {
        run(w, 1);
        chased = w.world().has<Chase>(footman) && w.world().get<Chase>(footman).target == creep;
    }
    REQUIRE(chased);
    REQUIRE(w.world().get<AttackMove>(footman).phase == AttackMove::kFighting);

    // The same walk as a plain move order ignores it.
    SimWorld plain(1);
    const Entity walker = plain.submit(Command::spawn_from_def(thalassa::sim::kUnitFootman, {0, 0, 0}, thalassa::core::PlayerId{1}, 0))[0];
    (void)plain.submit(Command::spawn_from_def(thalassa::sim::kUnitMeleeCreep, {10, 6, 0}, thalassa::core::PlayerId{2}, 1));
    run(plain, 1);
    (void)plain.submit(Command::move_to(walker, {20, 0, 0}, 0.0));
    for (int i = 0; i < 120; ++i) {
        run(plain, 1);
        REQUIRE_FALSE(plain.world().has<Chase>(walker));
    }
}

TEST_CASE("a move or attack order replaces an attack-move", "[attack][move]") {
    SimWorld w(1);
    const Entity unit = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 2.0, 1.0));
    const Entity enemy = spawn(w, Command::spawn_unit({30, 0, 0}, {}, 1, 100, 0, 0, 1.0));
    w.tick(SimTick{w.ticks_simulated()}, {Command::attack_move_to(unit, {20, 0, 0}, 5.0)});
    REQUIRE(w.world().has<AttackMove>(unit));
    w.tick(SimTick{w.ticks_simulated()}, {Command::move_to(unit, {0, 5, 0}, 5.0)});
    REQUIRE_FALSE(w.world().has<AttackMove>(unit));
    w.tick(SimTick{w.ticks_simulated()}, {Command::attack_move_to(unit, {20, 0, 0}, 5.0)});
    w.tick(SimTick{w.ticks_simulated()}, {Command::attack_target(unit, enemy, 5.0)});
    REQUIRE_FALSE(w.world().has<AttackMove>(unit));
    REQUIRE(w.world().has<Chase>(unit));
}

TEST_CASE("a move order with an unknown mode is refused and changes nothing", "[attack][move]") {
    SimWorld w(1);
    const Entity unit = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 2.0, 1.0));
    Command bad = Command::move_to(unit, {10, 0, 0}, 5.0);
    bad.unit_type = 2;
    (void)apply_commands(w.world(), {bad});
    REQUIRE_FALSE(w.world().has<Destination>(unit));
}

TEST_CASE("units without a profile keep the legacy instant projectile", "[attack]") {
    SimWorld w(1);
    w.set_events_enabled(true);
    spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 20, 1.0));  // no .as_*()
    spawn(w, Command::spawn_unit({10, 0, 0}, {}, 1, 100, 0, 0, 1.0));
    std::vector<SimEvent> ev;
    run(w, 2, &ev);
    REQUIRE(find(ev, Type::ProjectileLaunched) != nullptr);
    REQUIRE(find(ev, Type::AttackStarted) == nullptr);
}

TEST_CASE("UnitDied is reported with the death position", "[attack]") {
    SimWorld w(1);
    w.set_events_enabled(true);
    spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 500, 3.0, 1.0).as_melee(0.0));
    const Entity victim = spawn(w, Command::spawn_unit({1, 2, 0}, {}, 1, 100, 0, 0, 1.0));
    std::vector<SimEvent> ev;
    run(w, 3, &ev);
    const SimEvent* died = find(ev, Type::UnitDied);
    REQUIRE(died != nullptr);
    REQUIRE(died->target == victim);
    REQUIRE(died->position == thalassa::core::math::Vec3{1, 2, 0});
    REQUIRE_FALSE(w.world().is_alive(victim));
}

TEST_CASE("mixed melee+ranged fight: replay reproduces state AND the exact event stream", "[attack][replay]") {
    ReplayRecorder rec(99, 1.0 / 60.0, 30);
    rec.sim().set_events_enabled(true);

    std::vector<Command> spawns;
    for (int i = 0; i < 6; ++i) {
        const double y = i * 2.0;
        Command a = Command::spawn_unit({-6, y, 0}, {}, 0, 120, 14, 2.0, 0.7);
        Command b = Command::spawn_unit({6, y, 0}, {}, 1, 90, 9, 25.0, 0.8);
        spawns.push_back(i % 2 == 0 ? a.as_melee(0.25) : a.as_ranged(0.2, 30.0));
        spawns.push_back(i % 2 == 0 ? b.as_ranged(0.3, 25.0) : b.as_melee(0.15));
    }
    rec.step(spawns);

    std::vector<SimEvent> recorded;
    auto collect = [&] {
        auto e = rec.sim().drain_events();
        recorded.insert(recorded.end(), e.begin(), e.end());
    };
    collect();
    for (int i = 0; i < 900; ++i) {
        rec.step();
        collect();
    }
    const auto recording = rec.finish();
    REQUIRE(find(recorded, Type::MeleeHit) != nullptr);
    REQUIRE(find(recorded, Type::ProjectileHit) != nullptr);
    REQUIRE(find(recorded, Type::UnitDied) != nullptr);

    ReplayPlayer p(recording);
    std::vector<SimEvent> replayed;
    while (p.step_tick()) {
        auto e = p.drain_events();
        replayed.insert(replayed.end(), e.begin(), e.end());
    }
    REQUIRE_FALSE(p.desynced());
    REQUIRE(p.final_checksum_matches());
    REQUIRE(replayed.size() == recorded.size());
    for (std::size_t i = 0; i < recorded.size(); ++i) {
        REQUIRE(same(recorded[i], replayed[i]));
    }
}

TEST_CASE("attack profile survives replay file serialization", "[attack][replay]") {
    ReplayRecorder rec(5, 1.0 / 60.0, 0);
    (void)rec.submit(Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 2.0, 1.0).as_melee(0.4));
    (void)rec.submit(Command::spawn_unit({4, 0, 0}, {}, 1, 100, 10, 20.0, 1.0).as_ranged(0.35, 18.0));
    for (int i = 0; i < 120; ++i) rec.step();
    const auto r = rec.finish();

    thalassa::core::serialization::ByteWriter w;
    r.serialize(w);
    thalassa::sim::ReplayRecording loaded;
    thalassa::core::serialization::ByteReader reader(w.bytes());
    REQUIRE(loaded.deserialize(reader));

    const auto* cmds = loaded.commands.commands_at(0);
    REQUIRE(cmds != nullptr);
    REQUIRE(cmds->size() == 2);
    REQUIRE((*cmds)[0].attack_kind == 0);
    REQUIRE((*cmds)[0].attack_windup_seconds == 0.4);
    REQUIRE((*cmds)[1].attack_kind == 1);
    REQUIRE((*cmds)[1].projectile_speed == 18.0);

    ReplayPlayer p(loaded);
    while (p.step_tick()) {}
    REQUIRE(p.final_checksum_matches());
}

TEST_CASE("a swing goes on while its target stays within range + the range buffer, and is cancelled beyond it",
          "[attack][backswing]") {
    // Dota's attack range buffer (EconomyRules::attack_range_buffer, 2.5 m in the built-in data): a target that steps
    // away during the windup is still hit; one that gets further than range + buffer is not.
    const double buffer = thalassa::sim::GameData::builtin()->economy().attack_range_buffer;
    REQUIRE(buffer == 2.5);
    for (const bool beyond : {false, true}) {
        SimWorld w(1);
        w.set_events_enabled(true);
        const Entity hero = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 2.0, 5.0).as_melee(0.5));
        const Entity dummy = spawn(w, Command::spawn_unit({1, 0, 0}, {}, 1, 100, 0, 0, 1.0));
        std::vector<SimEvent> ev;
        run(w, 5, &ev);
        REQUIRE(w.world().get<AttackState>(hero).phase == AttackState::kWindup);

        w.world().get<Position>(dummy).value = {beyond ? 2.0 + buffer + 0.5 : 2.0 + buffer - 0.5, 0, 0};
        run(w, 40, &ev);  // past the 0.5 s windup
        if (beyond) {
            REQUIRE(find(ev, Type::AttackCancelled) != nullptr);
            REQUIRE(w.world().get<Health>(dummy).current == 100.0);
        } else {
            REQUIRE(find(ev, Type::AttackCancelled) == nullptr);
            REQUIRE(w.world().get<Health>(dummy).current == 90.0);
        }
        REQUIRE(w.world().get<Position>(hero).value == thalassa::core::math::Vec3{0, 0, 0});  // never walked
    }
}

TEST_CASE("after the hit an attacker finishes its backswing standing, then chases", "[attack][backswing]") {
    SimWorld w(1);
    w.set_events_enabled(true);
    const Entity hero = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 2.0, 1.0).as_melee(0.25));
    w.world().get<thalassa::sim::components::AttackProfile>(hero).backswing_seconds = 0.5;
    const Entity dummy = spawn(w, Command::spawn_unit({1.5, 0, 0}, {}, 1, 100, 0, 0, 1.0));
    w.tick(SimTick{w.ticks_simulated()}, {Command::attack_target(hero, dummy, 5.0)});
    std::vector<SimEvent> ev;
    while (find(ev, Type::MeleeHit) == nullptr) run(w, 1, &ev);
    REQUIRE(w.world().get<AttackState>(hero).phase == AttackState::kBackswing);

    // The target walks off: the hero keeps standing for the backswing (0.5 s = 30 ticks), then goes after it.
    w.world().get<Position>(dummy).value = {8, 0, 0};
    run(w, 28);
    REQUIRE(w.world().get<AttackState>(hero).phase == AttackState::kBackswing);
    REQUIRE(w.world().get<Position>(hero).value == thalassa::core::math::Vec3{0, 0, 0});
    run(w, 10);
    REQUIRE(w.world().get<AttackState>(hero).phase != AttackState::kBackswing);
    REQUIRE(w.world().get<Position>(hero).value.x > 0.0);
    REQUIRE(w.world().has<Chase>(hero));
}

TEST_CASE("an order cancels the backswing at once; a stun ends it", "[attack][backswing]") {
    for (const bool stun : {false, true}) {
        SimWorld w(1);
        w.set_events_enabled(true);
        const Entity hero = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 2.0, 2.0).as_melee(0.2));
        w.world().get<thalassa::sim::components::AttackProfile>(hero).backswing_seconds = 1.0;
        const Entity dummy = spawn(w, Command::spawn_unit({1.5, 0, 0}, {}, 1, 100, 0, 0, 1.0));
        std::vector<SimEvent> ev;
        while (find(ev, Type::MeleeHit) == nullptr) run(w, 1, &ev);
        REQUIRE(w.world().get<AttackState>(hero).phase == AttackState::kBackswing);

        if (stun) {
            w.tick(SimTick{w.ticks_simulated()}, {Command::apply_modifier(hero, 3, dummy, 0.5)});  // 3 = stun
            REQUIRE(w.world().get<AttackState>(hero).phase == AttackState::kIdle);
        } else {
            w.tick(SimTick{w.ticks_simulated()}, {Command::move_to(hero, {0, 5, 0}, 5.0)});
            REQUIRE(w.world().get<AttackState>(hero).phase == AttackState::kIdle);
            REQUIRE(w.world().get<Position>(hero).value.y > 0.0);  // walks on the order's tick
        }
    }
}

TEST_CASE("the backswing never delays the next attack (it is cut to the cooldown)", "[attack][backswing]") {
    SimWorld w(1);
    w.set_events_enabled(true);
    // Windup 0.25 s, 0.6 s between attacks, a backswing that would last 2 s: it lasts the 0.35 s left.
    const Entity hero = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 1000, 1, 2.0, 0.6).as_melee(0.25));
    w.world().get<thalassa::sim::components::AttackProfile>(hero).backswing_seconds = 2.0;
    spawn(w, Command::spawn_unit({1.5, 0, 0}, {}, 1, 1000, 0, 0, 1.0));
    std::vector<SimEvent> ev;
    run(w, 6 * 60, &ev);  // 6 s
    std::size_t hits = 0;
    for (const SimEvent& e : ev) hits += e.type == Type::MeleeHit ? 1u : 0u;
    REQUIRE(hits == 10);  // one every 0.6 s
}

TEST_CASE("GameData carries the backswing and the range buffer and refuses bad values", "[attack][backswing][data]") {
    using thalassa::sim::GameData;
    const auto builtin = GameData::builtin();
    const thalassa::sim::UnitDef* assassin = builtin->unit(107);
    REQUIRE(assassin != nullptr);
    REQUIRE(assassin->attack_backswing_seconds == 0.5);

    // Spawned from the def: the profile has it.
    SimWorld w(1);
    const Entity hero = w.submit(Command::spawn_from_def(107, {0, 0, 0}, thalassa::core::PlayerId{1}, 0)).at(0);
    REQUIRE(w.world().get<thalassa::sim::components::AttackProfile>(hero).backswing_seconds == 0.5);

    // Round trip through the bytes keeps both.
    const auto copy = GameData::deserialize(builtin->serialize());
    REQUIRE(copy != nullptr);
    REQUIRE(copy->hash() == builtin->hash());

    thalassa::sim::UnitDef bad = *assassin;
    bad.attack_backswing_seconds = -0.1;
    CHECK(GameData::create({bad}, builtin->modifiers()) == nullptr);
    thalassa::sim::EconomyRules rules = builtin->economy();
    rules.attack_range_buffer = -1.0;
    CHECK(thalassa::sim::test::data_of({}, {}, rules) == nullptr);
}

TEST_CASE("a unit ordered to attack while walking stops where it stands and fights standing", "[attack][move]") {
    // An attack order (or an attack-move finding a target) ends the walk: the unit must not keep the walk's velocity
    // and slide on while it attacks (it did: only the Destination was removed).
    for (const bool attack_move : {false, true}) {
        SimWorld w(1);
        w.set_events_enabled(true);
        const Entity hero = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 6.0, 1.0).as_ranged(0.3, 30.0));
        const Entity enemy = spawn(w, Command::spawn_unit({3, 4, 0}, {}, 1, 1000, 0, 0, 1.0));
        w.tick(SimTick{w.ticks_simulated()}, {Command::move_to(hero, {0, 40, 0}, 5.0)});  // walks past it...
        run(w, 6);
        const Command order = attack_move ? Command::attack_move_to(hero, {0, 40, 0}, 5.0)
                                          : Command::attack_target(hero, enemy, 5.0);  // ...then is told to fight
        w.tick(SimTick{w.ticks_simulated()}, {order});
        run(w, 2);
        const thalassa::core::math::Vec3 stopped = w.world().get<Position>(hero).value;
        std::vector<SimEvent> ev;
        run(w, 120, &ev);  // two seconds of shooting
        REQUIRE(find(ev, Type::ProjectileLaunched) != nullptr);
        REQUIRE(w.world().get<Position>(hero).value == stopped);
    }
}

TEST_CASE("an attack projectile hits only its target: a unit in its way is not hurt", "[attack][projectile]") {
    SimWorld w(1);
    w.set_events_enabled(true);
    const Entity shooter = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 12.0, 5.0).as_ranged(0.1, 12.0));
    const Entity target = spawn(w, Command::spawn_unit({10, 0, 0}, {}, 1, 100, 0, 0, 1.0));
    const Entity blocker = spawn(w, Command::spawn_unit({5, 0, 0}, {}, 1, 100, 0, 0, 1.0));  // right on the line
    w.tick(SimTick{w.ticks_simulated()}, {Command::attack_target(shooter, target, 5.0)});
    std::vector<SimEvent> ev;
    run(w, 90, &ev);  // windup + 10 m at 12 m/s
    const SimEvent* hit = find(ev, Type::ProjectileHit);
    REQUIRE(hit != nullptr);
    REQUIRE(hit->target == target);
    REQUIRE(w.world().get<Health>(target).current == 90.0);
    REQUIRE(w.world().get<Health>(blocker).current == 100.0);
}

TEST_CASE("an attack projectile follows its target", "[attack][projectile]") {
    SimWorld w(1);
    w.set_events_enabled(true);
    const Entity shooter = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 12.0, 5.0).as_ranged(0.1, 12.0));
    const Entity target = spawn(w, Command::spawn_unit({10, 0, 0}, {}, 1, 100, 0, 0, 1.0));
    w.tick(SimTick{w.ticks_simulated()}, {Command::attack_target(shooter, target, 5.0)});
    std::vector<SimEvent> ev;
    while (find(ev, Type::ProjectileLaunched) == nullptr) run(w, 1, &ev);
    w.tick(SimTick{w.ticks_simulated()}, {Command::move_to(target, {10, 8, 0}, 4.0)});  // sidesteps in flight
    run(w, 120, &ev);
    REQUIRE(w.world().get<Health>(target).current == 90.0);  // still hit
}

TEST_CASE("an attack projectile whose target dies in flight fizzles", "[attack][projectile]") {
    SimWorld w(1);
    w.set_events_enabled(true);
    const Entity shooter = spawn(w, Command::spawn_unit({0, 0, 0}, {}, 0, 100, 10, 12.0, 5.0).as_ranged(0.1, 12.0));
    const Entity target = spawn(w, Command::spawn_unit({10, 0, 0}, {}, 1, 100, 0, 0, 1.0));
    const Entity behind = spawn(w, Command::spawn_unit({11, 0, 0}, {}, 1, 100, 0, 0, 1.0));
    w.tick(SimTick{w.ticks_simulated()}, {Command::attack_target(shooter, target, 5.0)});
    std::vector<SimEvent> ev;
    while (find(ev, Type::ProjectileLaunched) == nullptr) run(w, 1, &ev);
    w.world().get<Health>(target).current = 0.0;  // killed by someone else
    run(w, 120, &ev);
    REQUIRE(find(ev, Type::ProjectileHit) == nullptr);
    REQUIRE(projectile_count(w) == 0);
    REQUIRE(w.world().get<Health>(behind).current == 100.0);
}
