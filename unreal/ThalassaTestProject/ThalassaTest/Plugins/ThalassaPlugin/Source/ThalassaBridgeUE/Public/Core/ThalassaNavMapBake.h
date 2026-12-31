#pragma once

#include <memory>
#include <vector>

#include "CoreMinimal.h"
#include "Core/ThalassaTerrain.h"
#include "thalassa/sim/nav/nav_map.hpp"

#include "ThalassaNavMapBake.generated.h"

class UWorld;

// Baking a navigation map from a level: the first, runtime-only part of step 6 of docs/pathfinding_plan.md (a
// .tnav file for the dedicated server and an editor workflow come later). The level is the source of truth:
//   - actors tagged BoundsTag (the arena floor) give the map's extent: the union of their XY bounds;
//   - actors tagged BlockerTag (walls) block every cell their XY bounds OVERLAP (touching a cell edge does not
//     block it, so walls aligned to the cell size block exactly their own cells; a wall thinner than a cell still
//     blocks it). Bounds are axis-aligned: a rotated wall blocks its whole bounding box;
//   - the level's AThalassaTerrain (Core/ThalassaTerrain.h; high ground, docs/fog_of_war.md F1c-2b), if any: each cell
//     gets the terrain level under its center (the nav map's terrain levels, read by vision), and a cell steeper than
//     the field's MaxWalkableSlopeDeg (central differences one cell apart) is a cliff: blocked. A terrain actor tagged
//     BoundsTag gives its height field's box as bounds.
// Walls use XY only. The result is deterministic for the same level (positions and heights are doubles, the
// arithmetic is plain IEEE), and a recorded match embeds it in its replay.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaNavBakeSettings
{
	GENERATED_BODY()

	// Edge of one square cell (Unreal units). Keep it at or below the smallest unit radius (docs/pathfinding_plan.md).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Nav")
	float CellSizeCm = 50.0f;

	// Unit-size classes the map is inflated for (Unreal units). Empty = every distinct UnitDef radius of the match's
	// GameData (UThalassaWorldSubsystem::BakeNavMapFromLevel).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Nav")
	TArray<float> UnitClassRadiiCm;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Nav")
	FName BoundsTag = TEXT("ThalassaNavBounds");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Nav")
	FName BlockerTag = TEXT("ThalassaNavBlocker");
};

// What a bake read from the level, in Unreal units.
struct FThalassaNavBakeInput
{
	FBox2D Bounds{ForceInit};  // invalid when no bounds actor was found
	TArray<FBox2D> Blockers;
	FThalassaHeightField Terrain;  // invalid (empty) on a flat level
};

// The bounds / blocker boxes of World's actors (see the file comment).
THALASSABRIDGEUE_API FThalassaNavBakeInput CollectThalassaNavBakeInput(const UWorld& World, const FThalassaNavBakeSettings& Settings);

// Builds the map from boxes in Unreal units; ClassRadiiMeters as for NavMap::create. Null (with a warning logged and
// OutError set) for an invalid bounds box, a non-positive cell size or a grid over NavGrid::kMaxDimension cells.
THALASSABRIDGEUE_API std::shared_ptr<const thalassa::sim::nav::NavMap> BakeThalassaNavMap(
	const FThalassaNavBakeInput& Input, float CellSizeCm, std::vector<double> ClassRadiiMeters, FString* OutError = nullptr);
