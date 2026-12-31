#pragma once

#include "CoreMinimal.h"
#include "Layout/Margin.h"

class APlayerController;
class UWorld;
namespace thalassa::sim { class SimWorld; }
namespace thalassa::sim::nav { class NavGrid; }

// The minimap's geometry, without any drawing or input (those are in UThalassaMinimapWidget). Design and plan:
// docs/minimap.md.

// Maps the world's XY rectangle (Unreal cm) to the unit square of the minimap. Oriented like the top-down camera
// (AThalassaCameraPawn looks along +X): U (right) = +Y world, V (down) = -X world, so "up" on the minimap is "up" on
// the screen. The box is padded to a square around its center, so the minimap never stretches the map.
struct THALASSABRIDGEUE_API FThalassaMinimapProjection
{
	// World XY box covered by the minimap, already square. Invalid (IsValid() false) by default.
	FBox2D WorldBounds = FBox2D(ForceInit);

	// The square box around Bounds' center whose side is Bounds' longer side. An invalid or empty box gives an
	// invalid projection.
	static FThalassaMinimapProjection FromBounds(const FBox2D& Bounds);

	[[nodiscard]] bool IsValid() const;

	// World point -> UV (not clamped: a point outside the bounds gives a UV outside [0, 1]).
	[[nodiscard]] FVector2D WorldToUV(const FVector& World) const;
	// UV -> world point on the ground plane (Z = 0).
	[[nodiscard]] FVector UVToWorld(const FVector2D& UV) const;
};

namespace ThalassaMinimap
{
	// Where the minimap's world bounds come from (ResolveWorldBounds), for logs and tests.
	enum class EBoundsSource : uint8
	{
		None,
		NavMap,       // the active simulation's nav map extent: the area units can route on
		TaggedActors, // the union of the XY bounds of actors tagged BoundsTag (the generated levels' floor)
		Fallback,     // FallbackBounds
	};

	// The world XY box the minimap shows: the nav map of Sim if it has one, else the actors of World tagged BoundsTag,
	// else FallbackBounds (if valid). OutSource says which one was used.
	THALASSABRIDGEUE_API FBox2D ResolveWorldBounds(const UWorld* World, const thalassa::sim::SimWorld* Sim, FName BoundsTag,
	                                               const FBox2D& FallbackBounds, EBoundsSource& OutSource);

	// The XY box (Unreal cm) a nav grid covers.
	THALASSABRIDGEUE_API FBox2D GetNavGridBounds(const thalassa::sim::nav::NavGrid& Grid);

	// The cells of Grid as an image in minimap orientation (row 0 = largest world X, column 0 = smallest world Y),
	// one pixel per cell, row-major: OutWidth = grid height (cells along Thalassa Y), OutHeight = grid width.
	// Draw it over GetNavGridBounds(Grid) projected with the minimap's projection.
	THALASSABRIDGEUE_API void RasterizeNavGrid(const thalassa::sim::nav::NavGrid& Grid, FColor Free, FColor Blocked,
	                                           TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight);

	// Clips the segment A-B to Box (Liang-Barsky). False if nothing of it lies inside; else A and B are moved onto
	// the part inside.
	THALASSABRIDGEUE_API bool ClipSegment(const FBox2D& Box, FVector2D& A, FVector2D& B);

	// The square the map is drawn in, in a widget of LocalSize: the largest square inside LocalSize minus Padding,
	// centered there. Invalid when nothing is left.
	THALASSABRIDGEUE_API FBox2D GetMapRect(const FVector2D& LocalSize, const FMargin& Padding);

	// The ray Origin + t * Direction (t > 0) meets the ground plane Z = 0 at OutPoint.
	THALASSABRIDGEUE_API bool IntersectGroundPlane(const FVector& Origin, const FVector& Direction, FVector& OutPoint);

	// Where the corners of Player's view (top-left, top-right, bottom-right, bottom-left) meet the ground plane Z = 0:
	// the camera's footprint. A corner whose ray misses the ground (above the horizon) or meets it farther than
	// MaxDistance is cut off at that distance. False without a viewport.
	THALASSABRIDGEUE_API bool GetCameraGroundFootprint(const APlayerController& Player, double MaxDistance,
	                                                   TArray<FVector>& OutCorners);
}
