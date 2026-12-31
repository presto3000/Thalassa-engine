#include "Core/ThalassaNavMapBake.h"

#include <cmath>

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"

#include "Core/ThalassaLog.h"
#include "thalassa/bridge/coordinate_conversion.hpp"

namespace
{
	FBox2D XYBounds(const AActor& Actor)
	{
		const FBox Box = Actor.GetComponentsBoundingBox(/*bNonColliding=*/true);
		return Box.IsValid ? FBox2D(FVector2D(Box.Min.X, Box.Min.Y), FVector2D(Box.Max.X, Box.Max.Y)) : FBox2D(ForceInit);
	}

	// Cells [First, Last] along one axis whose span [Offset + i * Cell, Offset + (i + 1) * Cell) overlaps
	// [Lo, Hi] with a positive length; Lo / Hi are distances from the grid's minimum edge in Unreal units.
	bool OverlappedCells(double Lo, double Hi, double Cell, int32 Count, int32& OutFirst, int32& OutLast)
	{
		// Clamp in double before converting: a blocker far outside the bounds must not overflow int32.
		const double Last = static_cast<double>(Count) - 1.0;
		OutFirst = static_cast<int32>(FMath::Clamp(std::floor(Lo / Cell), 0.0, Last + 1.0));
		OutLast = static_cast<int32>(FMath::Clamp(std::ceil(Hi / Cell) - 1.0, -1.0, Last));
		return Hi > Lo && OutFirst <= OutLast;
	}

	std::shared_ptr<const thalassa::sim::nav::NavMap> FailBake(const FString& Message, FString* OutError)
	{
		UE_LOG(LogThalassa, Warning, TEXT("Thalassa nav bake: %s"), *Message);
		if (OutError)
		{
			*OutError = Message;
		}
		return nullptr;
	}
}

FThalassaNavBakeInput CollectThalassaNavBakeInput(const UWorld& World, const FThalassaNavBakeSettings& Settings)
{
	FThalassaNavBakeInput Input;
	// The baked grid does not depend on the order actors are visited in (blocking is idempotent, bounds a union).
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		const AActor& Actor = **It;
		const AThalassaTerrain* Terrain = Cast<AThalassaTerrain>(&Actor);
		if (Terrain && Terrain->Field.IsValid())
		{
			if (Input.Terrain.IsValid())
			{
				UE_LOG(LogThalassa, Warning, TEXT("Thalassa nav bake: %s is a second terrain; only the first one counts"),
				       *Actor.GetName());
			}
			else
			{
				Input.Terrain = Terrain->Field;
			}
		}
		const bool bBounds = Actor.ActorHasTag(Settings.BoundsTag);
		const bool bBlocker = Actor.ActorHasTag(Settings.BlockerTag);
		if (!bBounds && !bBlocker)
		{
			continue;
		}
		// A terrain's mesh is built at runtime; its field says exactly what it covers.
		const FBox2D Box = Terrain && Terrain->Field.IsValid() ? Terrain->Field.GetBounds() : XYBounds(Actor);
		if (!Box.bIsValid)
		{
			UE_LOG(LogThalassa, Warning, TEXT("Thalassa nav bake: %s is tagged but has no bounds (no registered component)"),
			       *Actor.GetName());
			continue;
		}
		if (bBounds)
		{
			Input.Bounds += Box;
		}
		if (bBlocker)
		{
			Input.Blockers.Add(Box);
		}
	}
	return Input;
}

std::shared_ptr<const thalassa::sim::nav::NavMap> BakeThalassaNavMap(
	const FThalassaNavBakeInput& Input, float CellSizeCm, std::vector<double> ClassRadiiMeters, FString* OutError)
{
	using thalassa::sim::nav::NavGrid;
	using thalassa::sim::nav::NavMap;

	if (!Input.Bounds.bIsValid)
	{
		return FailBake(TEXT("no bounds (tag the arena floor)"), OutError);
	}
	const double Cell = static_cast<double>(CellSizeCm);
	if (!(Cell > 0.0) || !std::isfinite(Cell))
	{
		return FailBake(FString::Printf(TEXT("cell size %f is not positive"), Cell), OutError);
	}
	const FVector2D Size = Input.Bounds.GetSize();
	const double Columns = std::ceil(Size.X / Cell);
	const double Rows = std::ceil(Size.Y / Cell);
	if (!(Columns >= 1.0 && Rows >= 1.0 && Columns <= NavGrid::kMaxDimension && Rows <= NavGrid::kMaxDimension))
	{
		return FailBake(FString::Printf(TEXT("%.0f x %.0f cells (bounds %.0f x %.0f cm, cell %.0f cm); each side must be 1..%d"),
		                            Columns, Rows, Size.X, Size.Y, Cell, NavGrid::kMaxDimension),
		            OutError);
	}
	const int32 Width = static_cast<int32>(Columns);
	const int32 Height = static_cast<int32>(Rows);

	// Thalassa is right-handed in meters: X stays, Y flips. The grid's minimum corner is therefore the bounds'
	// (Min.X, Max.Y) corner, and Thalassa row j counts from Unreal's Max.Y towards Min.Y.
	const thalassa::core::math::Vec3 Origin = thalassa::bridge::to_thalassa(
		thalassa::bridge::UnrealVector{Input.Bounds.Min.X, Input.Bounds.Max.Y, 0.0});
	NavGrid Grid(thalassa::bridge::unreal_units_to_meters(Cell), Origin.x, Origin.y, Width, Height);

	for (const FBox2D& Blocker : Input.Blockers)
	{
		int32 X0 = 0, X1 = 0, Y0 = 0, Y1 = 0;
		if (OverlappedCells(Blocker.Min.X - Input.Bounds.Min.X, Blocker.Max.X - Input.Bounds.Min.X, Cell, Width, X0, X1) &&
		    OverlappedCells(Input.Bounds.Max.Y - Blocker.Max.Y, Input.Bounds.Max.Y - Blocker.Min.Y, Cell, Height, Y0, Y1))
		{
			for (int32 Y = Y0; Y <= Y1; ++Y)
			{
				for (int32 X = X0; X <= X1; ++X)
				{
					Grid.set_blocked(thalassa::sim::nav::Cell{X, Y}, true);
				}
			}
		}
	}

	std::vector<std::uint8_t> Levels;
	if (Input.Terrain.IsValid())
	{
		// Cell (I, J)'s center in Unreal XY (rows count from Max.Y, see above).
		const double MaxSlope = std::tan(FMath::DegreesToRadians(static_cast<double>(Input.Terrain.MaxWalkableSlopeDeg)));
		Levels.assign(static_cast<std::size_t>(Width) * static_cast<std::size_t>(Height), std::uint8_t{0});
		int32 Cliffs = 0;
		TMap<int32, int32> CellsPerLevel;
		for (int32 J = 0; J < Height; ++J)
		{
			const double Y = Input.Bounds.Max.Y - (static_cast<double>(J) + 0.5) * Cell;
			for (int32 I = 0; I < Width; ++I)
			{
				const double X = Input.Bounds.Min.X + (static_cast<double>(I) + 0.5) * Cell;
				const thalassa::sim::nav::Cell C{I, J};
				const int32 Level = Input.Terrain.LevelAt(X, Y);
				Levels[Grid.index_of(C)] = static_cast<std::uint8_t>(Level);
				++CellsPerLevel.FindOrAdd(Level);
				if (Input.Terrain.SlopeAt(X, Y, Cell) > MaxSlope && Grid.free(C))
				{
					Grid.set_blocked(C, true);
					++Cliffs;
				}
			}
		}
		CellsPerLevel.KeySort(TLess<int32>());
		FString PerLevel;
		for (const TPair<int32, int32>& Pair : CellsPerLevel)
		{
			PerLevel += FString::Printf(TEXT("%slevel %d: %d"), PerLevel.IsEmpty() ? TEXT("") : TEXT(", "), Pair.Key, Pair.Value);
		}
		UE_LOG(LogThalassa, Log, TEXT("Thalassa nav bake: terrain cells %s; %d cliff cells blocked"), *PerLevel, Cliffs);
	}
	return NavMap::create(std::move(Grid), std::move(ClassRadiiMeters), std::move(Levels));
}
