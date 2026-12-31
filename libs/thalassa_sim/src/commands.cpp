#include "thalassa/sim/commands.hpp"

#include <utility>

#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/courier.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/item_orders.hpp"
#include "thalassa/sim/rts/rts.hpp"
#include "thalassa/sim/rules/rules.hpp"
#include "thalassa/sim/respawn.hpp"
#include "thalassa/sim/runes.hpp"
#include "thalassa/sim/spellbook.hpp"
#include "thalassa/sim/systems/combat.hpp"
#include "thalassa/sim/systems/lane_creeps.hpp"
#include "thalassa/sim/systems/lane_waves.hpp"
#include "thalassa/sim/systems/neutrals.hpp"
#include "thalassa/sim/trees.hpp"

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/modifiers.hpp"
#include "thalassa/sim/vision.hpp"
#include "thalassa/sim/systems/movement.hpp"

namespace thalassa::sim {

using core::ecs::Entity;
using core::ecs::World;

namespace {

// Dota's auto-attack after a move order (components::AutoAttackSuppressed): only heroes stop picking targets after a
// plain move; any attack order, attack-move or cast turns it back on.
void set_auto_attack(World& world, Entity e, bool on) {
    if (on) {
        if (world.has<components::AutoAttackSuppressed>(e)) world.remove<components::AutoAttackSuppressed>(e);
        return;
    }
    if (world.has<components::UnitInfo>(e) &&
        world.get<components::UnitInfo>(e).kind == static_cast<std::uint32_t>(components::UnitKind::Hero)) {
        world.emplace<components::AutoAttackSuppressed>(e, components::AutoAttackSuppressed{});
    }
}

void add_attack_profile(World& world, Entity e, std::int32_t kind, core::Scalar windup_seconds,
                        core::Scalar backswing_seconds, core::Scalar projectile_speed) {
    components::AttackProfile profile;
    profile.kind = kind;
    profile.windup_seconds = windup_seconds;
    profile.backswing_seconds = backswing_seconds;
    profile.projectile_speed = projectile_speed;
    world.emplace<components::AttackProfile>(e, profile);
    world.emplace<components::AttackState>(e, components::AttackState{});
}

// The explicit stats of a command (no UnitDef): who owns the entity, its health and its attack.
void add_stats(World& world, Entity e, const Command& cmd, bool attacks) {
    world.emplace<components::Owner>(e, components::Owner{cmd.owner});
    world.emplace<components::Team>(e, components::Team{cmd.team});
    world.emplace<components::Health>(e, components::Health{cmd.max_health, cmd.max_health});
    if (!attacks) return;
    world.emplace<components::CombatStats>(
        e, components::CombatStats{cmd.attack_damage, cmd.attack_range, cmd.attack_cooldown_seconds, 0.0});
    if (cmd.attack_kind != Command::kNoProfile) {
        add_attack_profile(world, e, cmd.attack_kind, cmd.attack_windup_seconds, 0.0, cmd.projectile_speed);
    }
}

// Creates the entity for a SpawnObstacle / accepted PlaceBuilding: footprint, and (max_health > 0)
// Owner/Team/Health, and (attack stats) the combat components of a tower.
Entity create_obstacle(World& world, const Command& cmd) {
    const Entity e = world.create_entity();
    world.emplace<components::Position>(e, components::Position{cmd.position});
    components::Obstacle footprint = components::make_footprint(cmd.radius, cmd.half_y);
    footprint.kind = cmd.unit_type;
    world.emplace<components::Obstacle>(e, footprint);
    if (cmd.max_health > 0.0) add_stats(world, e, cmd, cmd.attack_range > 0.0 && cmd.attack_damage > 0.0);
    return e;
}

Entity create_unit_from_def(World& world, const UnitDef& def, const Command& cmd, const GameData* data);

// A player's first hero opens their wallet (start gold) with its stash, and brings their courier (courier.hpp) at the
// hero's spawn point, if the rules give couriers.
void open_player(World& world, const Command& hero_cmd, const GameData& data) {
    if (find_wallet(world, hero_cmd.owner).is_valid()) return;  // not the first hero
    const Entity wallet = ensure_wallet(world, hero_cmd.owner, hero_cmd.team, data.economy().start_gold);
    world.emplace<components::Stash>(wallet, components::Stash{});
    const UnitDef* courier = data.economy().courier_unit != 0 ? data.unit(data.economy().courier_unit) : nullptr;
    if (courier != nullptr) {
        Command spawn = hero_cmd;
        spawn.unit_type = courier->id;
        (void)create_unit_from_def(world, *courier, spawn, &data);
    }
}

Entity create_unit_from_def(World& world, const UnitDef& def, const Command& cmd, const GameData* data) {
    const Entity e = world.create_entity();
    world.emplace<components::Position>(e, components::Position{cmd.position});
    world.emplace<components::Owner>(e, components::Owner{cmd.owner});
    world.emplace<components::Team>(e, components::Team{cmd.team});
    world.emplace<components::Health>(e, components::Health{def.max_health, def.max_health});
    // A unit without attack damage (the ancient) has no attack at all.
    const bool attacks = def.attack_damage > 0.0;
    if (attacks) {
        world.emplace<components::CombatStats>(
            e, components::CombatStats{def.attack_damage, def.attack_range, def.attack_cooldown_seconds, 0.0});
    }
    if (def.armor != 0.0 || def.magic_resist != 0.0) {
        world.emplace<components::Defense>(e, components::Defense{def.armor, def.magic_resist});
    }
    if (def.radius > 0.0) world.emplace<components::Radius>(e, components::Radius{def.radius});
    if (def.footprint_half_x > 0.0) {
        // A building (buildings.hpp): its footprint blocks paths; GameData guarantees it cannot move.
        world.emplace<components::Obstacle>(e, components::make_footprint(def.footprint_half_x, def.footprint_half_y));
        components::Building building;
        building.flags = def.flags;
        world.emplace<components::Building>(e, building);
    }
    if (attacks && def.attack_kind != kNoAttackProfile) {
        add_attack_profile(world, e, def.attack_kind, def.attack_windup_seconds, def.attack_backswing_seconds,
                           def.projectile_speed);
    }
    world.emplace<components::UnitInfo>(e, components::UnitInfo{def.id, def.kind});
    if (def.max_mana > 0.0) {
        world.emplace<components::Mana>(e, components::Mana{def.max_mana, def.max_mana, def.mana_regen_per_second});
    }
    components::Abilities slots;
    bool any = false;
    for (std::uint32_t i = 0; i < components::kMaxAbilitySlots; ++i) {
        slots.id[i] = def.abilities[i];
        // Only heroes (who have Experience) must learn their abilities; everything else has them at level 1.
        slots.level[i] = (def.abilities[i] != 0 && def.kind != static_cast<std::uint32_t>(components::UnitKind::Hero)) ? 1u : 0u;
        any = any || def.abilities[i] != 0;
    }
    if (any) world.emplace<components::Abilities>(e, slots);
    if (any && has_spellbook(def)) world.emplace<components::Spellbook>(e, components::Spellbook{});
    if (def.kind == static_cast<std::uint32_t>(components::UnitKind::NeutralCreep)) {
        components::NeutralAI ai;  // systems/neutrals.hpp: home is where it spawned
        ai.home = cmd.position;
        ai.seen_health = def.max_health;
        world.emplace<components::NeutralAI>(e, ai);
    }
    if (def.kind == static_cast<std::uint32_t>(components::UnitKind::LaneCreep)) {
        world.emplace<components::LaneCreepAI>(e, components::LaneCreepAI{});  // systems/lane_creeps.hpp
    }
    if (def.kind == static_cast<std::uint32_t>(components::UnitKind::Hero)) {
        world.emplace<components::Experience>(e, components::Experience{});
        world.emplace<components::Inventory>(e, components::Inventory{});
        components::HeroRespawn respawn;  // respawn.hpp: it comes back where it was spawned
        respawn.home = cmd.position;
        world.emplace<components::HeroRespawn>(e, respawn);
    }
    if (def.kind == static_cast<std::uint32_t>(components::UnitKind::Courier)) {
        components::Courier courier;  // courier.hpp: its home is where it was spawned (the fountain: the stash)
        courier.home = cmd.position;
        world.emplace<components::Courier>(e, courier);
    }
    if ((def.flags & kUnitFlagFlying) != 0) world.emplace<components::Flying>(e, components::Flying{});
    if (def.kind == static_cast<std::uint32_t>(components::UnitKind::Hero) && cmd.owner.is_valid() && data != nullptr) {
        open_player(world, cmd, *data);
    }
    if (data != nullptr && data->rule_set() == RuleSet::Rts) rts::on_unit_created(world, *data, e, def, cmd);
    return e;
}

template <typename Component>
void remove_if_present(World& world, Entity e) {
    if (world.has<Component>(e)) world.remove<Component>(e);
}

// Applies commands one at a time. A command that names something dead, unknown or malformed changes nothing: with real
// (delayed) player input that is an expected case, not an error.
class CommandApplier {
public:
    CommandApplier(World& world, const CommandContext& context) : world_(world), context_(context) {}

    void apply(const Command& cmd);
    [[nodiscard]] std::vector<Entity> take_spawned() { return std::move(spawned_); }

private:
    // The commands that mean nothing without game data.
    void apply_with_data(const GameData& data, const Command& cmd);

    void spawn_unit(const Command& cmd);
    void place_building(const Command& cmd);
    void spawn_shop(const Command& cmd);
    void set_cheats(const Command& cmd);
    void move_to(const Command& cmd);
    void attack_target(const Command& cmd);

    [[nodiscard]] core::Scalar order_speed(const Command& cmd) const;
    void end_other_orders(Entity e);

    World& world_;
    const CommandContext& context_;
    std::vector<Entity> spawned_;
};

// Units made from a UnitDef move at the def's speed: the speed in an order is only a fallback for legacy units, so a
// client cannot speed-hack by sending a big number.
core::Scalar CommandApplier::order_speed(const Command& cmd) const {
    if (context_.data != nullptr && world_.has<components::UnitInfo>(cmd.entity)) {
        const UnitDef* def = context_.data->unit(world_.get<components::UnitInfo>(cmd.entity).def_id);
        if (def != nullptr) return def->move_speed;
    }
    return cmd.speed;
}

// A move or attack order replaces a cast point, the backswing (Dota), a walk to drop / give / pick up an item and a
// worker's harvest / build order.
void CommandApplier::end_other_orders(Entity e) {
    (void)interrupt_cast(world_, context_.events, e);
    systems::end_attack_backswing(world_, e);
    cancel_item_order(world_, e);
    rts::cancel_orders(world_, e);
}

void CommandApplier::spawn_unit(const Command& cmd) {
    // A unit_type that names a GameData definition spawns from it (the explicit stat fields are ignored);
    // unit_type 0 / unknown keeps the explicit-stats behavior (tests, legacy server templates).
    const UnitDef* def =
        cmd.unit_type != 0 && context_.data != nullptr ? context_.data->unit(cmd.unit_type) : nullptr;
    if (def != nullptr) {
        spawned_.push_back(create_unit_from_def(world_, *def, cmd, context_.data));
        return;
    }
    const Entity e = world_.create_entity();
    world_.emplace<components::Position>(e, components::Position{cmd.position});
    add_stats(world_, e, cmd, true);
    if (cmd.radius > 0.0) world_.emplace<components::Radius>(e, components::Radius{cmd.radius});
    spawned_.push_back(e);
}

void CommandApplier::place_building(const Command& cmd) {
    const components::Obstacle footprint = components::make_footprint(cmd.radius, cmd.half_y);
    const PlacementResult verdict = check_placement(world_, context_.map, cmd.position, footprint, context_.rules);
    if (verdict != PlacementResult::Ok) {
        emit(context_.events, SimEvent::Type::BuildingRejected, Entity{}, Entity{}, cmd.position,
             static_cast<core::Scalar>(verdict));
        return;
    }
    const Entity e = create_obstacle(world_, cmd);
    spawned_.push_back(e);
    emit(context_.events, SimEvent::Type::BuildingPlaced, Entity{}, e, cmd.position,
         static_cast<core::Scalar>(cmd.unit_type));
}

void CommandApplier::spawn_shop(const Command& cmd) {
    if (!(cmd.radius > 0.0) || cmd.unit_type == 0 || (cmd.unit_type & ~kShopAll) != 0 || cmd.team < -1) return;
    const Entity e = world_.create_entity();
    world_.emplace<components::Position>(e, components::Position{cmd.position});
    world_.emplace<components::Shop>(e, components::Shop{cmd.radius, cmd.team, cmd.unit_type});
    spawned_.push_back(e);
}

// Unknown bits are dropped; 0 removes the component (a unit without cheats has none).
void CommandApplier::set_cheats(const Command& cmd) {
    if (!world_.is_alive(cmd.entity)) return;
    const std::uint32_t flags = cmd.unit_type & components::kCheatAll;
    if (flags == 0) {
        remove_if_present<components::Cheats>(world_, cmd.entity);
    } else if (world_.has<components::Cheats>(cmd.entity)) {
        world_.get<components::Cheats>(cmd.entity).flags = flags;
    } else {
        components::Cheats cheats;
        cheats.flags = flags;
        world_.emplace<components::Cheats>(cmd.entity, cheats);
    }
}

void CommandApplier::move_to(const Command& cmd) {
    // Obstacles (buildings, trees) never move, nor does a dead hero (off the map: no Position).
    if (!world_.is_alive(cmd.entity) || cmd.unit_type > Command::kAttackMove ||
        world_.has<components::Obstacle>(cmd.entity) || !world_.has<components::Position>(cmd.entity)) {
        return;
    }
    end_other_orders(cmd.entity);
    remove_if_present<components::Chase>(world_, cmd.entity);
    cancel_courier_order(world_, cmd.entity);  // a courier's delivery ends
    // Arrival radius 0: a move order ends exactly on the ordered point (the last step lands on it), like a route on the
    // nav map; a goal that cannot be reached (occupied) ends through crowd stall detection.
    const core::Scalar speed = order_speed(cmd);
    world_.emplace<components::Destination>(cmd.entity, components::Destination{cmd.position, speed, 0.0});
    const bool attack_move = cmd.unit_type == Command::kAttackMove;
    if (attack_move) {
        // The walk is the order's first leg; attack_move_system stops it to fight (AttackMove).
        components::AttackMove order;
        order.goal = cmd.position;
        order.speed = speed;
        world_.emplace<components::AttackMove>(cmd.entity, order);
    } else {
        remove_if_present<components::AttackMove>(world_, cmd.entity);
    }
    set_auto_attack(world_, cmd.entity, attack_move);  // a hero after a plain move: no attacks of its own
}

void CommandApplier::attack_target(const Command& cmd) {
    // Ignored unless both are alive, the attacker can fight and walk (not a building), it is not itself, the target has
    // health and is not invulnerable (a protected tower), and the attacker's team sees it (fog of war).
    if (!world_.is_alive(cmd.entity) || !world_.is_alive(cmd.target) || cmd.entity == cmd.target ||
        !world_.has<components::CombatStats>(cmd.entity) || !world_.has<components::Position>(cmd.entity) ||
        world_.has<components::Obstacle>(cmd.entity) || !world_.has<components::Position>(cmd.target) ||
        !world_.has<components::Health>(cmd.target) || is_invulnerable(world_, cmd.target) ||
        !can_see(world_, context_.vision, cmd.entity, cmd.target)) {
        return;
    }
    end_other_orders(cmd.entity);
    systems::stop_walking(world_, cmd.entity);  // fights standing where it is (chase_system walks if needed)
    remove_if_present<components::AttackMove>(world_, cmd.entity);
    components::Chase chase;
    chase.target = cmd.target;
    chase.speed = order_speed(cmd);
    chase.last_seen = world_.get<components::Position>(cmd.target).value;
    world_.emplace<components::Chase>(cmd.entity, chase);
    set_auto_attack(world_, cmd.entity, true);
    // An attack order on an enemy hero draws lane creep aggro at once, one on an ally drops it.
    if (context_.data != nullptr) {
        systems::draw_lane_creep_aggro(world_, *context_.data, context_.vision, cmd.entity, cmd.target,
                                       context_.tick_duration_seconds);
    }
}

void CommandApplier::apply(const Command& cmd) {
    // A command of another rule set changes nothing (the server refuses it from clients already).
    if (context_.data != nullptr && !rules::accepts(context_.data->rule_set(), cmd.type)) return;

    switch (cmd.type) {  // exhaustive: a new type does not compile until it is handled here
        case Command::Type::SpawnUnit: return spawn_unit(cmd);
        case Command::Type::MoveTo: return move_to(cmd);
        case Command::Type::AttackTarget: return attack_target(cmd);
        case Command::Type::PlaceBuilding: return place_building(cmd);
        case Command::Type::SpawnShop: return spawn_shop(cmd);
        case Command::Type::SetCheats: return set_cheats(cmd);
        case Command::Type::SpawnObstacle:
            if (cmd.radius > 0.0) spawned_.push_back(create_obstacle(world_, cmd));  // a footprint needs a size
            return;
        case Command::Type::RemoveObstacle:
            if (world_.is_alive(cmd.entity) && world_.has<components::Obstacle>(cmd.entity)) {
                world_.destroy_entity(cmd.entity);
            }
            return;
        case Command::Type::SpawnTree:
            // A footprint needs a size, and a tree is no wider than a small building.
            if (cmd.radius > 0.0 && cmd.radius <= 10.0) {
                spawned_.push_back(spawn_tree(world_, cmd.position, cmd.radius));
            }
            return;
        case Command::Type::ProtectBuilding:
            (void)protect_building(world_, cmd.entity, cmd.target, cmd.unit_type);
            return;
        case Command::Type::ApplyModifier: {
            const core::Scalar duration = cmd.speed > 0.0 && cmd.speed < 1.0e5 ? cmd.speed : 0.0;
            (void)apply_modifier(world_, context_.data != nullptr ? context_.data->modifiers() : builtin_catalog(),
                                 ModifierApplication{cmd.entity, cmd.target, cmd.unit_type, duration},
                                 context_.tick_duration_seconds);
            return;
        }
        case Command::Type::SpawnRuneSpot:
            if (cmd.unit_type != 0 && cmd.unit_type <= kRuneSpotKinds) {
                spawned_.push_back(spawn_rune_spot(world_, cmd.unit_type, cmd.position));
            }
            return;
        case Command::Type::SetRally:
            (void)rts::set_rally(world_, context_.events, cmd.entity, cmd.position, cmd.target);
            return;
        case Command::Type::SpawnResource: {
            const Entity e = rts::spawn_field(world_, cmd);
            if (e.is_valid()) spawned_.push_back(e);
            return;
        }
        case Command::Type::SpawnCamp:
        case Command::Type::AddLanePoint:
        case Command::Type::CastAbility:
        case Command::Type::LearnAbility:
        case Command::Type::SetLoadout:
        case Command::Type::GrantExperience:
        case Command::Type::BuyItem:
        case Command::Type::SellItem:
        case Command::Type::MoveItem:
        case Command::Type::UseItem:
        case Command::Type::DropItem:
        case Command::Type::GiveItem:
        case Command::Type::PickUpItem:
        case Command::Type::CourierOrder:
        case Command::Type::SpawnRune:
        case Command::Type::BuyBack:
        case Command::Type::Harvest:
        case Command::Type::Build:
        case Command::Type::Train:
        case Command::Type::CancelProduction:
            if (context_.data != nullptr) apply_with_data(*context_.data, cmd);
            return;
    }
}

void CommandApplier::apply_with_data(const GameData& data, const Command& cmd) {
    EventBuffer* const events = context_.events;
    const core::Scalar dt = context_.tick_duration_seconds;
    switch (cmd.type) {
        // Map content.
        case Command::Type::SpawnCamp:
            // A known camp type and a spawn area no bigger than a map's region.
            if (data.camp(cmd.unit_type) != nullptr && cmd.radius > 0.0 && cmd.radius <= 50.0) {
                spawned_.push_back(spawn_camp(world_, cmd.unit_type, cmd.position, cmd.radius, cmd.speed, dt));
            }
            return;
        case Command::Type::AddLanePoint:
            // A team's lane; the WaveDef is checked when the point makes a new lane.
            if (cmd.team >= 0) {
                (void)add_lane_point(world_, data, cmd.team, cmd.lane_point_lane(), cmd.lane_point_wave(),
                                     cmd.position);
            }
            return;
        case Command::Type::SpawnRune:
            if (data.rune(cmd.unit_type) != nullptr) {
                spawned_.push_back(spawn_rune(world_, events, cmd.unit_type, cmd.position));
            }
            return;

        // Abilities.
        case Command::Type::CastAbility:
            if (cast_ability(world_, data, dt, events, cmd.entity, cmd.unit_type, cmd.target, cmd.position,
                             context_.vision) == CastResult::Ok) {
                set_auto_attack(world_, cmd.entity, true);  // Dota: auto-attack after spells
                systems::end_attack_backswing(world_, cmd.entity);
            }
            return;
        case Command::Type::LearnAbility:
            (void)learn_ability(world_, data, events, cmd.entity, cmd.unit_type);
            return;
        case Command::Type::SetLoadout:
            (void)set_loadout(world_, data, events, cmd.entity, cmd.unit_type);
            return;
        case Command::Type::BuyBack:
            (void)buy_back(world_, data, dt, events, cmd.entity);
            return;
        case Command::Type::GrantExperience:
            if (world_.is_alive(cmd.entity) && cmd.unit_type <= 0x7FFFFFFFu) {
                (void)grant_xp(world_, data, cmd.entity, static_cast<std::int32_t>(cmd.unit_type), events);
            }
            return;

        // Items.
        case Command::Type::BuyItem:
            (void)buy_item(world_, data, dt, events, cmd.entity, cmd.unit_type);
            return;
        case Command::Type::SellItem:
            (void)sell_item(world_, data, events, cmd.entity, cmd.unit_type);
            return;
        case Command::Type::MoveItem:
            if (cmd.unit_type <= 0xFFFFu) {  // else malformed
                (void)move_item(world_, data, dt, events, cmd.entity, Command::moved_item_from(cmd.unit_type),
                                Command::moved_item_to(cmd.unit_type));
            }
            return;
        case Command::Type::UseItem:
            (void)use_item(world_, data, dt, events, cmd.entity, cmd.unit_type, cmd.target, cmd.position,
                           context_.vision);
            return;
        case Command::Type::DropItem:
            (void)order_drop_item(world_, data, events, cmd.entity, cmd.unit_type, cmd.position, order_speed(cmd));
            return;
        case Command::Type::GiveItem:
            (void)order_give_item(world_, data, events, cmd.entity, cmd.unit_type, cmd.target, order_speed(cmd));
            return;
        case Command::Type::PickUpItem:
            (void)order_pick_up_item(world_, data, events, cmd.entity, cmd.target, order_speed(cmd));
            return;
        case Command::Type::CourierOrder:
            (void)courier_order(world_, data, events, cmd.entity, cmd.unit_type);
            return;

        // The Rts rule set (rts/rts.hpp).
        case Command::Type::Harvest:
        case Command::Type::Build: {
            const bool worker_order = world_.is_alive(cmd.entity) && world_.has<components::Position>(cmd.entity);
            const rts::RtsResult result =
                cmd.type == Command::Type::Harvest
                    ? rts::order_harvest(world_, data, events, cmd.entity, cmd.target)
                    : rts::order_build(world_, data, context_, cmd.entity, cmd.unit_type, cmd.position);
            if (worker_order && result == rts::RtsResult::Ok) (void)interrupt_cast(world_, events, cmd.entity);
            return;
        }
        case Command::Type::Train:
            (void)rts::train(world_, data, events, cmd.entity, cmd.unit_type);
            return;
        case Command::Type::CancelProduction:
            (void)rts::cancel_production(world_, data, events, cmd.entity, cmd.unit_type);
            return;
        default: return;  // handled by apply()
    }
}

}  // namespace

std::vector<Entity> apply_commands(World& world, const std::vector<Command>& commands, const CommandContext* context) {
    const CommandContext no_context;
    CommandApplier applier(world, context != nullptr ? *context : no_context);
    for (const Command& cmd : commands) applier.apply(cmd);
    return applier.take_spawned();
}

}  // namespace thalassa::sim
