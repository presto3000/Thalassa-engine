#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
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
using sim::GameData;
using sim::SimWorld;
using sim::UnitDef;
namespace comp = sim::components;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

UnitDef tank_def() {
    UnitDef u;
    u.id = 900;
    u.name = "tank";
    u.kind = static_cast<std::uint32_t>(comp::UnitKind::LaneCreep);
    u.max_health = 700.0;
    u.attack_damage = 30.0;
    u.attack_range = 2.0;
    u.attack_cooldown_seconds = 1.5;
    u.armor = 8.0;
    u.magic_resist = 0.1;
    u.radius = 0.75;
    u.attack_kind = comp::AttackProfile::kMelee;
    u.attack_windup_seconds = 0.4;
    return u;
}

std::shared_ptr<const GameData> custom_data() {
    sim::ModifierCatalog catalog = sim::builtin_catalog();
    sim::ModifierDef bleed;
    bleed.id = 500;
    bleed.name = "bleed";
    bleed.duration_seconds = 3.0;
    bleed.pulse_interval_seconds = 0.5;
    bleed.pulse_damage = 7.0;
    bleed.pulse_type = comp::DamageType::Pure;
    catalog.add(bleed);
    return GameData::create({tank_def()}, std::move(catalog));
}

}  // namespace

TEST_CASE("game data: the built-in content is valid and has a stable hash", "[gamedata]") {
    const auto& data = GameData::builtin();
    REQUIRE(data != nullptr);
    CHECK(data->unit(sim::kUnitFootman) != nullptr);
    CHECK(data->unit(sim::kUnitArcher) != nullptr);
    CHECK(data->unit(12345) == nullptr);
    CHECK(data->modifiers().find(sim::kModPoison) != nullptr);
    CHECK(data->hash() != 0);
    CHECK(data->hash() == GameData::builtin()->hash());
    CHECK(custom_data()->hash() != data->hash());
    CHECK(custom_data()->hash() == custom_data()->hash());  // equal content, equal hash
}

TEST_CASE("game data: invalid definitions are refused", "[gamedata]") {
    const sim::ModifierCatalog none;
    UnitDef u = tank_def();
    CHECK(GameData::create({u}, none) != nullptr);
    UnitDef zero = u; zero.id = 0;
    CHECK(GameData::create({zero}, none) == nullptr);
    CHECK(GameData::create({u, u}, none) == nullptr);  // duplicate id
    UnitDef nan_hp = u; nan_hp.max_health = std::numeric_limits<double>::quiet_NaN();
    CHECK(GameData::create({nan_hp}, none) == nullptr);
    UnitDef dead = u; dead.max_health = 0.0;
    CHECK(GameData::create({dead}, none) == nullptr);
    UnitDef negative = u; negative.attack_range = -1.0;
    CHECK(GameData::create({negative}, none) == nullptr);
    UnitDef bad_kind = u; bad_kind.kind = 99;
    CHECK(GameData::create({bad_kind}, none) == nullptr);
    UnitDef bad_attack = u; bad_attack.attack_kind = 7;
    CHECK(GameData::create({bad_attack}, none) == nullptr);
    sim::ModifierCatalog bad_mods;
    sim::ModifierDef d;
    d.id = 5; d.max_stacks = 0;
    bad_mods.add(d);
    CHECK(GameData::create({}, bad_mods) == nullptr);
}

TEST_CASE("game data: serialization round-trips exactly and survives hostile bytes", "[gamedata]") {
    const auto data = custom_data();
    const std::vector<std::byte> blob = data->serialize();
    const auto copy = GameData::deserialize(blob);
    REQUIRE(copy != nullptr);
    CHECK(copy->hash() == data->hash());
    const UnitDef* tank = copy->unit(900);
    REQUIRE(tank != nullptr);
    CHECK(tank->name == std::string("tank"));
    CHECK(tank->armor == 8.0);
    const sim::ModifierDef* bleed = copy->modifiers().find(500);
    REQUIRE(bleed != nullptr);
    CHECK(bleed->pulse_damage == 7.0);

    // every truncation is rejected, never crashes
    for (std::size_t n = 0; n < blob.size(); n += 7) {
        CHECK(GameData::deserialize(std::span<const std::byte>(blob.data(), n)) == nullptr);
    }
    // trailing bytes, flipped magic, absurd counts
    std::vector<std::byte> longer = blob;
    longer.push_back(std::byte{0});
    CHECK(GameData::deserialize(longer) == nullptr);
    std::vector<std::byte> bad_magic = blob;
    bad_magic[0] = static_cast<std::byte>(0xFF);
    CHECK(GameData::deserialize(bad_magic) == nullptr);
    std::vector<std::byte> huge = blob;
    for (std::size_t i = 8; i < 16; ++i) huge[i] = static_cast<std::byte>(0xFF);  // unit count
    CHECK(GameData::deserialize(huge) == nullptr);
    CHECK(GameData::deserialize({}) == nullptr);
}

TEST_CASE("game data: tables() gives back everything create() took", "[gamedata]") {
    for (const auto& data : {GameData::builtin(), GameData::builtin_rts(), custom_data()}) {
        const auto again = GameData::create(data->tables());
        REQUIRE(again != nullptr);
        CHECK(again->serialize() == data->serialize());
        CHECK(again->hash() == data->hash());
    }
}

TEST_CASE("game data: a boolean has one encoding", "[gamedata]") {
    sim::GameDataTables tables;
    sim::ModifierDef def;
    def.id = 1;
    def.debuff = false;
    tables.modifiers.add(def);
    const auto off = GameData::create(tables);
    def.debuff = true;
    tables.modifiers.add(def);
    const auto on = GameData::create(tables);
    REQUIRE((off != nullptr && on != nullptr));
    const std::vector<std::byte> zero = off->serialize();
    std::vector<std::byte> one = on->serialize();
    REQUIRE(zero.size() == one.size());
    std::size_t differing = 0;
    for (std::size_t i = 0; i < one.size(); ++i) {
        if (zero[i] == one[i]) continue;
        ++differing;
        one[i] = std::byte{2};  // neither 0 nor 1: the same content would have two hashes
    }
    CHECK(differing == 1);
    CHECK(GameData::deserialize(one) == nullptr);
}

TEST_CASE("game data: spawning from a definition takes everything from the definition", "[gamedata][spawn]") {
    SimWorld w(1);
    w.set_game_data(custom_data());
    // the explicit stat fields (a cheating request) are ignored when the type names a definition
    Command c = Command::spawn_from_def(900, at(5.0, 6.0), core::PlayerId{3}, 1);
    c.max_health = 1.0e9;
    c.attack_damage = 1.0e9;
    const sim::CommandContext context = w.command_context();
    const Entity e = sim::apply_commands(w.world(), {c}, &context).front();
    const auto& world = w.world();
    CHECK(world.get<comp::Health>(e).max == 700.0);
    CHECK(world.get<comp::CombatStats>(e).attack_damage == 30.0);
    CHECK(world.get<comp::Defense>(e).armor == 8.0);
    CHECK(world.get<comp::Defense>(e).magic_resist == 0.1);
    CHECK(world.get<comp::Radius>(e).value == 0.75);
    CHECK(world.get<comp::AttackProfile>(e).kind == comp::AttackProfile::kMelee);
    CHECK(world.get<comp::Owner>(e).player == core::PlayerId{3});
    CHECK(world.get<comp::Team>(e).id == 1);
    CHECK(world.get<comp::Position>(e).value.x == 5.0);
    CHECK(world.get<comp::UnitInfo>(e).def_id == 900);
    CHECK(world.get<comp::UnitInfo>(e).kind == static_cast<std::uint32_t>(comp::UnitKind::LaneCreep));

    // derived stats reflect the definition after a tick
    w.tick(SimTick{0}, {});
    CHECK(sim::get_stats(w.world(), e).armor == 8.0);

    // an unknown id, or no context, keeps the explicit-stats behavior (and records no UnitInfo)
    Command legacy = Command::spawn_unit(at(0.0, 0.0), core::PlayerId{1}, 0, 55.0, 5.0, 3.0, 1.0);
    legacy.unit_type = 4242;
    const Entity l = sim::apply_commands(w.world(), {legacy}, &context).front();
    CHECK(w.world().get<comp::Health>(l).max == 55.0);
    CHECK_FALSE(w.world().has<comp::UnitInfo>(l));
    const Entity no_ctx = sim::apply_commands(w.world(), {c}).front();
    CHECK_FALSE(w.world().has<comp::UnitInfo>(no_ctx));
}

TEST_CASE("game data: custom modifiers work through the match's own data", "[gamedata][modifiers]") {
    SimWorld w(1);
    w.set_game_data(custom_data());
    const sim::CommandContext context = w.command_context();
    const Entity e = sim::apply_commands(w.world(), {Command::spawn_from_def(900, at(0.0, 0.0), core::PlayerId{1}, 0)}, &context).front();
    w.tick(SimTick{0}, {Command::apply_modifier(e, 500)});
    for (int i = 0; i < 60 * 3; ++i) w.tick(SimTick{w.ticks_simulated()}, {});
    CHECK(w.world().get<comp::Health>(e).current == 700.0 - 6 * 7.0);  // pulses every 0.5 s for 3 s
    // the built-in world does not know that modifier
    SimWorld plain(1);
    const sim::CommandContext plain_context = plain.command_context();
    const Entity p = sim::apply_commands(plain.world(), {Command::spawn_unit(at(0.0, 0.0), core::PlayerId{1}, 0, 700.0, 1.0, 1.0, 1.0)}, &plain_context).front();
    plain.tick(SimTick{0}, {Command::apply_modifier(p, 500)});
    CHECK(plain.world().get<comp::Health>(p).current == 700.0);
}

TEST_CASE("game data: replays embed the content and play back exactly", "[gamedata][replay]") {
    sim::ReplayRecorder rec(11, 1.0 / 60.0, 30);
    rec.set_game_data(custom_data());
    const Entity a = rec.submit(Command::spawn_from_def(900, at(0.0, 0.0), core::PlayerId{1}, 0)).front();
    const Entity b = rec.submit(Command::spawn_from_def(900, at(1.5, 0.0), core::PlayerId{2}, 1)).front();
    rec.step({Command::attack_target(a, b, 5.0), Command::apply_modifier(b, 500, a)});
    for (int i = 0; i < 300; ++i) rec.step();
    const sim::ReplayRecording recording = rec.finish();

    core::serialization::ByteWriter w;
    recording.serialize(w);
    sim::ReplayRecording loaded;
    core::serialization::ByteReader r(w.bytes());
    REQUIRE(loaded.deserialize(r));
    REQUIRE(loaded.game_data != nullptr);
    CHECK(loaded.game_data->hash() == custom_data()->hash());
    sim::ReplayPlayer player(loaded);
    while (player.step_tick()) {}
    CHECK_FALSE(player.desynced());
    CHECK(player.final_checksum_matches());
    CHECK(player.sim().data_hash() == custom_data()->hash());
}

TEST_CASE("game data: snapshots carry UnitInfo and continue identically", "[gamedata][replay]") {
    SimWorld a(2);
    a.set_game_data(custom_data());
    const sim::CommandContext context = a.command_context();
    (void)sim::apply_commands(a.world(), {Command::spawn_from_def(900, at(0.0, 0.0), core::PlayerId{1}, 0),
                                          Command::spawn_from_def(900, at(1.5, 0.0), core::PlayerId{2}, 1)}, &context);
    for (int i = 0; i < 120; ++i) a.tick(SimTick{a.ticks_simulated()}, {});
    core::serialization::ByteWriter w;
    sim::save_world(a, w);
    SimWorld b(2);
    b.set_game_data(custom_data());
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(b, r);
    CHECK(sim::world_checksum(a) == sim::world_checksum(b));
    std::size_t infos = 0;
    b.world().each<comp::UnitInfo>([&](Entity, const comp::UnitInfo&) { ++infos; });
    CHECK(infos == 2);
    for (int i = 0; i < 120; ++i) {
        a.tick(SimTick{a.ticks_simulated()}, {});
        b.tick(SimTick{b.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(a) == sim::world_checksum(b));
}

TEST_CASE("game data: the hero pool lists the pickable heroes and only heroes may be in it", "[gamedata][lobby]") {
    const auto& data = GameData::builtin();
    // The Beast (footman row), the Wizard, the Assassin and the Arcanist; the placeholder archer / scout heroes are not
    // offered.
    CHECK(sim::hero_pool(*data) ==
          std::vector<std::uint32_t>{sim::kUnitFootman, sim::kUnitWizard, sim::kUnitAssassin, sim::kUnitArcanist});
    for (const std::uint32_t id : sim::hero_pool(*data)) {
        CHECK(data->unit(id)->kind == static_cast<std::uint32_t>(comp::UnitKind::Hero));
    }
    CHECK(sim::hero_pool(*custom_data()).empty());

    const sim::ModifierCatalog none;
    UnitDef creep = tank_def();
    creep.flags = sim::kUnitFlagHeroPool;  // a lane creep cannot be picked
    CHECK(GameData::create({creep}, none) == nullptr);
    UnitDef hero = tank_def();
    hero.kind = static_cast<std::uint32_t>(comp::UnitKind::Hero);
    hero.flags = sim::kUnitFlagHeroPool;
    const auto with_hero = GameData::create({hero}, none);
    REQUIRE(with_hero != nullptr);
    CHECK(sim::hero_pool(*with_hero) == std::vector<std::uint32_t>{900});
}
