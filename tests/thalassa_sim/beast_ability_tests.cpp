// The Beast's kit (UnitDef 101) and the mechanics it brought: cast points, leaps, modifier stacks per level
// (docs/beast_abilities.md).
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "test_game_data.hpp"
#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/nav/nav_map.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/stats.hpp"

using namespace thalassa;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::CastResult;
using sim::Command;
using sim::SimEvent;
using sim::SimWorld;
namespace comp = sim::components;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

constexpr std::uint32_t kRoar = 0;    // slots of the Beast
constexpr std::uint32_t kFury = 1;
constexpr std::uint32_t kPounce = 2;
constexpr std::uint32_t kFrenzy = 3;

struct Den {
    SimWorld world{3};
    Den() { world.set_events_enabled(true); }
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    void run(int n) { for (int i = 0; i < n; ++i) tick(); }

    // A Beast with every slot at `level` (the ultimate capped at its max), full mana.
    Entity beast(Vec3 p, int team, std::uint32_t level = 1) {
        const Entity e = world.submit(Command::spawn_from_def(sim::kUnitFootman, p, player(team), team)).at(0);
        comp::Abilities& slots = world.world().get<comp::Abilities>(e);
        for (std::uint32_t i = 0; i < comp::kMaxAbilitySlots; ++i) {
            const sim::AbilityDef* def = world.game_data()->ability(slots.id[i]);  // guarded: GCC's null analysis
            slots.level[i] = def != nullptr ? std::min(level, def->max_level) : 0u;
        }
        comp::Mana& mana = world.world().get<comp::Mana>(e);
        mana.max = mana.current = 1000.0;
        return e;
    }
    Entity dummy(Vec3 p, int team) {  // a sturdy target that does not fight back
        return world.submit(Command::spawn_unit(p, player(team), team, 5000.0, 0.0, 0.0, 1.0)).at(0);
    }
    static core::PlayerId player(int team) { return core::PlayerId{static_cast<std::uint32_t>(team + 1)}; }
    double hp(Entity e) const { return world.world().get<comp::Health>(e).current; }
    double mana(Entity e) const { return world.world().get<comp::Mana>(e).current; }
    Vec3 pos(Entity e) const { return world.world().get<comp::Position>(e).value; }
    std::uint32_t flags(Entity e) const { return sim::get_stats(world.world(), e).state_flags; }
    std::vector<SimEvent> events(SimEvent::Type type) {
        std::vector<SimEvent> out;
        for (const SimEvent& ev : world.drain_events()) {
            if (ev.type == type) out.push_back(ev);
        }
        return out;
    }
};

}  // namespace

TEST_CASE("beast: four abilities with Dota levels; the ultimate at hero levels 6 / 12 / 18", "[ability][beast]") {
    const sim::GameData& data = *sim::GameData::builtin();
    const sim::UnitDef& beast = *data.unit(sim::kUnitFootman);
    CHECK(beast.abilities[kRoar] == sim::kAbilitySavageRoar);
    CHECK(beast.abilities[kFury] == sim::kAbilityRendingFury);
    CHECK(beast.abilities[kPounce] == sim::kAbilityPounce);
    CHECK(beast.abilities[kFrenzy] == sim::kAbilityPrimalFrenzy);
    for (const std::uint32_t id : beast.abilities) {
        const sim::AbilityDef& def = *data.ability(id);
        CHECK(def.cast_point_seconds > 0.0);  // every one is timed to its animation
        const bool ultimate = id == sim::kAbilityPrimalFrenzy;
        CHECK(def.max_level == (ultimate ? 3u : 4u));
        CHECK(def.unlock_level == (ultimate ? 6u : 1u));
        CHECK(def.level_step == (ultimate ? 6u : 2u));
    }
    // Every level hits harder (or lasts longer) and the ultimate's frenzy grows by a stack.
    const sim::AbilityNumbers fury1 = sim::ability_numbers(*data.ability(sim::kAbilityRendingFury), 1);
    const sim::AbilityNumbers fury4 = sim::ability_numbers(*data.ability(sim::kAbilityRendingFury), 4);
    CHECK(fury4.damage > fury1.damage);
    CHECK(fury4.modifier_seconds > fury1.modifier_seconds);
    CHECK(fury4.cooldown_seconds < fury1.cooldown_seconds);
    CHECK(sim::ability_numbers(*data.ability(sim::kAbilityPrimalFrenzy), 1).modifier_stacks == 1);
    CHECK(sim::ability_numbers(*data.ability(sim::kAbilityPrimalFrenzy), 3).modifier_stacks == 3);
}

TEST_CASE("cast point: the cast happens after its wind-up and is paid then", "[ability][beast][cast]") {
    Den d;
    const Entity beast = d.beast(at(0, 0), 0);
    const Entity foe = d.dummy(at(4, 0), 1);
    const double mana = d.mana(beast);
    (void)d.world.drain_events();

    d.tick({Command::cast_ability(beast, kRoar)});
    const std::vector<SimEvent> started = d.events(SimEvent::Type::CastStarted);
    REQUIRE(started.size() == 1);
    CHECK(started[0].value == sim::kAbilitySavageRoar);
    CHECK(started[0].value2 == 0.4);
    CHECK(d.world.world().has<comp::Casting>(beast));
    CHECK(d.hp(foe) == 5000.0);   // nothing yet
    CHECK(d.mana(beast) >= mana);  // not paid yet (mana regenerates)

    std::uint64_t cast_tick = 0;
    for (int i = 0; i < 30 && cast_tick == 0; ++i) {
        d.tick();
        for (const SimEvent& ev : d.world.drain_events()) {
            if (ev.type == SimEvent::Type::AbilityCast) cast_tick = ev.tick;
        }
    }
    CHECK(cast_tick - started[0].tick == 24);  // 0.4 s at 60 Hz
    CHECK(d.hp(foe) < 5000.0);
    CHECK(d.mana(beast) < mana - 39.0);
    CHECK(sim::speed_scale(d.world.world(), foe) < 1.0);  // slowed
    CHECK_FALSE(d.world.world().has<comp::Casting>(beast));
    CHECK(d.world.world().get<comp::Abilities>(beast).cooldown_ticks[kRoar] > 0);
}

TEST_CASE("cast point: an order, a stun or a silence interrupts it at no cost", "[ability][beast][cast]") {
    Den d;
    const Entity beast = d.beast(at(0, 0), 0);
    const Entity foe = d.dummy(at(4, 0), 1);
    for (int way = 0; way < 4; ++way) {
        d.tick({Command::cast_ability(beast, kRoar)});
        const double mana = d.mana(beast);
        d.run(5);
        std::vector<Command> cut;
        if (way == 0) cut.push_back(Command::move_to(beast, at(-3, 0), 6.0));
        if (way == 1) cut.push_back(Command::attack_target(beast, foe, 6.0));
        if (way == 2) cut.push_back(Command::apply_modifier(beast, sim::kModStun, Entity{}, 0.2));
        if (way == 3) cut.push_back(Command::apply_modifier(beast, sim::kModSilence, Entity{}, 0.2));
        (void)d.world.drain_events();
        d.tick(cut);  // a stun / silence applied by a command is seen by casting_system in the same tick
        const std::vector<SimEvent> failed = d.events(SimEvent::Type::AbilityFailed);
        INFO("way " << way);
        REQUIRE(failed.size() == 1);
        CHECK(failed[0].value == static_cast<double>(CastResult::Interrupted));
        CHECK_FALSE(d.world.world().has<comp::Casting>(beast));
        CHECK(d.mana(beast) >= mana);  // nothing paid
        CHECK(d.world.world().get<comp::Abilities>(beast).cooldown_ticks[kRoar] == 0);
        d.run(30);
        CHECK(d.events(SimEvent::Type::AbilityCast).empty());  // and it never happens later
        d.world.world().get<comp::Position>(beast).value = at(0, 0);
        if (d.world.world().has<comp::Chase>(beast)) d.world.world().remove<comp::Chase>(beast);
        if (d.world.world().has<comp::Destination>(beast)) d.world.world().remove<comp::Destination>(beast);
    }
}

TEST_CASE("cast point: the caster stops, and does not attack while winding up", "[ability][beast][cast]") {
    Den d;
    const Entity beast = d.beast(at(0, 0), 0);
    const Entity foe = d.dummy(at(2, 0), 1);  // in attack range
    d.tick({Command::move_to(beast, at(10, 10), 6.0)});
    (void)d.world.drain_events();
    d.tick({Command::cast_ability(beast, kFury, foe)});
    CHECK_FALSE(d.world.world().has<comp::Destination>(beast));  // the walk ended
    const Vec3 stood = d.world.world().get<comp::Position>(beast).value;
    bool cast = false;
    for (int i = 0; i < 40 && !cast; ++i) {
        d.tick();
        for (const SimEvent& ev : d.world.drain_events()) {
            if (cast) break;  // after the cast it may fight again (Dota: auto-attack after spells), in the same tick too
            CHECK(ev.type != SimEvent::Type::AttackStarted);  // no swing during the 0.6 s wind-up
            cast = ev.type == SimEvent::Type::AbilityCast;
        }
    }
    CHECK(cast);
    CHECK(d.world.world().get<comp::Position>(beast).value == stood);  // it stood (no slide on the walk's velocity)
    CHECK((d.flags(foe) & sim::kStateStunned) != 0);
}

TEST_CASE("cast point: a target that stepped back a little is hit, one that ran is not", "[ability][beast][cast]") {
    Den d;
    const Entity beast = d.beast(at(0, 0), 0);
    const Entity foe = d.dummy(at(2.5, 0), 1);
    d.tick({Command::cast_ability(beast, kFury, foe)});
    d.world.world().get<comp::Position>(foe).value = at(5.0, 0);  // 3 m range + 2.5 m buffer
    d.run(40);
    CHECK(d.hp(foe) < 5000.0);

    const Entity runner = d.dummy(at(-2.5, 0), 1);
    d.world.world().get<comp::Abilities>(beast).cooldown_ticks[kFury] = 0;
    const double mana = d.mana(beast);
    (void)d.world.drain_events();
    d.tick({Command::cast_ability(beast, kFury, runner)});
    d.world.world().get<comp::Position>(runner).value = at(-7.0, 0);
    d.run(40);
    CHECK(d.hp(runner) == 5000.0);
    CHECK(d.mana(beast) >= mana);
    bool out_of_range = false;
    for (const SimEvent& ev : d.events(SimEvent::Type::AbilityFailed)) {
        out_of_range = out_of_range || ev.value == static_cast<double>(CastResult::OutOfRange);
    }
    CHECK(out_of_range);
}

TEST_CASE("rending fury: physical damage and stun grow with the level", "[ability][beast]") {
    double damage[2] = {0.0, 0.0};
    int stun_ticks[2] = {0, 0};
    for (const std::uint32_t level : {1u, 4u}) {
        Den d;
        const Entity beast = d.beast(at(0, 0), 0, level);
        const Entity foe = d.dummy(at(2, 0), 1);
        d.tick({Command::cast_ability(beast, kFury, foe)});
        d.run(37);
        const int i = level == 1 ? 0 : 1;
        damage[i] = 5000.0 - d.hp(foe);
        while ((d.flags(foe) & sim::kStateStunned) != 0) {
            d.tick();
            ++stun_ticks[i];
        }
    }
    CHECK(damage[0] > 0.0);
    CHECK(damage[1] > damage[0]);
    CHECK(stun_ticks[1] > stun_ticks[0]);
}

TEST_CASE("pounce: leaps to the point, then hits and roots the enemies around the landing", "[ability][beast][leap]") {
    Den d;
    const Entity beast = d.beast(at(0, 0), 0);
    const Entity near = d.dummy(at(8, 1), 1);    // 1 m from the landing
    const Entity far = d.dummy(at(8, 6), 1);     // 5 m: outside the 3 m radius
    const Entity friend_ = d.dummy(at(8, -1), 0);
    (void)d.world.drain_events();
    d.tick({Command::cast_ability(beast, kPounce, Entity{}, at(8, 0))});
    d.run(12);  // 0.2 s cast point
    REQUIRE(d.world.world().has<comp::Leap>(beast));
    CHECK(d.events(SimEvent::Type::AbilityCast).size() == 1);

    // In the air: orders wait, nothing is hit until the landing (8 m at 16 m/s = 0.5 s).
    d.tick({Command::move_to(beast, at(0, 0), 6.0)});
    const Vec3 mid = d.pos(beast);
    CHECK(mid.x > 0.0);
    CHECK(mid.x < 8.0);
    CHECK(d.hp(near) == 5000.0);
    std::vector<SimEvent> impacts;
    for (int i = 0; i < 40 && impacts.empty(); ++i) {
        d.tick();
        impacts = d.events(SimEvent::Type::AbilityImpact);
    }
    REQUIRE(impacts.size() == 1);
    CHECK(impacts[0].value == sim::kAbilityPounce);
    CHECK(impacts[0].position.x == 8.0);
    CHECK_FALSE(d.world.world().has<comp::Leap>(beast));
    CHECK(d.hp(near) < 5000.0);
    d.tick();  // the landing hits mid-tick (like a melee hit): the root is in the stats from the next tick
    CHECK((d.flags(near) & sim::kStateRooted) != 0);
    CHECK(d.hp(far) == 5000.0);
    CHECK(d.hp(friend_) == 5000.0);
    d.run(5);
    CHECK(d.pos(beast).x < 8.0);  // the order given in the air runs after the landing
}

TEST_CASE("pounce: at most its cast range; it lands in front of a wall", "[ability][beast][leap]") {
    sim::nav::NavGrid grid(0.5, -20.0, -20.0, 80, 80);
    (void)grid.block_rect(5.0, -20.0, 6.0, 20.0);  // a wall across x = 5..6
    SimWorld world(5);
    world.set_nav_map(sim::nav::NavMap::create(std::move(grid), {0.5}));
    const Entity beast = world.submit(Command::spawn_from_def(sim::kUnitFootman, at(0, 0), core::PlayerId{1}, 0)).at(0);
    world.world().get<comp::Abilities>(beast).level[kPounce] = 1;
    world.tick(SimTick{0}, {Command::cast_ability(beast, kPounce, Entity{}, at(7.9, 0))});
    for (int i = 0; i < 80; ++i) world.tick(SimTick{world.ticks_simulated()}, {});
    const Vec3 landed = world.world().get<comp::Position>(beast).value;
    CHECK(landed.x > 3.0);
    CHECK(landed.x < 5.0);  // stopped in front of the wall, not on or behind it
    CHECK_FALSE(world.world().has<comp::Leap>(beast));

    Den d;  // no nav map: an aim past the cast range (but inside the buffer) leaps the full 8 m only
    const Entity b = d.beast(at(0, 0), 0);
    (void)d.world.submit(Command::cast_ability(b, kPounce, Entity{}, at(7.9, 0)));
    d.world.world().get<comp::Casting>(b).point = at(10.0, 0);  // as if aimed at 10 m and allowed by the buffer
    d.run(60);
    CHECK(d.pos(b).x > 7.99);
    CHECK(d.pos(b).x < 8.01);
}

TEST_CASE("primal frenzy: one stack per level makes the Beast faster and stronger", "[ability][beast]") {
    double cooldown[3] = {0, 0, 0};
    double damage[3] = {0, 0, 0};
    for (std::uint32_t level = 1; level <= 3; ++level) {
        Den d;
        const Entity beast = d.beast(at(0, 0), 0, level);
        const comp::Stats before = sim::get_stats(d.world.world(), beast);
        d.tick({Command::cast_ability(beast, kFrenzy)});
        d.run(20);
        const comp::Stats now = sim::get_stats(d.world.world(), beast);
        CHECK(now.speed_scale > before.speed_scale);
        cooldown[level - 1] = now.attack_cooldown_seconds;
        damage[level - 1] = now.attack_damage - before.attack_damage;
    }
    CHECK(damage[0] == 8.0);
    CHECK(damage[1] == 16.0);
    CHECK(damage[2] == 24.0);
    CHECK(cooldown[1] < cooldown[0]);
    CHECK(cooldown[2] < cooldown[1]);
}

TEST_CASE("casts and leaps in progress survive snapshots", "[ability][beast][replay]") {
    Den a;
    const Entity beast = a.beast(at(0, 0), 0);
    const Entity other = a.beast(at(0, 5), 0);
    (void)a.dummy(at(8, 0), 1);
    a.tick({Command::cast_ability(beast, kPounce, Entity{}, at(8, 0)), Command::cast_ability(other, kRoar)});
    a.run(15);  // the beast is in the air, the other one still winding up? (0.4 s) yes
    REQUIRE(a.world.world().has<comp::Leap>(beast));
    REQUIRE(a.world.world().has<comp::Casting>(other));

    core::serialization::ByteWriter w;
    sim::save_world(a.world, w);
    SimWorld b(3);
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(b, r);
    REQUIRE(sim::world_checksum(b) == sim::world_checksum(a.world));
    for (int i = 0; i < 120; ++i) {
        a.tick();
        b.tick(SimTick{b.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(b) == sim::world_checksum(a.world));
    CHECK_FALSE(a.world.world().has<comp::Leap>(beast));
}

TEST_CASE("grant experience: a server-issued command levels a hero up (scenarios, tests)", "[ability][beast]") {
    Den d;
    const Entity beast = d.world.submit(Command::spawn_from_def(sim::kUnitFootman, at(0, 0), Den::player(0), 0)).at(0);
    d.tick({Command::grant_experience(beast, 17500)});  // the XP of level 18 (Dota's table)
    const comp::Experience& xp = d.world.world().get<comp::Experience>(beast);
    CHECK(xp.level == 18);
    CHECK(xp.skill_points == 18);
    std::vector<Command> learn;
    for (std::uint32_t slot = 0; slot < 4; ++slot) {
        for (int i = 0; i < 4; ++i) learn.push_back(Command::learn_ability(beast, slot));
    }
    d.tick(learn);
    const comp::Abilities& slots = d.world.world().get<comp::Abilities>(beast);
    CHECK(slots.level[kRoar] == 4);
    CHECK(slots.level[kFrenzy] == 3);  // the ultimate's last level at hero level 18
    d.tick({Command::grant_experience(Entity{}, 100)});  // nobody: nothing happens
}

TEST_CASE("game data: cast points, leaps and modifier stacks are validated and round-trip", "[ability][data]") {
    const sim::GameData& builtin = *sim::GameData::builtin();
    const auto copy = sim::GameData::deserialize(builtin.serialize());
    REQUIRE(copy != nullptr);
    CHECK(copy->hash() == builtin.hash());
    CHECK(copy->ability(sim::kAbilityPounce)->leap_speed == 16.0);
    CHECK(copy->ability(sim::kAbilityPrimalFrenzy)->modifier_stacks_per_level == 1);

    sim::AbilityDef leap;
    leap.id = 900;
    leap.name = "leap";
    leap.target = static_cast<std::uint32_t>(sim::AbilityTarget::Point);
    leap.cast_range = 5.0;
    leap.leap_speed = 10.0;
    CHECK(sim::GameData::create({}, sim::builtin_catalog(), {leap}) != nullptr);
    sim::AbilityDef bad = leap;
    bad.target = static_cast<std::uint32_t>(sim::AbilityTarget::Unit);  // a leap needs a point
    CHECK(sim::GameData::create({}, sim::builtin_catalog(), {bad}) == nullptr);
    bad = leap;
    bad.cast_point_seconds = -1.0;
    CHECK(sim::GameData::create({}, sim::builtin_catalog(), {bad}) == nullptr);
    bad = leap;
    bad.modifier = sim::kModStun;  // Refresh: one stack only
    bad.modifier_stacks = 2;
    CHECK(sim::GameData::create({}, sim::builtin_catalog(), {bad}) == nullptr);
    bad.modifier = sim::kModFrenzy;  // Stack: fine
    CHECK(sim::GameData::create({}, sim::builtin_catalog(), {bad}) != nullptr);

    sim::ItemDef item;  // item actives are instant: no cast point, no leap
    item.id = 901;
    item.name = "boots of pouncing";
    item.cost = 10;
    item.ability = leap.id;
    CHECK(sim::test::data_of({}, {item}, {}, {leap}) == nullptr);
}
