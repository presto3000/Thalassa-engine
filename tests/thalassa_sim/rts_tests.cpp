// Rule sets and the Rts rule set (docs/rule_sets.md, docs/rts.md; rules/rules.hpp, rts/rts.hpp): the tick runs the
// match's rule set; an Rts match has player resources gathered by workers, production queues, timed construction,
// supply and a team losing with its last building.

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/map_def.hpp"
#include "thalassa/sim/replay.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/rts/rts.hpp"
#include "thalassa/sim/rules/rules.hpp"
#include "thalassa/sim/sim_world.hpp"

using namespace thalassa;
using core::PlayerId;
using core::SimTick;
using core::ecs::Entity;
using core::math::Vec3;
using sim::Command;
using sim::SimEvent;
using sim::SimWorld;
using sim::rts::RtsResult;
namespace comp = sim::components;

namespace {

constexpr int kTicksPerSecond = 60;
const PlayerId kRed{1};
const PlayerId kBlue{2};

Vec3 at(double x, double y) { return Vec3{x, y, 0.0}; }

// The built-in Rts data with other rules (e.g. more starting resources).
std::shared_ptr<const sim::GameData> rts_data_with(const sim::RtsRules& rules) {
    sim::GameDataTables tables = sim::GameData::builtin_rts()->tables();
    tables.rts = rules;
    return sim::GameData::create(std::move(tables));
}

std::shared_ptr<const sim::GameData> rich_rts_data() {
    sim::RtsRules rules = sim::GameData::builtin_rts()->rts();
    rules.start_resources[0] = 10000;
    return rts_data_with(rules);
}

struct Match {
    SimWorld world{7};
    std::vector<SimEvent> events;

    explicit Match(std::shared_ptr<const sim::GameData> data = sim::GameData::builtin_rts()) {
        world.set_game_data(std::move(data));
        world.set_events_enabled(true);
    }
    Entity spawn(std::uint32_t def, Vec3 where, PlayerId owner = kRed, std::int32_t team = 0) {
        const std::vector<Entity> made = world.submit(Command::spawn_from_def(def, where, owner, team));
        REQUIRE(made.size() == 1);
        return made.front();
    }
    Entity field(Vec3 where, std::uint32_t amount = 1500) {
        const std::vector<Entity> made = world.submit(Command::spawn_resource(where, 1.0, 0.5, 0, amount));
        REQUIRE(made.size() == 1);
        return made.front();
    }
    void order(const Command& command) { (void)world.submit(command); }
    void run(double seconds) {
        const int ticks = static_cast<int>(seconds * kTicksPerSecond);
        for (int i = 0; i < ticks; ++i) {
            world.tick(SimTick{world.ticks_simulated()}, {});
            for (const SimEvent& e : world.drain_events()) events.push_back(e);
        }
    }
    [[nodiscard]] std::int32_t crystals(PlayerId player = kRed) const {
        return sim::rts::resources_of(world.world(), player, 0);
    }
    [[nodiscard]] sim::rts::Supply supply(PlayerId player = kRed) const {
        return sim::rts::supply(world.world(), *world.game_data(), player);
    }
    [[nodiscard]] int count(SimEvent::Type type) const {
        int n = 0;
        for (const SimEvent& e : events) n += e.type == type ? 1 : 0;
        return n;
    }
    [[nodiscard]] bool refused(RtsResult result) const {
        for (const SimEvent& e : events) {
            if (e.type == SimEvent::Type::RtsOrderFailed && static_cast<RtsResult>(static_cast<int>(e.value)) == result) {
                return true;
            }
        }
        return false;
    }
    [[nodiscard]] std::vector<Entity> units_of(std::uint32_t def) const {
        std::vector<Entity> out;
        world.world().each<comp::UnitInfo>([&](Entity e, const comp::UnitInfo& info) {
            if (info.def_id == def) out.push_back(e);
        });
        return out;
    }
    void drain() {
        for (const SimEvent& e : world.drain_events()) events.push_back(e);
    }
};

}  // namespace

// --- Rule sets -------------------------------------------------------------------------------------------------------

TEST_CASE("rule sets: the built-in data names its rule set, which survives a round trip and changes the hash", "[rts][rules]") {
    CHECK(sim::GameData::builtin()->rule_set() == sim::RuleSet::Moba);
    const auto& rts = sim::GameData::builtin_rts();
    REQUIRE(rts != nullptr);
    CHECK(rts->rule_set() == sim::RuleSet::Rts);
    CHECK(rts->rts().start_building == sim::kRtsHeadquarters);

    const std::vector<std::byte> bytes = rts->serialize();
    const auto copy = sim::GameData::deserialize(bytes);
    REQUIRE(copy != nullptr);
    CHECK(copy->hash() == rts->hash());
    CHECK(copy->rule_set() == sim::RuleSet::Rts);
    CHECK(copy->unit(sim::kRtsWorker)->produces[0] == sim::kRtsHeadquarters);
    CHECK(copy->unit(sim::kRtsBarracks)->cost[0] == 150);

    // The same rows under the other rule set are other rules.
    sim::GameDataTables tables = rts->tables();
    tables.rule_set = sim::RuleSet::Moba;
    const auto as_moba = sim::GameData::create(std::move(tables));
    REQUIRE(as_moba != nullptr);
    CHECK(as_moba->hash() != rts->hash());
}

TEST_CASE("rule sets: GameData refuses broken Rts rows", "[rts][rules]") {
    const sim::GameData& base = *sim::GameData::builtin_rts();
    const auto with_units = [&](std::vector<sim::UnitDef> units, sim::RtsRules rules) {
        sim::GameDataTables tables = base.tables();
        tables.units = std::move(units);
        tables.rts = rules;
        return sim::GameData::create(std::move(tables));
    };
    CHECK(with_units(base.tables().units, base.rts()) != nullptr);

    auto units = base.tables().units;
    for (sim::UnitDef& u : units) {
        if (u.id == sim::kRtsBarracks) u.produces[2] = sim::kRtsHabitat;  // a building that trains a building
    }
    CHECK(with_units(units, base.rts()) == nullptr);

    units = base.tables().units;
    for (sim::UnitDef& u : units) {
        if (u.id == sim::kRtsTrooper) u.produces[0] = sim::kRtsBarracks;  // builds, but is no worker
    }
    CHECK(with_units(units, base.rts()) == nullptr);

    units = base.tables().units;
    for (sim::UnitDef& u : units) {
        if (u.id == sim::kRtsWorker) u.cost[0] = -1;
    }
    CHECK(with_units(units, base.rts()) == nullptr);

    sim::RtsRules rules = base.rts();
    rules.start_building = sim::kRtsBarracks;  // not a drop-off
    CHECK(with_units(base.tables().units, rules) == nullptr);
    rules = base.rts();
    rules.cancel_refund_percent = 101;
    CHECK(with_units(base.tables().units, rules) == nullptr);
}

TEST_CASE("rule sets: each rule set accepts the core commands and its own only", "[rts][rules]") {
    using T = Command::Type;
    for (const T core_type : {T::SpawnUnit, T::MoveTo, T::AttackTarget, T::CastAbility, T::SetCheats, T::SpawnTree}) {
        CHECK(sim::rules::accepts(sim::RuleSet::Moba, core_type));
        CHECK(sim::rules::accepts(sim::RuleSet::Rts, core_type));
    }
    for (const T moba : {T::BuyItem, T::SpawnShop, T::CourierOrder, T::SpawnCamp, T::AddLanePoint, T::PickUpItem,
                        T::SetLoadout, T::BuyBack}) {
        CHECK(sim::rules::accepts(sim::RuleSet::Moba, moba));
        CHECK_FALSE(sim::rules::accepts(sim::RuleSet::Rts, moba));
    }
    for (const T rts : {T::Harvest, T::Train, T::Build, T::CancelProduction, T::SetRally, T::SpawnResource}) {
        CHECK(sim::rules::accepts(sim::RuleSet::Rts, rts));
        CHECK_FALSE(sim::rules::accepts(sim::RuleSet::Moba, rts));
    }
}

TEST_CASE("rule sets: a command of the other rule set changes nothing", "[rts][rules]") {
    // A Dota match skips Rts commands ...
    SimWorld moba(1);
    CHECK(moba.submit(Command::spawn_resource(at(0, 0), 1.0, 0.5, 0, 100)).empty());
    CHECK(moba.world().component_count<comp::ResourceField>() == 0);
    // ... and an Rts match Dota's.
    Match match;
    CHECK(match.world.submit(Command::spawn_shop(at(0, 0), sim::kShopBase, 5.0)).empty());
    CHECK(match.world.submit(Command::spawn_camp(sim::kCampWasps, at(0, 0), 3.0)).empty());
    CHECK(match.world.world().component_count<comp::Shop>() == 0);
    CHECK(match.world.world().component_count<comp::NeutralCamp>() == 0);
}

// --- Players, supply -------------------------------------------------------------------------------------------------

TEST_CASE("rts: a player's first unit opens their resources; supply counts units and complete buildings", "[rts]") {
    Match match;
    CHECK_FALSE(sim::rts::find_player(match.world.world(), kRed).is_valid());
    const Entity hq = match.spawn(sim::kRtsHeadquarters, at(0, 0));
    REQUIRE(sim::rts::find_player(match.world.world(), kRed).is_valid());
    CHECK(match.crystals() == 50);
    CHECK(match.supply().used == 0);
    CHECK(match.supply().cap == 15);
    CHECK(match.world.world().has<comp::Production>(hq));  // it trains workers

    (void)match.spawn(sim::kRtsWorker, at(5, 0));
    (void)match.spawn(sim::kRtsBrute, at(6, 0));
    CHECK(match.supply().used == 3);
    // Another player is someone else.
    (void)match.spawn(sim::kRtsWorker, at(50, 0), kBlue, 1);
    CHECK(match.supply().used == 3);
    CHECK(match.supply(kBlue).used == 1);
    CHECK(match.supply(kBlue).cap == 0);
}

TEST_CASE("rts: supply never goes past the rules' maximum", "[rts]") {
    sim::RtsRules rules = sim::GameData::builtin_rts()->rts();
    rules.max_supply = 20;
    Match match(rts_data_with(rules));
    (void)match.spawn(sim::kRtsHeadquarters, at(0, 0));
    (void)match.spawn(sim::kRtsHabitat, at(10, 0));
    CHECK(match.supply().cap == 20);  // 15 + 8, capped
}

// --- Harvesting ------------------------------------------------------------------------------------------------------

TEST_CASE("rts: a worker gathers loads from a field and delivers them to its headquarters", "[rts][harvest]") {
    Match match;
    (void)match.spawn(sim::kRtsHeadquarters, at(0, 0));
    const Entity field = match.field(at(0, 7));
    const Entity worker = match.spawn(sim::kRtsWorker, at(3.5, 0));
    match.order(Command::harvest(worker, field));
    REQUIRE(match.world.world().has<comp::Harvest>(worker));
    CHECK(match.world.world().has<comp::Phasing>(worker));  // walks through the others while it works

    match.run(30.0);
    const int delivered = match.count(SimEvent::Type::ResourcesDelivered);
    CHECK(delivered >= 8);  // a trip: 2 s gathering and two short walks
    CHECK(match.crystals() == 50 + 5 * delivered);
    CHECK(match.world.world().get<comp::ResourceField>(field).amount == 1500 - 5 * delivered -
                                                                           (match.world.world().has<comp::Cargo>(worker) ? 5 : 0));
    const comp::PlayerResources& held =
        match.world.world().get<comp::PlayerResources>(sim::rts::find_player(match.world.world(), kRed));
    CHECK(held.gathered[0] == static_cast<std::uint32_t>(5 * delivered));

    // Another order ends the work; the load it carries stays (StarCraft 2) and is delivered first on the next harvest.
    while (!match.world.world().has<comp::Cargo>(worker)) match.run(0.1);
    match.order(Command::move_to(worker, at(10, 0), 1.0));
    CHECK_FALSE(match.world.world().has<comp::Harvest>(worker));
    CHECK_FALSE(match.world.world().has<comp::Phasing>(worker));
    CHECK(match.world.world().has<comp::Cargo>(worker));
    match.order(Command::harvest(worker, field));
    CHECK(match.world.world().get<comp::Harvest>(worker).state == comp::Harvest::kToDropOff);
    const std::int32_t before = match.crystals();
    match.run(5.0);
    CHECK(match.crystals() > before);
}

TEST_CASE("rts: one worker gathers from a field at a time; the second one takes a free field or waits", "[rts][harvest]") {
    Match match;
    (void)match.spawn(sim::kRtsHeadquarters, at(0, 0));
    const Entity field = match.field(at(0, 7));
    const Entity a = match.spawn(sim::kRtsWorker, at(3.5, 0));
    const Entity b = match.spawn(sim::kRtsWorker, at(-3.5, 0));
    match.order(Command::harvest(a, field));
    match.order(Command::harvest(b, field));
    bool both_waited_or_gathered = false;
    for (int i = 0; i < 20 * kTicksPerSecond; ++i) {
        match.run(1.0 / kTicksPerSecond);
        int gathering = 0;
        for (const Entity w : {a, b}) {
            const comp::Harvest& order = match.world.world().get<comp::Harvest>(w);
            gathering += order.state == comp::Harvest::kGathering ? 1 : 0;
            both_waited_or_gathered = both_waited_or_gathered || order.state == comp::Harvest::kWaiting;
        }
        REQUIRE(gathering <= 1);
    }
    CHECK(both_waited_or_gathered);

    // With a second field nearby, the second worker goes there instead of waiting.
    const Entity other = match.field(at(3, 7));
    match.order(Command::harvest(a, field));
    match.order(Command::harvest(b, field));
    match.run(5.0);
    const Entity field_a = match.world.world().get<comp::Harvest>(a).field;
    const Entity field_b = match.world.world().get<comp::Harvest>(b).field;
    CHECK(field_a != field_b);
    CHECK((field_a == other || field_b == other));
}

TEST_CASE("rts: an emptied field is removed and its worker moves on to the next one", "[rts][harvest]") {
    Match match;
    (void)match.spawn(sim::kRtsHeadquarters, at(0, 0));
    const Entity small = match.field(at(0, 7), 10);
    const Entity next = match.field(at(4, 7));
    const Entity worker = match.spawn(sim::kRtsWorker, at(1, 3.5));
    match.order(Command::harvest(worker, small));
    match.run(20.0);
    CHECK_FALSE(match.world.world().is_alive(small));
    CHECK(match.count(SimEvent::Type::ResourceDepleted) == 1);
    REQUIRE(match.world.world().has<comp::Harvest>(worker));
    CHECK(match.world.world().get<comp::Harvest>(worker).field == next);
    CHECK(match.crystals() > 60);  // the 10 of the small field and more from the next
}

TEST_CASE("rts: harvest orders are refused for non-workers and bad targets", "[rts][harvest]") {
    Match match;
    const Entity hq = match.spawn(sim::kRtsHeadquarters, at(0, 0));
    const Entity field = match.field(at(0, 7));
    const Entity trooper = match.spawn(sim::kRtsTrooper, at(4, 0));
    const Entity worker = match.spawn(sim::kRtsWorker, at(3.5, 0));
    match.order(Command::harvest(trooper, field));
    match.order(Command::harvest(worker, hq));  // a drop-off, but it carries nothing
    match.drain();
    CHECK(match.refused(RtsResult::NotAWorker));
    CHECK(match.refused(RtsResult::BadTarget));
    CHECK_FALSE(match.world.world().has<comp::Harvest>(trooper));
    CHECK_FALSE(match.world.world().has<comp::Harvest>(worker));
}

// --- Production ------------------------------------------------------------------------------------------------------

TEST_CASE("rts: a building trains its units: paid when queued, done after the build time, refunded when cancelled", "[rts][production]") {
    Match match(rich_rts_data());
    const Entity hq = match.spawn(sim::kRtsHeadquarters, at(0, 0));
    match.order(Command::train(hq, sim::kRtsWorker));
    match.order(Command::train(hq, sim::kRtsWorker));
    CHECK(match.crystals() == 10000 - 100);
    const comp::Production& queue = match.world.world().get<comp::Production>(hq);
    CHECK(queue.count == 2);

    match.run(11.9);
    CHECK(match.units_of(sim::kRtsWorker).empty());
    match.run(0.2);
    REQUIRE(match.units_of(sim::kRtsWorker).size() == 1);
    CHECK(match.count(SimEvent::Type::UnitTrained) == 1);
    CHECK(match.world.world().get<comp::Production>(hq).count == 1);  // the next one is in production

    // Cancelling the one in production refunds it in full and empties the queue.
    match.order(Command::cancel_production(hq, 0));
    CHECK(match.world.world().get<comp::Production>(hq).count == 0);
    CHECK(match.crystals() == 10000 - 50);
    match.run(15.0);
    CHECK(match.units_of(sim::kRtsWorker).size() == 1);
}

TEST_CASE("rts: training is refused without resources, room, supply or the right building", "[rts][production]") {
    Match match;
    const Entity hq = match.spawn(sim::kRtsHeadquarters, at(0, 0));
    match.order(Command::train(hq, sim::kRtsTrooper));  // the headquarters trains workers only
    match.order(Command::train(hq, sim::kRtsWorker));   // 50 crystals: affordable once
    match.order(Command::train(hq, sim::kRtsWorker));
    match.drain();
    CHECK(match.refused(RtsResult::CannotProduce));
    CHECK(match.refused(RtsResult::NotEnoughResources));
    CHECK(match.crystals() == 0);
    CHECK(match.world.world().get<comp::Production>(hq).count == 1);

    Match rich(rich_rts_data());
    const Entity rich_hq = rich.spawn(sim::kRtsHeadquarters, at(0, 0));
    for (std::uint32_t i = 0; i < comp::kProductionQueue + 1; ++i) rich.order(Command::train(rich_hq, sim::kRtsWorker));
    rich.drain();
    CHECK(rich.refused(RtsResult::QueueFull));
    CHECK(rich.world.world().get<comp::Production>(rich_hq).count == comp::kProductionQueue);

    // Supply: 15 workers fill the headquarters' 15; the first unit of an empty queue is refused.
    Match full(rich_rts_data());
    const Entity full_hq = full.spawn(sim::kRtsHeadquarters, at(0, 0));
    for (int i = 0; i < 15; ++i) (void)full.spawn(sim::kRtsWorker, at(-10.0 + i, -6));
    full.order(Command::train(full_hq, sim::kRtsWorker));
    full.drain();
    CHECK(full.refused(RtsResult::NotEnoughSupply));
    CHECK(full.world.world().get<comp::Production>(full_hq).count == 0);
}

TEST_CASE("rts: a queued unit waits for supply before it starts", "[rts][production]") {
    Match match(rich_rts_data());
    const Entity hq = match.spawn(sim::kRtsHeadquarters, at(0, 0));
    std::vector<Entity> workers;
    for (int i = 0; i < 13; ++i) workers.push_back(match.spawn(sim::kRtsWorker, at(-10.0 + i, -6)));
    match.order(Command::train(hq, sim::kRtsWorker));  // 14 / 15
    match.order(Command::train(hq, sim::kRtsWorker));  // queued behind it; 15 / 15 once the first is out
    match.order(Command::train(hq, sim::kRtsWorker));  // no supply left for it
    match.run(25.0);
    CHECK(match.units_of(sim::kRtsWorker).size() == 15);
    const comp::Production& queue = match.world.world().get<comp::Production>(hq);
    CHECK(queue.count == 1);
    CHECK(queue.started == 0);  // waits
    // A worker dies: the queue goes on.
    match.world.world().get<comp::Health>(workers[0]).current = 0.0;
    match.run(12.5);
    CHECK(match.units_of(sim::kRtsWorker).size() == 15);
    CHECK(match.world.world().get<comp::Production>(hq).count == 0);
}

TEST_CASE("rts: new units walk to the rally point; a worker rallied to a field harvests it", "[rts][production]") {
    Match match(rich_rts_data());
    const Entity hq = match.spawn(sim::kRtsHeadquarters, at(0, 0));
    const Entity field = match.field(at(0, 8));
    match.order(Command::set_rally(hq, at(10, 0)));
    match.order(Command::train(hq, sim::kRtsWorker));
    match.run(12.1);
    REQUIRE(match.units_of(sim::kRtsWorker).size() == 1);
    const Entity first = match.units_of(sim::kRtsWorker).front();
    // It came out on the rally point's side and walks there.
    CHECK(match.world.world().get<comp::Position>(first).value.x > 2.5);
    match.run(3.0);
    CHECK((match.world.world().get<comp::Position>(first).value - at(10, 0)).length() < 0.5);

    match.order(Command::set_rally(hq, at(0, 8), field));
    match.order(Command::train(hq, sim::kRtsWorker));
    match.run(12.1);
    const std::vector<Entity> workers = match.units_of(sim::kRtsWorker);
    REQUIRE(workers.size() == 2);
    const Entity second = workers[0] == first ? workers[1] : workers[0];
    REQUIRE(match.world.world().has<comp::Harvest>(second));
    CHECK(match.world.world().get<comp::Harvest>(second).field == field);
}

// --- Construction ----------------------------------------------------------------------------------------------------

TEST_CASE("rts: a worker walks to the site, pays and starts a building that finishes itself", "[rts][construction]") {
    Match match(rich_rts_data());
    (void)match.spawn(sim::kRtsHeadquarters, at(0, 0));
    const Entity worker = match.spawn(sim::kRtsWorker, at(10, 0));
    match.order(Command::build(worker, sim::kRtsHabitat, at(10, 8)));
    REQUIRE(match.world.world().has<comp::BuildOrder>(worker));
    CHECK(match.crystals() == 10000);  // paid when it starts
    match.run(3.0);
    REQUIRE(match.units_of(sim::kRtsHabitat).size() == 1);
    const Entity habitat = match.units_of(sim::kRtsHabitat).front();
    CHECK(match.crystals() == 10000 - 100);
    CHECK_FALSE(match.world.world().has<comp::BuildOrder>(worker));
    REQUIRE(match.world.world().has<comp::Construction>(habitat));
    CHECK(match.world.world().get<comp::Health>(habitat).current < 0.2 * 400.0);
    CHECK(match.supply().cap == 15);  // nothing until it is finished
    CHECK(match.count(SimEvent::Type::ConstructionStarted) == 1);

    match.run(21.5);
    CHECK_FALSE(match.world.world().has<comp::Construction>(habitat));
    CHECK(match.world.world().get<comp::Health>(habitat).current > 399.0);
    CHECK(match.supply().cap == 23);
    CHECK(match.count(SimEvent::Type::ConstructionCompleted) == 1);
}

TEST_CASE("rts: a building under construction trains nothing and can be cancelled for part of its cost", "[rts][construction]") {
    Match match(rich_rts_data());
    const Entity worker = match.spawn(sim::kRtsWorker, at(0, 0));
    match.order(Command::build(worker, sim::kRtsBarracks, at(0, 4)));
    match.run(1.0);
    REQUIRE(match.units_of(sim::kRtsBarracks).size() == 1);
    const Entity barracks = match.units_of(sim::kRtsBarracks).front();
    CHECK(match.crystals() == 10000 - 150);
    match.order(Command::train(barracks, sim::kRtsTrooper));
    match.drain();
    CHECK(match.refused(RtsResult::UnderConstruction));
    match.order(Command::cancel_production(barracks, Command::kCancelConstruction));
    match.drain();
    CHECK_FALSE(match.world.world().is_alive(barracks));
    CHECK(match.crystals() == 10000 - 150 + 150 * 75 / 100);
    CHECK(match.count(SimEvent::Type::ConstructionCancelled) == 1);
}

TEST_CASE("rts: build orders are refused on a blocked site, without resources or by the wrong unit", "[rts][construction]") {
    Match match;
    (void)match.spawn(sim::kRtsHeadquarters, at(0, 0));
    const Entity worker = match.spawn(sim::kRtsWorker, at(5, 0));
    const Entity trooper = match.spawn(sim::kRtsTrooper, at(6, 0));
    match.order(Command::build(worker, sim::kRtsBarracks, at(10, 0)));  // 150, the player has 50
    match.order(Command::build(trooper, sim::kRtsHabitat, at(10, 0)));
    match.order(Command::build(worker, sim::kRtsTrooper, at(10, 0)));  // no building
    match.drain();
    CHECK(match.refused(RtsResult::NotEnoughResources));
    CHECK(match.refused(RtsResult::NotAWorker));
    CHECK(match.refused(RtsResult::CannotProduce));
    CHECK_FALSE(match.world.world().has<comp::BuildOrder>(worker));
    CHECK(match.crystals() == 50);

    Match rich(rich_rts_data());
    (void)rich.spawn(sim::kRtsHeadquarters, at(0, 0));
    const Entity builder = rich.spawn(sim::kRtsWorker, at(5, 0));
    rich.order(Command::build(builder, sim::kRtsHabitat, at(1, 1)));  // on the headquarters
    rich.drain();
    CHECK(rich.refused(RtsResult::Blocked));
    CHECK_FALSE(rich.world.world().has<comp::BuildOrder>(builder));
}

TEST_CASE("rts: a unit standing on the site makes the worker wait, then give up", "[rts][construction]") {
    Match match(rich_rts_data());
    const Entity worker = match.spawn(sim::kRtsWorker, at(0, 0));
    (void)match.spawn(sim::kRtsBrute, at(0, 4));  // stands right on the site
    match.order(Command::build(worker, sim::kRtsHabitat, at(0, 4)));
    match.run(3.0);
    CHECK(match.world.world().has<comp::BuildOrder>(worker));  // waiting
    match.run(5.0);
    CHECK_FALSE(match.world.world().has<comp::BuildOrder>(worker));
    CHECK(match.refused(RtsResult::Blocked));
    CHECK(match.units_of(sim::kRtsHabitat).empty());
    CHECK(match.crystals() == 10000);
}

// --- Victory ---------------------------------------------------------------------------------------------------------

TEST_CASE("rts: a team that loses its last building loses the match", "[rts][victory]") {
    Match match;
    (void)match.spawn(sim::kRtsHeadquarters, at(0, 0));
    const Entity blue_habitat = match.spawn(sim::kRtsHabitat, at(40, 0), kBlue, 1);
    (void)match.spawn(sim::kRtsWorker, at(42, 4), kBlue, 1);  // units do not keep a team in the match
    match.run(1.0);
    CHECK_FALSE(sim::match_result(match.world.world()).has_value());

    match.world.world().get<comp::Health>(blue_habitat).current = 0.0;
    match.run(0.1);
    const auto result = sim::match_result(match.world.world());
    REQUIRE(result.has_value());
    CHECK(result->winner_team == 0);
    CHECK(result->loser_team == 1);
    CHECK(match.count(SimEvent::Type::MatchEnded) == 1);
    match.run(1.0);
    CHECK(match.count(SimEvent::Type::MatchEnded) == 1);  // decided once
}

// --- Match setup, maps, determinism ----------------------------------------------------------------------------------

namespace {

// A 1v1 map: a start and eight crystal fields per side.
sim::MapDef duel_map() {
    sim::MapDef map;
    for (std::int32_t team = 0; team < 2; ++team) {
        const double side = team == 0 ? -1.0 : 1.0;
        map.hero_starts.push_back(sim::MapHeroStart{team, at(side * 30.0, 0)});
        for (int i = 0; i < 8; ++i) {
            sim::MapResource field;
            field.position = at(side * 38.0, -7.0 + 2.0 * i);
            field.amount = 1500;
            field.half_x = 0.5;
            field.half_y = 0.9;
            map.resources.push_back(field);
        }
    }
    return map;
}

}  // namespace

TEST_CASE("rts: maps carry resource fields; spawn_map puts them on the ground", "[rts][map]") {
    const sim::MapDef map = duel_map();
    const auto bytes = sim::serialize_map(map);
    const auto copy = sim::deserialize_map(bytes);
    REQUIRE(copy.has_value());
    REQUIRE(copy->resources.size() == 16);
    CHECK(copy->resources[3].half_y == 0.9);
    CHECK(sim::map_hash(*copy) == sim::map_hash(map));
    std::string error;
    CHECK(sim::validate_map(map, *sim::GameData::builtin_rts(), &error));

    sim::MapDef bad = map;
    bad.resources[2].amount = 0;
    CHECK_FALSE(sim::validate_map(bad, *sim::GameData::builtin_rts(), &error));
    CHECK(error.find("resource field 2") != std::string::npos);

    Match match;
    const sim::MapSpawnResult spawned =
        sim::spawn_map(map, match.world, [&](const Command& c) { return match.world.submit(c); });
    CHECK(spawned.resources.size() == 16);
    CHECK(match.world.world().component_count<comp::ResourceField>() == 16);
}

TEST_CASE("rts: a starting base is a headquarters and workers that go to work at once", "[rts][map]") {
    Match match;
    const sim::MapDef map = duel_map();
    (void)sim::spawn_map(map, match.world, [&](const Command& c) { return match.world.submit(c); });
    const auto submit = [&](const Command& c) { return match.world.submit(c); };
    const sim::rts::StartingBase red =
        sim::rts::spawn_starting_base(match.world.world(), *match.world.game_data(), submit, kRed, 0, map.hero_starts[0].position);
    const sim::rts::StartingBase blue =
        sim::rts::spawn_starting_base(match.world.world(), *match.world.game_data(), submit, kBlue, 1, map.hero_starts[1].position);
    REQUIRE(red.building.is_valid());
    REQUIRE(red.workers.size() == 12);
    REQUIRE(blue.workers.size() == 12);
    for (const Entity w : red.workers) CHECK(match.world.world().has<comp::Harvest>(w));
    // The workers stand between the headquarters and its fields (west of it for red).
    CHECK(match.world.world().get<comp::Position>(red.workers[0]).value.x < -30.0);

    match.run(60.0);
    // StarCraft 2 pace: 12 workers bring several hundred crystals a minute.
    CHECK(match.crystals(kRed) > 50 + 400);
    CHECK(match.crystals(kBlue) > 50 + 400);
}

TEST_CASE("rts: a recorded Rts match replays to the same world, and survives a snapshot", "[rts][replay]") {
    sim::ReplayRecorder recorder(11);
    recorder.set_game_data(rich_rts_data());
    const sim::MapDef map = duel_map();
    const auto submit = [&](const Command& c) { return recorder.submit(c); };
    (void)sim::spawn_map(map, recorder.sim(), submit);
    const sim::rts::StartingBase red =
        sim::rts::spawn_starting_base(recorder.sim().world(), *recorder.sim().game_data(), submit, kRed, 0, map.hero_starts[0].position);
    const sim::rts::StartingBase blue =
        sim::rts::spawn_starting_base(recorder.sim().world(), *recorder.sim().game_data(), submit, kBlue, 1, map.hero_starts[1].position);
    for (int i = 0; i < 30 * kTicksPerSecond; ++i) {
        std::vector<Command> commands;
        if (i == 60) {
            commands.push_back(Command::train(red.building, sim::kRtsWorker));
            commands.push_back(Command::build(red.workers[0], sim::kRtsBarracks, at(-30, 10)));
            commands.push_back(Command::build(blue.workers[0], sim::kRtsHabitat, at(30, 10)));
        }
        if (i == 900) commands.push_back(Command::cancel_production(red.building, 0));
        recorder.step(commands);
    }
    const sim::ReplayRecording recording = recorder.finish();
    sim::ReplayPlayer player(recording);
    while (!player.finished()) (void)player.step_tick();
    CHECK_FALSE(player.desynced());
    CHECK(player.final_checksum_matches());

    // A snapshot in the middle of the work continues exactly like the original.
    core::serialization::ByteWriter writer;
    sim::save_world(recorder.sim(), writer);
    SimWorld copy(11);
    copy.set_game_data(recorder.sim().game_data());
    core::serialization::ByteReader reader(writer.bytes());
    sim::load_world(copy, reader);
    CHECK(sim::world_checksum(copy) == sim::world_checksum(recorder.sim()));
    for (int i = 0; i < 20 * kTicksPerSecond; ++i) {
        recorder.step();
        copy.tick(SimTick{copy.ticks_simulated()}, {});
    }
    CHECK(sim::world_checksum(copy) == sim::world_checksum(recorder.sim()));
    CHECK(copy.world().component_count<comp::Construction>() + copy.world().component_count<comp::Production>() > 0);
}
