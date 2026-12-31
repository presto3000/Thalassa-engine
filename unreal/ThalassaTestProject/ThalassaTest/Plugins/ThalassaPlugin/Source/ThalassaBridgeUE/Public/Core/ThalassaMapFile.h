#pragma once

#include <optional>

#include "CoreMinimal.h"
#include "thalassa/sim/map_file.hpp"

// Map files (.tmap: a map's content and nav map; thalassa/sim/map_file.hpp, docs/map_file.md): what thalassa.map.export
// writes from a level and the dedicated server loads with --map. A net client loads the same file to present the
// server's map hash and nav map (UThalassaNetClientSubsystem::SetMapFile).

// Reads Path. Unset, with a warning logged, if the file is missing or not a valid map file.
THALASSABRIDGEUE_API std::optional<thalassa::sim::MapFile> LoadThalassaMapFile(const FString& Path);

// Writes File to Path (making its folder). False, with a warning logged, on an I/O failure.
THALASSABRIDGEUE_API bool SaveThalassaMapFile(const FString& Path, const thalassa::sim::MapFile& File);
