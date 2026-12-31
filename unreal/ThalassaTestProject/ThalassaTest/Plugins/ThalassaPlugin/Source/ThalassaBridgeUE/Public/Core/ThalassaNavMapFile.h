#pragma once

#include <memory>

#include "CoreMinimal.h"
#include "thalassa/sim/nav/nav_map.hpp"

// Loads a navigation map file: the raw bytes of thalassa::sim::nav::NavMap::serialize()
// (the headless server's --nav-file reads the same file). Returns null and logs a warning if
// the file is missing or is not a valid map. Baking these files from level geometry is step 6
// of docs/pathfinding_plan.md; until then they come from a Thalassa tool or a test.
THALASSABRIDGEUE_API std::shared_ptr<const thalassa::sim::nav::NavMap> LoadThalassaNavMapFile(const FString& Path);
