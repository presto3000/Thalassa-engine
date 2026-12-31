#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "thalassa/sim/map_def.hpp"
#include "thalassa/sim/nav/nav_map.hpp"

// A map file (".tmap", docs/map_file.md): everything a dedicated server needs to host a match on a map authored in a
// level: its content (MapDef) and its navigation map. Unreal exports it from the level (thalassa.map.export); the
// headless server loads it with --map. Layout: magic "THMP", format version, then the MapDef bytes and the NavMap
// bytes (NavMap::serialize; empty = no nav map), each prefixed with its u64 size.
//
// Uses std::filesystem/fstream only, so it works headless (server) and inside Unreal alike.

namespace thalassa::sim {

struct MapFile {
    MapDef content;
    std::shared_ptr<const nav::NavMap> nav_map;  // null: units walk straight lines
};

[[nodiscard]] std::vector<std::byte> serialize_map_file(const MapFile& file);
// Safe on untrusted bytes: nullopt on a bad header, a short buffer, trailing bytes or a part that does not load.
[[nodiscard]] std::optional<MapFile> deserialize_map_file(std::span<const std::byte> bytes);

// Writes `file` to `path` (overwrites). False on I/O failure.
[[nodiscard]] bool save_map_file(const std::filesystem::path& path, const MapFile& file);
// Reads `path`. Nullopt if it is missing, unreadable or not a valid map file.
[[nodiscard]] std::optional<MapFile> load_map_file(const std::filesystem::path& path);

}  // namespace thalassa::sim
