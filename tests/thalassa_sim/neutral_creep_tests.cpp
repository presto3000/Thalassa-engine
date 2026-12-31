// Neutral creeps (docs/neutral_creeps.md): the built-in rows, their team (components::kNeutralTeam), their rewards
// (gold to the last hitter of either team, XP shared by the heroes of both teams), their AI (calm until attacked, the
// camp aggroes together, leash, the walk home; systems/neutrals.hpp) and the camps (schedule, spawn area, data).

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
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

constexpr std::uint32_t kNoPlayer = 0;  // neutral creeps belong to no player

// A copy of a built-in UnitDef row (guarded: GCC's null analysis flags row->field in release builds, see CLAUDE.md).
sim::UnitDef builtin_unit(std::uint32_t id) {
    const sim::UnitDef* row = sim::GameData::builtin()->unit(id);
    REQUIRE(row != nullptr);
    return row != nullptr ? *row : sim::UnitDef{};
}

// The rows of a GameData table as a list (to build a changed copy).
// The built-in content with other camp times (seconds).
std::shared_ptr<const sim::GameData> neutral_data(double first_spawn, double respawn) {
    sim::GameDataTables tables = sim::GameData::builtin()->tables();
    tables.economy.neutral_first_spawn_seconds = first_spawn;
    tables.economy.neutral_respawn_seconds = respawn;
    tables.waves.clear();
    auto data = sim::GameData::create(std::move(tables));
    REQUIRE(data != nullptr);
    return data;
}

struct Match {
    Match() : world(1) {}
    explicit Match(std::shared_ptr<const sim::GameData> data) : world(1) { world.set_game_data(std::move(data)); }
    SimWorld world;
    // An order or map setup applied now (routed by the next tick); returns what it spawned.
    std::vector<Entity> order_now(const Command& command) { return world.submit(command); }
    void order(const Command& command) { (void)world.submit(command); }
    const comp::NeutralAI& ai(Entity e) { return world.world().get<comp::NeutralAI>(e); }
    Vec3 position(Entity e) { return world.world().get<comp::Position>(e).value; }
    // The living neutral creeps, in entity order.
    std::vector<Entity> neutrals() {
        std::vector<Entity> out;
        const auto& w = world.world();
        w.each<comp::NeutralAI>([&](Entity e, const comp::NeutralAI&) {
            if (w.has<comp::Health>(e) && w.get<comp::Health>(e).current > 0.0) out.push_back(e);
        });
        return out;
    }
    void tick() { world.tick(SimTick{world.ticks_simulated()}, {}); }
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) tick();
    }
    Entity spawn(std::uint32_t def, Vec3 p, int team, std::uint32_t player) {
        const sim::CommandContext ctx = world.command_context();
        return sim::apply_commands(world.world(), {Command::spawn_from_def(def, p, PlayerId{player}, team)}, &ctx).at(0);
    }
    Entity neutral(std::uint32_t def, Vec3 p) { return spawn(def, p, comp::kNeutralTeam, kNoPlayer); }
    void kill(Entity killer, Entity victim) {
        (void)sim::apply_damage(world.world(), sim::make_damage(world.world(), killer, victim, 1.0e6, comp::DamageType::Pure));
        tick();
    }
    double health(Entity e) { return world.world().get<comp::Health>(e).current; }
    double max_health(Entity e) { return world.world().get<comp::Health>(e).max; }
    int gold(std::uint32_t player) { return sim::gold_of(world.world(), PlayerId{player}); }
    int xp(Entity e) { return world.world().get<comp::Experience>(e).xp; }
    const comp::Wallet& wallet(std::uint32_t player) {
        return world.world().get<comp::Wallet>(sim::find_wallet(world.world(), PlayerId{player}));
    }
};

}  // namespace

TEST_CASE("neutral creeps: the built-in wasp and small dinosaur are melee neutral creeps with rewards", "[neutral][gamedata]") {
    const sim::UnitDef wasp = builtin_unit(sim::kUnitWasp);
    const sim::UnitDef dinosaur = builtin_unit(sim::kUnitSmallDinosaur);
    for (const sim::UnitDef& def : {wasp, dinosaur}) {
        CHECK(def.kind == static_cast<std::uint32_t>(comp::UnitKind::NeutralCreep));
        CHECK(def.attack_kind == comp::AttackProfile::kMelee);
        CHECK(def.attack_windup_seconds > 0.0);
        CHECK(def.bounty_min > 0);
        CHECK(def.bounty_max >= def.bounty_min);
        CHECK(def.xp_bounty > 0);
        CHECK(def.team_bounty == 0);
        for (const std::uint32_t ability : def.abilities) CHECK(ability == 0);
    }
    // The medium camp's creep is the tougher one.
    CHECK(dinosaur.max_health > wasp.max_health);
    CHECK(dinosaur.xp_bounty > wasp.xp_bounty);
}

TEST_CASE("neutral creeps: spawned on the neutral team, without experience or a wallet", "[neutral][spawn]") {
    Match m;
    const Entity wasp = m.neutral(sim::kUnitWasp, at(0, 0));
    const auto& w = m.world.world();

    const auto& teamid = w.get<comp::Team>(wasp).id;
    CHECK(teamid == comp::kNeutralTeam);

    CHECK(w.get<comp::UnitInfo>(wasp).def_id == sim::kUnitWasp);
    CHECK(w.get<comp::UnitInfo>(wasp).kind == static_cast<std::uint32_t>(comp::UnitKind::NeutralCreep));
    CHECK(m.max_health(wasp) == 300.0);
    CHECK_FALSE(w.has<comp::Experience>(wasp));
    CHECK_FALSE(sim::find_wallet(w, PlayerId{kNoPlayer}).is_valid());
    REQUIRE(w.has<comp::NeutralAI>(wasp));  // its behavior: idle at home, where it spawned
    CHECK(m.ai(wasp).state == comp::NeutralAI::kIdle);
    CHECK(m.ai(wasp).home == at(0, 0));
    CHECK_FALSE(w.has<comp::NeutralAI>(m.spawn(sim::kUnitMeleeCreep, at(5, 0), 0, 9)));
}

TEST_CASE("neutral creeps: the last hitter of either team gets the gold, the heroes of both teams share the XP", "[neutral][economy][xp]") {
    Match m;
    const Entity radiant = m.spawn(sim::kUnitFootman, at(-3, 0), 0, 1);
    const Entity dire = m.spawn(sim::kUnitFootman, at(3, 0), 1, 2);
    const Entity far_hero = m.spawn(sim::kUnitArcher, at(500, 0), 0, 3);

    m.kill(radiant, m.neutral(sim::kUnitWasp, at(0, 6)));
    const int radiant_paid = m.gold(1) - 600;
    CHECK(radiant_paid >= 18);
    CHECK(radiant_paid <= 22);
    CHECK(m.gold(2) == 600);
    CHECK(m.xp(radiant) == 20);  // 40 split by the two heroes near the death, whatever their team
    CHECK(m.xp(dire) == 20);
    CHECK(m.xp(far_hero) == 0);
    CHECK(m.wallet(1).last_hits == 1);
    CHECK(m.wallet(1).denies == 0);

    m.kill(dire, m.neutral(sim::kUnitSmallDinosaur, at(0, 6)));
    const int dire_paid = m.gold(2) - 600;
    CHECK(dire_paid >= 30);
    CHECK(dire_paid <= 36);
    CHECK(m.xp(radiant) == 20 + 31);
    CHECK(m.xp(dire) == 20 + 31);
}

TEST_CASE("neutral creeps: a neutral killing a neutral or a hero pays nobody", "[neutral][economy]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(0, 0), 0, 1);
    const Entity wasp = m.neutral(sim::kUnitWasp, at(2, 0));
    m.kill(wasp, m.neutral(sim::kUnitSmallDinosaur, at(4, 0)));  // a neutral's own side: no deny, no reward
    CHECK(m.gold(1) == 600);
    CHECK(m.xp(hero) == 62);  // the only hero near the death gets all of its XP
    m.kill(wasp, hero);
    CHECK(m.wallet(1).deaths == 1);
    CHECK(m.gold(1) == 600);
}

TEST_CASE("neutral creeps: calm neutrals and the units next to them leave each other alone", "[neutral][ai]") {
    Match m;
    const Entity wasp = m.neutral(sim::kUnitWasp, at(0, 0));
    const Entity dino = m.neutral(sim::kUnitSmallDinosaur, at(1.5, 0));     // another neutral in reach
    const Entity hero = m.spawn(sim::kUnitFootman, at(-2, 0), 0, 1);       // an idle hero in reach
    const Entity creep = m.spawn(sim::kUnitMeleeCreep, at(3.5, 0), 0, 9);   // an idle lane creep in reach
    const Entity walker = m.spawn(sim::kUnitFootman, at(-10, 2), 0, 2);  // all on team 0: only neutrals to fight
    m.order(Command::attack_move_to(walker, at(10, 2), 6.0));              // attack-moves right past the camp
    m.run(300);
    for (const Entity e : {wasp, dino, hero, creep, walker}) CHECK(m.health(e) == m.max_health(e));
    CHECK(m.ai(wasp).state == comp::NeutralAI::kIdle);
    CHECK(m.ai(dino).state == comp::NeutralAI::kIdle);
}

TEST_CASE("neutral creeps: attacked, the whole camp goes after the attacker and fights only it", "[neutral][ai]") {
    Match m;
    const Entity wasp = m.neutral(sim::kUnitWasp, at(0, 0));
    const Entity mate = m.neutral(sim::kUnitWasp, at(1.5, 0.5));            // same camp (homes within 4 m)
    const Entity other_camp = m.neutral(sim::kUnitWasp, at(30, 0));
    const Entity attacker = m.spawn(sim::kUnitFootman, at(-3, 0), 0, 1);
    const Entity bystander = m.spawn(sim::kUnitFootman, at(1, -2), 1, 2);   // next to the camp, attacks nobody
    m.order(Command::attack_target(attacker, wasp, 6.0));
    m.run(120);
    CHECK(m.ai(wasp).state == comp::NeutralAI::kAggro);
    CHECK(m.ai(wasp).target == attacker);
    CHECK(m.ai(mate).state == comp::NeutralAI::kAggro);
    CHECK(m.ai(mate).target == attacker);
    CHECK(m.ai(other_camp).state == comp::NeutralAI::kIdle);
    CHECK(m.health(attacker) < m.max_health(attacker));
    // The bystander auto-attacks the now fighting wasps (fair game), but they keep to their target.
    CHECK(m.health(bystander) == m.max_health(bystander));
    CHECK(m.health(other_camp) == m.max_health(other_camp));
}

TEST_CASE("neutral creeps: a target that runs past the leash is let go; the camp walks home and calms down", "[neutral][ai]") {
    Match m;
    const Entity wasp = m.neutral(sim::kUnitWasp, at(0, 0));
    const Entity hero = m.spawn(sim::kUnitFootman, at(-3, 0), 0, 1);
    m.order(Command::attack_target(hero, wasp, 6.0));
    for (int i = 0; i < 300 && m.ai(wasp).state != comp::NeutralAI::kAggro; ++i) m.tick();
    REQUIRE(m.ai(wasp).state == comp::NeutralAI::kAggro);
    m.order(Command::move_to(hero, at(-40, 0), 6.0));  // faster than the wasp (6 vs 5 m/s): it gets away
    bool returned = false;
    for (int i = 0; i < 600 && m.ai(wasp).state != comp::NeutralAI::kIdle; ++i) {
        m.tick();
        returned = returned || m.ai(wasp).state == comp::NeutralAI::kReturning;
    }
    CHECK(returned);
    CHECK(m.ai(wasp).state == comp::NeutralAI::kIdle);
    CHECK((m.position(wasp) - at(0, 0)).length() <= 1.0);
    CHECK_FALSE(m.world.world().has<comp::Chase>(wasp));
    // Gone from the fight, the hero (6 m/s) is far beyond the leash (8 m from the camp).
    CHECK((m.position(hero) - at(0, 0)).length() > 8.0);
}

TEST_CASE("neutral creeps: when their target dies the camp walks home; attacked again on the way, it fights again", "[neutral][ai]") {
    Match m;
    const Entity wasp = m.neutral(sim::kUnitWasp, at(0, 0));
    const Entity first = m.spawn(sim::kUnitFootman, at(-3, 0), 0, 1);
    m.order(Command::attack_target(first, wasp, 6.0));
    for (int i = 0; i < 300 && m.ai(wasp).state != comp::NeutralAI::kAggro; ++i) m.tick();
    REQUIRE(m.ai(wasp).state == comp::NeutralAI::kAggro);
    m.world.world().get<comp::Health>(first).current = 0.0;  // dies to nothing in particular
    m.run(2);
    CHECK(m.ai(wasp).state != comp::NeutralAI::kAggro);

    const Entity second = m.spawn(sim::kUnitArcher, at(-6, 0), 1, 2);  // ranged: shoots from afar
    m.order(Command::attack_target(second, wasp, 6.0));
    for (int i = 0; i < 300 && m.ai(wasp).target != second; ++i) m.tick();
    CHECK(m.ai(wasp).state == comp::NeutralAI::kAggro);
    CHECK(m.ai(wasp).target == second);
}

TEST_CASE("neutral creeps: a fighting neutral is fair game: idle lane creeps near it join in", "[neutral][ai]") {
    Match m;
    const Entity wasp = m.neutral(sim::kUnitWasp, at(0, 0));
    // One team, so nothing but the wasp is worth a shot (projectiles hit the first enemy on their way).
    const Entity hero = m.spawn(sim::kUnitArcher, at(-2, 0), 1, 1);       // in the wasp's reach: it need not walk
    const Entity creep = m.spawn(sim::kUnitMeleeCreep, at(1.5, 1.5), 1, 9);  // idle, in reach of the wasp
    m.run(60);
    CHECK(m.health(wasp) == m.max_health(wasp));  // calm: the creep leaves it alone
    m.order(Command::attack_target(hero, wasp, 6.0));
    bool creep_hit_it = false;
    for (int i = 0; i < 300 && !creep_hit_it; ++i) {
        m.tick();
        const auto& w = m.world.world();
        creep_hit_it = w.is_alive(wasp) && w.has<comp::LastAttacker>(wasp) && w.get<comp::LastAttacker>(wasp).attacker == creep;
    }
    CHECK(creep_hit_it);
}

TEST_CASE("neutral camps: on the schedule the first creeps come at 1:00, around the camp's center", "[neutral][camps]") {
    Match m;
    const Vec3 center = at(10, 10);
    (void)m.order_now(Command::spawn_camp(sim::kCampWasps, center, 3.0));
    m.run(3600);  // the first 60 s
    CHECK(m.neutrals().empty());
    m.tick();     // the tick that starts at 60 s
    const std::vector<Entity> wasps = m.neutrals();
    REQUIRE(wasps.size() == 3);
    for (const Entity e : wasps) {
        CHECK(m.world.world().get<comp::UnitInfo>(e).def_id == sim::kUnitWasp);
        CHECK(m.world.world().get<comp::Team>(e).id == comp::kNeutralTeam);
        CHECK((m.ai(e).home - center).length() <= 2.0);
        CHECK(m.ai(e).home == m.position(e));
    }
}

TEST_CASE("neutral camps: a new set every interval only while the spawn area is empty", "[neutral][camps]") {
    Match m(neutral_data(1.0, 1.0));  // first spawn at 1 s, then every second (60 ticks)
    const Vec3 center = at(0, 0);
    (void)m.order_now(Command::spawn_camp(sim::kCampSmallDinosaurs, center, 3.0, 0.0));  // at once
    m.tick();
    REQUIRE(m.neutrals().size() == 2);
    m.run(130);
    CHECK(m.neutrals().size() == 2);  // the first set still stands in the area: no new one

    // Pulled out of the area (a stack): the next spawn adds a set.
    for (const Entity e : m.neutrals()) m.world.world().get<comp::Position>(e).value.y += 20.0;
    m.run(61);
    CHECK(m.neutrals().size() == 4);

    // A hero standing in the area blocks it, even with the camp's own creeps dead.
    for (const Entity e : m.neutrals()) m.world.world().get<comp::Health>(e).current = 0.0;
    const Entity hero = m.spawn(sim::kUnitFootman, center + at(1, 0), 0, 1);
    m.run(130);
    CHECK(m.neutrals().empty());
    m.world.world().get<comp::Position>(hero).value = at(30, 0);
    m.run(61);
    CHECK(m.neutrals().size() == 2);
}

TEST_CASE("neutral camps: a camp made later waits for the next schedule moment", "[neutral][camps]") {
    Match m(neutral_data(1.0, 1.0));  // moments at ticks 60, 120, 180 ...
    m.run(90);
    (void)m.order_now(Command::spawn_camp(sim::kCampWasps, at(0, 0), 3.0));
    m.run(30);  // ticks 90-119
    CHECK(m.neutrals().empty());
    m.tick();   // tick 120
    CHECK(m.neutrals().size() == 3);
}

TEST_CASE("neutral camps: SpawnCamp needs a known camp type and a sane area", "[neutral][camps]") {
    Match m;
    CHECK(m.order_now(Command::spawn_camp(9999, at(0, 0), 3.0, 0.0)).empty());
    CHECK(m.order_now(Command::spawn_camp(sim::kCampWasps, at(0, 0), 0.0, 0.0)).empty());
    CHECK(m.order_now(Command::spawn_camp(sim::kCampWasps, at(0, 0), 500.0, 0.0)).empty());
    const std::vector<Entity> camp = m.order_now(Command::spawn_camp(sim::kCampWasps, at(0, 0), 3.0, 0.0));
    REQUIRE(camp.size() == 1);
    CHECK(m.world.world().get<comp::NeutralCamp>(camp[0]).def == sim::kCampWasps);
    CHECK_FALSE(m.world.world().has<comp::Position>(camp[0]));  // not a unit: never drawn, never in the way
}

TEST_CASE("neutral camps: GameData checks camps and neutral rules and keeps them", "[neutral][camps][gamedata]") {
    const sim::GameData& base = *sim::GameData::builtin();
    const auto copy = sim::GameData::deserialize(base.serialize());
    REQUIRE(copy);
    CHECK(copy->hash() == base.hash());
    REQUIRE(copy->camp(sim::kCampWasps) != nullptr);
    CHECK(copy->camps().size() == 2);
    CHECK(copy->economy().neutral_leash_radius == 8.0);
    CHECK(copy->economy().neutral_first_spawn_seconds == 60.0);

    const auto with = [&](std::vector<sim::CampDef> camps, sim::EconomyRules economy) {
        sim::GameDataTables tables = base.tables();
        tables.economy = economy;
        tables.camps = std::move(camps);
        tables.waves.clear();
        return sim::GameData::create(std::move(tables));
    };
    sim::CampDef camp;
    camp.id = 1;
    camp.name = "camp";
    camp.units[0] = sim::kUnitWasp;
    CHECK(with({camp}, base.economy()) != nullptr);
    sim::CampDef lane = camp;
    lane.units[1] = sim::kUnitMeleeCreep;  // not a neutral creep
    CHECK(with({lane}, base.economy()) == nullptr);
    sim::CampDef unknown = camp;
    unknown.units[1] = 9999;
    CHECK(with({unknown}, base.economy()) == nullptr);
    sim::CampDef empty = camp;
    empty.units[0] = 0;
    CHECK(with({empty}, base.economy()) == nullptr);
    CHECK(with({camp, camp}, base.economy()) == nullptr);  // repeated id
    sim::EconomyRules rules = base.economy();
    rules.neutral_leash_radius = -1.0;
    CHECK(with({camp}, rules) == nullptr);
    rules = base.economy();
    rules.neutral_respawn_seconds = 0.0;  // a spawn every tick
    CHECK(with({camp}, rules) == nullptr);
}

TEST_CASE("neutral camps: camps and neutral fights survive snapshots and replay exactly", "[neutral][replay]") {
    auto play = [](Match& m) {
        (void)m.order_now(Command::spawn_camp(sim::kCampWasps, at(0, 0), 3.0, 0.0));
        (void)m.order_now(Command::spawn_camp(sim::kCampSmallDinosaurs, at(20, 0), 3.0));
        m.tick();
        const Entity hero = m.spawn(sim::kUnitFootman, at(-4, 0), 0, 1);
        m.order(Command::attack_target(hero, m.neutrals().at(0), 6.0));
        m.run(240);
        m.order(Command::move_to(hero, at(-30, 0), 6.0));
        m.run(120);
    };
    Match a(neutral_data(1.0, 1.0)), b(neutral_data(1.0, 1.0));
    play(a);
    play(b);
    CHECK(sim::world_checksum(a.world) == sim::world_checksum(b.world));

    core::serialization::ByteWriter w;
    sim::save_world(a.world, w);
    SimWorld c(1);
    c.set_game_data(a.world.game_data());
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(c, r);
    CHECK(sim::world_checksum(c) == sim::world_checksum(a.world));
    for (int i = 0; i < 200; ++i) {
        a.tick();
        c.tick(SimTick{c.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(c) == sim::world_checksum(a.world));
}

TEST_CASE("neutral camps: a recorded match with camps, pulls and a leash plays back exactly", "[neutral][replay]") {
    sim::ReplayRecorder rec(7, 1.0 / 60.0, 30);
    rec.set_game_data(neutral_data(1.0, 2.0));
    (void)rec.submit(Command::spawn_camp(sim::kCampWasps, at(0, 0), 3.0));           // on the schedule: 1 s, 3 s ...
    (void)rec.submit(Command::spawn_camp(sim::kCampSmallDinosaurs, at(15, 0), 3.0, 0.0));  // at once
    const Entity hero = rec.submit(Command::spawn_from_def(sim::kUnitFootman, at(-5, 0), PlayerId{1}, 0)).at(0);
    for (int i = 0; i < 90; ++i) rec.step();
    (void)rec.submit(Command::attack_move_to(hero, at(20, 0), 6.0));  // walks past the calm camps
    for (int i = 0; i < 120; ++i) rec.step();
    const std::vector<Entity> neutrals = [&] {
        std::vector<Entity> out;
        rec.sim().world().each<comp::NeutralAI>([&](Entity e, const comp::NeutralAI&) { out.push_back(e); });
        return out;
    }();
    REQUIRE_FALSE(neutrals.empty());
    (void)rec.submit(Command::attack_target(hero, neutrals.front(), 6.0));  // the pull
    for (int i = 0; i < 120; ++i) rec.step();
    (void)rec.submit(Command::move_to(hero, at(-40, 0), 6.0));           // run: the camp is leashed and walks home
    for (int i = 0; i < 300; ++i) rec.step();
    const sim::ReplayRecording recording = rec.finish();
    sim::ReplayPlayer player(recording);
    while (player.step_tick()) {}
    CHECK(player.final_checksum_matches());
}
