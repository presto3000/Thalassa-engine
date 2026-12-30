#include "thalassa/sim/replay.hpp"

#include <type_traits>

#include "thalassa/core/assert.hpp"
#include "thalassa/sim/components.hpp"

namespace thalassa::sim {

using core::serialization::ByteReader;
using core::serialization::ByteWriter;
using components::AttackProfile;
using components::AttackState;
using components::CombatStats;
using components::Destination;
using components::Health;
using components::Owner;
using components::Path;
using components::Position;
using components::Radius;
using components::Projectile;
using components::Team;
using components::Velocity;

void save_world(const SimWorld& world, ByteWriter& writer) {
    writer.write_u32(kSnapshotMagic);
    writer.write_u32(kSnapshotVersion);

    // Which nav map the world runs on (0 = none). The map itself is match configuration, not
    // snapshot data; a snapshot only loads into a world that has the same one.
    writer.write_u64(world.nav_hash());
    writer.write_u64(world.data_hash());  // which content (snapshot v11)
    writer.write_u64(world.ticks_simulated());
    writer.write_u64(world.rng().state());
    writer.write_u64(world.rng().inc());

    world.world().save_entity_allocator(writer);

    // Fixed, explicit list of serializable component types (see file-level
    // comment in replay.hpp for why this list lives here, not in
    // thalassa_core). find_pool<T>() returning nullptr (a component type
    // never used in this World) is written as an explicit empty pool
    // rather than skipped, so save/load stays a fixed-shape format that
    // doesn't need presence flags per type.
    auto save_component = [&writer](const auto* pool) {
        static const std::remove_reference_t<decltype(*pool)> kEmpty{};
        (pool != nullptr ? *pool : kEmpty).serialize(writer);
    };
    save_component(world.world().find_pool<Position>());
    save_component(world.world().find_pool<Velocity>());
    save_component(world.world().find_pool<Destination>());
    // Milestone 2 additions (bumped kSnapshotVersion to 2 — see replay.hpp):
    save_component(world.world().find_pool<Team>());
    save_component(world.world().find_pool<Owner>());
    save_component(world.world().find_pool<Health>());
    save_component(world.world().find_pool<CombatStats>());
    save_component(world.world().find_pool<Projectile>());
    // Attack-profile slice (snapshot v3):
    save_component(world.world().find_pool<AttackProfile>());
    save_component(world.world().find_pool<AttackState>());
    // Navigation slice (snapshot v4):
    save_component(world.world().find_pool<Radius>());
    save_component(world.world().find_pool<Path>());
    // Crowd slice (snapshot v5):
    save_component(world.world().find_pool<components::MoveProgress>());
    // Attack-order slice (snapshot v6):
    save_component(world.world().find_pool<components::Chase>());
    // Obstacle slice (snapshot v7):
    save_component(world.world().find_pool<components::Obstacle>());
    // Kill-credit slice (snapshot v8):
    save_component(world.world().find_pool<components::LastAttacker>());
    // Stats slice (snapshot v9): base defenses (Stats itself is derived, never saved).
    save_component(world.world().find_pool<components::Defense>());
    // Modifier slice (snapshot v10): active effects, one entity each.
    save_component(world.world().find_pool<components::Modifier>());
    // Unit-info slice (snapshot v11).
    save_component(world.world().find_pool<components::UnitInfo>());
    // Ability slice (snapshot v12): mana pools and ability slots / cooldowns.
    save_component(world.world().find_pool<components::Mana>());
    save_component(world.world().find_pool<components::Abilities>());
    // Economy slice (snapshot v13): player wallets.
    save_component(world.world().find_pool<components::Wallet>());
    // Experience slice (snapshot v14): hero XP, level, skill points.
    save_component(world.world().find_pool<components::Experience>());
}

void load_world(SimWorld& world, ByteReader& reader) {
    const auto magic = reader.read_u32();
    THALASSA_ASSERT_MSG(magic == kSnapshotMagic, "load_world: bad snapshot magic (not a Thalassa snapshot?)");
    const auto version = reader.read_u32();
    THALASSA_ASSERT_MSG(version == kSnapshotVersion, "load_world: unsupported snapshot version");

    const auto nav_hash = reader.read_u64();
    THALASSA_ASSERT_MSG(nav_hash == world.nav_hash(), "load_world: snapshot was taken on a different nav map");
    const auto data_hash = reader.read_u64();
    THALASSA_ASSERT_MSG(data_hash == world.data_hash(), "load_world: snapshot was taken with different game data");
    const auto ticks = reader.read_u64();
    const auto rng_state = reader.read_u64();
    const auto rng_inc = reader.read_u64();

    world.world().load_entity_allocator(reader);

    world.world().ensure_pool<Position>().deserialize(reader);
    world.world().ensure_pool<Velocity>().deserialize(reader);
    world.world().ensure_pool<Destination>().deserialize(reader);
    world.world().ensure_pool<Team>().deserialize(reader);
    world.world().ensure_pool<Owner>().deserialize(reader);
    world.world().ensure_pool<Health>().deserialize(reader);
    world.world().ensure_pool<CombatStats>().deserialize(reader);
    world.world().ensure_pool<Projectile>().deserialize(reader);
    world.world().ensure_pool<AttackProfile>().deserialize(reader);
    world.world().ensure_pool<AttackState>().deserialize(reader);
    world.world().ensure_pool<Radius>().deserialize(reader);
    world.world().ensure_pool<Path>().deserialize(reader);
    world.world().ensure_pool<components::MoveProgress>().deserialize(reader);
    world.world().ensure_pool<components::Chase>().deserialize(reader);
    world.world().ensure_pool<components::Obstacle>().deserialize(reader);
    world.world().ensure_pool<components::LastAttacker>().deserialize(reader);
    world.world().ensure_pool<components::Defense>().deserialize(reader);
    world.world().ensure_pool<components::Modifier>().deserialize(reader);
    world.world().ensure_pool<components::UnitInfo>().deserialize(reader);
    world.world().ensure_pool<components::Mana>().deserialize(reader);
    world.world().ensure_pool<components::Abilities>().deserialize(reader);
    world.world().ensure_pool<components::Wallet>().deserialize(reader);
    world.world().ensure_pool<components::Experience>().deserialize(reader);

    world.rng().restore(rng_state, rng_inc);
    world.set_ticks_simulated(ticks);
    world.rebuild_spatial_index();
    world.resync_nav();
}

}  // namespace thalassa::sim
