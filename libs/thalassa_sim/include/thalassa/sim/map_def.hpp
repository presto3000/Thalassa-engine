#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "thalassa/core/ecs/entity.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/commands.hpp"

namespace thalassa::sim {
class GameData;
class SimWorld;
namespace nav {
class NavMap;
}
}  // namespace thalassa::sim

// MapDef: what a map puts on the ground at the start of a match (docs/map_file.md): trees, the team's buildings and
// their tier protections, shops, neutral camps, lanes and hero starts. Positions and ids only, in meters (Thalassa
// coordinates); every stat comes from the match's GameData. The level is where it is authored (Unreal's map markers,
// docs/dota_map.md); a map file (map_file.hpp) carries it to the dedicated server.
//
// A map is not simulation state: spawn_map turns it into ordinary map-setup commands (SpawnTree, SpawnUnit from a
// def, ProtectBuilding, SpawnShop, SpawnCamp, AddLanePoint, SpawnRuneSpot), so a match and its replay hold only those commands.
// map_hash() identifies the content (the handshake checks it like the nav map hash: the client draws the map it
// has, the server simulates the one it loaded).

namespace thalassa::sim {

struct MapUnit {
    std::uint32_t unit_def = 0;  // GameData UnitDef (towers, the ancient, any unit owned by no player)
    core::math::Vec3 position{};
    std::int32_t team = 0;
    // Buildings: invulnerable while these units stand (indices into MapDef::units; Command::ProtectBuilding).
    std::vector<std::uint32_t> protected_by;
    bool protected_while_all_stand = false;  // false: while ANY of them stands; true: while ALL of them stand
};

struct MapShop {
    core::math::Vec3 position{};
    std::uint32_t kinds = 0;  // kShop* bits
    core::Scalar radius = 0.0;
    std::int32_t team = -1;  // -1: every team
};

struct MapCamp {
    std::uint32_t camp_def = 0;  // GameData CampDef
    core::math::Vec3 position{};
    core::Scalar radius = 0.0;  // spawn area: creeps come only while no unit stands in it
};

struct MapLane {
    std::int32_t team = 0;
    std::uint32_t wave_def = 0;  // GameData WaveDef
    std::vector<core::math::Vec3> points;  // from the team's base to the enemy's (2..components::kMaxLanePoints)
};

struct MapHeroStart {
    std::int32_t team = 0;
    core::math::Vec3 position{};
};

// A resource field (the Rts rule set, rts/rts.hpp): Command::SpawnResource's footprint, kind and amount.
struct MapResource {
    core::math::Vec3 position{};
    std::uint32_t kind = 0;    // < components::kResourceKinds
    std::uint32_t amount = 0;  // 1 .. Command::kMaxResourceAmount - 1
    core::Scalar half_x = 1.0;  // a box of half extents (half_x, half_y); a circle of radius half_x when half_y is 0
    core::Scalar half_y = 0.5;
};

// Where runes appear (runes.hpp).
struct MapRuneSpot {
    core::math::Vec3 position{};
    std::uint32_t kind = 0;  // kRuneSpot*
};

struct MapDef {
    core::Scalar tree_radius = 0.6;  // every tree's footprint (meters)
    std::vector<core::math::Vec3> trees;
    std::vector<MapUnit> units;
    std::vector<MapShop> shops;
    std::vector<MapCamp> camps;
    std::vector<MapLane> lanes;  // numbered per team in this order (AddLanePoint's lane number)
    std::vector<MapHeroStart> hero_starts;  // an Rts match: the teams' start locations (rts::spawn_starting_base)
    std::vector<MapResource> resources;     // map format 2
    std::vector<MapRuneSpot> rune_spots;    // map format 3
};

// The first hero start of `team` (null: none).
[[nodiscard]] const core::math::Vec3* hero_start(const MapDef& map, std::int32_t team);

// Bytes of the content (magic "THMC", format version, then every table). deserialize_map is safe on untrusted bytes
// (nullopt on a bad header, a short buffer, trailing bytes or an absurd count); it checks layout only: validate_map
// checks the content.
[[nodiscard]] std::vector<std::byte> serialize_map(const MapDef& map);
[[nodiscard]] std::optional<MapDef> deserialize_map(std::span<const std::byte> bytes);

// FNV-1a of serialize_map: equal hash <=> same content.
[[nodiscard]] std::uint64_t map_hash(const MapDef& map);

// Whether every entry makes sense for `data`: finite positions, known UnitDefs / CampDefs / WaveDefs (a wave's lane
// needs 2..kMaxLanePoints points and a team >= 0), protections naming other units, shop kinds and radii in the
// ranges the commands accept. On false, `error` (optional) says which entry.
[[nodiscard]] bool validate_map(const MapDef& map, const GameData& data, std::string* error = nullptr);

// What spawn_map made, per MapDef entry (an invalid entity: the command was refused or the entry skipped).
struct MapSpawnResult {
    std::vector<core::ecs::Entity> units;
    std::vector<core::ecs::Entity> shops;
    std::vector<core::ecs::Entity> camps;
    std::vector<core::ecs::Entity> lanes;
    std::vector<core::ecs::Entity> resources;
    std::vector<core::ecs::Entity> rune_spots;
    std::uint32_t trees = 0;        // trees made
    std::uint32_t protections = 0;  // ProtectBuilding commands given (both units made)

    // Every entity made (trees, units, shops, camps, lanes).
    [[nodiscard]] std::uint32_t created() const noexcept;
};

// Runs a command now and returns what it spawned: SimWorld::submit, or a ReplayRecorder's submit (which also logs it).
using MapSubmit = std::function<std::vector<core::ecs::Entity>(const Command&)>;

// Puts `map` into `world` through `submit` (which must act on `world`), in a fixed order: trees, units (unknown
// UnitDefs skipped), protections, shops, camps, lanes (numbered per team in MapDef order, every point an AddLanePoint;
// a lane with a negative team or no points is skipped). Neutral camps wait for the GameData schedule.
MapSpawnResult spawn_map(const MapDef& map, const SimWorld& world, const MapSubmit& submit);

// The commands spawn_map gives on a fresh world with this content and nav map (null: GameData::builtin(), no nav
// map), in order. Scheduled first for tick 0 of a match with the same configuration, they make the same entities, so
// their ProtectBuilding commands name the right buildings: this is how a server sets up a match from a map file.
[[nodiscard]] std::vector<Command> map_setup_commands(const MapDef& map, std::shared_ptr<const GameData> data,
                                                      std::shared_ptr<const nav::NavMap> nav_map);

}  // namespace thalassa::sim
