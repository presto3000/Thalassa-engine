#include "thalassa/sim/replay.hpp"

#include "thalassa/core/assert.hpp"
#include "thalassa/core/ecs/component_pool.hpp"
#include "thalassa/sim/snapshot_components.hpp"

namespace thalassa::sim {

using core::serialization::ByteReader;
using core::serialization::ByteWriter;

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

    // Every pool of SnapshotComponents, in list order. A type no entity has (find_pool<T>() == nullptr) is
    // written as an explicit empty pool rather than skipped, so the format has a fixed shape without presence
    // flags per type.
    SnapshotComponents::for_each([&](auto tag) {
        using T = typename decltype(tag)::type;
        static const core::ecs::ComponentPool<T> kEmpty{};
        const auto* pool = world.world().find_pool<T>();
        (pool != nullptr ? *pool : kEmpty).serialize(writer);
    });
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

    SnapshotComponents::for_each([&](auto tag) {
        using T = typename decltype(tag)::type;
        world.world().ensure_pool<T>().deserialize(reader);
    });

    world.rng().restore(rng_state, rng_inc);
    world.set_ticks_simulated(ticks);
    world.rebuild_spatial_index();
    world.resync_nav();
    world.refresh_vision();  // derived state: the loaded world sees exactly what the saved one saw
}

}  // namespace thalassa::sim
