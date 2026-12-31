#pragma once

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "thalassa/core/ecs/entity.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/events.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/placement.hpp"

namespace thalassa::core::ecs {
class World;  // forward declaration: apply_commands only needs a reference/pointer here
}  // namespace thalassa::core::ecs

namespace thalassa::sim {
class Vision;  // vision.hpp
}  // namespace thalassa::sim

// The Milestone 2 "command buffer pattern (input -> commands)" deliverable:
// gameplay-affecting input is expressed as a Command, never applied to the
// World directly by caller code. This is what makes "full replay of a
// fight from recorded commands" possible (see CommandLog below and
// tests/thalassa_sim/command_tests.cpp) — a match is fully reconstructible
// from (rng seed, tick_duration_seconds, the sequence of Commands and
// which tick each was applied on), nothing else, which is also exactly
// the shape Milestone 3's networking needs: a client's input becomes a
// Command, the server decides which tick it's authoritative for, and
// applying the same CommandLog to a fresh SimWorld reproduces the match.
//
// Command is a flat, trivially-copyable struct with a type tag rather
// than a tagged union/std::variant of distinct per-command-type structs.
// That trades a few always-present-but-sometimes-unused fields for: (a)
// staying trivially copyable, matching every other wire-shaped type in
// this project (see components.hpp), which keeps the door open to
// reusing ByteWriter::write_pod_array for a future networked command
// stream without bespoke variant serialization, and (b) a simpler,
// single concrete type at every call site (no std::visit boilerplate) for
// a command set that's still small. Revisit as a tagged union if the
// command set grows large enough that the wasted fields become a real
// size/clarity problem.

namespace thalassa::sim {

struct Command {
    enum class Type : std::uint8_t {
        SpawnUnit,
        MoveTo,
        AttackTarget,  // go after `target` until it is in attack range, then fight it (see systems/chase.hpp)
        SpawnObstacle,   // a building / tower / tree footprint appears (see components::Obstacle)
        RemoveObstacle,  // `entity` (an obstacle) is destroyed and its space reopens
        PlaceBuilding,   // like SpawnObstacle, but only if check_placement() allows it (see placement.hpp);
                         // otherwise nothing is created and a BuildingRejected event is emitted
        ApplyModifier,   // `entity` gets modifier `unit_type` (a ModifierDef id) from `target` (the source, optional)
                         // for `speed` seconds (0 = the modifier's default length). Server-issued only.
        CastAbility,     // `entity` casts ability slot `unit_type` (0..3) aimed at `target` and/or `position`;
                         // the simulation checks legality when it runs (see abilities.hpp)
        LearnAbility,    // `entity` (a hero) spends a skill point on ability slot `unit_type` (0..3)
        // Items (items.hpp; the simulation decides legality when they run):
        SpawnShop,  // a shop at `position`: kShop* bits in `unit_type`, range `radius`, `team` (-1 = every team).
                    // Map setup, server-issued only.
        BuyItem,    // `entity` (a hero) buys item `unit_type` (an ItemDef id): at a shop in range, else into the stash
        SellItem,   // `entity` sells the item in slot `unit_type`: 0..8 its own (at a shop in range), 9..14 the stash
        MoveItem,   // `entity` swaps item slots: `unit_type` = from | to << 8 (see move_item / moved_item_*)
        UseItem,    // `entity` uses the item in slot `unit_type` (0..5) aimed at `target` and/or `position`
        GrantExperience,  // `entity` (a hero) gains `unit_type` XP (levels, skill points). Server-issued only:
                          // scenarios, tests, admin tools
        SetCheats,        // `entity`'s cheats become `unit_type` (components::kCheat* bits; 0 = none). Server-issued
                          // only: sandbox, tests, admin tools
        // Map setup (docs/dota_map.md). Server-issued only.
        SpawnTree,        // a tree (components::Tree) at `position` with footprint radius `radius` (trees.hpp)
        ProtectBuilding,  // `entity` (a map building) is invulnerable while `target` stands: adds `target` to its
                          // protectors; `unit_type` = Building::kWhileAnyAlive / kWhileAllAlive for all of them
                          // (buildings.hpp)
        SpawnCamp,        // a neutral camp (components::NeutralCamp) at `position`: CampDef `unit_type`, spawn area
                          // `radius`, first spawn after `speed` seconds (negative: on the rules' schedule, Dota 1:00
                          // and every minute; systems/neutrals.hpp)
        AddLanePoint,     // `position` becomes the next waypoint of team `team`'s lane number lane_point_lane(); the
                          // first point makes the lane (components::LaneSpawner) with WaveDef lane_point_wave(), where
                          // its waves spawn (systems/lane_waves.hpp). Both are packed in `unit_type`.
        CourierOrder,     // `entity` (a courier) gets order `unit_type`: kCourierDeliver / kCourierReturn (courier.hpp)
        // Item orders (item_orders.hpp): `entity` (a hero) walks within reach, then acts.
        DropItem,         // drop the item in slot `unit_type` (0..8) at `position`
        GiveItem,         // give the item in slot `unit_type` (0..8) to `target` (a unit of the same owner holding items)
        PickUpItem,       // pick up the item on the ground, or take the rune, `target`
        // The Rts rule set (rts/rts.hpp, docs/rts.md; the simulation decides legality when they run).
        Harvest,           // `entity` (a worker) gathers from the resource field `target` and carries the loads to its
                           // player's nearest drop-off; `target` an own drop-off: deliver the load it carries
        Train,             // `entity` (a building) queues UnitDef `unit_type` (paid now)
        Build,             // `entity` (a worker) builds UnitDef `unit_type` (a building) centered at `position`
        CancelProduction,  // `entity` (a building): cancels queue slot `unit_type` (refunded), or with
                           // kCancelConstruction the building itself while it is under construction
        SetRally,          // `entity` (a producing building): its new units walk to `position`, or harvest `target`
                           // (a resource field)
        SpawnResource,     // a resource field at `position`, footprint like SpawnObstacle (`radius`, `half_y`), kind and
                           // amount packed in `unit_type` (resource_kind() / resource_amount()). Map setup,
                           // server-issued only.
        // Spellbooks (spellbook.hpp, docs/arcanist_abilities.md; the Moba rule set).
        SetLoadout,        // `entity` (a spellbook hero) puts the book spells packed in `unit_type` (pack_loadout: a
                           // book index per slot) into its four slots: now in its base or while dead, else queued
        // Runes (runes.hpp, docs/runes.md). Server-issued only; a hero takes one with PickUpItem.
        SpawnRuneSpot,     // a rune spot of kind `unit_type` (kRuneSpot*) at `position`. Map setup
        SpawnRune,         // the rune `unit_type` (a RuneDef id) at `position` now: scenarios, tests
        BuyBack,           // `entity` (a dead hero) pays its buyback cost and comes back now (respawn.hpp)
    };

    // MoveTo modes (in `unit_type`).
    static constexpr std::uint32_t kMove = 0;
    static constexpr std::uint32_t kAttackMove = 1;

    Type type = Type::MoveTo;

    // MoveTo: which entity to move. Ignored for SpawnUnit — the caller
    // can't know a not-yet-created entity's id in advance; apply_commands()
    // returns created entities instead (see below).
    core::ecs::Entity entity{};

    // AttackTarget: the enemy to pursue (the attacker is `entity`, `speed` its pursuit speed).
    core::ecs::Entity target{};

    // SpawnUnit: initial position. MoveTo: destination.
    // MoveTo also uses `unit_type` (below) as the move mode: kMove (default: walk past enemies) or kAttackMove
    // (stop to fight the enemies met on the way, then walk on; components::AttackMove); any other value refuses it.
    core::math::Vec3 position{0.0, 0.0, 0.0};

    // MoveTo: movement speed, units/second. Unused for SpawnUnit — units
    // always spawn stationary; a separate MoveTo command sets them moving,
    // exactly like a real move order issued after a unit already exists.
    core::Scalar speed = 5.0;

    // SpawnUnit only, below this line.
    core::PlayerId owner{};
    std::int32_t team = 0;
    core::Scalar max_health = 100.0;
    core::Scalar attack_damage = 10.0;
    core::Scalar attack_range = 15.0;
    core::Scalar attack_cooldown_seconds = 1.0;

    // SpawnUnit only: how the unit's basic attack is delivered.
    // kNoProfile (default) = legacy instant projectile (Milestone 2).
    // See components::AttackProfile.
    static constexpr std::int32_t kNoProfile = -1;
    std::int32_t attack_kind = kNoProfile;  // kNoProfile, AttackProfile::kMelee or ::kRanged
    core::Scalar attack_windup_seconds = 0.0;
    core::Scalar projectile_speed = 40.0;

    // SpawnUnit only: which server-defined unit template a CLIENT is asking for
    // (see GameServer's ClientSpawnPolicy). Clients are untrusted, so they never
    // choose stats: the server looks the template up and overwrites every stat
    // field above, then runs the command with the stamped values (unit_type is
    // kept for information; the simulation ignores it). 0 = not a template
    // request (server-issued spawns carry their stats directly).
    std::uint32_t unit_type = 0;

    // SpawnUnit only: the unit's ground radius in meters (0 = a point). Decides which
    // inflated nav map copy it is routed on; see components::Radius.
    core::Scalar radius = 0.0;

    // SpawnObstacle only: footprint. A circle of `radius` (the field above) when half_y == 0, otherwise an
    // axis-aligned box of half extents (radius, half_y). `unit_type` carries components::Obstacle::kind.
    // If max_health > 0 the obstacle also gets Health/Team/Owner from the unit fields above, so it can
    // be damaged and destroyed (a tree with 50 HP, a tower with 800); if attack_range and attack_damage
    // are both > 0 it also gets CombatStats (+ AttackProfile if attack_kind is set): a tower.
    core::Scalar half_y = 0.0;

    [[nodiscard]] static Command spawn_obstacle_circle(core::math::Vec3 center, core::Scalar radius_meters,
                                                        std::uint32_t kind = 0) {
        Command c;
        c.type = Type::SpawnObstacle;
        c.position = center;
        c.max_health = 0.0;  // indestructible unless with_health() says otherwise
        c.attack_damage = 0.0;  // and harmless unless with_attack() says otherwise
        c.attack_range = 0.0;
        c.radius = radius_meters;
        c.unit_type = kind;
        return c;
    }
    [[nodiscard]] static Command spawn_obstacle_box(core::math::Vec3 center, core::Scalar half_x_meters,
                                                     core::Scalar half_y_meters, std::uint32_t kind = 0) {
        Command c = spawn_obstacle_circle(center, half_x_meters, kind);
        c.half_y = half_y_meters;
        return c;
    }
    // A building the player asks to put down; same footprint/health/attack fields as SpawnObstacle, and
    // `owner`/`team` identify who builds it. The placement rules decide when the command executes.
    [[nodiscard]] static Command place_building_box(core::math::Vec3 center, core::Scalar half_x_meters,
                                                     core::Scalar half_y_meters, core::PlayerId builder,
                                                     std::int32_t team_id, std::uint32_t kind = 2) {
        Command c = spawn_obstacle_box(center, half_x_meters, half_y_meters, kind);
        c.type = Type::PlaceBuilding;
        c.owner = builder;
        c.team = team_id;
        return c;
    }
    [[nodiscard]] static Command place_building_circle(core::math::Vec3 center, core::Scalar radius_meters,
                                                        core::PlayerId builder, std::int32_t team_id,
                                                        std::uint32_t kind = 2) {
        Command c = spawn_obstacle_circle(center, radius_meters, kind);
        c.type = Type::PlaceBuilding;
        c.owner = builder;
        c.team = team_id;
        return c;
    }
    [[nodiscard]] static Command apply_modifier(core::ecs::Entity target_unit, std::uint32_t modifier_def,
                                                 core::ecs::Entity source_unit = {}, core::Scalar seconds = 0.0) {
        Command c;
        c.type = Type::ApplyModifier;
        c.entity = target_unit;
        c.target = source_unit;
        c.unit_type = modifier_def;
        c.speed = seconds;
        return c;
    }
    [[nodiscard]] static Command cast_ability(core::ecs::Entity caster, std::uint32_t slot,
                                               core::ecs::Entity target_unit = {},
                                               core::math::Vec3 aim_point = {0.0, 0.0, 0.0}) {
        Command c;
        c.type = Type::CastAbility;
        c.entity = caster;
        c.unit_type = slot;
        c.target = target_unit;
        c.position = aim_point;
        return c;
    }
    [[nodiscard]] static Command learn_ability(core::ecs::Entity hero, std::uint32_t slot) {
        Command c;
        c.type = Type::LearnAbility;
        c.entity = hero;
        c.unit_type = slot;
        return c;
    }
    // A shop selling the items whose ItemDef::shops share a bit with `kinds` to the heroes of `team_id` (-1 = every
    // team) within `radius_meters` of `center`.
    [[nodiscard]] static Command spawn_shop(core::math::Vec3 center, std::uint32_t kinds, core::Scalar radius_meters,
                                             std::int32_t team_id = -1) {
        Command c;
        c.type = Type::SpawnShop;
        c.position = center;
        c.unit_type = kinds;
        c.radius = radius_meters;
        c.team = team_id;
        return c;
    }
    [[nodiscard]] static Command buy_item(core::ecs::Entity hero, std::uint32_t item_id) {
        Command c;
        c.type = Type::BuyItem;
        c.entity = hero;
        c.unit_type = item_id;
        return c;
    }
    [[nodiscard]] static Command sell_item(core::ecs::Entity hero, std::uint32_t slot) {
        Command c;
        c.type = Type::SellItem;
        c.entity = hero;
        c.unit_type = slot;
        return c;
    }
    [[nodiscard]] static Command move_item(core::ecs::Entity hero, std::uint32_t from_slot, std::uint32_t to_slot) {
        Command c;
        c.type = Type::MoveItem;
        c.entity = hero;
        c.unit_type = (from_slot & 0xFFu) | ((to_slot & 0xFFu) << 8);
        return c;
    }
    // The two slots of a MoveItem (anything above the low 16 bits of unit_type makes the command invalid).
    [[nodiscard]] static constexpr std::uint32_t moved_item_from(std::uint32_t unit_type) { return unit_type & 0xFFu; }
    [[nodiscard]] static constexpr std::uint32_t moved_item_to(std::uint32_t unit_type) { return (unit_type >> 8) & 0xFFu; }
    [[nodiscard]] static Command use_item(core::ecs::Entity hero, std::uint32_t slot,
                                           core::ecs::Entity target_unit = {},
                                           core::math::Vec3 aim_point = {0.0, 0.0, 0.0}) {
        Command c;
        c.type = Type::UseItem;
        c.entity = hero;
        c.unit_type = slot;
        c.target = target_unit;
        c.position = aim_point;
        return c;
    }
    [[nodiscard]] static Command grant_experience(core::ecs::Entity hero, std::uint32_t amount) {
        Command c;
        c.type = Type::GrantExperience;
        c.entity = hero;
        c.unit_type = amount;
        return c;
    }
    [[nodiscard]] static Command set_cheats(core::ecs::Entity unit, std::uint32_t cheat_flags) {
        Command c;
        c.type = Type::SetCheats;
        c.entity = unit;
        c.unit_type = cheat_flags;
        return c;
    }
    [[nodiscard]] static Command spawn_tree(core::math::Vec3 center, core::Scalar radius_meters) {
        Command c;
        c.type = Type::SpawnTree;
        c.position = center;
        c.radius = radius_meters;
        return c;
    }
    // `rule`: components::Building::kWhileAnyAlive (0) or kWhileAllAlive (1).
    [[nodiscard]] static Command protect_building(core::ecs::Entity building, core::ecs::Entity protector,
                                                   std::uint32_t rule = 0) {
        Command c;
        c.type = Type::ProtectBuilding;
        c.entity = building;
        c.target = protector;
        c.unit_type = rule;
        return c;
    }
    // A neutral camp (map setup, server-issued only). `first_spawn_seconds` < 0: spawn on the schedule of
    // EconomyRules (neutral_first_spawn_seconds of match time, then every neutral_respawn_seconds); >= 0: first spawn
    // that long after the command (0 = at once), then every neutral_respawn_seconds.
    [[nodiscard]] static Command spawn_camp(std::uint32_t camp_def, core::math::Vec3 center, core::Scalar radius_meters,
                                            core::Scalar first_spawn_seconds = -1.0) {
        Command c;
        c.type = Type::SpawnCamp;
        c.unit_type = camp_def;
        c.position = center;
        c.radius = radius_meters;
        c.speed = first_spawn_seconds;
        return c;
    }
    // A lane's next waypoint (map setup, server-issued only): send the points of a lane in order, from the spawn point
    // in the team's base to the enemy's. `wave` (a WaveDef id, below kMaxLaneWave) counts for the first point only.
    static constexpr std::uint32_t kMaxLaneWave = 1u << 24;
    static constexpr std::uint32_t kMaxLaneNumber = 255;
    [[nodiscard]] static Command add_lane_point(std::int32_t team, std::uint32_t lane, std::uint32_t wave,
                                                core::math::Vec3 point) {
        Command c;
        c.type = Type::AddLanePoint;
        c.team = team;
        c.unit_type = (wave & (kMaxLaneWave - 1)) | (lane << 24);
        c.position = point;
        return c;
    }
    [[nodiscard]] std::uint32_t lane_point_wave() const noexcept { return unit_type & (kMaxLaneWave - 1); }
    [[nodiscard]] std::uint32_t lane_point_lane() const noexcept { return unit_type >> 24; }
    // A courier order (courier.hpp): kCourierDeliver (stash -> hero) or kCourierReturn (fly home).
    [[nodiscard]] static Command drop_item(core::ecs::Entity hero, std::uint32_t slot, core::math::Vec3 where) {
        Command c;
        c.type = Type::DropItem;
        c.entity = hero;
        c.unit_type = slot;
        c.position = where;
        return c;
    }
    [[nodiscard]] static Command give_item(core::ecs::Entity hero, std::uint32_t slot, core::ecs::Entity receiver) {
        Command c;
        c.type = Type::GiveItem;
        c.entity = hero;
        c.unit_type = slot;
        c.target = receiver;
        return c;
    }
    [[nodiscard]] static Command pick_up_item(core::ecs::Entity hero, core::ecs::Entity item_on_ground) {
        Command c;
        c.type = Type::PickUpItem;
        c.entity = hero;
        c.target = item_on_ground;
        return c;
    }
    // --- Rts commands (rts/rts.hpp) ---
    // CancelProduction's `unit_type` that cancels the building under construction (not a queue slot).
    static constexpr std::uint32_t kCancelConstruction = 0xFFu;
    static constexpr std::uint32_t kMaxResourceAmount = 1u << 24;
    [[nodiscard]] static Command harvest(core::ecs::Entity worker, core::ecs::Entity field_or_drop_off) {
        Command c;
        c.type = Type::Harvest;
        c.entity = worker;
        c.target = field_or_drop_off;
        return c;
    }
    [[nodiscard]] static Command train(core::ecs::Entity building, std::uint32_t unit_def) {
        Command c;
        c.type = Type::Train;
        c.entity = building;
        c.unit_type = unit_def;
        return c;
    }
    [[nodiscard]] static Command build(core::ecs::Entity worker, std::uint32_t building_def, core::math::Vec3 site) {
        Command c;
        c.type = Type::Build;
        c.entity = worker;
        c.unit_type = building_def;
        c.position = site;
        return c;
    }
    [[nodiscard]] static Command cancel_production(core::ecs::Entity building, std::uint32_t slot) {
        Command c;
        c.type = Type::CancelProduction;
        c.entity = building;
        c.unit_type = slot;
        return c;
    }
    [[nodiscard]] static Command set_rally(core::ecs::Entity building, core::math::Vec3 point,
                                           core::ecs::Entity field = {}) {
        Command c;
        c.type = Type::SetRally;
        c.entity = building;
        c.position = point;
        c.target = field;
        return c;
    }
    // A box footprint of half extents (half_x, half_y), or a circle of radius half_x when half_y is 0.
    [[nodiscard]] static Command spawn_resource(core::math::Vec3 center, core::Scalar half_x, core::Scalar half_y,
                                                std::uint32_t kind, std::uint32_t amount) {
        Command c;
        c.type = Type::SpawnResource;
        c.position = center;
        c.radius = half_x;
        c.half_y = half_y;
        c.unit_type = (amount & (kMaxResourceAmount - 1)) | (kind << 24);
        return c;
    }
    [[nodiscard]] std::uint32_t resource_amount() const noexcept { return unit_type & (kMaxResourceAmount - 1); }
    [[nodiscard]] std::uint32_t resource_kind() const noexcept { return unit_type >> 24; }

    [[nodiscard]] static Command courier_order(core::ecs::Entity courier, std::uint32_t order) {
        Command c;
        c.type = Type::CourierOrder;
        c.entity = courier;
        c.unit_type = order;
        return c;
    }
    // `packed_loadout`: pack_loadout(...) (spellbook.hpp), the book index of the spell for each slot.
    [[nodiscard]] static Command set_loadout(core::ecs::Entity hero, std::uint32_t packed_loadout) {
        Command c;
        c.type = Type::SetLoadout;
        c.entity = hero;
        c.unit_type = packed_loadout;
        return c;
    }
    [[nodiscard]] static Command spawn_rune_spot(std::uint32_t spot_kind, core::math::Vec3 where) {
        Command c;
        c.type = Type::SpawnRuneSpot;
        c.unit_type = spot_kind;
        c.position = where;
        return c;
    }
    [[nodiscard]] static Command spawn_rune(std::uint32_t rune_def, core::math::Vec3 where) {
        Command c;
        c.type = Type::SpawnRune;
        c.unit_type = rune_def;
        c.position = where;
        return c;
    }
    [[nodiscard]] static Command buy_back(core::ecs::Entity hero) {
        Command c;
        c.type = Type::BuyBack;
        c.entity = hero;
        return c;
    }
    [[nodiscard]] static Command remove_obstacle(core::ecs::Entity obstacle) {
        Command c;
        c.type = Type::RemoveObstacle;
        c.entity = obstacle;
        return c;
    }
    // Chainable: gives a spawned obstacle hit points (and a team), so it can be destroyed.
    [[nodiscard]] Command with_health(core::Scalar hit_points, core::PlayerId owner_player = core::PlayerId{},
                                       std::int32_t team_id = -1) const {
        Command c = *this;
        c.max_health = hit_points;
        c.owner = owner_player;
        c.team = team_id;
        return c;
    }

    // Chainable: makes a spawned obstacle (with health) a tower that attacks enemies in range. Combine with
    // as_ranged(windup, projectile_speed) / as_melee(windup) for the attack style (default: instant projectile).
    [[nodiscard]] Command with_attack(core::Scalar damage, core::Scalar range_meters, core::Scalar cooldown_seconds) const {
        Command c = *this;
        c.attack_damage = damage;
        c.attack_range = range_meters;
        c.attack_cooldown_seconds = cooldown_seconds;
        return c;
    }

    [[nodiscard]] Command with_radius(core::Scalar meters) const {
        Command c = *this;
        c.radius = meters;
        return c;
    }

    // A unit created from a GameData definition (stats, defenses, attack, radius all come from the UnitDef; only
    // position, owner and team are given here). Needs a CommandContext with game data; otherwise it is ignored.
    [[nodiscard]] static Command spawn_from_def(std::uint32_t unit_def_id, core::math::Vec3 spawn_position,
                                                 core::PlayerId owner_player, std::int32_t team_id) {
        Command c;
        c.type = Type::SpawnUnit;
        c.position = spawn_position;
        c.unit_type = unit_def_id;
        c.owner = owner_player;
        c.team = team_id;
        return c;
    }

    // A client's spawn REQUEST: only unit type and position matter; the server
    // fills in owner, team and all stats.
    [[nodiscard]] static Command request_spawn(std::uint32_t requested_unit_type, core::math::Vec3 spawn_position) {
        Command c;
        c.type = Type::SpawnUnit;
        c.position = spawn_position;
        c.unit_type = requested_unit_type;
        return c;
    }

    // A client's building REQUEST: only the building type (a server template id, 0 is never valid) and the
    // footprint center matter; the server fills in owner, team, footprint, health and attack stats.
    [[nodiscard]] static Command request_building(std::uint32_t requested_building_type, core::math::Vec3 center) {
        Command c;
        c.type = Type::PlaceBuilding;
        c.position = center;
        c.unit_type = requested_building_type;
        return c;
    }

    // Chainable: Command::spawn_unit(...).as_melee(0.3) / .as_ranged(0.25, 30.0)
    [[nodiscard]] Command as_melee(core::Scalar windup_seconds) const {
        Command c = *this;
        c.attack_kind = 0;  // AttackProfile::kMelee
        c.attack_windup_seconds = windup_seconds;
        return c;
    }
    [[nodiscard]] Command as_ranged(core::Scalar windup_seconds, core::Scalar projectile_speed_per_second) const {
        Command c = *this;
        c.attack_kind = 1;  // AttackProfile::kRanged
        c.attack_windup_seconds = windup_seconds;
        c.projectile_speed = projectile_speed_per_second;
        return c;
    }

    [[nodiscard]] static Command spawn_unit(core::math::Vec3 spawn_position, core::PlayerId owner_player,
                                             std::int32_t owner_team, core::Scalar max_health,
                                             core::Scalar attack_damage, core::Scalar attack_range,
                                             core::Scalar attack_cooldown_seconds) {
        Command c;
        c.type = Type::SpawnUnit;
        c.position = spawn_position;
        c.owner = owner_player;
        c.team = owner_team;
        c.max_health = max_health;
        c.attack_damage = attack_damage;
        c.attack_range = attack_range;
        c.attack_cooldown_seconds = attack_cooldown_seconds;
        return c;
    }

    // "Attack that one": `attacker` walks (routed on the nav map, re-routed as the target moves)
    // until the target is within its attack range, and prefers it over other enemies in range.
    // A later MoveTo cancels it; it cancels an attack-move.
    [[nodiscard]] static Command attack_target(core::ecs::Entity attacker, core::ecs::Entity victim,
                                                core::Scalar pursuit_speed) {
        Command c;
        c.type = Type::AttackTarget;
        c.entity = attacker;
        c.target = victim;
        c.speed = pursuit_speed;
        return c;
    }

    // Dota's move order: walk there, past enemies (no attacks until the order ends).
    [[nodiscard]] static Command move_to(core::ecs::Entity moving_entity, core::math::Vec3 destination,
                                          core::Scalar move_speed) {
        Command c;
        c.type = Type::MoveTo;
        c.entity = moving_entity;
        c.position = destination;
        c.speed = move_speed;
        c.unit_type = kMove;
        return c;
    }
    // Dota's attack-move (A + click): walk there, stop to fight the enemies that come within acquisition range,
    // then walk on (lane creeps, scripted fights, the player's attack-move key).
    [[nodiscard]] static Command attack_move_to(core::ecs::Entity moving_entity, core::math::Vec3 destination,
                                                 core::Scalar move_speed) {
        Command c = move_to(moving_entity, destination, move_speed);
        c.unit_type = kAttackMove;
        return c;
    }
};

// Applies `commands` to `world` in order. Returns the Entity created for
// each SpawnUnit command, in the same relative order those commands
// appeared in `commands` — non-SpawnUnit commands contribute nothing to
// the returned list (not even a placeholder), so callers that issued N
// spawn commands read the first N entries positionally against just their
// spawn commands, not against `commands` as a whole.
//
// `context` supplies what PlaceBuilding needs (terrain map, rules, event sink); without it a
// PlaceBuilding is checked against the world only (no map bounds / terrain). A PlaceBuilding that is
// accepted also contributes its new Entity to the returned list, like a spawn.
struct CommandContext {
    const nav::NavMap* map = nullptr;
    PlacementRules rules{};
    EventBuffer* events = nullptr;
    const GameData* data = nullptr;  // unit / modifier definitions (null = built-in modifiers, no spawning from defs)
    core::Scalar tick_duration_seconds = 1.0 / 60.0;  // for converting seconds to ticks (modifier durations)
    // Fog of war: AttackTarget and unit-target casts need a target the actor's team sees (null = all visible).
    const Vision* vision = nullptr;
};
[[nodiscard]] std::vector<core::ecs::Entity> apply_commands(core::ecs::World& world,
                                                              const std::vector<Command>& commands,
                                                              const CommandContext* context = nullptr);

// CommandLog: records which Commands were applied on which simulation
// tick, so a match can be reconstructed by replaying them against a fresh
// SimWorld started from the same seed — see the file-level comment above.
class CommandLog {
public:
    void add(std::uint64_t tick, Command command) { by_tick_[tick].push_back(command); }

    // Returns the commands recorded for `tick`, in add() call order for
    // that tick, or nullptr if none were recorded. Looking up one
    // specific, known tick key never depends on unordered_map's iteration
    // order — only the *returned vector's* order does, and that's
    // insertion order, controlled entirely by the caller. Same "index by
    // explicit key, never iterate the container" pattern as UniformGrid —
    // see determinism rule 3 in docs/floating_point_policy.md.
    [[nodiscard]] const std::vector<Command>* commands_at(std::uint64_t tick) const {
        const auto it = by_tick_.find(tick);
        return it == by_tick_.end() ? nullptr : &it->second;
    }

    // All ticks that have at least one command, ascending. This is the
    // ONLY sanctioned way to enumerate the log (used by replay
    // serialization): the unordered_map's own order is unspecified, so we
    // sort the keys, keeping file bytes identical across platforms.
    [[nodiscard]] std::vector<std::uint64_t> ticks() const {
        std::vector<std::uint64_t> out;
        out.reserve(by_tick_.size());
        for (const auto& kv : by_tick_) out.push_back(kv.first);
        std::sort(out.begin(), out.end());
        return out;
    }

    [[nodiscard]] bool empty() const noexcept { return by_tick_.empty(); }
    [[nodiscard]] std::size_t tick_count() const noexcept { return by_tick_.size(); }

private:
    std::unordered_map<std::uint64_t, std::vector<Command>> by_tick_;
};

}  // namespace thalassa::sim
