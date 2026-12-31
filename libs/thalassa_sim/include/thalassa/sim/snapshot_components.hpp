#pragma once

#include "thalassa/core/ecs/component_list.hpp"
#include "thalassa/sim/components.hpp"

// SnapshotComponents: every component type that is simulation state, in snapshot order. This one list drives
// save_world / load_world (replay.hpp), and through them world_checksum (desync detection, replay checkpoints), and
// the network delta (thalassa/net/snapshot_delta.hpp).
//
// Adding a component (CLAUDE.md checklist): append it at the END (the order is the snapshot layout), give it a
// static_assert on its size in components.hpp (raw bytes: no implicit padding), and bump kSnapshotVersion and
// kReplayVersion together (replay.hpp / replay_recording.hpp). Derived data (components::Stats, vision) is rebuilt
// after a load and is never listed here.

namespace thalassa::sim {

using SnapshotComponents = core::ecs::ComponentList<
    // Milestone 1-2
    components::Position, components::Velocity, components::Destination, components::Team, components::Owner,
    components::Health, components::CombatStats, components::Projectile,
    // v3 attack profiles
    components::AttackProfile, components::AttackState,
    // v4 navigation, v5 crowd, v6 attack orders, v7 obstacles, v8 kill credit, v9 base defenses
    components::Radius, components::Path, components::MoveProgress, components::Chase, components::Obstacle,
    components::LastAttacker, components::Defense,
    // v10 modifiers, v11 unit info, v12 abilities, v13 wallets, v14 experience
    components::Modifier, components::UnitInfo, components::Mana, components::Abilities, components::Wallet,
    components::Experience,
    // v19 attack-move, v20 items, v21 cast points and leaps, v23 cheats
    components::AttackMove, components::Inventory, components::Shop, components::Casting, components::Leap,
    components::Cheats,
    // v24 Dota map, v25 neutral creeps, v26 lane creep aggro and respawn, v27 lane waves
    components::Tree, components::Building, components::MatchResult, components::NeutralAI, components::NeutralCamp,
    components::LaneCreepAI, components::HeroRespawn, components::AutoAttackSuppressed, components::LaneSpawner,
    components::LaneWalk,
    // v32 couriers and the stash, v34 items on the ground and item orders
    components::Flying, components::Stash, components::Courier, components::GroundItem, components::ItemOrder,
    // v35 the Rts rule set (docs/rts.md)
    components::Phasing, components::PlayerResources, components::ResourceField, components::Harvest, components::Cargo,
    components::Production, components::Construction, components::BuildOrder,
    // v37 spellbooks (docs/arcanist_abilities.md)
    components::Spellbook,
    // v38 runes (docs/runes.md)
    components::Rune, components::RuneSpot>;

}  // namespace thalassa::sim
