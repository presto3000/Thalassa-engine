#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/random.hpp"
#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/nav/nav_map.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/trees.hpp"
#include "thalassa/sim/vision.hpp"
#include "test_game_data.hpp"

// Fog of war, steps F1a / F1b / F1c (docs/fog_of_war.md): per-team vision grids derived from the state, the rules
// that read them, line of sight through trees and over high ground.

using namespace thalassa;
using core::PlayerId;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::SimWorld;
using sim::VisionRules;
namespace comp = sim::components;

namespace {

constexpr double kDt = 1.0 / 60.0;

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

std::shared_ptr<const sim::GameData> data_with(const VisionRules& vision) { return sim::test::builtin_with_vision(vision); }

// A 100 x 100 m open map (1 m nav cells) with the built-in content (0.5 m vision cells).
struct Match {
    explicit Match(std::shared_ptr<const sim::GameData> data = nullptr, bool with_map = true)
        : Match(std::move(data),
                with_map ? sim::nav::NavMap::create(sim::nav::NavGrid(1.0, 0.0, 0.0, 100, 100)) : nullptr) {}
    Match(std::shared_ptr<const sim::GameData> data, std::shared_ptr<const sim::nav::NavMap> map) : world(7) {
        if (data) world.set_game_data(std::move(data));
        if (map) world.set_nav_map(std::move(map));
    }
    Entity spawn(std::uint32_t def, Vec3 p, std::int32_t team, std::uint32_t player = 1) {
        const sim::CommandContext ctx = world.command_context();
        return sim::apply_commands(world.world(), {Command::spawn_from_def(def, p, PlayerId{player}, team)}, &ctx).at(0);
    }
    void tick(const std::vector<Command>& cmds = {}) { world.tick(SimTick{world.ticks_simulated()}, cmds); }
    void run(int ticks) { for (int i = 0; i < ticks; ++i) tick(); }
    [[nodiscard]] bool sees(std::int32_t team, Entity e) const { return world.vision().entity_visible(world.world(), team, e); }
    [[nodiscard]] double hp(Entity e) const { return world.world().get<comp::Health>(e).current; }
    void learn_all(Entity hero) {
        comp::Abilities& slots = world.world().get<comp::Abilities>(hero);
        for (std::uint32_t i = 0; i < comp::kMaxAbilitySlots; ++i) slots.level[i] = slots.id[i] != 0 ? 1u : 0u;
    }
    [[nodiscard]] static bool emitted(const std::vector<sim::SimEvent>& events, sim::SimEvent::Type type) {
        for (const sim::SimEvent& e : events) {
            if (e.type == type) return true;
        }
        return false;
    }

    SimWorld world;
};

// Always night: heroes see 8 m (the archer still shoots 15 m), creeps 7.5 m.
std::shared_ptr<const sim::GameData> night_data() {
    VisionRules rules;
    rules.day_seconds = 0.0;
    rules.night_seconds = 1.0;
    return data_with(rules);
}

Entity plant(Match& m, Vec3 p) {
    return sim::apply_commands(m.world.world(), {Command::spawn_tree(p, 0.6)}).at(0);
}

// A legacy unit without a UnitDef: no courier comes with it, it sees the 19 m default range.
Entity watcher(Match& m, Vec3 p, std::int32_t team) {
    return sim::apply_commands(m.world.world(),
                               {Command::spawn_unit(p, PlayerId{static_cast<std::uint32_t>(team) + 1u}, team, 100.0,
                                                    0.0, 0.0, 1.0)})
        .at(0);
}

// A solid line of trees along x = `x` from y = 40 to y = 60 (1 m apart, 0.6 m radius: no gaps).
void plant_wall(Match& m, double x) {
    for (int y = 40; y <= 60; ++y) (void)plant(m, at(x, y));
}

// Terrain raised to `level` over [x0, x1) x [y0, y1) meters (whole 1 m nav cells); later raises cover earlier ones.
struct Raise {
    int x0, y0, x1, y1;
    std::uint8_t level;
};

// The 100 x 100 m map of Match with terrain levels.
std::shared_ptr<const sim::nav::NavMap> terrain(std::initializer_list<Raise> raises) {
    sim::nav::NavGrid grid(1.0, 0.0, 0.0, 100, 100);
    std::vector<std::uint8_t> levels(grid.cell_count(), 0);
    for (const Raise& r : raises) {
        for (int y = r.y0; y < r.y1; ++y) {
            for (int x = r.x0; x < r.x1; ++x) levels[grid.index_of(sim::nav::Cell{x, y})] = r.level;
        }
    }
    return sim::nav::NavMap::create(std::move(grid), {}, std::move(levels));
}

}  // namespace

TEST_CASE("vision: without a nav map there is no fog, everyone sees everything", "[vision]") {
    Match m(nullptr, /*with_map=*/false);
    const Entity hero = m.spawn(sim::kUnitFootman, at(10, 10), 0);
    const Entity far = m.spawn(sim::kUnitMeleeCreep, at(90, 90), 1);
    m.tick();
    CHECK_FALSE(m.world.vision().active());
    CHECK(m.sees(0, far));
    CHECK(m.sees(1, hero));
    CHECK(m.world.vision().point_visible(5, at(-1000, 0)));
    CHECK_FALSE(m.world.vision().grid(0).has_value());
    CHECK(m.world.vision().teams().empty());
}

TEST_CASE("vision: disabled rules turn the fog off even with a nav map", "[vision]") {
    VisionRules rules;
    rules.enabled = false;
    Match m(data_with(rules));
    const Entity far = m.spawn(sim::kUnitMeleeCreep, at(90, 90), 1);
    (void)m.spawn(sim::kUnitFootman, at(10, 10), 0);
    m.tick();
    CHECK_FALSE(m.world.vision().active());
    CHECK(m.sees(0, far));
}

TEST_CASE("vision: a team sees what its units see, and no further", "[vision]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(10, 10), 0);       // hero: 18 m by day
    const Entity near = m.spawn(sim::kUnitMeleeCreep, at(25, 10), 1);    // 15 m from the hero
    const Entity far = m.spawn(sim::kUnitMeleeCreep, at(40, 10), 1);     // 30 m from the hero
    m.tick();  // vision is rebuilt at the end of the tick

    REQUIRE(m.world.vision().active());
    CHECK(m.sees(0, hero));
    CHECK(m.sees(0, near));
    CHECK_FALSE(m.sees(0, far));
    // The creeps see 7.5 m: neither sees the hero; each team always sees its own units.
    CHECK_FALSE(m.sees(1, hero));
    CHECK(m.sees(1, near));
    CHECK(m.sees(1, far));
    // A team without any unit sees nothing.
    CHECK_FALSE(m.sees(2, hero));
    CHECK_FALSE(m.world.vision().grid(2).has_value());
    CHECK(m.world.vision().teams() == std::vector<std::int32_t>{0, 1});

    CHECK(m.world.vision().point_visible(0, at(10, 27.5)));
    CHECK_FALSE(m.world.vision().point_visible(0, at(10, 28.5)));
    CHECK_FALSE(m.world.vision().point_visible(0, at(-5, 10)));  // outside the map
}

TEST_CASE("vision: teammates share vision", "[vision]") {
    Match m;
    (void)m.spawn(sim::kUnitFootman, at(10, 10), 0, 1);
    (void)m.spawn(sim::kUnitArcher, at(80, 80), 0, 2);  // another player of team 0
    const Entity enemy_a = m.spawn(sim::kUnitMeleeCreep, at(20, 10), 1);
    const Entity enemy_b = m.spawn(sim::kUnitMeleeCreep, at(80, 70), 1);
    const Entity enemy_c = m.spawn(sim::kUnitMeleeCreep, at(50, 50), 1);  // ~42 m from both
    m.world.refresh_vision();
    CHECK(m.sees(0, enemy_a));
    CHECK(m.sees(0, enemy_b));
    CHECK_FALSE(m.sees(0, enemy_c));
}

TEST_CASE("vision: follows the units and forgets what they no longer see", "[vision]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(10, 10), 0);
    const Entity enemy = m.spawn(sim::kUnitMeleeCreep, at(20, 10), 1);
    m.world.refresh_vision();
    REQUIRE(m.sees(0, enemy));

    m.world.world().get<comp::Position>(hero).value = at(60, 60);
    m.world.world().get<comp::Position>(sim::courier_of(m.world.world(), m.world.world().get<comp::Owner>(hero).player))
        .value = at(60, 60);  // the courier that came with the hero (it sees too)
    m.world.refresh_vision();
    CHECK_FALSE(m.sees(0, enemy));
    CHECK(m.world.vision().point_visible(0, at(60, 70)));
    CHECK_FALSE(m.world.vision().point_visible(0, at(10, 10)));  // no memory: Dota has fog, not explored shroud

    // A dead unit is seen by nobody.
    m.world.world().destroy_entity(enemy);
    CHECK_FALSE(m.sees(1, enemy));
}

TEST_CASE("vision: units without a UnitDef and buildings use the default ranges", "[vision]") {
    Match m;
    const Entity legacy = sim::apply_commands(
        m.world.world(), {Command::spawn_unit(at(10, 10), PlayerId{1}, 0, 100.0, 0.0, 0.0, 1.0)}).front();
    const Entity enemy = m.spawn(sim::kUnitMeleeCreep, at(10, 28), 1);  // 18 m: inside the 19 m default
    m.world.refresh_vision();
    CHECK(sim::vision_range(m.world.world(), *m.world.game_data(), legacy, false) == 19.0);
    CHECK(sim::vision_range(m.world.world(), *m.world.game_data(), legacy, true) == 8.0);
    CHECK(sim::vision_range(m.world.world(), *m.world.game_data(), enemy, true) == 7.5);
    CHECK(m.sees(0, enemy));
}

TEST_CASE("vision: day and night alternate on the VisionRules cycle", "[vision]") {
    VisionRules rules;
    rules.day_seconds = 1.0;
    rules.night_seconds = 0.5;
    CHECK_FALSE(sim::is_night(rules, 0, kDt));
    CHECK_FALSE(sim::is_night(rules, 59, kDt));
    CHECK(sim::is_night(rules, 60, kDt));
    CHECK(sim::is_night(rules, 89, kDt));
    CHECK_FALSE(sim::is_night(rules, 90, kDt));  // next day
    rules.night_seconds = 0.0;
    CHECK_FALSE(sim::is_night(rules, 1000000, kDt));
    rules.day_seconds = 0.0;
    rules.night_seconds = 1.0;
    CHECK(sim::is_night(rules, 0, kDt));

    // Dota default: 5 minutes of day first.
    CHECK_FALSE(sim::is_night(VisionRules{}, 300 * 60 - 1, kDt));
    CHECK(sim::is_night(VisionRules{}, 300 * 60, kDt));

    // At night a hero sees 8 m instead of 18 m.
    VisionRules short_day;
    short_day.day_seconds = 1.0;
    short_day.night_seconds = 1.0;
    Match m(data_with(short_day));
    (void)m.spawn(sim::kUnitFootman, at(10, 10), 0);
    const Entity enemy = m.spawn(sim::kUnitMeleeCreep, at(22, 10), 1);  // 12 m
    m.tick();
    CHECK_FALSE(m.world.vision().night());
    CHECK(m.sees(0, enemy));
    for (int i = 0; i < 60; ++i) m.tick();
    CHECK(m.world.vision().night());
    CHECK_FALSE(m.sees(0, enemy));
}

TEST_CASE("vision: a loaded snapshot sees exactly what the saved world saw", "[vision][replay]") {
    VisionRules short_day;
    short_day.day_seconds = 0.5;
    short_day.night_seconds = 0.5;
    Match a(data_with(short_day));
    const Entity hero = a.spawn(sim::kUnitFootman, at(10, 10), 0);
    (void)a.spawn(sim::kUnitArcher, at(70, 30), 0, 2);
    (void)a.spawn(sim::kUnitRangedCreep, at(50, 50), 1);
    for (int i = 0; i < 12; ++i) (void)plant(a, at(30.0 + i, 46.0));  // trees shadow part of the view
    a.world.submit(Command::move_to(hero, at(40, 40), 6.0));
    for (int i = 0; i < 40; ++i) a.tick();  // night by now, hero walked

    core::serialization::ByteWriter w;
    sim::save_world(a.world, w);
    Match b(data_with(short_day));
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(b.world, r);

    CHECK(b.world.vision().night() == a.world.vision().night());
    CHECK(b.world.vision().teams() == a.world.vision().teams());
    for (const std::int32_t team : a.world.vision().teams()) {
        const auto ga = a.world.vision().grid(team);
        const auto gb = b.world.vision().grid(team);
        REQUIRE(ga.has_value());
        REQUIRE(gb.has_value());
        CHECK(ga->width == gb->width);
        CHECK(ga->height == gb->height);
        CHECK(std::vector<std::uint8_t>(ga->cells.begin(), ga->cells.end()) ==
              std::vector<std::uint8_t>(gb->cells.begin(), gb->cells.end()));
    }
    // Vision is derived: not part of the snapshot, so the checksums agree too.
    CHECK(sim::world_checksum(a.world) == sim::world_checksum(b.world));
}

TEST_CASE("vision: a fresh world with a nav map is active before its first tick", "[vision]") {
    Match m;
    CHECK(m.world.vision().active());
    CHECK(m.world.vision().teams().empty());
    const auto grid = m.world.vision().grid(0);
    CHECK_FALSE(grid.has_value());
}

TEST_CASE("vision: the grid covers the nav map in VisionRules cells", "[vision]") {
    Match m;
    (void)m.spawn(sim::kUnitFootman, at(0.2, 99.8), 0);  // in a corner: lighting is clipped to the grid
    m.world.refresh_vision();
    const auto grid = m.world.vision().grid(0);
    REQUIRE(grid.has_value());
    CHECK(grid->cell_size == 0.5);
    CHECK(grid->width == 200);
    CHECK(grid->height == 200);
    CHECK(grid->cells.size() == 200u * 200u);
    CHECK(grid->cells[199u * 200u] != 0);  // cell (0, 199): the hero's own
    CHECK(grid->cells[199u] == 0);         // cell (199, 0): the far corner
}

TEST_CASE("vision: GameData round-trips and validates the vision rules", "[vision][game_data]") {
    VisionRules rules;
    rules.enabled = false;
    rules.cell_size = 0.25;
    rules.day_seconds = 120.0;
    rules.night_seconds = 60.0;
    rules.default_day_range = 12.0;
    rules.default_night_range = 4.0;
    rules.trees_block_sight = false;
    rules.high_ground_blocks_sight = false;
    const auto data = data_with(rules);
    REQUIRE(data != nullptr);
    CHECK(data->hash() != sim::GameData::builtin()->hash());
    const auto copy = sim::GameData::deserialize(data->serialize());
    REQUIRE(copy != nullptr);
    CHECK(copy->hash() == data->hash());
    CHECK_FALSE(copy->vision().enabled);
    CHECK(copy->vision().cell_size == 0.25);
    CHECK(copy->vision().night_seconds == 60.0);
    CHECK(copy->vision().default_night_range == 4.0);
    CHECK_FALSE(copy->vision().trees_block_sight);
    CHECK(sim::GameData::builtin()->vision().trees_block_sight);
    CHECK_FALSE(copy->vision().high_ground_blocks_sight);
    CHECK(sim::GameData::builtin()->vision().high_ground_blocks_sight);
    const sim::UnitDef* creep = copy->unit(sim::kUnitMeleeCreep);
    REQUIRE(creep != nullptr);
    CHECK(creep->vision_day == 7.5);
    CHECK(creep->vision_night == 7.5);

    VisionRules bad;
    bad.cell_size = 0.0;
    CHECK(data_with(bad) == nullptr);
    bad = {};
    bad.night_seconds = -1.0;
    CHECK(data_with(bad) == nullptr);
    bad = {};
    bad.default_day_range = -1.0;
    CHECK(data_with(bad) == nullptr);
    bad = {};
    bad.default_night_range = 1001.0;  // vision ranges are capped at 1000 m
    CHECK(data_with(bad) == nullptr);

    const auto& builtin = *sim::GameData::builtin();
    std::vector<sim::UnitDef> units;
    for (const auto& [id, u] : builtin.units()) units.push_back(u);
    std::vector<sim::AbilityDef> abilities;
    for (const auto& [id, ab] : builtin.abilities()) abilities.push_back(ab);
    REQUIRE(sim::GameData::create(units, builtin.modifiers(), abilities) != nullptr);
    units.front().vision_night = -2.0;
    CHECK(sim::GameData::create(std::move(units), builtin.modifiers(), std::move(abilities)) == nullptr);
}

// ---- F1c: line of sight (trees block the sight of ground units) ---------------------------------------------------

TEST_CASE("line of sight: a tree hides what stands behind it, from both sides", "[vision][line_of_sight]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(20, 50), 0, 1);   // 18 m by day; its courier sees 6 m
    const Entity enemy = m.spawn(sim::kUnitFootman, at(28, 50), 1, 2);  // 8 m away, straight behind the tree
    const Entity beside = m.spawn(sim::kUnitMeleeCreep, at(28, 55), 1, 2);
    (void)plant(m, at(24, 50));
    m.world.refresh_vision();

    CHECK_FALSE(m.sees(0, enemy));
    CHECK_FALSE(m.sees(1, hero));  // symmetric: the enemy does not see the hero either
    CHECK(m.sees(0, beside));      // the tree's shadow is narrow
    CHECK(m.world.vision().point_visible(0, at(24, 50)));  // the tree itself is seen
    CHECK(m.world.vision().point_visible(0, at(23, 50)));
    CHECK_FALSE(m.world.vision().point_visible(0, at(32, 50)));
}

TEST_CASE("line of sight: a forest line hides everything behind it, its own edge stays visible",
          "[vision][line_of_sight]") {
    Match m;
    (void)m.spawn(sim::kUnitFootman, at(20, 50), 0, 1);
    const Entity behind = m.spawn(sim::kUnitMeleeCreep, at(35, 50), 1, 2);  // 15 m: in range, behind the trees
    const Entity around = m.spawn(sim::kUnitMeleeCreep, at(31, 63), 1, 2);  // past the end of the line
    m.world.refresh_vision();
    REQUIRE(m.sees(0, behind));  // without trees

    plant_wall(m, 30);
    m.world.refresh_vision();
    CHECK_FALSE(m.sees(0, behind));
    CHECK(m.sees(0, around));
    for (int y = 42; y <= 58; y += 4) {
        CHECK(m.world.vision().point_visible(0, at(29.5, y)));       // the near edge of the trees
        CHECK_FALSE(m.world.vision().point_visible(0, at(31.5, y)));  // right behind them
    }
}

TEST_CASE("line of sight: a cut tree opens the view, a tree that grows back closes it", "[vision][line_of_sight]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(20, 50), 0, 1);
    const Entity enemy = m.spawn(sim::kUnitFootman, at(28, 50), 1, 2);
    const Entity tree = plant(m, at(24, 50));
    m.tick();
    REQUIRE_FALSE(m.sees(0, enemy));

    REQUIRE(sim::cut_tree(m.world.world(), tree, 600, nullptr));
    m.world.refresh_vision();
    CHECK(m.sees(0, enemy));
    CHECK(m.sees(1, hero));

    m.world.world().get<comp::Tree>(tree).regrow_ticks = 0;  // due: grows back in the next tick (nobody stands there)
    m.tick();
    REQUIRE(sim::is_standing_tree(m.world.world(), tree));
    CHECK_FALSE(m.sees(0, enemy));
    CHECK_FALSE(m.sees(1, hero));
}

TEST_CASE("line of sight: cached sights equal a fresh cast while units walk and trees fall and grow back",
          "[vision][line_of_sight]") {
    Match m;
    std::vector<Entity> trees;
    for (int i = 0; i < 25; ++i) trees.push_back(plant(m, at(30.0 + 2.0 * (i % 5), 30.0 + 2.0 * (i / 5))));
    std::vector<Entity> walkers;
    for (int i = 0; i < 6; ++i) {
        const Entity w = watcher(m, at(20.0 + 3.0 * i, 20.0), i % 2);
        walkers.push_back(w);
        m.world.submit(Command::move_to(w, at(50.0 - 3.0 * i, 50.0), 4.0));
    }
    const Entity tower = m.spawn(sim::kUnitTowerTier1, at(45, 25), 0, 0);  // stands still: always a cached sight
    REQUIRE(m.world.world().is_alive(tower));

    for (int t = 0; t < 240; ++t) {
        if (t == 60) (void)sim::cut_tree(m.world.world(), trees[12], 90, nullptr);  // grows back at ~t = 150
        if (t == 100) (void)sim::cut_tree(m.world.world(), trees[3], 600, nullptr);
        m.tick();
        sim::Vision fresh;
        fresh.rebuild(m.world.world(), *m.world.game_data(), m.world.nav_map().get(), m.world.ticks_simulated(),
                      m.world.tick_duration_seconds());
        for (const std::int32_t team : {0, 1}) {
            const auto cached = m.world.vision().grid(team);
            const auto cast = fresh.grid(team);
            REQUIRE(cached.has_value());
            REQUIRE(cast.has_value());
            REQUIRE(std::vector<std::uint8_t>(cached->cells.begin(), cached->cells.end()) ==
                    std::vector<std::uint8_t>(cast->cells.begin(), cast->cells.end()));
        }
    }
    CHECK(sim::is_standing_tree(m.world.world(), trees[12]));
    CHECK_FALSE(sim::is_standing_tree(m.world.world(), trees[3]));
}

TEST_CASE("line of sight: flying units see over trees", "[vision][line_of_sight]") {
    Match m;
    const Entity hero = m.spawn(sim::kUnitFootman, at(20, 50), 0, 1);
    const Entity enemy = m.spawn(sim::kUnitMeleeCreep, at(32, 50), 1, 2);
    plant_wall(m, 30);
    const Entity courier = sim::courier_of(m.world.world(), m.world.world().get<comp::Owner>(hero).player);
    REQUIRE(m.world.world().has<comp::Flying>(courier));
    m.world.refresh_vision();
    REQUIRE_FALSE(m.sees(0, enemy));

    m.world.world().get<comp::Position>(courier).value = at(27, 50);  // 5 m from the enemy, trees in between
    m.world.refresh_vision();
    CHECK(m.sees(0, enemy));

    m.world.world().remove<comp::Flying>(courier);  // the same unit on the ground
    m.world.refresh_vision();
    CHECK_FALSE(m.sees(0, enemy));
}

TEST_CASE("line of sight: VisionRules::trees_block_sight false lets every unit see through trees",
          "[vision][line_of_sight]") {
    VisionRules rules;
    rules.trees_block_sight = false;
    Match m(data_with(rules));
    (void)m.spawn(sim::kUnitFootman, at(20, 50), 0, 1);
    const Entity behind = m.spawn(sim::kUnitMeleeCreep, at(35, 50), 1, 2);
    plant_wall(m, 30);
    m.world.refresh_vision();
    CHECK(m.sees(0, behind));
}

TEST_CASE("line of sight: sight is symmetric between any two units among trees", "[vision][line_of_sight]") {
    Match m;
    core::Rng rng(11);
    const auto coord = [&](double lo, double hi) {
        return lo + (hi - lo) * static_cast<double>(rng.next_u32() % 10000u) / 10000.0;
    };
    std::vector<Vec3> trees;
    for (int i = 0; i < 60; ++i) trees.push_back(at(coord(30, 70), coord(30, 70)));
    for (const Vec3& t : trees) (void)plant(m, t);
    const auto clear_of_trees = [&](Vec3 p) {
        for (const Vec3& t : trees) {
            if ((p.x - t.x) * (p.x - t.x) + (p.y - t.y) * (p.y - t.y) < 1.5 * 1.5) return false;
        }
        return true;
    };

    int hidden = 0;
    int seen = 0;
    for (int pair = 0; pair < 300; ++pair) {
        const Vec3 a = at(coord(25, 75), coord(25, 75));
        const Vec3 b = at(a.x + coord(-12, 12), a.y + coord(-12, 12));
        if (!clear_of_trees(a) || !clear_of_trees(b)) continue;
        const Entity ua = watcher(m, a, 0);
        const Entity ub = watcher(m, b, 1);
        m.world.refresh_vision();
        const bool a_sees_b = m.sees(0, ub);
        CHECK(a_sees_b == m.sees(1, ua));
        (a_sees_b ? seen : hidden) += 1;
        m.world.world().destroy_entity(ua);
        m.world.world().destroy_entity(ub);
    }
    // Both outcomes happened, so the property was really exercised.
    CHECK(hidden > 10);
    CHECK(seen > 10);
}

TEST_CASE("high ground: the low ground does not see up, the high ground sees down", "[vision][high_ground]") {
    Match m(nullptr, terrain({{50, 0, 100, 100, 1}}));  // the east half is high ground
    const Entity low = watcher(m, at(45.2, 50.2), 0);
    const Entity high = watcher(m, at(54.8, 50.2), 1);
    m.tick();
    CHECK_FALSE(m.sees(0, high));
    CHECK(m.sees(1, low));
    // The low ground sees up to the cliff, not the plateau's first cell.
    CHECK(m.world.vision().point_visible(0, at(49.9, 50.2)));
    CHECK_FALSE(m.world.vision().point_visible(0, at(50.1, 50.2)));
    // The high ground sees its own level and everything below it in range.
    CHECK(m.world.vision().point_visible(1, at(64.0, 50.2)));
    CHECK(m.world.vision().point_visible(1, at(40.0, 50.2)));

    // Walking up: on the plateau the same unit sees the other one.
    m.world.world().get<comp::Position>(low).value = at(51.2, 50.2);
    m.world.refresh_vision();
    CHECK(m.sees(0, high));
}

TEST_CASE("high ground: a ridge hides what lies behind it; from on top both sides are seen", "[vision][high_ground]") {
    Match m(nullptr, terrain({{48, 0, 52, 100, 1}}));  // a ridge 4 m wide from south to north
    const Entity west = watcher(m, at(42.2, 50.2), 0);
    const Entity east = watcher(m, at(57.8, 50.2), 1);
    m.tick();
    CHECK_FALSE(m.sees(0, east));
    CHECK_FALSE(m.sees(1, west));

    const Entity scout = watcher(m, at(50.2, 40.2), 1);  // on the ridge
    m.world.refresh_vision();
    CHECK(m.sees(1, west));
    CHECK_FALSE(m.sees(0, scout));

    // Without the ridge the two would see each other.
    Match flat;
    const Entity w = watcher(flat, at(42.2, 50.2), 0);
    const Entity e = watcher(flat, at(57.8, 50.2), 1);
    flat.tick();
    CHECK(flat.sees(0, e));
    CHECK(flat.sees(1, w));
}

TEST_CASE("high ground: only terrain above the viewer's own level blocks", "[vision][high_ground]") {
    // Level 1 from x = 40, level 2 from x = 60: a unit on level 1 sees levels 0 and 1, not level 2.
    Match m(nullptr, terrain({{40, 0, 100, 100, 1}, {60, 0, 100, 100, 2}}));
    const Entity middle = watcher(m, at(50.2, 50.2), 0);
    const Entity below = watcher(m, at(35.2, 50.2), 1);
    const Entity above = watcher(m, at(62.2, 50.2), 1);
    m.tick();
    CHECK(m.sees(0, below));
    CHECK_FALSE(m.sees(0, above));
    CHECK(m.sees(1, middle));  // the top level sees down
}

TEST_CASE("high ground: trees on the low ground still block the high ground's sight", "[vision][high_ground]") {
    Match m(nullptr, terrain({{0, 0, 25, 100, 1}}));
    (void)watcher(m, at(20.2, 50.2), 0);  // on the high ground
    const Entity behind = watcher(m, at(34.2, 50.2), 1);
    plant_wall(m, 30);
    m.tick();
    CHECK_FALSE(m.sees(0, behind));
}

TEST_CASE("high ground: flying units see the high ground", "[vision][high_ground]") {
    Match m(nullptr, terrain({{54, 0, 100, 100, 1}}));
    const Entity hero = m.spawn(sim::kUnitFootman, at(30, 50), 0, 1);
    const Entity enemy = m.spawn(sim::kUnitMeleeCreep, at(56, 50), 1, 2);
    const Entity courier = sim::courier_of(m.world.world(), m.world.world().get<comp::Owner>(hero).player);
    REQUIRE(m.world.world().has<comp::Flying>(courier));
    m.world.world().get<comp::Position>(courier).value = at(52, 50);  // on the low ground, 4 m from the enemy
    m.world.refresh_vision();
    CHECK(m.sees(0, enemy));

    m.world.world().remove<comp::Flying>(courier);  // the same unit on the ground
    m.world.refresh_vision();
    CHECK_FALSE(m.sees(0, enemy));
}

TEST_CASE("high ground: VisionRules::high_ground_blocks_sight false ignores the terrain levels",
          "[vision][high_ground]") {
    VisionRules rules;
    rules.high_ground_blocks_sight = false;
    Match m(data_with(rules), terrain({{50, 0, 100, 100, 1}}));
    (void)watcher(m, at(45.2, 50.2), 0);
    const Entity high = watcher(m, at(54.8, 50.2), 1);
    m.tick();
    CHECK(m.sees(0, high));
}

TEST_CASE("high ground: cached sights equal a fresh cast while units walk up and down and trees fall",
          "[vision][high_ground][line_of_sight]") {
    // Routing ignores levels, so the walkers cross every level boundary.
    Match m(nullptr, terrain({{30, 30, 45, 70, 1}, {55, 30, 70, 70, 1}, {60, 40, 65, 60, 2}}));
    std::vector<Entity> trees;
    for (int i = 0; i < 12; ++i) trees.push_back(plant(m, at(46.0 + 2.0 * (i % 4), 35.0 + 3.0 * (i / 4))));
    for (int i = 0; i < 6; ++i) {
        const Entity w = watcher(m, at(20.0 + 3.0 * i, 25.0 + 4.0 * i), i % 2);
        m.world.submit(Command::move_to(w, at(80.0 - 3.0 * i, 75.0 - 5.0 * i), 4.0));
    }
    const Entity tower = m.spawn(sim::kUnitTowerTier1, at(62, 50), 0, 0);  // on the top level
    REQUIRE(m.world.world().is_alive(tower));

    for (int t = 0; t < 420; ++t) {
        if (t == 80) (void)sim::cut_tree(m.world.world(), trees[5], 120, nullptr);
        m.tick();
        sim::Vision fresh;
        fresh.rebuild(m.world.world(), *m.world.game_data(), m.world.nav_map().get(), m.world.ticks_simulated(),
                      m.world.tick_duration_seconds());
        for (const std::int32_t team : {0, 1}) {
            const auto cached = m.world.vision().grid(team);
            const auto cast = fresh.grid(team);
            REQUIRE(cached.has_value());
            REQUIRE(cast.has_value());
            REQUIRE(std::vector<std::uint8_t>(cached->cells.begin(), cached->cells.end()) ==
                    std::vector<std::uint8_t>(cast->cells.begin(), cast->cells.end()));
        }
    }
}

namespace {

// No fog (the attacks below need no spotter) and an uphill miss chance.
std::shared_ptr<const sim::GameData> data_with_uphill_miss(double chance) {
    VisionRules vision;
    vision.enabled = false;
    sim::EconomyRules economy = sim::GameData::builtin()->economy();
    economy.uphill_miss_chance = chance;
    return sim::test::builtin_with(vision, economy);
}

// A target that never fights back or dies: a legacy unit with a million HP and no attack.
Entity dummy(Match& m, Vec3 p, std::int32_t team) {
    return sim::apply_commands(m.world.world(),
                               {Command::spawn_unit(p, PlayerId{9}, team, 1.0e6, 0.0, 0.0, 1.0)})
        .at(0);
}

struct AttackCount {
    int hits = 0;      // MeleeHit, or ProjectileHit with damage
    int misses = 0;    // AttackMissed
    int empty_hits = 0;  // ProjectileHit with value 0 (a ranged miss arriving)
};

// `attacker` attacks `target` for `seconds`; what the events said.
AttackCount attack_for(Match& m, Entity attacker, Entity target, double seconds) {
    m.world.set_events_enabled(true);
    (void)m.world.drain_events();
    m.tick({Command::attack_target(attacker, target, 3.0)});
    AttackCount count;
    const int ticks = static_cast<int>(seconds * 60.0);
    for (int t = 0; t < ticks; ++t) {
        m.tick();
        for (const sim::SimEvent& e : m.world.drain_events()) {
            if (e.type == sim::SimEvent::Type::MeleeHit && e.target == target) ++count.hits;
            if (e.type == sim::SimEvent::Type::ProjectileHit && e.target == target) {
                (e.value > 0.0 ? count.hits : count.empty_hits) += 1;
            }
            if (e.type == sim::SimEvent::Type::AttackMissed && e.target == target) {
                ++count.misses;
                CHECK(e.source == attacker);
            }
        }
    }
    return count;
}

}  // namespace

TEST_CASE("high ground: attacks from below miss with EconomyRules::uphill_miss_chance, from above never",
          "[vision][high_ground][combat]") {
    const auto plateau = [] { return terrain({{50, 0, 100, 100, 1}}); };
    SECTION("melee from below, chance 1: every swing misses, no damage") {
        Match m(data_with_uphill_miss(1.0), plateau());
        const Entity hero = m.spawn(sim::kUnitFootman, at(49.4, 50.2), 0, 1);
        const Entity target = dummy(m, at(50.6, 50.2), 1);
        const AttackCount c = attack_for(m, hero, target, 4.0);
        CHECK(c.misses >= 3);
        CHECK(c.hits == 0);
        CHECK(m.hp(target) == 1.0e6);
    }
    SECTION("ranged from below, chance 1: the shot flies and hits for nothing") {
        Match m(data_with_uphill_miss(1.0), plateau());
        const Entity archer = m.spawn(sim::kUnitArcher, at(45.2, 50.2), 0, 1);
        const Entity target = dummy(m, at(52.2, 50.2), 1);
        const AttackCount c = attack_for(m, archer, target, 4.0);
        CHECK(c.misses >= 2);
        CHECK(c.empty_hits == c.misses);
        CHECK(c.hits == 0);
        CHECK(m.hp(target) == 1.0e6);
    }
    SECTION("from above, chance 1: no miss") {
        Match m(data_with_uphill_miss(1.0), plateau());
        const Entity hero = m.spawn(sim::kUnitFootman, at(50.6, 50.2), 0, 1);
        const Entity target = dummy(m, at(49.4, 50.2), 1);
        const AttackCount c = attack_for(m, hero, target, 4.0);
        CHECK(c.misses == 0);
        CHECK(c.hits >= 3);
        CHECK(m.hp(target) < 1.0e6);
    }
    SECTION("same level, chance 1: no miss") {
        Match m(data_with_uphill_miss(1.0), plateau());
        const Entity hero = m.spawn(sim::kUnitFootman, at(55.0, 50.2), 0, 1);
        const Entity target = dummy(m, at(56.2, 50.2), 1);
        CHECK(attack_for(m, hero, target, 3.0).misses == 0);
    }
    SECTION("a flying attacker never misses") {
        Match m(data_with_uphill_miss(1.0), plateau());
        const Entity hero = m.spawn(sim::kUnitFootman, at(49.4, 50.2), 0, 1);
        m.world.world().emplace<comp::Flying>(hero, comp::Flying{});
        const Entity target = dummy(m, at(50.6, 50.2), 1);
        CHECK(attack_for(m, hero, target, 3.0).misses == 0);
    }
    SECTION("chance 0: attacks from below hit") {
        Match m(data_with_uphill_miss(0.0), plateau());
        const Entity hero = m.spawn(sim::kUnitFootman, at(49.4, 50.2), 0, 1);
        const Entity target = dummy(m, at(50.6, 50.2), 1);
        const AttackCount c = attack_for(m, hero, target, 3.0);
        CHECK(c.misses == 0);
        CHECK(c.hits >= 2);
    }
    SECTION("Dota's 25 %: about a quarter of the swings from below miss, the same ones in a second world") {
        const auto run = [&] {
            Match m(data_with_uphill_miss(0.25), plateau());
            const Entity hero = m.spawn(sim::kUnitFootman, at(49.4, 50.2), 0, 1);
            const Entity target = dummy(m, at(50.6, 50.2), 1);
            const AttackCount c = attack_for(m, hero, target, 150.0);
            return std::make_pair(c, sim::world_checksum(m.world));
        };
        const auto [c, checksum] = run();
        const double share = static_cast<double>(c.misses) / static_cast<double>(c.misses + c.hits);
        INFO("misses " << c.misses << " of " << (c.misses + c.hits));
        CHECK(c.misses + c.hits > 100);
        CHECK(share > 0.15);
        CHECK(share < 0.35);
        const auto [again, checksum_again] = run();
        CHECK(again.misses == c.misses);
        CHECK(checksum_again == checksum);
    }
}

TEST_CASE("high ground: the uphill miss chance round-trips in the GameData and is validated", "[high_ground][game_data]") {
    CHECK(sim::GameData::builtin()->economy().uphill_miss_chance == 0.25);
    const auto data = data_with_uphill_miss(0.6);
    REQUIRE(data != nullptr);
    const auto copy = sim::GameData::deserialize(data->serialize());
    REQUIRE(copy != nullptr);
    CHECK(copy->economy().uphill_miss_chance == 0.6);
    CHECK(data_with_uphill_miss(1.5) == nullptr);
    CHECK(data_with_uphill_miss(-0.1) == nullptr);
}

// Hidden (wall-clock numbers depend on the machine): what line of sight costs on a Dota-sized map, as a cold rebuild
// (a fresh Vision: every sight cast, e.g. after loading a snapshot) and as whole ticks while two creep waves walk the
// lanes (sights cached); without line of sight, with trees, and with trees plus high ground (both bases and eight
// jungle plateaus, which the waves walk down from). thalassa_sim_tests "[.benchmark][vision]" (docs/fog_of_war.md,
// "F1c design").
TEST_CASE("vision benchmark: rebuild cost on a 160 m map with 1600 trees and 132 sources", "[.benchmark][vision]") {
    for (int variant = 0; variant < 3; ++variant) {
        VisionRules rules;
        rules.trees_block_sight = variant >= 1;
        rules.high_ground_blocks_sight = variant == 2;
        sim::nav::NavGrid grid(0.5, -80.0, -80.0, 320, 320);
        std::vector<std::uint8_t> levels(grid.cell_count(), 0);
        const auto raise = [&](double x0, double y0, double x1, double y1) {
            for (int y = 0; y < grid.height(); ++y) {
                for (int x = 0; x < grid.width(); ++x) {
                    const Vec3 c = grid.cell_center(sim::nav::Cell{x, y});
                    if (c.x >= x0 && c.x < x1 && c.y >= y0 && c.y < y1) levels[grid.index_of(sim::nav::Cell{x, y})] = 1;
                }
            }
        };
        raise(-80.0, -80.0, -55.0, -55.0);  // the bases
        raise(55.0, 55.0, 80.0, 80.0);
        for (int i = 0; i < 8; ++i) {  // jungle plateaus off the lanes
            const double cx = (i % 2 == 0 ? -1.0 : 1.0) * (20.0 + 12.0 * static_cast<double>(i / 2));
            const double cy = -cx * 0.2 + (i % 4 < 2 ? 30.0 : -30.0);
            raise(cx - 6.0, cy - 6.0, cx + 6.0, cy + 6.0);
        }
        SimWorld world(77);
        world.set_nav_map(sim::nav::NavMap::create(std::move(grid), {0.5}, std::move(levels)));
        world.set_game_data(data_with(rules));
        core::Rng layout(5);
        const auto coord = [&] { return -74.0 + 148.0 * static_cast<double>(layout.next_u32() % 10000u) / 10000.0; };
        std::vector<Command> setup;
        while (setup.size() < 1600u) {
            const double x = coord();
            const double y = coord();
            if (std::abs(x - y) < 8.0 || std::abs(x + y) < 8.0) continue;  // two diagonal lanes stay free
            setup.push_back(Command::spawn_tree(at(x, y), 0.6));
        }
        for (int i = 0; i < 11; ++i) {  // 22 towers along the lanes
            const double d = -60.0 + 11.0 * i;
            setup.push_back(Command::spawn_from_def(sim::kUnitTowerTier1, at(d + 3.0, d), PlayerId{0}, i < 6 ? 0 : 1));
            setup.push_back(Command::spawn_from_def(sim::kUnitTowerTier2, at(d - 3.0, -d), PlayerId{0}, i < 6 ? 0 : 1));
        }
        for (int i = 0; i < 10; ++i) {  // 10 heroes (19 m), spread along the lanes
            const double d = -50.0 + 10.0 * i;
            setup.push_back(Command::spawn_unit(at(d, d - 2.0), PlayerId{static_cast<std::uint32_t>(i + 1)}, i % 2,
                                                500.0, 0.0, 0.0, 1.0));
        }
        for (int i = 0; i < 50; ++i) {  // 100 creeps (7.5 m) in the two corners
            const double off = static_cast<double>(i % 5);
            const double row = static_cast<double>(i / 5);
            setup.push_back(Command::spawn_from_def(sim::kUnitMeleeCreep, at(-72.0 + off, -70.0 + row), PlayerId{0}, 0));
            setup.push_back(Command::spawn_from_def(sim::kUnitMeleeCreep, at(72.0 - off, 70.0 - row), PlayerId{0}, 1));
        }
        world.tick(SimTick{0}, setup);
        std::vector<Command> orders;  // both waves walk the lane to the other corner
        world.world().each<comp::UnitInfo>([&](Entity e, const comp::UnitInfo& info) {
            if (info.def_id != sim::kUnitMeleeCreep) return;
            const bool radiant = world.world().get<comp::Team>(e).id == 0;
            orders.push_back(Command::move_to(e, radiant ? at(70, 70) : at(-70, -70), 3.0));
        });
        world.tick(SimTick{world.ticks_simulated()}, orders);

        constexpr int kColdRuns = 50;
        double cold = 0.0;
        for (int i = 0; i < kColdRuns; ++i) {
            const auto start = std::chrono::steady_clock::now();
            sim::Vision fresh;
            fresh.rebuild(world.world(), *world.game_data(), world.nav_map().get(), world.ticks_simulated(),
                          world.tick_duration_seconds());
            cold += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
        }
        // A second Vision fed the same states tick after tick keeps its cache warm like the world's own.
        sim::Vision warm;
        constexpr int kTicks = 600;
        double total = 0.0;
        double worst = 0.0;
        for (int i = 0; i < kTicks; ++i) {
            world.tick(SimTick{world.ticks_simulated()}, {});
            const auto start = std::chrono::steady_clock::now();
            warm.rebuild(world.world(), *world.game_data(), world.nav_map().get(), world.ticks_simulated(),
                         world.tick_duration_seconds());
            const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
            if (i > 0) {  // the first one is cold
                total += us;
                worst = std::max(worst, us);
            }
        }
        WARN((variant == 0 ? "no line of sight" : variant == 1 ? "trees block sight" : "trees and high ground block sight")
             << ": cold rebuild " << cold / kColdRuns << " us; while the waves walk " << total / (kTicks - 1)
             << " us per rebuild, worst " << worst << " us");
        CHECK(world.vision().active());
    }
}

// ---- F1b: rules that depend on vision ----------------------------------------------------------------------------

TEST_CASE("fog rules: an attack order on an enemy in the fog is refused and changes nothing", "[vision][fog_rules]") {
    Match a;
    Match b;
    Entity hero{};
    Entity hidden{};
    Entity seen{};
    for (Match* m : {&a, &b}) {
        hero = m->spawn(sim::kUnitFootman, at(10, 10), 0);
        hidden = m->spawn(sim::kUnitMeleeCreep, at(40, 10), 1);  // 30 m: beyond the hero's 18 m
        seen = m->spawn(sim::kUnitMeleeCreep, at(20, 10), 1);    // 10 m: seen
        m->tick();  // a unit sees from the end of the tick it appeared in
    }
    REQUIRE_FALSE(a.sees(0, hidden));
    a.tick({Command::attack_target(hero, hidden, 6.0)});
    b.tick();
    CHECK_FALSE(a.world.world().has<comp::Chase>(hero));
    CHECK(sim::world_checksum(a.world) == sim::world_checksum(b.world));

    a.tick({Command::attack_target(hero, seen, 6.0)});
    REQUIRE(a.world.world().has<comp::Chase>(hero));
    CHECK(a.world.world().get<comp::Chase>(hero).last_seen.x == 20.0);
}

TEST_CASE("fog rules: a unit-target spell needs a visible target, a point spell may aim into the fog",
          "[vision][fog_rules][ability]") {
    Match m(night_data());
    const Entity archer = m.spawn(sim::kUnitArcher, at(10, 10), 0);
    const Entity foe = m.spawn(sim::kUnitFootman, at(20, 10), 1);  // 10 m: inside fire bolt's 12 m, outside the 8 m
    m.learn_all(archer);
    m.tick();
    REQUIRE(m.world.vision().night());
    REQUIRE_FALSE(m.sees(0, foe));
    const double full = m.world.world().get<comp::Health>(foe).max;
    const double mana = m.world.world().get<comp::Mana>(archer).current;
    CHECK(sim::cast_ability(m.world.world(), *m.world.game_data(), kDt, nullptr, archer, 0, foe, {},
                            &m.world.vision()) == sim::CastResult::NotVisible);
    m.world.set_events_enabled(true);
    m.tick({Command::cast_ability(archer, 0, foe)});
    CHECK(Match::emitted(m.world.drain_events(), sim::SimEvent::Type::AbilityFailed));
    CHECK(m.world.world().get<comp::Mana>(archer).current >= mana);  // nothing paid
    CHECK(m.world.world().get<comp::Abilities>(archer).cooldown_ticks[0] == 0);
    CHECK(m.hp(foe) == full);

    // Frost nova (point, 6 m radius) aimed at the unseen hero: allowed, and the area hits it in the fog.
    m.tick({Command::cast_ability(archer, 1, Entity{}, at(20, 10))});
    CHECK(m.hp(foe) < full);
}

TEST_CASE("fog rules: auto-attack picks only enemies the team sees; a teammate's vision is enough",
          "[vision][fog_rules][combat]") {
    Match m(night_data());
    (void)m.spawn(sim::kUnitArcher, at(10, 10), 0);                   // range 15 m, sees 8 m at night
    const Entity foe = m.spawn(sim::kUnitMeleeCreep, at(22, 10), 1);  // 12 m: in range, in the fog
    m.run(180);
    CHECK(m.hp(foe) == 550.0);

    (void)m.spawn(sim::kUnitFootman, at(22, 14), 0);  // a teammate 4 m from the creep (out of melee range)
    m.run(180);
    CHECK(m.hp(foe) < 550.0);
}

TEST_CASE("fog rules: a windup is cancelled when the target disappears, a launched projectile still hits",
          "[vision][fog_rules][combat]") {
    Match m(night_data());
    m.world.set_events_enabled(true);
    (void)m.spawn(sim::kUnitArcher, at(10, 10), 0);
    const Entity foe = m.spawn(sim::kUnitMeleeCreep, at(22, 10), 1);
    const Entity spotter = m.spawn(sim::kUnitFootman, at(22, 14), 0);
    // Wait for the archer's swing to start, then take the spotter away mid-windup (by hand, like a death).
    bool started = false;
    for (int i = 0; i < 120 && !started; ++i) {
        m.tick();
        started = Match::emitted(m.world.drain_events(), sim::SimEvent::Type::AttackStarted);
    }
    REQUIRE(started);
    m.world.world().destroy_entity(spotter);
    m.world.refresh_vision();
    m.tick();
    CHECK(Match::emitted(m.world.drain_events(), sim::SimEvent::Type::AttackCancelled));
    m.run(120);
    CHECK(m.hp(foe) == 550.0);

    // Again, with the spotter gone only after the arrow left the bow.
    const Entity spotter2 = m.spawn(sim::kUnitFootman, at(22, 14), 0);
    bool launched = false;
    for (int i = 0; i < 180 && !launched; ++i) {
        m.tick();
        launched = Match::emitted(m.world.drain_events(), sim::SimEvent::Type::ProjectileLaunched);
    }
    REQUIRE(launched);
    m.world.world().destroy_entity(spotter2);
    m.world.refresh_vision();
    REQUIRE_FALSE(m.sees(0, foe));
    m.run(60);
    CHECK(m.hp(foe) < 550.0);
}

namespace {
// A footman (6 m/s, 8 m night vision) ordered to attack a fast runner (12 m/s) that flees east.
std::pair<Entity, Entity> start_lost_chase(Match& m) {
    const Entity hunter = m.spawn(sim::kUnitFootman, at(10, 50), 0);
    const Entity prey = sim::apply_commands(
        m.world.world(), {Command::spawn_unit(at(16, 50), PlayerId{2}, 1, 1000.0, 0.0, 0.0, 1.0)}).front();
    m.tick();
    m.tick({Command::attack_target(hunter, prey, 6.0), Command::move_to(prey, at(95, 50), 12.0)});
    return {hunter, prey};
}
}  // namespace

TEST_CASE("fog rules: a target lost in the fog is followed to where it was last seen, then the hunter stops",
          "[vision][fog_rules][chase]") {
    Match m(night_data());
    const auto [hunter, prey] = start_lost_chase(m);
    REQUIRE(m.world.world().has<comp::Chase>(hunter));
    bool lost = false;
    double lost_at = 0.0;
    for (int i = 0; i < 120 && !lost; ++i) {
        const double last_seen = m.world.world().get<comp::Chase>(hunter).last_seen.x;
        m.tick();
        if (!m.world.world().has<comp::Chase>(hunter)) {
            lost = true;
            lost_at = last_seen;
        }
    }
    REQUIRE(lost);
    // The order became a walk to the last seen spot...
    REQUIRE(m.world.world().has<comp::Destination>(hunter));
    CHECK(m.world.world().get<comp::Destination>(hunter).target.x == lost_at);
    m.run(240);
    const Vec3 rest = m.world.world().get<comp::Position>(hunter).value;
    CHECK_FALSE(m.world.world().has<comp::Destination>(hunter));
    CHECK(std::abs(rest.x - lost_at) < 1.0);
    CHECK(m.world.world().get<comp::Position>(prey).value.x > rest.x + 30.0);  // the prey got away
    // ...and it does not resume the attack when the prey shows up again.
    m.world.world().get<comp::Position>(prey).value = rest + Vec3{3.0, 0.0, 0.0};
    m.run(60);
    CHECK_FALSE(m.world.world().has<comp::Chase>(hunter));
}

TEST_CASE("fog rules: a snapshot taken mid-chase (Chase::last_seen) continues exactly", "[vision][fog_rules][replay]") {
    Match a(night_data());
    (void)start_lost_chase(a);
    a.run(20);
    core::serialization::ByteWriter w;
    sim::save_world(a.world, w);
    Match b(night_data());
    core::serialization::ByteReader r(w.bytes());
    sim::load_world(b.world, r);
    a.run(200);
    b.run(200);
    CHECK(sim::world_checksum(a.world) == sim::world_checksum(b.world));
}

TEST_CASE("fog rules: without vision (no nav map) attack orders work at any distance", "[vision][fog_rules]") {
    Match m(nullptr, /*with_map=*/false);
    const Entity hero = m.spawn(sim::kUnitFootman, at(10, 10), 0);
    const Entity far = m.spawn(sim::kUnitMeleeCreep, at(90, 90), 1);
    m.tick({Command::attack_target(hero, far, 6.0)});
    CHECK(m.world.world().has<comp::Chase>(hero));
}
