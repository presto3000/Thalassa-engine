// The Wizard's kit (UnitDef 106, docs/wizard_abilities.md): data rows only, built from the mechanics the Beast brought
// (cast points, leaps). These tests pin the kit's numbers and that each ability does what its effects show.
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/nav/nav_map.hpp"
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

constexpr std::uint32_t kLightning = 0;  // slots of the Wizard
constexpr std::uint32_t kBurst = 1;
constexpr std::uint32_t kBlink = 2;
constexpr std::uint32_t kCataclysm = 3;

struct Tower {
    SimWorld world{7};
    Tower() { world.set_events_enabled(true); }
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    void run(int n) { for (int i = 0; i < n; ++i) tick(); }

    // A Wizard with every slot at `level` (the ultimate capped at its max), full mana.
    Entity wizard(Vec3 p, int team, std::uint32_t level = 1) {
        const Entity e = world.submit(Command::spawn_from_def(sim::kUnitWizard, p, player(team), team)).at(0);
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
    // Ticks until the next event of `type` (and the events of that tick), at most `limit`.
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

TEST_CASE("wizard: a ranged caster with four abilities, the ultimate at hero levels 6 / 12 / 18", "[ability][wizard]") {
    const sim::GameData& data = *sim::GameData::builtin();
    const sim::UnitDef& wizard = *data.unit(sim::kUnitWizard);
    CHECK(wizard.kind == static_cast<std::uint32_t>(comp::UnitKind::Hero));
    CHECK(wizard.attack_kind == comp::AttackProfile::kRanged);
    CHECK(wizard.attack_range == 6.0);
    CHECK(wizard.abilities[kLightning] == sim::kAbilityLightningStrike);
    CHECK(wizard.abilities[kBurst] == sim::kAbilityGlacialBurst);
    CHECK(wizard.abilities[kBlink] == sim::kAbilityBlink);
    CHECK(wizard.abilities[kCataclysm] == sim::kAbilityArcaneCataclysm);
    for (const std::uint32_t id : wizard.abilities) {
        const sim::AbilityDef& def = *data.ability(id);
        CHECK(def.cast_point_seconds > 0.0);  // every one is timed to its animation
        const bool ultimate = id == sim::kAbilityArcaneCataclysm;
        CHECK(def.max_level == (ultimate ? 3u : 4u));
        CHECK(def.unlock_level == (ultimate ? 6u : 1u));
        CHECK(def.level_step == (ultimate ? 6u : 2u));
    }
    const sim::AbilityNumbers burst1 = sim::ability_numbers(*data.ability(sim::kAbilityGlacialBurst), 1);
    const sim::AbilityNumbers burst4 = sim::ability_numbers(*data.ability(sim::kAbilityGlacialBurst), 4);
    CHECK(burst4.damage > burst1.damage);
    CHECK(burst4.modifier_seconds > burst1.modifier_seconds);
    CHECK(burst4.cooldown_seconds < burst1.cooldown_seconds);
    const sim::AbilityNumbers cataclysm3 = sim::ability_numbers(*data.ability(sim::kAbilityArcaneCataclysm), 3);
    CHECK(cataclysm3.damage == 350.0);
    CHECK(cataclysm3.cooldown_seconds == 50.0);
}

TEST_CASE("wizard: its attack is a projectile from 6 m", "[ability][wizard]") {
    Tower t;
    const Entity wizard = t.wizard(at(0, 0), 0);
    const Entity foe = t.dummy(at(5.5, 0), 1);
    t.tick({Command::attack_target(wizard, foe, 6.0)});
    int ticks = 0;
    const std::vector<SimEvent> launched = t.run_until(SimEvent::Type::ProjectileLaunched, 60, ticks);
    REQUIRE(launched.size() == 1);
    CHECK(ticks >= 23);  // the 0.4 s attack point
    CHECK(t.hp(foe) == 5000.0);  // in flight
    const std::vector<SimEvent> hit = t.run_until(SimEvent::Type::ProjectileHit, 60, ticks);
    REQUIRE(hit.size() == 1);
    CHECK(t.hp(foe) < 5000.0);
}

TEST_CASE("lightning strike: after its 0.3 s cast point, damage and a short stun", "[ability][wizard]") {
    Tower t;
    const Entity wizard = t.wizard(at(0, 0), 0);
    const Entity foe = t.dummy(at(7, 0), 1);
    (void)t.world.drain_events();
    t.tick({Command::cast_ability(wizard, kLightning, foe)});
    int ticks = 0;
    const std::vector<SimEvent> cast = t.run_until(SimEvent::Type::AbilityCast, 40, ticks);
    REQUIRE(cast.size() == 1);
    CHECK(ticks == 18);  // 0.3 s at 60 Hz
    CHECK(t.hp(foe) == 5000.0 - 75.0);  // the dummy has no magic resistance
    t.tick();
    CHECK((t.flags(foe) & sim::kStateStunned) != 0);
    t.run(16);  // 0.25 s
    CHECK((t.flags(foe) & sim::kStateStunned) == 0);
}

TEST_CASE("glacial burst: damages and slows the enemies around the aimed point only", "[ability][wizard]") {
    Tower t;
    const Entity wizard = t.wizard(at(0, 0), 0);
    const Entity inside = t.dummy(at(9, 3), 1);    // 3 m from the point
    const Entity outside = t.dummy(at(9, 4), 1);   // 4 m: outside the 3.5 m radius
    const Entity friend_ = t.dummy(at(9, -1), 0);
    t.tick({Command::cast_ability(wizard, kBurst, Entity{}, at(9, 0))});
    t.run(30);  // 0.45 s cast point
    CHECK(t.hp(inside) < 5000.0);
    CHECK(sim::speed_scale(t.world.world(), inside) < 1.0);
    CHECK(t.hp(outside) == 5000.0);
    CHECK(sim::speed_scale(t.world.world(), outside) == 1.0);
    CHECK(t.hp(friend_) == 5000.0);
}

TEST_CASE("blink: the wizard is at the aimed point two ticks after the cast and hits nothing", "[ability][wizard][leap]") {
    Tower t;
    const Entity wizard = t.wizard(at(0, 0), 0);
    const Entity foe = t.dummy(at(10, 0.5), 1);  // standing at the landing
    (void)t.world.drain_events();
    t.tick({Command::cast_ability(wizard, kBlink, Entity{}, at(10, 0))});
    int ticks = 0;
    REQUIRE(t.run_until(SimEvent::Type::AbilityCast, 20, ticks).size() == 1);
    CHECK(ticks == 6);  // 0.1 s cast point
    const std::vector<SimEvent> landed = t.run_until(SimEvent::Type::AbilityImpact, 5, ticks);
    REQUIRE(landed.size() == 1);
    CHECK(ticks <= 2);
    CHECK(landed[0].value == sim::kAbilityBlink);
    CHECK(t.pos(wizard).x == 10.0);
    CHECK(t.hp(foe) == 5000.0);
    CHECK(t.flags(foe) == 0u);
}

TEST_CASE("blink: at most 10 m, and never through a wall", "[ability][wizard][leap]") {
    sim::nav::NavGrid grid(0.5, -20.0, -20.0, 80, 80);
    (void)grid.block_rect(5.0, -20.0, 6.0, 20.0);  // a wall across x = 5..6
    SimWorld world(5);
    world.set_nav_map(sim::nav::NavMap::create(std::move(grid), {0.5}));
    const Entity wizard = world.submit(Command::spawn_from_def(sim::kUnitWizard, at(0, 0), core::PlayerId{1}, 0)).at(0);
    world.world().get<comp::Abilities>(wizard).level[kBlink] = 1;
    world.tick(SimTick{0}, {Command::cast_ability(wizard, kBlink, Entity{}, at(9, 0))});
    for (int i = 0; i < 30; ++i) world.tick(SimTick{world.ticks_simulated()}, {});
    const Vec3 landed = world.world().get<comp::Position>(wizard).value;
    CHECK(landed.x > 3.0);
    CHECK(landed.x < 5.0);  // in front of the wall, not behind it

    // 8 m is one tick at 500 m/s: the whole jump is a single step, over a thin wall that its end point clears.
    sim::nav::NavGrid thin(0.5, -20.0, -20.0, 80, 80);
    (void)thin.block_rect(3.0, -20.0, 3.5, 20.0);
    SimWorld world2(5);
    world2.set_nav_map(sim::nav::NavMap::create(std::move(thin), {0.5}));
    const Entity w2 = world2.submit(Command::spawn_from_def(sim::kUnitWizard, at(0, 0), core::PlayerId{1}, 0)).at(0);
    world2.world().get<comp::Abilities>(w2).level[kBlink] = 1;
    world2.tick(SimTick{0}, {Command::cast_ability(w2, kBlink, Entity{}, at(8, 0))});
    for (int i = 0; i < 30; ++i) world2.tick(SimTick{world2.ticks_simulated()}, {});
    const Vec3 stopped = world2.world().get<comp::Position>(w2).value;
    CHECK(stopped.x > 1.5);
    CHECK(stopped.x < 3.0);  // stopped in front of it, not carried through

    Tower t;  // no nav map: an aim beyond the cast range is refused, one inside it is reached exactly
    const Entity w = t.wizard(at(0, 0), 0);
    t.tick({Command::cast_ability(w, kBlink, Entity{}, at(13, 0))});
    t.run(20);
    CHECK(t.pos(w).x == 0.0);
    t.tick({Command::cast_ability(w, kBlink, Entity{}, at(0, -10))});
    t.run(20);
    CHECK(t.pos(w).y == -10.0);
}

TEST_CASE("arcane cataclysm: a long wind-up, then damage and a stun that grow with the level", "[ability][wizard]") {
    double damage[2] = {0.0, 0.0};
    int stun_ticks[2] = {0, 0};
    for (const std::uint32_t level : {1u, 3u}) {
        Tower t;
        const Entity wizard = t.wizard(at(0, 0), 0, level);
        const Entity foe = t.dummy(at(10, 2), 1);  // 2 m from the point, inside 4.5 m
        const Entity far = t.dummy(at(10, 6), 1);  // 6 m: outside
        (void)t.world.drain_events();
        t.tick({Command::cast_ability(wizard, kCataclysm, Entity{}, at(10, 0))});
        int ticks = 0;
        REQUIRE(t.run_until(SimEvent::Type::AbilityCast, 60, ticks).size() == 1);
        CHECK(ticks == 45);  // 0.75 s
        const int i = level == 1 ? 0 : 1;
        damage[i] = 5000.0 - t.hp(foe);
        CHECK(t.hp(far) == 5000.0);
        t.tick();
        while ((t.flags(foe) & sim::kStateStunned) != 0) {
            t.tick();
            ++stun_ticks[i];
        }
    }
    CHECK(damage[0] == 150.0);
    CHECK(damage[1] == 350.0);
    CHECK(stun_ticks[1] > stun_ticks[0]);
}
