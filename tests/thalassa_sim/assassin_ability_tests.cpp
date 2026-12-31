// The Assassin's kit (UnitDef 107, docs/assassin_abilities.md): data rows only (a leap, a melee nuke with poison, an
// area silence, a pure-damage ultimate). These tests pin the numbers and that each ability does what its effects show.
#include <algorithm>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/stats.hpp"

using namespace thalassa;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::SimEvent;
using sim::SimWorld;
namespace comp = sim::components;

namespace {

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

constexpr std::uint32_t kLeap = 0;  // slots of the Assassin
constexpr std::uint32_t kFlurry = 1;
constexpr std::uint32_t kSmoke = 2;
constexpr std::uint32_t kAssassinate = 3;

struct Alley {
    SimWorld world{13};
    Alley() { world.set_events_enabled(true); }
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    void run(int n) { for (int i = 0; i < n; ++i) tick(); }

    // An Assassin with every slot at `level` (the ultimate capped at its max), full mana.
    Entity assassin(Vec3 p, int team, std::uint32_t level = 1) {
        const Entity e = world.submit(Command::spawn_from_def(sim::kUnitAssassin, p, player(team), team)).at(0);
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
    Vec3 pos(Entity e) const { return world.world().get<comp::Position>(e).value; }
    std::uint32_t flags(Entity e) const { return sim::get_stats(world.world(), e).state_flags; }
    bool has_modifier(Entity e, std::uint32_t id) {  // every applied effect is an entity with a Modifier
        bool found = false;
        world.world().each<comp::Modifier>([&](Entity, const comp::Modifier& m) { found = found || (m.target == e && m.def == id); });
        return found;
    }
    std::vector<SimEvent> run_until(SimEvent::Type type, int limit, int& ticks) {
        for (ticks = 1; ticks <= limit; ++ticks) {
            tick();
            std::vector<SimEvent> found;
            for (const SimEvent& ev : world.drain_events()) {
                if (ev.type == type) found.push_back(ev);
            }
            if (!found.empty()) return found;
        }
        return {};
    }
};

}  // namespace

TEST_CASE("assassin: a quick melee hero with four abilities, the ultimate at hero levels 6 / 12 / 18", "[ability][assassin]") {
    const sim::GameData& data = *sim::GameData::builtin();
    const sim::UnitDef& assassin = *data.unit(sim::kUnitAssassin);
    CHECK(assassin.kind == static_cast<std::uint32_t>(comp::UnitKind::Hero));
    CHECK(assassin.attack_kind == comp::AttackProfile::kMelee);
    CHECK(assassin.attack_cooldown_seconds < data.unit(sim::kUnitFootman)->attack_cooldown_seconds);  // quicker than the Beast
    CHECK(assassin.abilities[kLeap] == sim::kAbilityShadowLeap);
    CHECK(assassin.abilities[kFlurry] == sim::kAbilityVenomFlurry);
    CHECK(assassin.abilities[kSmoke] == sim::kAbilitySmokeBomb);
    CHECK(assassin.abilities[kAssassinate] == sim::kAbilityAssassinate);
    for (const std::uint32_t id : assassin.abilities) {
        const sim::AbilityDef& def = *data.ability(id);
        CHECK(def.cast_point_seconds > 0.0);  // every one is timed to its animation
        const bool ultimate = id == sim::kAbilityAssassinate;
        CHECK(def.max_level == (ultimate ? 3u : 4u));
        CHECK(def.unlock_level == (ultimate ? 6u : 1u));
        CHECK(def.level_step == (ultimate ? 6u : 2u));
    }
    const sim::AbilityNumbers ult3 = sim::ability_numbers(*data.ability(sim::kAbilityAssassinate), 3);
    CHECK(ult3.damage == 450.0);
    CHECK(ult3.cooldown_seconds == 40.0);
}

TEST_CASE("shadow leap: leaps to the point and hits the enemies 2 m around the landing", "[ability][assassin][leap]") {
    Alley a;
    const Entity me = a.assassin(at(0, 0), 0);
    const Entity near = a.dummy(at(7, 1.5), 1);   // 1.5 m from the landing
    const Entity far = a.dummy(at(7, 3), 1);      // 3 m: outside
    (void)a.world.drain_events();
    a.tick({Command::cast_ability(me, kLeap, Entity{}, at(7, 0))});
    int ticks = 0;
    REQUIRE(a.run_until(SimEvent::Type::AbilityCast, 30, ticks).size() == 1);
    CHECK(ticks == 18);  // 0.3 s cast point
    const std::vector<SimEvent> landed = a.run_until(SimEvent::Type::AbilityImpact, 60, ticks);
    REQUIRE(landed.size() == 1);
    CHECK(ticks == 20);  // 7 m at 20 m/s = 21 ticks, the first one in the tick of the cast
    CHECK(a.pos(me).x == 7.0);
    CHECK(a.hp(near) == 5000.0 - 50.0);  // physical, the dummy has no armor
    CHECK(a.hp(far) == 5000.0);
}

TEST_CASE("venom flurry: the combo's last blow, then poison that lasts longer per level", "[ability][assassin]") {
    double damage[2] = {0.0, 0.0};
    bool poisoned_later[2] = {false, false};
    for (const std::uint32_t level : {1u, 4u}) {
        Alley a;
        const Entity me = a.assassin(at(0, 0), 0, level);
        const Entity foe = a.dummy(at(2, 0), 1);
        (void)a.world.drain_events();
        a.tick({Command::cast_ability(me, kFlurry, foe)});
        int ticks = 0;
        REQUIRE(a.run_until(SimEvent::Type::AbilityCast, 40, ticks).size() == 1);
        CHECK(ticks == 30);  // 0.5 s
        const int i = level == 1 ? 0 : 1;
        damage[i] = 5000.0 - a.hp(foe);
        CHECK(a.has_modifier(foe, sim::kModPoison));
        a.run(5 * 60);  // 5 s: level 1 poison (4 s) is over, level 4's (7 s) is not
        poisoned_later[i] = a.has_modifier(foe, sim::kModPoison);
    }
    CHECK(damage[0] == 60.0);
    CHECK(damage[1] == 180.0);
    CHECK_FALSE(poisoned_later[0]);
    CHECK(poisoned_later[1]);
}

TEST_CASE("smoke bomb: silences the enemies in its 3 m and stops their casts", "[ability][assassin]") {
    Alley a;
    const Entity me = a.assassin(at(0, 0), 0);
    const Entity caster = a.assassin(at(6, 0), 1);
    const Entity outside = a.dummy(at(6, 4), 1);
    a.tick({Command::cast_ability(me, kSmoke, Entity{}, at(6, 0))});
    a.run(31);  // 0.5 s cast point
    CHECK((a.flags(caster) & sim::kStateSilenced) != 0);
    CHECK((a.flags(outside) & sim::kStateSilenced) == 0);
    CHECK(a.hp(outside) == 5000.0);
    (void)a.world.drain_events();
    a.tick({Command::cast_ability(caster, kFlurry, me)});
    bool refused = false;
    for (const SimEvent& ev : a.world.drain_events()) {
        refused = refused || (ev.type == SimEvent::Type::AbilityFailed &&
                              ev.value == static_cast<double>(sim::CastResult::Disabled));
    }
    CHECK(refused);
}

TEST_CASE("assassinate: pure damage that armor and magic resistance do not reduce", "[ability][assassin]") {
    Alley a;
    const Entity me = a.assassin(at(0, 0), 0, 3);
    const Entity beast = a.world.submit(Command::spawn_from_def(sim::kUnitFootman, at(2, 0), Alley::player(1), 1)).at(0);
    a.world.world().get<comp::Health>(beast).max = a.world.world().get<comp::Health>(beast).current = 2000.0;
    (void)a.world.drain_events();
    a.tick({Command::cast_ability(me, kAssassinate, beast)});
    int ticks = 0;
    REQUIRE(a.run_until(SimEvent::Type::AbilityCast, 40, ticks).size() == 1);
    CHECK(ticks == 27);  // 0.45 s
    CHECK(a.hp(beast) <= 2000.0 - 450.0);  // the Beast's 2 armor and 25 % resistance do not count
    CHECK(a.hp(beast) > 2000.0 - 450.0 - 30.0);  // (a melee swing of the Beast's own may have been regenerated or not)
}
