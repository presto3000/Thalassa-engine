#include "thalassa/sim/runes.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "thalassa/sim/components.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/ticks.hpp"

namespace thalassa::sim {

using core::Scalar;
using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;

namespace {

bool due(const RuneSpawnDef& def, Scalar dt, std::uint64_t tick) {
    const std::uint64_t first = seconds_to_ticks(def.first_seconds, dt);
    const std::uint64_t interval = std::max<std::uint64_t>(1u, seconds_to_ticks(def.interval_seconds, dt));
    if (tick < first || (tick - first) % interval != 0) return false;
    return !(def.last_seconds > 0.0) || tick <= seconds_to_ticks(def.last_seconds, dt);
}

std::uint32_t draw(core::Rng& rng, std::size_t count) {  // an index below count
    return count > 1 ? static_cast<std::uint32_t>(rng.next_range(0, static_cast<std::uint32_t>(count - 1))) : 0u;
}

// Every player of the hero's team, in wallet order (like a tower's team bounty).
std::int32_t pay_team(World& world, const RuneDef& def, Scalar dt, std::uint64_t tick, EventBuffer* events, Entity hero,
                      const Vec3& where) {
    const Scalar minutes = static_cast<Scalar>(tick) * dt / 60.0;
    const std::int32_t gold = def.team_gold + static_cast<std::int32_t>(std::floor(def.team_gold_per_minute * minutes));
    if (gold <= 0) return 0;
    const std::int32_t team = world.get<components::Team>(hero).id;
    const core::PlayerId taker = world.get<components::Owner>(hero).player;
    std::vector<std::uint32_t> players;
    world.each<components::Wallet>([&](Entity, const components::Wallet& w) {
        if (w.team == team) players.push_back(w.player);
    });
    for (const std::uint32_t player : players) {
        grant_gold(world, core::PlayerId{player}, gold);
        if (events == nullptr) continue;
        SimEvent ev;
        ev.type = SimEvent::Type::GoldEarned;
        if (player == taker.value()) ev.source = hero;  // the others: a team share
        ev.position = where;
        ev.value = static_cast<Scalar>(gold);
        ev.value2 = static_cast<Scalar>(player);
        events->emit(ev);
    }
    return gold;
}

}  // namespace

Entity spawn_rune_spot(World& world, std::uint32_t spot_kind, const Vec3& position) {
    components::RuneSpot spot;
    spot.position = position;
    spot.kind = spot_kind;
    const Entity e = world.create_entity();
    world.emplace<components::RuneSpot>(e, spot);
    return e;
}

Entity spawn_rune(World& world, EventBuffer* events, std::uint32_t rune_def, const Vec3& position) {
    const Entity e = world.create_entity();
    world.emplace<components::Position>(e, components::Position{position});
    components::Rune rune;
    rune.def = rune_def;
    world.emplace<components::Rune>(e, rune);
    if (events != nullptr) {
        SimEvent ev;
        ev.type = SimEvent::Type::RuneSpawned;
        ev.target = e;
        ev.position = position;
        ev.value = static_cast<Scalar>(rune_def);
        events->emit(ev);
    }
    return e;
}

bool can_take_runes(const World& world, Entity unit) {
    return world.is_alive(unit) && world.has<components::Position>(unit) && world.has<components::Health>(unit) &&
           world.has<components::Team>(unit) && world.has<components::Owner>(unit) &&
           world.has<components::UnitInfo>(unit) &&
           world.get<components::UnitInfo>(unit).kind == static_cast<std::uint32_t>(components::UnitKind::Hero);
}

void take_rune(World& world, const GameData& data, Scalar dt, std::uint64_t tick, EventBuffer* events, Entity hero,
               Entity rune) {
    const std::uint32_t id = world.get<components::Rune>(rune).def;
    const Vec3 where = world.get<components::Position>(rune).value;
    world.destroy_entity(rune);
    const RuneDef* def = data.rune(id);
    if (def == nullptr) return;

    SimEvent taken;
    taken.type = SimEvent::Type::RuneTaken;
    taken.source = hero;
    taken.position = where;
    taken.value = static_cast<Scalar>(id);
    if (def->modifier != 0) {
        ModifierApplication application;
        application.target = hero;
        application.source = hero;
        application.def = def->modifier;
        application.duration_seconds = def->modifier_seconds;
        (void)apply_modifier(world, data.modifiers(), application, dt);
    }
    components::Health& health = world.get<components::Health>(hero);
    if (health.current > 0.0) health.current = std::min(health.max, health.current + def->heal);
    if (world.has<components::Mana>(hero)) {
        components::Mana& mana = world.get<components::Mana>(hero);
        mana.current = std::min(mana.max, mana.current + def->mana);
    }
    taken.value2 = static_cast<Scalar>(pay_team(world, *def, dt, tick, events, hero, where));
    if (events != nullptr) events->emit(taken);
}

namespace systems {

void rune_system(World& world, const GameData& data, core::Rng& rng, Scalar dt, std::uint64_t tick, EventBuffer* events) {
    for (const auto& [id, def] : data.rune_spawns()) {
        if (!due(def, dt, tick)) continue;
        std::vector<Entity> spots;
        world.each<components::RuneSpot>([&](Entity e, const components::RuneSpot& spot) {
            if (spot.kind == def.spot_kind) spots.push_back(e);
        });
        std::sort(spots.begin(), spots.end(), [](Entity a, Entity b) { return a.index() < b.index(); });
        for (const Entity e : spots) {
            const Entity old = world.get<components::RuneSpot>(e).rune;
            if (world.is_alive(old)) world.destroy_entity(old);
        }
        if (def.spots != 0 && def.spots < spots.size()) {  // the first def.spots of a shuffle
            for (std::size_t i = 0; i < def.spots; ++i) std::swap(spots[i], spots[i + draw(rng, spots.size() - i)]);
            spots.resize(def.spots);
        }
        std::vector<std::uint32_t> choices;
        for (const std::uint32_t rune : def.runes) {
            if (rune != 0) choices.push_back(rune);
        }
        for (const Entity e : spots) {
            const Vec3 where = world.get<components::RuneSpot>(e).position;
            const Entity rune = spawn_rune(world, events, choices[draw(rng, choices.size())], where);
            world.get<components::RuneSpot>(e).rune = rune;
        }
    }
}

}  // namespace systems
}  // namespace thalassa::sim
