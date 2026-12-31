#include "thalassa/sim/rts/rts.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

#include "thalassa/core/math/strictfp.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/footprint.hpp"
#include "thalassa/sim/systems/combat.hpp"
#include "thalassa/sim/systems/movement.hpp"
#include "rts_internal.hpp"

namespace thalassa::sim::rts {

using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;

const char* to_string(RtsResult result) noexcept {
    switch (result) {
        case RtsResult::Ok: return "ok";
        case RtsResult::NotOwned: return "not owned";
        case RtsResult::NotAWorker: return "not a worker";
        case RtsResult::BadTarget: return "bad target";
        case RtsResult::CannotProduce: return "cannot produce that";
        case RtsResult::UnderConstruction: return "under construction";
        case RtsResult::QueueFull: return "queue full";
        case RtsResult::NotEnoughResources: return "not enough resources";
        case RtsResult::NotEnoughSupply: return "not enough supply";
        case RtsResult::Blocked: return "blocked";
        case RtsResult::BadSlot: return "bad slot";
        case RtsResult::Unreachable: return "unreachable";
    }
    return "?";
}

namespace detail {

bool on_map(const World& world, Entity e) { return world.is_alive(e) && world.has<components::Position>(e); }

Vec3 position_of(const World& world, Entity e) { return world.get<components::Position>(e).value; }

core::PlayerId owner_of(const World& world, Entity e) {
    return world.has<components::Owner>(e) ? world.get<components::Owner>(e).player : core::PlayerId{};
}

const UnitDef* def_of(const World& world, const GameData& data, Entity e) {
    return world.has<components::UnitInfo>(e) ? data.unit(world.get<components::UnitInfo>(e).def_id) : nullptr;
}

bool is_worker(const World& world, const GameData& data, Entity e) {
    const UnitDef* def = def_of(world, data, e);
    return def != nullptr && (def->flags & kUnitFlagWorker) != 0;
}

bool lists(const UnitDef& maker, std::uint32_t made) {
    return made != 0 && std::find(std::begin(maker.produces), std::end(maker.produces), made) != std::end(maker.produces);
}

Scalar radius_of(const World& world, Entity e) {
    return world.has<components::Radius>(e) ? world.get<components::Radius>(e).value : 0.0;
}

components::Obstacle footprint_of(const UnitDef& def) {
    return components::make_footprint(def.footprint_half_x, def.footprint_half_y);
}

Scalar outline_distance(const World& world, Entity target, const Vec3& from) {
    return attack_distance(world, target, from);  // to a footprint's outline, or to a unit's center
}

RtsResult refuse(EventBuffer* events, const World& world, Entity who, RtsResult result, std::uint32_t about) {
    if (events != nullptr) {
        SimEvent ev;
        ev.type = SimEvent::Type::RtsOrderFailed;
        ev.source = who;
        if (on_map(world, who)) ev.position = position_of(world, who);
        ev.value = static_cast<Scalar>(result);
        ev.value2 = static_cast<Scalar>(about);
        events->emit(ev);
    }
    return result;
}

bool pay(World& world, core::PlayerId player, const UnitDef& def) {
    if (!can_afford(world, player, def)) return false;
    components::PlayerResources& held = world.get<components::PlayerResources>(find_player(world, player));
    for (std::uint32_t kind = 0; kind < components::kResourceKinds; ++kind) held.amount[kind] -= def.cost[kind];
    return true;
}

void refund(World& world, core::PlayerId player, const UnitDef& def, std::int32_t percent) {
    const Entity e = find_player(world, player);
    if (!e.is_valid()) return;
    components::PlayerResources& held = world.get<components::PlayerResources>(e);
    for (std::uint32_t kind = 0; kind < components::kResourceKinds; ++kind) {
        held.amount[kind] += def.cost[kind] * percent / 100;
    }
}

void end_other_orders(World& world, Entity unit) {
    if (world.has<components::Chase>(unit)) world.remove<components::Chase>(unit);
    if (world.has<components::AttackMove>(unit)) world.remove<components::AttackMove>(unit);
    sim::systems::end_attack_backswing(world, unit);
    cancel_orders(world, unit);
    sim::systems::stop_walking(world, unit);
}

}  // namespace detail

using namespace detail;

// --- Players ---------------------------------------------------------------------------------------------------------

Entity find_player(const World& world, core::PlayerId player) {
    Entity found{};
    world.each<components::PlayerResources>([&](Entity e, const components::PlayerResources& held) {
        if (!found.is_valid() && held.player == player.value()) found = e;
    });
    return found;
}

Entity ensure_player(World& world, const GameData& data, core::PlayerId player, std::int32_t team) {
    const Entity existing = find_player(world, player);
    if (existing.is_valid()) return existing;
    const Entity e = world.create_entity();
    components::PlayerResources held;
    held.player = player.value();
    held.team = team;
    for (std::uint32_t kind = 0; kind < components::kResourceKinds; ++kind) {
        held.amount[kind] = data.rts().start_resources[kind];
    }
    world.emplace<components::PlayerResources>(e, held);
    return e;
}

std::int32_t resources_of(const World& world, core::PlayerId player, std::uint32_t kind) {
    const Entity e = find_player(world, player);
    return e.is_valid() && kind < components::kResourceKinds ? world.get<components::PlayerResources>(e).amount[kind] : 0;
}

bool can_afford(const World& world, core::PlayerId player, const UnitDef& def) {
    const Entity e = find_player(world, player);
    if (!e.is_valid()) return false;
    const components::PlayerResources& held = world.get<components::PlayerResources>(e);
    for (std::uint32_t kind = 0; kind < components::kResourceKinds; ++kind) {
        if (held.amount[kind] < def.cost[kind]) return false;
    }
    return true;
}

Supply supply(const World& world, const GameData& data, core::PlayerId player) {
    Supply total;
    world.each<components::UnitInfo, components::Owner>(
        [&](Entity e, const components::UnitInfo& info, const components::Owner& owner) {
            if (owner.player != player) return;
            const UnitDef* def = data.unit(info.def_id);
            if (def == nullptr) return;
            total.used += def->supply_cost;
            if (!world.has<components::Construction>(e)) total.cap += def->supply_provided;
            if (world.has<components::Production>(e)) {
                const components::Production& production = world.get<components::Production>(e);
                const UnitDef* made = production.started != 0 ? data.unit(production.queue[0]) : nullptr;
                if (made != nullptr) total.used += made->supply_cost;
            }
        });
    total.cap = std::min(total.cap, data.rts().max_supply);
    return total;
}

// --- Buildings and fields --------------------------------------------------------------------------------------------

bool under_construction(const World& world, Entity e) { return world.is_alive(e) && world.has<components::Construction>(e); }

bool is_drop_off(const World& world, Entity e, core::PlayerId player) {
    return on_map(world, e) && world.has<components::Building>(e) &&
           (world.get<components::Building>(e).flags & kUnitFlagDropOff) != 0 && !world.has<components::Construction>(e) &&
           owner_of(world, e) == player;
}

Entity nearest_drop_off(const World& world, core::PlayerId player, const Vec3& from) {
    Entity best{};
    Scalar best_distance = 0.0;
    world.each<components::Building>([&](Entity e, const components::Building&) {
        if (!is_drop_off(world, e, player)) return;
        const Scalar d = outline_distance(world, e, from);
        if (!best.is_valid() || d < best_distance) {
            best = e;
            best_distance = d;
        }
    });
    return best;
}

Entity nearest_field(const World& world, const Vec3& from, Scalar radius, Entity worker, Entity except) {
    Entity best{};
    Scalar best_distance = 0.0;
    bool best_free = false;
    world.each<components::ResourceField>([&](Entity e, const components::ResourceField& field) {
        if (e == except || !on_map(world, e) || field.amount <= 0) return;
        const Scalar d = outline_distance(world, e, from);
        if (d > radius) return;
        const bool free = !field_taken(world, e, worker);
        // Free fields first, then the nearest (pool order breaks ties: deterministic).
        if (!best.is_valid() || (free && !best_free) || (free == best_free && d < best_distance)) {
            best = e;
            best_distance = d;
            best_free = free;
        }
    });
    return best;
}

RtsResult check_build_site(const World& world, const nav::NavMap* map, const PlacementRules& rules, const UnitDef& def,
                           const Vec3& site, bool units_block) {
    if (!(def.footprint_half_x > 0.0)) return RtsResult::CannotProduce;
    const PlacementResult verdict = check_placement(world, map, site, footprint_of(def), rules);
    if (verdict == PlacementResult::Ok || (verdict == PlacementResult::UnitsInTheWay && !units_block)) {
        return RtsResult::Ok;  // (units are checked last: every other rule passed)
    }
    return RtsResult::Blocked;
}

// --- Command appliers ------------------------------------------------------------------------------------------------

RtsResult train(World& world, const GameData& data, EventBuffer* events, Entity building, std::uint32_t unit_def) {
    if (!on_map(world, building) || !world.has<components::Production>(building) || !owner_of(world, building).is_valid()) {
        return refuse(events, world, building, RtsResult::NotOwned, unit_def);
    }
    const UnitDef* maker = def_of(world, data, building);
    const UnitDef* made = data.unit(unit_def);
    if (maker == nullptr || made == nullptr || !lists(*maker, unit_def)) {
        return refuse(events, world, building, RtsResult::CannotProduce, unit_def);
    }
    if (world.has<components::Construction>(building)) {
        return refuse(events, world, building, RtsResult::UnderConstruction, unit_def);
    }
    components::Production& production = world.get<components::Production>(building);
    if (production.count >= components::kProductionQueue) {
        return refuse(events, world, building, RtsResult::QueueFull, unit_def);
    }
    const core::PlayerId player = owner_of(world, building);
    if (!can_afford(world, player, *made)) return refuse(events, world, building, RtsResult::NotEnoughResources, unit_def);
    // StarCraft 2: the first unit of an empty queue needs its supply now; the ones behind wait for it when they start.
    if (production.count == 0) {
        const Supply have = supply(world, data, player);
        if (have.used + made->supply_cost > have.cap) {
            return refuse(events, world, building, RtsResult::NotEnoughSupply, unit_def);
        }
    }
    (void)pay(world, player, *made);
    production.queue[production.count++] = unit_def;
    return RtsResult::Ok;
}

RtsResult cancel_production(World& world, const GameData& data, EventBuffer* events, Entity building,
                            std::uint32_t slot) {
    if (!on_map(world, building) || !owner_of(world, building).is_valid()) {
        return refuse(events, world, building, RtsResult::NotOwned, slot);
    }
    const core::PlayerId player = owner_of(world, building);
    if (slot == Command::kCancelConstruction) {
        const UnitDef* def = def_of(world, data, building);
        if (!world.has<components::Construction>(building) || def == nullptr) {
            return refuse(events, world, building, RtsResult::BadSlot, slot);
        }
        refund(world, player, *def, data.rts().cancel_refund_percent);
        emit(events, SimEvent::Type::ConstructionCancelled, Entity{}, building, position_of(world, building),
             static_cast<Scalar>(def->id), 0.0);
        world.destroy_entity(building);  // the space opens at the next obstacle sync
        return RtsResult::Ok;
    }
    if (!world.has<components::Production>(building)) return refuse(events, world, building, RtsResult::BadSlot, slot);
    components::Production& production = world.get<components::Production>(building);
    if (slot >= production.count) return refuse(events, world, building, RtsResult::BadSlot, slot);
    const UnitDef* made = data.unit(production.queue[slot]);
    if (made != nullptr) refund(world, player, *made, 100);  // StarCraft 2: training is refunded in full
    for (std::uint32_t i = slot; i + 1 < production.count; ++i) production.queue[i] = production.queue[i + 1];
    production.queue[--production.count] = 0;
    if (slot == 0) {  // the next unit starts from scratch (and takes its supply when it starts)
        production.started = 0;
        production.ticks_left = 0;
    }
    return RtsResult::Ok;
}

RtsResult set_rally(World& world, EventBuffer* events, Entity building, const Vec3& point, Entity field) {
    if (!on_map(world, building) || !owner_of(world, building).is_valid()) {
        return refuse(events, world, building, RtsResult::NotOwned, 0);
    }
    if (!world.has<components::Production>(building) || !std::isfinite(point.x) || !std::isfinite(point.y) ||
        !std::isfinite(point.z)) {
        return refuse(events, world, building, RtsResult::BadTarget, 0);
    }
    components::Production& production = world.get<components::Production>(building);
    production.has_rally = 1;
    const bool is_field = on_map(world, field) && world.has<components::ResourceField>(field);
    production.rally_target = is_field ? field : Entity{};
    production.rally = is_field ? position_of(world, field) : point;
    return RtsResult::Ok;
}

Entity spawn_field(World& world, const Command& command) {
    const std::uint32_t amount = command.resource_amount();
    if (amount == 0 || command.resource_kind() >= components::kResourceKinds || !(command.radius > 0.0) ||
        !(command.radius <= kMaxFootprintHalf) || !(command.half_y <= kMaxFootprintHalf) ||
        !std::isfinite(command.position.x) || !std::isfinite(command.position.y)) {
        return Entity{};
    }
    const Entity e = world.create_entity();
    world.emplace<components::Position>(e, components::Position{command.position});
    world.emplace<components::Obstacle>(e, components::make_footprint(command.radius, command.half_y));
    components::ResourceField field;
    field.kind = command.resource_kind();
    field.amount = static_cast<std::int32_t>(amount);
    world.emplace<components::ResourceField>(e, field);
    return e;
}

void cancel_orders(World& world, Entity unit) {
    if (!world.is_alive(unit)) return;
    if (world.has<components::Harvest>(unit)) end_harvest(world, unit);
    if (world.has<components::BuildOrder>(unit)) world.remove<components::BuildOrder>(unit);
}

void on_unit_created(World& world, const GameData& data, Entity unit, const UnitDef& def, const Command& spawn) {
    if (spawn.owner.is_valid() && spawn.team >= 0) (void)ensure_player(world, data, spawn.owner, spawn.team);
    const bool trains = def.footprint_half_x > 0.0 &&
                        std::any_of(std::begin(def.produces), std::end(def.produces), [](std::uint32_t id) { return id != 0; });
    if (trains) world.emplace<components::Production>(unit, components::Production{});
}

// --- Match setup -----------------------------------------------------------------------------------------------------

StartingBase spawn_starting_base(const World& world, const GameData& data, const MapSubmit& submit, core::PlayerId owner,
                                 std::int32_t team, const Vec3& position) {
    StartingBase base;
    const RtsRules& rules = data.rts();
    const UnitDef* building = rules.start_building != 0 ? data.unit(rules.start_building) : nullptr;
    const UnitDef* worker = rules.start_worker != 0 ? data.unit(rules.start_worker) : nullptr;
    if (building == nullptr) return base;
    const std::vector<Entity> made = submit(Command::spawn_from_def(building->id, position, owner, team));
    if (!made.empty()) base.building = made.front();
    if (worker == nullptr || rules.start_workers == 0) return base;

    // The fields of this base, nearest first (pool order breaks ties).
    std::vector<std::pair<Scalar, Entity>> fields;
    world.each<components::ResourceField>([&](Entity e, const components::ResourceField& field) {
        if (field.amount <= 0 || !world.has<components::Position>(e)) return;
        const Scalar d = (position_of(world, e) - position).length();
        if (d <= rules.field_search_radius + building->footprint_half_x) fields.emplace_back(d, e);
    });
    std::stable_sort(fields.begin(), fields.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });

    // Workers stand in a row in front of the building, facing the fields (or "south" without any).
    Vec3 toward{0.0, -1.0, 0.0};
    if (!fields.empty()) {
        Vec3 sum{0.0, 0.0, 0.0};
        for (const auto& [d, e] : fields) sum = sum + (position_of(world, e) - position);
        const Scalar length = core::math::strictfp::sqrt(sum.x * sum.x + sum.y * sum.y);
        if (length > 1.0e-6) toward = Vec3{sum.x / length, sum.y / length, 0.0};
    }
    const Vec3 side{-toward.y, toward.x, 0.0};
    const Scalar reach = std::max(building->footprint_half_x, building->footprint_half_y > 0.0 ? building->footprint_half_y
                                                                                               : building->footprint_half_x);
    const Scalar spacing = std::max(2.0 * worker->radius + 0.1, 0.5);
    const Scalar front = reach + worker->radius + 0.5;
    const std::uint32_t per_row = 6;
    for (std::uint32_t i = 0; i < rules.start_workers; ++i) {
        const Scalar column = static_cast<Scalar>(i % per_row) - 0.5 * static_cast<Scalar>(per_row - 1);
        const Scalar row = static_cast<Scalar>(i / per_row);
        const Vec3 at = position + toward * (front + row * spacing) + side * (column * spacing);
        const std::vector<Entity> spawned = submit(Command::spawn_from_def(worker->id, at, owner, team));
        if (spawned.empty()) continue;
        base.workers.push_back(spawned.front());
        if (!fields.empty()) {  // two workers per field, nearest fields first
            const Entity field = fields[(i / 2) % fields.size()].second;
            (void)submit(Command::harvest(spawned.front(), field));
        }
    }
    return base;
}

namespace systems {

void victory_system(World& world, std::uint64_t tick, EventBuffer* events) {
    bool decided = false;
    world.each<components::MatchResult>([&](Entity, const components::MatchResult&) { decided = true; });
    if (decided) return;
    // The teams in the match: those with a player (std::vector kept sorted: deterministic).
    std::vector<std::int32_t> teams;
    world.each<components::PlayerResources>([&](Entity, const components::PlayerResources& held) {
        if (held.team >= 0 && std::find(teams.begin(), teams.end(), held.team) == teams.end()) teams.push_back(held.team);
    });
    if (teams.size() < 2) return;  // a match against nobody is never decided
    std::sort(teams.begin(), teams.end());
    std::vector<std::int32_t> standing;
    for (const std::int32_t team : teams) {
        bool any = false;
        world.each<components::Building, components::Team>([&](Entity e, const components::Building&, const components::Team& t) {
            if (!any && t.id == team && world.has<components::Health>(e)) any = true;
        });
        if (any) standing.push_back(team);
    }
    if (standing.size() > 1) return;
    std::int32_t loser = -1;
    for (const std::int32_t team : teams) {
        if (std::find(standing.begin(), standing.end(), team) == standing.end()) {
            loser = team;
            break;
        }
    }
    components::MatchResult result;
    result.winner_team = standing.empty() ? -1 : standing.front();
    result.loser_team = loser;
    result.decided_tick = tick;
    world.emplace<components::MatchResult>(world.create_entity(), result);
    emit(events, SimEvent::Type::MatchEnded, Entity{}, Entity{}, Vec3{0.0, 0.0, 0.0},
         static_cast<Scalar>(result.winner_team), static_cast<Scalar>(result.loser_team));
}

}  // namespace systems

}  // namespace thalassa::sim::rts
