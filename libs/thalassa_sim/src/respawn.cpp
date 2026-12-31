#include "thalassa/sim/respawn.hpp"

#include <algorithm>
#include <vector>

#include "thalassa/core/math/vector.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/ticks.hpp"

namespace thalassa::sim {

using core::ecs::Entity;
using core::ecs::World;
using core::math::Vec3;
using components::HeroRespawn;

namespace {

template <typename Component>
void drop(World& world, Entity e) {
    if (world.has<Component>(e)) world.remove<Component>(e);
}

// A unit that died leaves the map until it respawns (see respawn.hpp).
void take_off_map(World& world, Entity hero) {
    drop<components::Position>(world, hero);
    drop<components::Velocity>(world, hero);
    drop<components::Destination>(world, hero);
    drop<components::Path>(world, hero);
    drop<components::MoveProgress>(world, hero);
    drop<components::Chase>(world, hero);
    drop<components::ItemOrder>(world, hero);
    drop<components::AttackMove>(world, hero);
    drop<components::Casting>(world, hero);
    drop<components::Leap>(world, hero);
    if (world.has<components::AttackState>(hero)) world.get<components::AttackState>(hero) = components::AttackState{};
    (void)remove_modifiers(world, hero);
}

// A unit comes back at `home` with full health and mana, its last life's attacker forgotten.
void return_to_map(World& world, Entity unit, const Vec3& home) {
    world.emplace<components::Position>(unit, components::Position{home});
    world.emplace<components::Velocity>(unit, components::Velocity{Vec3{0.0, 0.0, 0.0}});
    if (world.has<components::Health>(unit)) {
        components::Health& health = world.get<components::Health>(unit);
        health.current = health.max;
    }
    if (world.has<components::Mana>(unit)) {
        components::Mana& mana = world.get<components::Mana>(unit);
        mana.current = mana.max;
    }
    drop<components::LastAttacker>(world, unit);  // the last life's attacker gets no credit for this one
}

// The credited killer of a unit that just died (death_system's rule; the kill feed names them): its last attacker,
// a deny if that one was on the unit's own team.
Entity credited_killer(const World& world, Entity unit, bool* denied) {
    *denied = false;
    if (!world.has<components::LastAttacker>(unit)) return Entity{};
    const components::LastAttacker& last = world.get<components::LastAttacker>(unit);
    *denied = world.has<components::Team>(unit) && last.team >= 0 && last.team == world.get<components::Team>(unit).id;
    return last.attacker;
}

// The hero comes back at its home with full health and mana (see respawn.hpp).
void bring_back(World& world, Entity hero, HeroRespawn& respawn, EventBuffer* events) {
    const Vec3 home = respawn.home;
    respawn.dead = 0;
    respawn.ticks_left = 0;
    return_to_map(world, hero, home);
    if (world.has<components::CombatStats>(hero)) world.get<components::CombatStats>(hero).cooldown_remaining_seconds = 0.0;
    drop<components::AutoAttackSuppressed>(world, hero);  // a fresh start: it fights what comes near
    if (events != nullptr) {
        events->emit(SimEvent{SimEvent::Type::HeroRespawned, 0, Entity{}, hero, Entity{}, home, 0.0});
    }
}

}  // namespace

core::Scalar respawn_seconds(const EconomyRules& rules, std::int32_t level) {
    const auto& table = rules.respawn_seconds;
    if (table.empty()) return 0.0;
    const std::size_t index = level <= 1 ? 0u : static_cast<std::size_t>(level - 1);
    return table[index < table.size() ? index : table.size() - 1];
}

bool is_dead_hero(const World& world, Entity entity) {
    return world.is_alive(entity) && world.has<HeroRespawn>(entity) && world.get<HeroRespawn>(entity).dead != 0;
}

bool is_awaiting_respawn(const World& world, Entity entity) {
    return is_dead_hero(world, entity) || (world.is_alive(entity) && world.has<components::Courier>(entity) &&
                                           world.get<components::Courier>(entity).dead != 0);
}

core::Scalar respawn_seconds_left(const World& world, Entity entity, core::Scalar tick_duration_seconds) {
    if (!is_awaiting_respawn(world, entity)) return 0.0;
    const std::uint32_t ticks = world.has<HeroRespawn>(entity) && world.get<HeroRespawn>(entity).dead != 0
                                    ? world.get<HeroRespawn>(entity).ticks_left
                                    : world.get<components::Courier>(entity).ticks_left;
    return static_cast<core::Scalar>(ticks) * tick_duration_seconds;
}

std::int32_t buyback_cost(const World& world, const GameData& data, Entity hero) {
    const EconomyRules& rules = data.economy();
    const std::int64_t cost = rules.buyback_base_cost + net_worth(world, data, hero) / rules.buyback_net_worth_divisor;
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(cost, 0, 0x7FFFFFFF));
}

core::Scalar buyback_cooldown_left(const World& world, Entity hero, core::Scalar tick_duration_seconds) {
    if (!world.is_alive(hero) || !world.has<HeroRespawn>(hero)) return 0.0;
    return static_cast<core::Scalar>(world.get<HeroRespawn>(hero).buyback_cooldown_ticks) * tick_duration_seconds;
}

BuybackResult can_buy_back(const World& world, const GameData& data, Entity hero) {
    if (!is_dead_hero(world, hero)) return BuybackResult::NotDead;
    if (world.get<HeroRespawn>(hero).buyback_cooldown_ticks > 0) return BuybackResult::OnCooldown;
    if (!world.has<components::Owner>(hero)) return BuybackResult::NotEnoughGold;
    const core::PlayerId player = world.get<components::Owner>(hero).player;
    if (!find_wallet(world, player).is_valid() || gold_of(world, player) < buyback_cost(world, data, hero)) {
        return BuybackResult::NotEnoughGold;
    }
    return BuybackResult::Ok;
}

BuybackResult buy_back(World& world, const GameData& data, core::Scalar tick_duration_seconds, EventBuffer* events,
                       Entity hero) {
    BuybackResult result = can_buy_back(world, data, hero);
    const std::int32_t cost = buyback_cost(world, data, hero);
    if (result == BuybackResult::Ok && !spend_gold(world, world.get<components::Owner>(hero).player, cost)) {
        result = BuybackResult::NotEnoughGold;  // unreachable: checked above
    }
    if (result != BuybackResult::Ok) {
        emit(events, SimEvent::Type::BuybackFailed, hero, Entity{}, Vec3{0.0, 0.0, 0.0},
             static_cast<core::Scalar>(result), static_cast<core::Scalar>(cost));
        return result;
    }
    HeroRespawn respawn = world.get<HeroRespawn>(hero);
    bring_back(world, hero, respawn, events);
    respawn.buyback_cooldown_ticks = seconds_to_ticks(data.economy().buyback_cooldown_seconds, tick_duration_seconds);
    world.get<HeroRespawn>(hero) = respawn;
    emit(events, SimEvent::Type::HeroBoughtBack, Entity{}, hero, respawn.home, static_cast<core::Scalar>(cost));
    return result;
}

namespace systems {

void respawn_system(World& world, const GameData& data, core::Scalar tick_duration_seconds, EventBuffer* events) {
    std::vector<Entity> heroes;
    world.each<HeroRespawn>([&heroes](Entity e, HeroRespawn&) { heroes.push_back(e); });

    for (const Entity hero : heroes) {
        HeroRespawn respawn = world.get<HeroRespawn>(hero);
        if (respawn.buyback_cooldown_ticks > 0) --respawn.buyback_cooldown_ticks;
        if (respawn.dead != 0) {
            if (respawn.ticks_left > 0) --respawn.ticks_left;
            if (respawn.ticks_left == 0) bring_back(world, hero, respawn, events);
        } else if (world.has<components::Health>(hero) && world.get<components::Health>(hero).current <= 0.0) {
            // Died this tick (death_system reported it and left it to us).
            const Vec3 where = world.has<components::Position>(hero) ? world.get<components::Position>(hero).value : respawn.home;
            const std::int32_t level = world.has<components::Experience>(hero) ? world.get<components::Experience>(hero).level : 1;
            const core::Scalar seconds = respawn_seconds(data.economy(), level);
            bool denied = false;
            const Entity killer = credited_killer(world, hero, &denied);
            take_off_map(world, hero);
            world.get<components::Health>(hero).current = 0.0;
            respawn.dead = 1;
            respawn.ticks_left = seconds_to_ticks(seconds, tick_duration_seconds);
            if (events != nullptr) {
                events->emit(SimEvent{SimEvent::Type::HeroDied, 0, killer, hero, Entity{}, where, seconds, denied ? 1.0 : 0.0});
            }
            if (respawn.ticks_left == 0) bring_back(world, hero, respawn, events);  // a zero respawn time: back at once
        }
        world.get<HeroRespawn>(hero) = respawn;
    }

    std::vector<Entity> couriers;
    world.each<components::Courier>([&couriers](Entity e, components::Courier&) { couriers.push_back(e); });
    for (const Entity e : couriers) {
        components::Courier courier = world.get<components::Courier>(e);
        if (courier.dead != 0) {
            if (courier.ticks_left > 0) --courier.ticks_left;
            if (courier.ticks_left == 0) {
                courier.dead = 0;
                return_to_map(world, e, courier.home);
                if (events != nullptr) {
                    events->emit(SimEvent{SimEvent::Type::CourierRespawned, 0, Entity{}, e, Entity{}, courier.home, 0.0});
                }
            }
        } else if (world.has<components::Health>(e) && world.get<components::Health>(e).current <= 0.0) {
            // Died this tick: off the map with its items, idle when it comes back (courier.hpp).
            const Vec3 where = world.has<components::Position>(e) ? world.get<components::Position>(e).value : courier.home;
            const core::Scalar seconds = data.economy().courier_respawn_seconds;
            bool denied = false;
            const Entity killer = credited_killer(world, e, &denied);
            take_off_map(world, e);
            world.get<components::Health>(e).current = 0.0;
            courier.dead = 1;
            courier.state = components::Courier::kIdle;
            courier.hero = Entity{};
            for (std::uint32_t& item : courier.collect) item = 0;
            courier.ticks_left = seconds_to_ticks(seconds, tick_duration_seconds);
            if (events != nullptr) {
                events->emit(SimEvent{SimEvent::Type::CourierDied, 0, killer, e, Entity{}, where, seconds, 0.0});
            }
            if (courier.ticks_left == 0) {  // a zero respawn time: back at once
                courier.dead = 0;
                return_to_map(world, e, courier.home);
            }
        }
        world.get<components::Courier>(e) = courier;
    }
}

}  // namespace systems

}  // namespace thalassa::sim
