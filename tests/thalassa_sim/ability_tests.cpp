#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/stats.hpp"

using namespace thalassa;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::SimWorld;
namespace comp = sim::components;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

struct Arena {
    SimWorld world{1};
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    void run(int n) { for (int i = 0; i < n; ++i) tick(); }

    Entity spawn(std::uint32_t def, Vec3 p, int team) {
        const sim::CommandContext context = world.command_context();
        const auto made = sim::apply_commands(
            world.world(), {Command::spawn_from_def(def, p, core::PlayerId{static_cast<std::uint32_t>(team + 1)}, team)},
            &context);
        return made.at(0);
    }
    double hp(Entity e) { return world.world().get<comp::Health>(e).current; }
    double mana(Entity e) { return world.world().get<comp::Mana>(e).current; }
};

}  // namespace

TEST_CASE("abilities: units made from a def get mana and slots", "[ability]") {
    Arena a;
    const Entity archer = a.spawn(sim::kUnitArcher, at(0, 0), 0);
    REQUIRE(a.world.world().has<comp::Mana>(archer));
    CHECK(a.mana(archer) == 150.0);
    CHECK(a.world.world().get<comp::Abilities>(archer).id[0] == sim::kAbilityFireBolt);
    const Entity scout = a.spawn(sim::kUnitScout, at(5, 0), 0);
    CHECK_FALSE(a.world.world().has<comp::Abilities>(scout));
}

TEST_CASE("abilities: a unit-target spell costs mana, starts the cooldown and hurts the enemy", "[ability]") {
    Arena a;
    const Entity archer = a.spawn(sim::kUnitArcher, at(0, 0), 0);
    const Entity foe = a.spawn(sim::kUnitFootman, at(8, 0), 1);
    const double before = a.hp(foe);
    a.tick({Command::cast_ability(archer, 0, foe)});
    // 60 magical damage, 25 % resist: 45 (the footman may also have been attacked; archer has no auto-attack range issues
    // here, so only compare the spell's share).
    CHECK(a.hp(foe) <= before - 45.0 + 1e-9);
    CHECK(a.mana(archer) < 150.0 - 24.0);
    CHECK(a.world.world().get<comp::Abilities>(archer).cooldown_ticks[0] > 200);

    // On cooldown: the second cast changes nothing.
    const double mana_after = a.mana(archer);
    a.tick({Command::cast_ability(archer, 0, foe)});
    CHECK(a.mana(archer) >= mana_after);  // only regeneration
}

TEST_CASE("abilities: refusals - range, team, mana, empty slot, dead target", "[ability]") {
    Arena a;
    const Entity archer = a.spawn(sim::kUnitArcher, at(0, 0), 0);
    const Entity far = a.spawn(sim::kUnitFootman, at(40, 0), 1);
    const Entity friend_ = a.spawn(sim::kUnitFootman, at(2, 5), 0);
    const auto cd = [&] { return a.world.world().get<comp::Abilities>(archer).cooldown_ticks[0]; };

    CHECK(sim::cast_ability(a.world.world(), *a.world.game_data(), 1.0 / 60, nullptr, archer, 0, far, {}) ==
          sim::CastResult::OutOfRange);
    CHECK(sim::cast_ability(a.world.world(), *a.world.game_data(), 1.0 / 60, nullptr, archer, 0, friend_, {}) ==
          sim::CastResult::BadTarget);  // fire bolt hits enemies only
    CHECK(sim::cast_ability(a.world.world(), *a.world.game_data(), 1.0 / 60, nullptr, archer, 3, far, {}) ==
          sim::CastResult::BadSlot);
    CHECK(sim::cast_ability(a.world.world(), *a.world.game_data(), 1.0 / 60, nullptr, archer, 9, far, {}) ==
          sim::CastResult::BadSlot);
    CHECK(sim::cast_ability(a.world.world(), *a.world.game_data(), 1.0 / 60, nullptr, archer, 0, Entity{}, {}) ==
          sim::CastResult::BadTarget);
    CHECK(cd() == 0);
    CHECK(a.mana(archer) == 150.0);  // refusals are free

    a.world.world().get<comp::Mana>(archer).current = 1.0;
    const Entity near = a.spawn(sim::kUnitFootman, at(5, 0), 1);
    CHECK(sim::cast_ability(a.world.world(), *a.world.game_data(), 1.0 / 60, nullptr, archer, 0, near, {}) ==
          sim::CastResult::NotEnoughMana);
}

TEST_CASE("abilities: stun and silence stop casting", "[ability]") {
    Arena a;
    const Entity archer = a.spawn(sim::kUnitArcher, at(0, 0), 0);
    const Entity foe = a.spawn(sim::kUnitFootman, at(8, 0), 1);
    a.tick({Command::apply_modifier(archer, sim::kModSilence)});
    CHECK(sim::cast_ability(a.world.world(), *a.world.game_data(), 1.0 / 60, nullptr, archer, 0, foe, {}) ==
          sim::CastResult::Disabled);
    a.run(300);  // silence (4 s) wears off
    CHECK(sim::cast_ability(a.world.world(), *a.world.game_data(), 1.0 / 60, nullptr, archer, 0, foe, {}) ==
          sim::CastResult::Ok);
}

TEST_CASE("abilities: a point spell hits every enemy in the radius and slows them", "[ability]") {
    Arena a;
    const Entity archer = a.spawn(sim::kUnitArcher, at(0, 0), 0);
    const Entity in1 = a.spawn(sim::kUnitScout, at(10, 0), 1);
    const Entity in2 = a.spawn(sim::kUnitScout, at(12, 2), 1);
    const Entity out = a.spawn(sim::kUnitScout, at(10, 20), 1);
    const Entity ally = a.spawn(sim::kUnitScout, at(10, 1), 0);
    REQUIRE(sim::cast_ability(a.world.world(), *a.world.game_data(), 1.0 / 60, nullptr, archer, 1, Entity{},
                              at(10, 0)) == sim::CastResult::Ok);
    CHECK(a.hp(in1) < 100.0);
    CHECK(a.hp(in2) < 100.0);
    CHECK(a.hp(out) == 100.0);
    CHECK(a.hp(ally) == 100.0);
    a.tick();
    CHECK(sim::speed_scale(a.world.world(), in1) < 1.0);
    CHECK(sim::speed_scale(a.world.world(), out) == 1.0);
}

TEST_CASE("abilities: an untargeted buff reaches allies around the caster", "[ability]") {
    Arena a;
    const Entity footman = a.spawn(sim::kUnitFootman, at(0, 0), 0);
    const Entity buddy = a.spawn(sim::kUnitScout, at(4, 0), 0);
    const Entity foe = a.spawn(sim::kUnitScout, at(3, 0), 1);
    REQUIRE(sim::cast_ability(a.world.world(), *a.world.game_data(), 1.0 / 60, nullptr, footman, 0, Entity{}, {}) ==
            sim::CastResult::Ok);
    a.tick();
    CHECK(sim::speed_scale(a.world.world(), buddy) > 1.0);
    CHECK(sim::speed_scale(a.world.world(), footman) > 1.0);  // the caster is an ally too
    CHECK(sim::speed_scale(a.world.world(), foe) == 1.0);
}

TEST_CASE("abilities: a kill by spell is credited to the caster", "[ability][kills]") {
    Arena a;
    const Entity archer = a.spawn(sim::kUnitArcher, at(0, 0), 0);
    const Entity weak = a.spawn(sim::kUnitScout, at(8, 0), 1);
    a.world.world().get<comp::Health>(weak).current = 10.0;
    a.tick({Command::cast_ability(archer, 0, weak)});
    REQUIRE(a.world.last_tick_kills().size() == 1);
    CHECK(a.world.last_tick_kills()[0].killer_team == 0);
}

TEST_CASE("abilities: mana regenerates, cooldowns expire, state survives a snapshot", "[ability][replay]") {
    Arena a;
    const Entity archer = a.spawn(sim::kUnitArcher, at(0, 0), 0);
    const Entity foe = a.spawn(sim::kUnitFootman, at(8, 0), 1);
    a.tick({Command::cast_ability(archer, 0, foe)});
    const double low = a.mana(archer);
    a.run(120);
    CHECK(a.mana(archer) > low);

    core::serialization::ByteWriter w;
    sim::save_world(a.world, w);
    SimWorld b(1);
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(b, r);
    REQUIRE(sim::world_checksum(b) == sim::world_checksum(a.world));
    for (int i = 0; i < 400; ++i) {
        a.tick({});
        b.tick(SimTick{b.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(b) == sim::world_checksum(a.world));
    CHECK(a.world.world().get<comp::Abilities>(archer).cooldown_ticks[0] == 0);
}

TEST_CASE("abilities: game data validates and round-trips abilities", "[ability][data]") {
    const auto data = sim::GameData::builtin();
    REQUIRE(data->ability(sim::kAbilityFrostNova) != nullptr);
    const auto bytes = data->serialize();
    const auto copy = sim::GameData::deserialize(bytes);
    REQUIRE(copy != nullptr);
    CHECK(copy->hash() == data->hash());
    CHECK(copy->abilities().size() == data->abilities().size());

    // A unit naming an unknown ability, an ability naming an unknown modifier, a bad enum: all refused.
    sim::UnitDef u;
    u.id = 1;
    u.name = "x";
    u.abilities[0] = 77;
    CHECK(sim::GameData::create({u}, sim::builtin_catalog(), {}) == nullptr);
    sim::AbilityDef ab;
    ab.id = 77;
    ab.name = "a";
    ab.modifier = 9999;
    CHECK(sim::GameData::create({}, sim::builtin_catalog(), {ab}) == nullptr);
    ab.modifier = 0;
    ab.target = 9;
    CHECK(sim::GameData::create({}, sim::builtin_catalog(), {ab}) == nullptr);
    ab.target = 1;
    CHECK(sim::GameData::create({u}, sim::builtin_catalog(), {ab}) != nullptr);
}
