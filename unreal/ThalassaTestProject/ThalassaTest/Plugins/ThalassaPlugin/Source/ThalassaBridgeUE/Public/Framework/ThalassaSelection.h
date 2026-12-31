#pragma once

#include "CoreMinimal.h"

// ThalassaSelection: the Dota 2 selection rules of AThalassaPlayerControllerBase as pure functions (no actors, no
// viewport), so they are unit-tested headless. Design and the rules' sources: docs/selection.md.
//
//   Click on a unit            select only it (any unit: own units to command, others to inspect)
//   Shift + click own unit     add it to the group / remove it (the last unit of a group stays selected)
//   Shift + click other unit   no change while a group of own units is selected (enemies never join a group)
//   Click on the ground        no change (Dota keeps the selection; there is no "nothing selected")
//   Drag a box                 select the commandable units it touches; none touched: no change
//   Shift + drag a box         add those units to the group
// A selection is either a group of commandable units or one inspected unit. Groups are ordered heroes first (the
// first unit is the one whose abilities Q W E R cast), then by entity index; Shift adds append in that order too.
namespace ThalassaSelection
{
	// Mouse travel (viewport pixels) from the press after which a left button drag becomes a box instead of a click.
	inline constexpr double kDefaultDragThresholdPixels = 6.0;

	// The screen box between the press point and the current cursor point, whatever the drag direction.
	inline FBox2D MakeScreenBox(const FVector2D& A, const FVector2D& B)
	{
		return FBox2D(FVector2D(FMath::Min(A.X, B.X), FMath::Min(A.Y, B.Y)), FVector2D(FMath::Max(A.X, B.X), FMath::Max(A.Y, B.Y)));
	}

	// Has the cursor moved far enough from the press to draw a box? (Strictly more than the threshold.)
	inline bool IsDrag(const FVector2D& Press, const FVector2D& Cursor, double ThresholdPixels)
	{
		return FVector2D::DistSquared(Press, Cursor) > ThresholdPixels * ThresholdPixels;
	}

	// Does a unit drawn as a circle on screen (its selection ring) touch the box? Touching the edge counts.
	inline bool CircleTouchesBox(const FVector2D& Center, double Radius, const FBox2D& Box)
	{
		if (!Box.bIsValid)
		{
			return false;
		}
		const FVector2D Closest(FMath::Clamp(Center.X, Box.Min.X, Box.Max.X), FMath::Clamp(Center.Y, Box.Min.Y, Box.Max.Y));
		const double R = FMath::Max(Radius, 0.0);
		return FVector2D::DistSquared(Center, Closest) <= R * R;
	}

	// A unit on screen, as the box selection sees it.
	struct FBoxCandidate
	{
		FVector2D ScreenCenter = FVector2D::ZeroVector;  // viewport pixels
		double ScreenRadius = 0.0;                       // viewport pixels
		bool bCommandable = false;                       // this player may give it orders
		bool bHero = false;
		int32 EntityIndex = 0;                           // tie break: a stable order between frames
	};

	// Group order: heroes first, then by entity index. Returns indices into Candidates.
	inline void SortGroupOrder(TArray<int32>& Indices, TArrayView<const FBoxCandidate> Candidates)
	{
		Indices.Sort([Candidates](int32 A, int32 B)
		{
			if (Candidates[A].bHero != Candidates[B].bHero)
			{
				return Candidates[A].bHero;
			}
			return Candidates[A].EntityIndex < Candidates[B].EntityIndex;
		});
	}

	// The commandable candidates the box touches, in group order (indices into Candidates).
	inline TArray<int32> PickInBox(TArrayView<const FBoxCandidate> Candidates, const FBox2D& Box)
	{
		TArray<int32> Picked;
		for (int32 I = 0; I < Candidates.Num(); ++I)
		{
			if (Candidates[I].bCommandable && CircleTouchesBox(Candidates[I].ScreenCenter, Candidates[I].ScreenRadius, Box))
			{
				Picked.Add(I);
			}
		}
		SortGroupOrder(Picked, Candidates);
		return Picked;
	}

	// A unit as the tolerant cursor pick sees it: an upright capsule (a vertical segment from Base up Height, widened by
	// Radius) around where the unit is drawn. It follows the drawn location, not the animated mesh, so a still cursor
	// does not lose a unit whose idle animation sways out from under it (docs/selection.md, "Picking a unit").
	struct FPickCapsule
	{
		FVector Base = FVector::ZeroVector;  // the unit's location on the ground
		double Height = 0.0;                 // up from Base (the top of the unit's meshes)
		double Radius = 0.0;                 // the selection ring's radius
	};

	inline constexpr double kPickRayLength = 1.0e6;

	// Does the cursor ray (Origin, unit Direction, at most MaxDistance long) pass through Capsule? OutAlong: how far
	// along the ray it passes closest to the capsule's axis; OutMiss: how far from the axis.
	inline bool RayThroughCapsule(const FPickCapsule& Capsule, const FVector& Origin, const FVector& Direction,
	                              double& OutAlong, double& OutMiss, double MaxDistance = kPickRayLength)
	{
		FVector OnAxis;
		FVector OnRay;
		FMath::SegmentDistToSegmentSafe(Capsule.Base, Capsule.Base + FVector(0.0, 0.0, FMath::Max(Capsule.Height, 0.0)),
		                                Origin, Origin + Direction * MaxDistance, OnAxis, OnRay);
		OutMiss = FVector::Dist(OnAxis, OnRay);
		OutAlong = FVector::Dist(Origin, OnRay);
		return OutMiss <= FMath::Max(Capsule.Radius, 0.0);
	}

	// The capsule the cursor ray passes through, the one nearest to the camera along the ray (ties: the one the ray
	// passes closer to the axis of); INDEX_NONE if none.
	inline int32 PickCapsule(TConstArrayView<FPickCapsule> Capsules, const FVector& Origin, const FVector& Direction,
	                         double MaxDistance = kPickRayLength)
	{
		int32 Best = INDEX_NONE;
		double BestAlong = 0.0;
		double BestMiss = 0.0;
		for (int32 I = 0; I < Capsules.Num(); ++I)
		{
			double Along = 0.0;
			double Miss = 0.0;
			if (!RayThroughCapsule(Capsules[I], Origin, Direction, Along, Miss, MaxDistance))
			{
				continue;
			}
			if (Best == INDEX_NONE || Along < BestAlong - UE_KINDA_SMALL_NUMBER ||
			    (FMath::IsNearlyEqual(Along, BestAlong, UE_KINDA_SMALL_NUMBER) && Miss < BestMiss))
			{
				Best = I;
				BestAlong = Along;
				BestMiss = Miss;
			}
		}
		return Best;
	}

	// Which unit the cursor picks (indices into Capsules; INDEX_NONE = none), so a still cursor never flips between two
	// units: Kept (the unit picked last time) while the cursor is still on it (TraceHit == Kept, or the ray passes
	// through its capsule), else the unit whose mesh the cursor trace hit (TraceHit), else PickCapsule. Two overlapping
	// units (a hero on a shop) with an animated mesh made the plain trace alternate between them every few frames.
	inline int32 PickSticky(TConstArrayView<FPickCapsule> Capsules, int32 TraceHit, int32 Kept, const FVector& Origin,
	                        const FVector& Direction)
	{
		if (Capsules.IsValidIndex(Kept))
		{
			double Along = 0.0;
			double Miss = 0.0;
			if (TraceHit == Kept || RayThroughCapsule(Capsules[Kept], Origin, Direction, Along, Miss))
			{
				return Kept;
			}
		}
		if (Capsules.IsValidIndex(TraceHit))
		{
			return TraceHit;
		}
		return PickCapsule(Capsules, Origin, Direction);
	}

	// The selection after a box. Picked is in group order; bCurrentIsGroup: Current holds commandable units (not an
	// inspected enemy). Empty Picked keeps Current; Shift appends the picked units not selected yet to a group.
	template <typename T>
	TArray<T> AfterBox(const TArray<T>& Current, bool bCurrentIsGroup, const TArray<T>& Picked, bool bShift)
	{
		if (Picked.Num() == 0)
		{
			return Current;
		}
		if (!bShift || !bCurrentIsGroup)
		{
			return Picked;
		}
		TArray<T> Result = Current;
		for (const T& Unit : Picked)
		{
			Result.AddUnique(Unit);
		}
		return Result;
	}

	// The selection after a left click on a unit (a click on the ground changes nothing and does not call this).
	template <typename T>
	TArray<T> AfterUnitClick(const TArray<T>& Current, bool bCurrentIsGroup, const T& Clicked, bool bClickedCommandable,
	                         bool bShift)
	{
		if (!bShift || !bCurrentIsGroup || Current.Num() == 0)
		{
			return TArray<T>{Clicked};
		}
		if (!bClickedCommandable)
		{
			return Current;  // an enemy / ally unit never joins a group of own units
		}
		TArray<T> Result = Current;
		if (!Result.Contains(Clicked))
		{
			Result.Add(Clicked);
		}
		else if (Result.Num() > 1)
		{
			Result.Remove(Clicked);  // Shift toggles, but the selection never becomes empty
		}
		return Result;
	}
}
