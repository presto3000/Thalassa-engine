#include "Presentation/ThalassaMinimap.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

#include "Core/ThalassaNavMapBake.h"
#include "thalassa/bridge/coordinate_conversion.hpp"
#include "thalassa/sim/nav/nav_grid.hpp"
#include "thalassa/sim/sim_world.hpp"

FThalassaMinimapProjection FThalassaMinimapProjection::FromBounds(const FBox2D& Bounds)
{
	FThalassaMinimapProjection Projection;
	if (!Bounds.bIsValid)
	{
		return Projection;
	}
	const FVector2D Size = Bounds.GetSize();
	const double Side = FMath::Max(Size.X, Size.Y);
	if (!(Side > 0.0))
	{
		return Projection;
	}
	const FVector2D Half(Side * 0.5, Side * 0.5);
	const FVector2D Center = Bounds.GetCenter();
	Projection.WorldBounds = FBox2D(Center - Half, Center + Half);
	return Projection;
}

bool FThalassaMinimapProjection::IsValid() const
{
	return WorldBounds.bIsValid && WorldBounds.GetSize().X > 0.0;
}

FVector2D FThalassaMinimapProjection::WorldToUV(const FVector& World) const
{
	if (!IsValid())
	{
		return FVector2D::ZeroVector;
	}
	const FVector2D Size = WorldBounds.GetSize();
	return FVector2D((World.Y - WorldBounds.Min.Y) / Size.Y, (WorldBounds.Max.X - World.X) / Size.X);
}

FVector FThalassaMinimapProjection::UVToWorld(const FVector2D& UV) const
{
	if (!IsValid())
	{
		return FVector::ZeroVector;
	}
	const FVector2D Size = WorldBounds.GetSize();
	return FVector(WorldBounds.Max.X - UV.Y * Size.X, WorldBounds.Min.Y + UV.X * Size.Y, 0.0);
}

namespace ThalassaMinimap
{
	FBox2D GetNavGridBounds(const thalassa::sim::nav::NavGrid& Grid)
	{
		using thalassa::bridge::meters_to_unreal_units;
		const double MinX = meters_to_unreal_units(Grid.origin_x());
		const double MaxX = meters_to_unreal_units(Grid.origin_x() + Grid.cell_size() * Grid.width());
		// Thalassa Y is Unreal -Y: the grid's Y range flips.
		const double MinY = -meters_to_unreal_units(Grid.origin_y() + Grid.cell_size() * Grid.height());
		const double MaxY = -meters_to_unreal_units(Grid.origin_y());
		return FBox2D(FVector2D(MinX, MinY), FVector2D(MaxX, MaxY));
	}

	FBox2D ResolveWorldBounds(const UWorld* World, const thalassa::sim::SimWorld* Sim, FName BoundsTag,
	                          const FBox2D& FallbackBounds, EBoundsSource& OutSource)
	{
		if (Sim && Sim->nav_map())
		{
			OutSource = EBoundsSource::NavMap;
			return GetNavGridBounds(Sim->nav_map()->base());
		}
		if (World)
		{
			FThalassaNavBakeSettings Settings;
			Settings.BoundsTag = BoundsTag;
			Settings.BlockerTag = NAME_None;  // only the bounds are needed
			const FThalassaNavBakeInput Input = CollectThalassaNavBakeInput(*World, Settings);
			if (Input.Bounds.bIsValid)
			{
				OutSource = EBoundsSource::TaggedActors;
				return Input.Bounds;
			}
		}
		if (FallbackBounds.bIsValid)
		{
			OutSource = EBoundsSource::Fallback;
			return FallbackBounds;
		}
		OutSource = EBoundsSource::None;
		return FBox2D(ForceInit);
	}

	void RasterizeNavGrid(const thalassa::sim::nav::NavGrid& Grid, FColor Free, FColor Blocked, TArray<FColor>& OutPixels,
	                      int32& OutWidth, int32& OutHeight)
	{
		// Column c = grid row (height - 1 - c) (Unreal Y grows as Thalassa Y shrinks); row r = grid column
		// (width - 1 - r) (row 0 is the largest X, the top of the minimap).
		OutWidth = Grid.height();
		OutHeight = Grid.width();
		OutPixels.SetNumUninitialized(OutWidth * OutHeight);
		for (int32 Row = 0; Row < OutHeight; ++Row)
		{
			const int32 CellX = Grid.width() - 1 - Row;
			for (int32 Col = 0; Col < OutWidth; ++Col)
			{
				const int32 CellY = Grid.height() - 1 - Col;
				OutPixels[Row * OutWidth + Col] = Grid.blocked(thalassa::sim::nav::Cell{CellX, CellY}) ? Blocked : Free;
			}
		}
	}

	bool ClipSegment(const FBox2D& Box, FVector2D& A, FVector2D& B)
	{
		const FVector2D D = B - A;
		double T0 = 0.0;
		double T1 = 1.0;
		// For each edge: P * t <= Q keeps the point inside.
		const double P[4] = {-D.X, D.X, -D.Y, D.Y};
		const double Q[4] = {A.X - Box.Min.X, Box.Max.X - A.X, A.Y - Box.Min.Y, Box.Max.Y - A.Y};
		for (int32 I = 0; I < 4; ++I)
		{
			if (P[I] == 0.0)
			{
				if (Q[I] < 0.0)
				{
					return false;  // parallel to this edge and outside it
				}
				continue;
			}
			const double T = Q[I] / P[I];
			if (P[I] < 0.0)
			{
				T0 = FMath::Max(T0, T);
			}
			else
			{
				T1 = FMath::Min(T1, T);
			}
			if (T0 > T1)
			{
				return false;
			}
		}
		const FVector2D Start = A;
		A = Start + D * T0;
		B = Start + D * T1;
		return true;
	}

	FBox2D GetMapRect(const FVector2D& LocalSize, const FMargin& Padding)
	{
		const FVector2D Inner(LocalSize.X - Padding.Left - Padding.Right, LocalSize.Y - Padding.Top - Padding.Bottom);
		const double Side = FMath::Min(Inner.X, Inner.Y);
		if (!(Side > 0.0))
		{
			return FBox2D(ForceInit);
		}
		const FVector2D Min(Padding.Left + (Inner.X - Side) * 0.5, Padding.Top + (Inner.Y - Side) * 0.5);
		return FBox2D(Min, Min + FVector2D(Side, Side));
	}

	bool IntersectGroundPlane(const FVector& Origin, const FVector& Direction, FVector& OutPoint)
	{
		if (FMath::Abs(Direction.Z) < UE_KINDA_SMALL_NUMBER)
		{
			return false;
		}
		const double T = -Origin.Z / Direction.Z;
		if (T <= 0.0)
		{
			return false;
		}
		OutPoint = Origin + Direction * T;
		OutPoint.Z = 0.0;
		return true;
	}

	bool GetCameraGroundFootprint(const APlayerController& Player, double MaxDistance, TArray<FVector>& OutCorners)
	{
		OutCorners.Reset();
		int32 SizeX = 0;
		int32 SizeY = 0;
		Player.GetViewportSize(SizeX, SizeY);
		if (SizeX <= 0 || SizeY <= 0)
		{
			return false;
		}
		const FVector2D Size(SizeX, SizeY);
		const FVector2D Corners[] = {FVector2D(0.0, 0.0), FVector2D(Size.X, 0.0), Size, FVector2D(0.0, Size.Y)};
		for (const FVector2D& Corner : Corners)
		{
			FVector Origin, Direction, Point;
			if (!Player.DeprojectScreenPositionToWorld(static_cast<float>(Corner.X), static_cast<float>(Corner.Y), Origin, Direction))
			{
				OutCorners.Reset();
				return false;
			}
			if (!IntersectGroundPlane(Origin, Direction, Point) || FVector::Dist(Origin, Point) > MaxDistance)
			{
				Point = Origin + Direction * MaxDistance;
				Point.Z = 0.0;
			}
			OutCorners.Add(Point);
		}
		return true;
	}
}
