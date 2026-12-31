// The Arcanist (UnitDef 108, docs/arcanist_abilities.md): a spellbook hero. Eight spells in its book, four in its
// loadout; levels belong to the slots, cooldowns to the spells; the loadout changes in the base or while dead, and a
// loadout chosen elsewhere waits for the base (spellbook.hpp).
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/damage.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/respawn.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/spellbook.hpp"
#include "thalassa/sim/stats.hpp"

using namespace thalassa;
using core::PlayerId;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::LoadoutResult;
using sim::SimEvent;
using sim::SimWorld;
namespace comp = sim::components;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

// Book indices of the built-in Arcanist.
constexpr std::uint32_t kMissile = 0;
constexpr std::uint32_t kNova = 1;
constexpr std::uint32_t kSeal = 2;
constexpr std::uint32_t kWard = 3;
constexpr std::uint32_t kThunder = 4;
constexpr std::uint32_t kIcicle = 5;
constexpr std::uint32_t kBlizzard = 6;
constexpr std::uint32_t kStarfall = 7;
constexpr std::uint32_t kStart = sim::pack_loadout(kMissile, kNova, kSeal, kStarfall);

// The built-in data with the Arcanist row changed by `edit`.
template <typename Edit>
std::shared_ptr<const sim::GameData> data_with_arcanist(Edit edit) {
    sim::GameDataTables tables = sim::GameData::builtin()->tables();
    for (sim::UnitDef& u : tables.units) {
        if (u.id == sim::kUnitArcanist) edit(u);
    }
    return sim::GameData::create(std::move(tables));
}

struct Arena {
    SimWorld world{11};
    Arena() { world.set_events_enabled(true); }
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    void run(int n) {
        for (int i = 0; i < n; ++i) tick();
    }
    static PlayerId player(int team) { return PlayerId{static_cast<std::uint32_t>(team + 1)}; }

    // An Arcanist with every slot at `level` (the ultimate capped at its max) and a deep mana pool.
    Entity arcanist(Vec3 p, int team, std::uint32_t level = 1) {
        const Entity e = world.submit(Command::spawn_from_def(sim::kUnitArcanist, p, player(team), team)).at(0);
        comp::Abilities& slots = world.world().get<comp::Abilities>(e);
        for (std::uint32_t i = 0; i < comp::kMaxAbilitySlots; ++i) {
            const sim::AbilityDef* def = world.game_data()->ability(slots.id[i]);  // guarded: GCC's null analysis
            slots.level[i] = def != nullptr ? std::min(level, def->max_level) : 0u;
        }
        comp::Mana& mana = world.world().get<comp::Mana>(e);
        mana.max = mana.current = 2000.0;
        return e;
    }
    // Team `team`'s base shop: 7 m around `p`.
    void base(Vec3 p, int team) { (void)world.submit(Command::spawn_shop(p, sim::kShopBase, 7.0, team)); }
    Entity dummy(Vec3 p, int team) {  // a sturdy target that does not fight back
        return world.submit(Command::spawn_unit(p, player(team), team, 5000.0, 0.0, 0.0, 1.0)).at(0);
    }
    const comp::Abilities& slots(Entity e) const { return world.world().get<comp::Abilities>(e); }
    const comp::Spellbook& book(Entity e) const { return world.world().get<comp::Spellbook>(e); }
    std::uint32_t loadout(Entity e) const { return sim::current_loadout(world.world(), *world.game_data(), e); }
    std::uint32_t flags(Entity e) const { return sim::get_stats(world.world(), e).state_flags; }
    std::vector<SimEvent> events_of(SimEvent::Type type) {
        std::vector<SimEvent> out;
        for (const SimEvent& ev : world.drain_events()) {
            if (ev.type == type) out.push_back(ev);
        }
        return out;
    }
};

}  // namespace

TEST_CASE("arcanist: eight spells in its book, six basics and two ultimates; it starts with four of them",
          "[spellbook][arcanist]") {
    const sim::GameData& data = *sim::GameData::builtin();
    const sim::UnitDef& arcanist = *data.unit(sim::kUnitArcanist);
    CHECK(arcanist.kind == static_cast<std::uint32_t>(comp::UnitKind::Hero));
    CHECK((arcanist.flags & sim::kUnitFlagHeroPool) != 0);
    CHECK(arcanist.attack_kind == comp::AttackProfile::kRanged);
    CHECK(arcanist.max_mana > data.unit(sim::kUnitWizard)->max_mana);  // the stronger caster
    CHECK(arcanist.mana_regen_per_second > data.unit(sim::kUnitWizard)->mana_regen_per_second);
    REQUIRE(sim::has_spellbook(arcanist));
    CHECK_FALSE(sim::has_spellbook(*data.unit(sim::kUnitWizard)));
    CHECK(sim::starting_loadout(arcanist) == kStart);

    const std::uint32_t book[comp::kSpellbookSize] = {sim::kAbilityArcaneMissile, sim::kAbilityFrostNovaArc,
                                                      sim::kAbilityArcaneSeal,    sim::kAbilityArcaneWard,
                                                      sim::kAbilityThunderbolt,   sim::kAbilityIcicle,
                                                      sim::kAbilityBlizzard,      sim::kAbilityStarfall};
    for (std::uint32_t i = 0; i < comp::kSpellbookSize; ++i) {
        CHECK(arcanist.spellbook[i] == book[i]);
        const sim::AbilityDef& def = *data.ability(book[i]);
        CHECK(def.cast_point_seconds > 0.0);  // every one timed to an animation
        const bool ultimate = i == kBlizzard || i == kStarfall;
        CHECK(def.max_level == (ultimate ? 3u : 4u));
        CHECK(def.unlock_level == (ultimate ? 6u : 1u));
        const sim::AbilityDef* slot_start = data.ability(arcanist.abilities[ultimate ? 3 : 0]);  // guarded: GCC's null
        REQUIRE(slot_start != nullptr);                                                          // analysis
        CHECK(sim::same_level_rules(def, *slot_start));
    }
    CHECK(sim::ability_numbers(*data.ability(sim::kAbilityStarfall), 3).damage == 400.0);
    CHECK(sim::ability_numbers(*data.ability(sim::kAbilityBlizzard), 3).cooldown_seconds == 50.0);
}

TEST_CASE("arcanist: GameData refuses a broken spellbook and round-trips a good one", "[spellbook][gamedata]") {
    CHECK(data_with_arcanist([](sim::UnitDef&) {}) != nullptr);
    CHECK(data_with_arcanist([](sim::UnitDef& u) { u.spellbook[3] = 999; }) == nullptr);  // unknown spell
    CHECK(data_with_arcanist([](sim::UnitDef& u) { u.spellbook[3] = u.spellbook[4]; }) == nullptr);  // twice
    CHECK(data_with_arcanist([](sim::UnitDef& u) { u.abilities[1] = sim::kAbilityLightningStrike; }) == nullptr);
    CHECK(data_with_arcanist([](sim::UnitDef& u) { u.abilities[1] = u.abilities[0]; }) == nullptr);  // starting twice
    CHECK(data_with_arcanist([](sim::UnitDef& u) { u.abilities[2] = 0; }) == nullptr);  // the loadout has four
    // A spell no slot takes: an item active (max level 1).
    CHECK(data_with_arcanist([](sim::UnitDef& u) { u.spellbook[3] = sim::kAbilityStunRod; }) == nullptr);
    // Only heroes have books.
    CHECK(data_with_arcanist([](sim::UnitDef& u) { u.kind = static_cast<std::uint32_t>(comp::UnitKind::LaneCreep); }) ==
          nullptr);

    const sim::GameData& data = *sim::GameData::builtin();
    const auto copy = sim::GameData::deserialize(data.serialize());
    REQUIRE(copy != nullptr);
    CHECK(copy->hash() == data.hash());
    const sim::UnitDef* arcanist = copy->unit(sim::kUnitArcanist);
    REQUIRE(arcanist != nullptr);
    CHECK(arcanist->spellbook[kIcicle] == sim::kAbilityIcicle);
}

TEST_CASE("arcanist: in its base a loadout applies at once; the slots keep their levels", "[spellbook][arcanist]") {
    Arena a;
    a.base(at(0, 0), 0);
    const Entity hero = a.arcanist(at(1, 0), 0, 2);
    REQUIRE(a.world.world().has<comp::Spellbook>(hero));
    CHECK(a.loadout(hero) == kStart);
    a.world.world().get<comp::Abilities>(hero).level[0] = 3;  // Q at 3: whatever spell Q holds is at level 3
    (void)a.world.drain_events();

    const std::uint32_t lineup = sim::pack_loadout(kThunder, kIcicle, kWard, kBlizzard);
    a.tick({Command::set_loadout(hero, lineup)});
    CHECK(a.loadout(hero) == lineup);
    CHECK(a.slots(hero).id[0] == sim::kAbilityThunderbolt);
    CHECK(a.slots(hero).id[3] == sim::kAbilityBlizzard);
    CHECK(a.slots(hero).level[0] == 3);
    CHECK(a.slots(hero).level[3] == 2);  // R as it was, now holding the blizzard
    const auto changed = a.events_of(SimEvent::Type::LoadoutChanged);
    REQUIRE(changed.size() == 1);
    CHECK(changed[0].source == hero);
    CHECK(static_cast<std::uint32_t>(changed[0].value) == lineup);

    // The new Q is an ordinary slot: the thunderbolt stuns.
    const Entity foe = a.dummy(at(6, 0), 1);
    a.tick({Command::cast_ability(hero, 0, foe)});
    a.run(30);
    CHECK((a.flags(foe) & sim::kStateStunned) != 0);
}

TEST_CASE("arcanist: the arcane seal hurts and silences everyone in its area, not the units outside",
          "[spellbook][arcanist]") {
    Arena a;
    const Entity hero = a.arcanist(at(0, 0), 0, 1);
    const Entity near = a.dummy(at(8, 0), 1);
    const Entity edge = a.dummy(at(8, 2.4), 1);
    const Entity outside = a.dummy(at(8, 3.0), 1);
    a.tick({Command::cast_ability(hero, 2, Entity{}, at(8, 0))});  // E: the seal, 0.4 s cast point
    a.run(30);
    for (const Entity e : {near, edge}) {
        CHECK((a.flags(e) & sim::kStateSilenced) != 0);
        CHECK(a.world.world().get<comp::Health>(e).current < 5000.0);
    }
    CHECK((a.flags(outside) & sim::kStateSilenced) == 0);
    CHECK(a.world.world().get<comp::Health>(outside).current == 5000.0);
    a.run(2 * 60);  // 2 s of silence at level 1
    CHECK((a.flags(near) & sim::kStateSilenced) == 0);
}

TEST_CASE("arcanist: a loadout that breaks the rules is refused and changes nothing", "[spellbook][arcanist]") {
    Arena a;
    a.base(at(0, 0), 0);
    const Entity hero = a.arcanist(at(0, 0), 0);
    const sim::GameData& data = *a.world.game_data();
    sim::EventBuffer events;
    events.set_enabled(true);
    auto& w = a.world.world();
    CHECK(sim::set_loadout(w, data, &events, hero, sim::pack_loadout(kMissile, kMissile, kSeal, kStarfall)) ==
          LoadoutResult::Duplicate);
    CHECK(sim::set_loadout(w, data, &events, hero, sim::pack_loadout(kBlizzard, kNova, kSeal, kStarfall)) ==
          LoadoutResult::WrongSlot);  // an ultimate in Q
    CHECK(sim::set_loadout(w, data, &events, hero, sim::pack_loadout(kMissile, kNova, kSeal, kWard)) ==
          LoadoutResult::WrongSlot);  // a basic in R
    CHECK(sim::set_loadout(w, data, &events, hero, sim::pack_loadout(kMissile, kNova, 8, kStarfall)) ==
          LoadoutResult::BadSpell);  // past the book
    const Entity wizard = a.world.submit(Command::spawn_from_def(sim::kUnitWizard, at(1, 0), Arena::player(0), 0)).at(0);
    CHECK(sim::set_loadout(w, data, &events, wizard, kStart) == LoadoutResult::NoHero);  // no book
    CHECK(a.loadout(hero) == kStart);
    CHECK(a.book(hero).pending == comp::kNoPendingLoadout);
    std::size_t failed = 0;
    for (const SimEvent& ev : events.drain()) {
        CHECK(ev.type == SimEvent::Type::LoadoutFailed);
        ++failed;
    }
    CHECK(failed == 5);
}

TEST_CASE("arcanist: away from the base a loadout is queued and applies when the hero walks in",
          "[spellbook][arcanist]") {
    Arena a;
    a.base(at(0, 0), 0);
    const Entity hero = a.arcanist(at(20, 0), 0);
    const std::uint32_t lineup = sim::pack_loadout(kIcicle, kNova, kSeal, kBlizzard);
    a.tick({Command::set_loadout(hero, lineup)});
    CHECK(a.loadout(hero) == kStart);  // not here
    CHECK(a.book(hero).pending == lineup);
    CHECK(a.events_of(SimEvent::Type::LoadoutQueued).size() == 1);
    const sim::UnitStatus away = sim::unit_status(a.world.world(), *a.world.game_data(), hero, a.world.tick_duration_seconds());
    CHECK(away.spellbook.valid);
    CHECK_FALSE(away.spellbook.can_change_now);
    CHECK(away.spellbook.pending == lineup);

    // Choosing the current loadout cancels the queued one; queue it again and walk home.
    a.tick({Command::set_loadout(hero, kStart)});
    CHECK(a.book(hero).pending == comp::kNoPendingLoadout);
    a.tick({Command::set_loadout(hero, lineup), Command::move_to(hero, at(0, 0), 6.0)});
    bool applied = false;
    for (int i = 0; i < 4 * 60 && !applied; ++i) {
        a.tick();
        applied = !a.events_of(SimEvent::Type::LoadoutChanged).empty();
    }
    REQUIRE(applied);
    CHECK(a.loadout(hero) == lineup);
    CHECK(a.book(hero).pending == comp::kNoPendingLoadout);
    const Vec3 p = a.world.world().get<comp::Position>(hero).value;
    CHECK(p.x <= 7.01);  // it changed at the shop's edge, not before
}

TEST_CASE("arcanist: a dead hero changes its loadout at once, a queued one applies when it dies", "[spellbook][arcanist]") {
    Arena a;
    const Entity hero = a.arcanist(at(20, 0), 0);
    const Entity foe = a.dummy(at(25, 0), 1);
    const std::uint32_t lineup = sim::pack_loadout(kWard, kThunder, kIcicle, kBlizzard);
    a.tick({Command::set_loadout(hero, lineup)});
    CHECK(a.book(hero).pending == lineup);
    (void)sim::apply_damage(a.world.world(), sim::make_damage(a.world.world(), foe, hero, 1.0e6, comp::DamageType::Pure));
    a.run(2);
    REQUIRE(sim::is_dead_hero(a.world.world(), hero));
    CHECK(a.loadout(hero) == lineup);

    a.tick({Command::set_loadout(hero, kStart)});  // still dead: at once
    CHECK(a.loadout(hero) == kStart);
}

TEST_CASE("arcanist: cooldowns belong to the spells; a swap neither resets nor shares one", "[spellbook][arcanist]") {
    Arena a;
    a.base(at(0, 0), 0);
    const Entity hero = a.arcanist(at(0, 0), 0);
    const Entity foe = a.dummy(at(5, 0), 1);
    a.tick({Command::cast_ability(hero, 0, foe)});  // the missile: 0.3 s cast point, 7 s cooldown
    a.run(30);
    const std::uint32_t missile_cd = a.slots(hero).cooldown_ticks[0];
    REQUIRE(missile_cd > 6 * 60);

    // The icicle takes Q: ready at once. The missile moves to W and brings its cooldown along.
    a.tick({Command::set_loadout(hero, sim::pack_loadout(kIcicle, kMissile, kSeal, kStarfall))});
    CHECK(a.slots(hero).cooldown_ticks[0] == 0);
    CHECK(a.slots(hero).cooldown_ticks[1] + 1 == missile_cd);  // one tick counted down since

    // Out of the slots it keeps counting down; back into Q it brings what is left.
    a.tick({Command::set_loadout(hero, sim::pack_loadout(kIcicle, kNova, kSeal, kStarfall))});
    a.run(60);
    a.tick({Command::set_loadout(hero, kStart)});
    CHECK(a.slots(hero).cooldown_ticks[0] + 63 == missile_cd);  // one per tick, in a slot or not
    const sim::UnitStatus status = sim::unit_status(a.world.world(), *a.world.game_data(), hero, a.world.tick_duration_seconds());
    CHECK(status.spellbook.cooldown_remaining_seconds[kMissile] == status.abilities[0].cooldown_remaining_seconds);
    CHECK(status.spellbook.cooldown_remaining_seconds[kIcicle] == 0.0);
}

TEST_CASE("arcanist: a swap interrupts a cast point only when it changes that slot's spell", "[spellbook][arcanist]") {
    Arena a;
    a.base(at(0, 0), 0);
    const Entity hero = a.arcanist(at(0, 0), 0);
    const Entity foe = a.dummy(at(5, 0), 1);
    a.tick({Command::cast_ability(hero, 0, foe)});  // the missile winds up (0.3 s)
    REQUIRE(a.world.world().has<comp::Casting>(hero));
    a.tick({Command::set_loadout(hero, sim::pack_loadout(kMissile, kIcicle, kSeal, kStarfall))});  // W only
    CHECK(a.world.world().has<comp::Casting>(hero));
    a.tick({Command::set_loadout(hero, sim::pack_loadout(kThunder, kIcicle, kSeal, kStarfall))});  // Q changes
    CHECK_FALSE(a.world.world().has<comp::Casting>(hero));
    CHECK(a.slots(hero).cooldown_ticks[0] == 0);  // nothing was paid
    CHECK(a.world.world().get<comp::Mana>(hero).current == 2000.0);
}

TEST_CASE("arcanist: the book panel lists the spells, where each fits and the loadout", "[spellbook][arcanist]") {
    Arena a;
    a.base(at(0, 0), 0);
    const Entity hero = a.arcanist(at(0, 0), 0);
    const sim::UnitStatus s = sim::unit_status(a.world.world(), *a.world.game_data(), hero, a.world.tick_duration_seconds());
    REQUIRE(s.spellbook.valid);
    CHECK(s.spellbook.can_change_now);
    CHECK(s.spellbook.loadout == kStart);
    CHECK(s.spellbook.pending == comp::kNoPendingLoadout);
    CHECK(s.spellbook.spells[kWard] == sim::kAbilityArcaneWard);
    CHECK(s.spellbook.fits_slots[kWard] == 0b0111u);      // Q / W / E
    CHECK(s.spellbook.fits_slots[kStarfall] == 0b1000u);  // R
    const sim::UnitStatus wizard = sim::unit_status(
        a.world.world(), *a.world.game_data(),
        a.world.submit(Command::spawn_from_def(sim::kUnitWizard, at(2, 0), Arena::player(0), 0)).at(0),
        a.world.tick_duration_seconds());
    CHECK_FALSE(wizard.spellbook.valid);
}

TEST_CASE("arcanist: the book and a queued loadout are state: snapshots keep them, the checksum sees them",
          "[spellbook][arcanist][replay]") {
    Arena a;
    a.base(at(0, 0), 0);
    const Entity hero = a.arcanist(at(0, 0), 0);
    const Entity foe = a.dummy(at(5, 0), 1);
    a.tick({Command::cast_ability(hero, 0, foe)});
    a.run(30);
    a.tick({Command::set_loadout(hero, sim::pack_loadout(kIcicle, kNova, kSeal, kStarfall)),
            Command::move_to(hero, at(20, 0), 6.0)});
    a.run(4 * 60);
    a.tick({Command::set_loadout(hero, kStart)});  // queued: out of the base
    REQUIRE(a.book(hero).pending == kStart);
    REQUIRE(a.book(hero).cooldown_ticks[kMissile] > 0);

    core::serialization::ByteWriter writer;
    sim::save_world(a.world, writer);
    SimWorld copy{11};
    core::serialization::ByteReader reader(writer.bytes());
    sim::load_world(copy, reader);
    CHECK(sim::world_checksum(copy) == sim::world_checksum(a.world));
    REQUIRE(copy.world().has<comp::Spellbook>(hero));
    CHECK(copy.world().get<comp::Spellbook>(hero).pending == kStart);
    CHECK(copy.world().get<comp::Spellbook>(hero).cooldown_ticks[kMissile] == a.book(hero).cooldown_ticks[kMissile]);

    const std::uint64_t before = sim::world_checksum(a.world);
    a.world.world().get<comp::Spellbook>(hero).pending = comp::kNoPendingLoadout;
    CHECK(sim::world_checksum(a.world) != before);
}
