// Cheats (components::Cheats, Command::SetCheats; docs/cheats.md): god mode and free spells are simulation state set by
// a server-issued command, so a match with cheats is deterministic and replays exactly.
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/cheats.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"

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

struct Arena {
    SimWorld world{11};
    Arena() { world.set_events_enabled(true); }
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    void run(int n) { for (int i = 0; i < n; ++i) tick(); }
    Entity hero(std::uint32_t def, Vec3 p, int team) {
        const Entity e = world.submit(Command::spawn_from_def(def, p, core::PlayerId{static_cast<std::uint32_t>(team + 1)}, team)).at(0);
        comp::Abilities& slots = world.world().get<comp::Abilities>(e);
        for (std::uint32_t i = 0; i < comp::kMaxAbilitySlots; ++i) slots.level[i] = 1;
        return e;
    }
    double hp(Entity e) const { return world.world().get<comp::Health>(e).current; }
    double mana(Entity e) const { return world.world().get<comp::Mana>(e).current; }
    int casts() {
        int n = 0;
        for (const SimEvent& ev : world.drain_events()) n += ev.type == SimEvent::Type::AbilityCast ? 1 : 0;
        return n;
    }
};

}  // namespace

TEST_CASE("cheats: set by a command, unknown bits dropped, 0 removes them", "[cheats]") {
    Arena a;
    const Entity w = a.hero(sim::kUnitWizard, at(0, 0), 0);
    CHECK(sim::cheat_flags(a.world.world(), w) == 0u);
    a.tick({Command::set_cheats(w, comp::kCheatGodMode | 0x80u)});
    CHECK(sim::cheat_flags(a.world.world(), w) == comp::kCheatGodMode);
    a.tick({Command::set_cheats(w, comp::kCheatAll)});
    CHECK(sim::cheat_flags(a.world.world(), w) == comp::kCheatAll);
    a.tick({Command::set_cheats(w, 0)});
    CHECK_FALSE(a.world.world().has<comp::Cheats>(w));
    a.tick({Command::set_cheats(Entity{}, comp::kCheatAll)});  // nobody: nothing happens
}

TEST_CASE("cheats: god mode takes no damage from attacks or abilities, and ends with the cheat", "[cheats]") {
    Arena a;
    const Entity god = a.hero(sim::kUnitFootman, at(0, 0), 0);
    const Entity foe = a.hero(sim::kUnitWizard, at(5, 0), 1);
    comp::Mana& foe_mana = a.world.world().get<comp::Mana>(foe);
    foe_mana.max = foe_mana.current = 1000.0;
    const double full = a.hp(god);
    a.tick({Command::set_cheats(god, comp::kCheatGodMode), Command::attack_target(foe, god, 6.0),
            Command::cast_ability(foe, 0, god)});  // bolts and a lightning strike
    a.run(240);
    CHECK(a.hp(god) == full);
    CHECK(a.world.world().is_alive(god));

    a.tick({Command::set_cheats(god, 0)});
    a.run(120);
    CHECK(a.hp(god) < full);
}

TEST_CASE("cheats: free spells cost no mana and start no cooldown; the panel shows them castable", "[cheats]") {
    Arena a;
    const Entity w = a.hero(sim::kUnitWizard, at(0, 0), 0);
    (void)a.hero(sim::kUnitFootman, at(5, 0), 1);
    comp::Mana& mana = a.world.world().get<comp::Mana>(w);
    mana.current = 0.0;
    const double dt = a.world.tick_duration_seconds();
    CHECK_FALSE(sim::unit_status(a.world.world(), *a.world.game_data(), w, dt).abilities[1].castable);  // no mana

    a.tick({Command::set_cheats(w, comp::kCheatFreeSpells)});
    const sim::UnitStatus status = sim::unit_status(a.world.world(), *a.world.game_data(), w, dt);
    CHECK(status.cheats == comp::kCheatFreeSpells);
    CHECK(status.abilities[1].castable);
    (void)a.world.drain_events();
    for (int i = 0; i < 3; ++i) {  // glacial burst three times in a row, with an empty pool
        a.tick({Command::cast_ability(w, 1, Entity{}, at(5, 0))});
        a.run(30);  // its 0.45 s cast point
    }
    CHECK(a.casts() == 3);
    CHECK(a.mana(w) < 20.0);  // regeneration only: nothing was paid
    CHECK(a.world.world().get<comp::Abilities>(w).cooldown_ticks[1] == 0);

    a.tick({Command::set_cheats(w, 0)});
    a.world.world().get<comp::Mana>(w).current = 1000.0;
    a.tick({Command::cast_ability(w, 1, Entity{}, at(5, 0))});
    a.run(30);
    a.tick({Command::cast_ability(w, 1, Entity{}, at(5, 0))});  // refused: on cooldown now
    a.run(30);
    CHECK(a.casts() == 1);
    CHECK(a.world.world().get<comp::Abilities>(w).cooldown_ticks[1] > 0);
}

TEST_CASE("cheats: free spells also free item actives", "[cheats][items]") {
    Arena a;
    const Entity hero = a.hero(sim::kUnitFootman, at(0, 0), 0);
    const Entity foe = a.hero(sim::kUnitFootman, at(3, 0), 1);
    a.tick({Command::spawn_shop(at(0, 0), sim::kShopAll, 7.0)});
    sim::grant_gold(a.world.world(), core::PlayerId{1}, 5000);
    a.tick({Command::buy_item(hero, sim::kItemStunRod), Command::set_cheats(hero, comp::kCheatFreeSpells)});
    REQUIRE(a.world.world().get<comp::Inventory>(hero).slots[0].item == sim::kItemStunRod);
    a.world.world().get<comp::Mana>(hero).current = 0.0;
    int stuns = 0;
    for (int i = 0; i < 2; ++i) {
        a.tick({Command::use_item(hero, 0, foe)});
        for (const SimEvent& ev : a.world.drain_events()) stuns += ev.type == SimEvent::Type::ItemUsed ? 1 : 0;
    }
    CHECK(stuns == 2);
    CHECK(a.world.world().get<comp::Inventory>(hero).slots[0].cooldown_ticks == 0);
}

TEST_CASE("cheats: survive snapshots and keep the match deterministic", "[cheats][replay]") {
    Arena a;
    const Entity god = a.hero(sim::kUnitFootman, at(0, 0), 0);
    const Entity foe = a.hero(sim::kUnitFootman, at(2, 0), 1);
    a.tick({Command::set_cheats(god, comp::kCheatAll), Command::attack_target(foe, god, 6.0)});
    a.run(10);
    core::serialization::ByteWriter w;
    sim::save_world(a.world, w);
    SimWorld b(11);
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(b, r);
    REQUIRE(sim::world_checksum(b) == sim::world_checksum(a.world));
    CHECK(sim::cheat_flags(b.world(), god) == comp::kCheatAll);
    for (int i = 0; i < 120; ++i) {
        a.tick();
        b.tick(SimTick{b.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(b) == sim::world_checksum(a.world));
}
