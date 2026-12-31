#pragma once

#include "thalassa/core/serialization/byte_stream.hpp"
#include "thalassa/sim/sim_world.hpp"

// World-state snapshotting for SimWorld, built on thalassa_core's
// ByteWriter/ByteReader and ComponentPool<T>::serialize/deserialize. This
// is the Milestone 1 "serialization of world state (for save/replay
// later)" deliverable: a snapshot captures everything needed to resume an
// identical simulation (entity allocator state, RNG state, tick counter,
// and every registered component pool), and reloading one and continuing
// to simulate produces bit-identical results to an uninterrupted run — see
// tests/thalassa_sim/replay_tests.cpp for that proof.
//
// This is deliberately NOT a full replay system yet (that needs the
// command-buffer pattern from Milestone 2: record *inputs*, not just
// periodic full-state snapshots, so a replay is "resimulate from initial
// state + recorded commands" rather than "store every tick's full
// state"). What's here is the save/load primitive that milestone will
// build on, plus it's independently useful right now as a save-game /
// server-resync mechanism.
//
// Component-type registration: World's serialization support
// (ensure_pool<T>()/find_pool<T>()) is generic over T, but something has
// to know the concrete, fixed list of component types this project
// actually uses. That is sim::SnapshotComponents
// (thalassa/sim/snapshot_components.hpp), not thalassa_core, because
// thalassa_core must stay gameplay-agnostic (see the module-boundary rule
// in the root CMakeLists.txt comments and docs/ecs_decision.md).
// save_world()/load_world() walk that list in order, so adding a
// serializable component means appending it there (and bumping the
// versions) — nothing here or in thalassa_core changes.

namespace thalassa::sim {

inline constexpr std::uint32_t kSnapshotMagic = 0x54484C41;  // "THLA" (Thalassa)
inline constexpr std::uint32_t kSnapshotVersion = 39;  // v2: Team/Owner/Health/CombatStats/Projectile; v3: AttackProfile/AttackState; v4: nav hash, Radius/Path; v5: MoveProgress; v6: Chase; v7: Obstacle; v8: LastAttacker (+ Projectile source/target); v9: Defense (+ Projectile damage type); v10: Modifier; v11: game data hash, UnitInfo; v12: Mana, Abilities; v13: Wallet; v14: Experience; v15: Abilities::level; v16: Wallet scoreboard counters; v17: Chase::last_seen (fog of war); v18: no arrival snap (moves with kReplayVersion; layout unchanged); v19: AttackMove (attack-move orders); v20: Inventory, Shop (items); v21: Casting, Leap (cast points, leaps); v22: leaps checked against walls along their path (moves with kReplayVersion; layout unchanged); v23: Cheats; v24: Tree, Building, MatchResult (Dota map: trees, towers, the ancient); v25: NeutralAI, NeutralCamp (neutral creeps); v26: LaneCreepAI (lane creep aggro), HeroRespawn (heroes respawn), AutoAttackSuppressed (no auto-attack after a move order); v27: LaneSpawner, LaneWalk (lane creep waves in the simulation); v28: Wallet kill streak / multi-kill (kill streaks); v29: AttackProfile::backswing_seconds, AttackState::kBackswing (Dota backswing); v30: ended walks stop at once (moves with kReplayVersion; layout unchanged); v31: homing projectiles that hit only their target (moves with kReplayVersion; layout unchanged); v32: Flying, Stash, Courier (couriers, the stash); v33: shop rules (moves with kReplayVersion; layout unchanged); v34: GroundItem, ItemOrder (items on the ground, item orders); v35: Phasing, PlayerResources, ResourceField, Harvest, Cargo, Production, Construction, BuildOrder (the Rts rule set); v36: trees and high ground block sight, nav map terrain levels (moves with kReplayVersion; layout unchanged); v37: Spellbook (spellbook heroes: the book's cooldowns, a pending loadout); v38: Rune, RuneSpot, Modifier::flags (docs/runes.md); v39: HeroRespawn::buyback_cooldown_ticks (docs/respawn.md)

// Serializes `world` into `writer`. See the file-level comment for scope.
void save_world(const SimWorld& world, core::serialization::ByteWriter& writer);

// Replaces the contents of `world` with what `reader` holds. `world`
// should be freshly constructed (any existing entities/components are
// discarded — see World::load_entity_allocator). The RNG seed originally
// used to construct `world` is irrelevant after this call: RNG *state* is
// restored from the snapshot, overriding whatever the constructor seeded.
void load_world(SimWorld& world, core::serialization::ByteReader& reader);

}  // namespace thalassa::sim
