// Unreal automation tests for baking a navigation map from a level (Core/ThalassaNavMapBake.h) and for a local match
// routing on the baked map. Run headless:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "Core/ThalassaNavMapBake.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "thalassa/bridge/coordinate_conversion.hpp"

namespace
{
	constexpr int32 kMeleeCreep = 104;

	FBox2D MakeBox2D(double MinX, double MinY, double MaxX, double MaxY)
	{
		return FBox2D(FVector2D(MinX, MinY), FVector2D(MaxX, MaxY));
	}

	bool BlockedAt(const thalassa::sim::nav::NavGrid& Grid, double X, double Y)
	{
		const thalassa::core::math::Vec3 P = thalassa::bridge::to_thalassa(thalassa::bridge::UnrealVector{X, Y, 0.0});
		const std::optional<thalassa::sim::nav::Cell> Cell = Grid.to_cell(P);
		return !Cell || Grid.blocked(*Cell);
	}

	int32 CountBlocked(const thalassa::sim::nav::NavGrid& Grid)
	{
		int32 Count = 0;
		for (std::size_t I = 0; I < Grid.cell_count(); ++I)
		{
			Count += Grid.blocked(Grid.cell_of(I)) ? 1 : 0;
		}
		return Count;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaNavBakeGeometryTest, "Thalassa.Nav.BakeGeometry", kThalassaTestFlags)
bool FThalassaNavBakeGeometryTest::RunTest(const FString& Parameters)
{
	FThalassaNavBakeInput Input;
	Input.Bounds = MakeBox2D(-1000.0, -500.0, 1000.0, 1500.0);  // 40 x 40 cells of 50 cm
	Input.Blockers.Add(MakeBox2D(0.0, 200.0, 100.0, 300.0));    // aligned to cells: exactly 2 x 2 cells
	Input.Blockers.Add(MakeBox2D(-505.0, -100.0, -495.0, -90.0));  // 10 cm wide, across a cell edge: 2 x 1 cells
	Input.Blockers.Add(MakeBox2D(5000.0, 0.0, 6000.0, 100.0));  // outside the bounds: nothing

	const auto Map = BakeThalassaNavMap(Input, 50.0f, {0.5});
	if (!TestTrue(TEXT("baked"), Map != nullptr))
	{
		return false;
	}
	const thalassa::sim::nav::NavGrid& Grid = Map->base();
	TestEqual(TEXT("width"), Grid.width(), 40);
	TestEqual(TEXT("height"), Grid.height(), 40);
	TestEqual(TEXT("cell size in meters"), Grid.cell_size(), 0.5);
	// Thalassa's Y is Unreal's -Y: the grid's minimum corner is the bounds' (Min.X, Max.Y) corner.
	TestEqual(TEXT("origin x"), Grid.origin_x(), -10.0);
	TestEqual(TEXT("origin y"), Grid.origin_y(), -15.0);
	TestEqual(TEXT("one extra size class"), static_cast<int32>(Map->class_count()), 2);

	TestEqual(TEXT("blocked cells: 4 + 2"), CountBlocked(Grid), 6);
	TestTrue(TEXT("aligned wall blocks its cells"), BlockedAt(Grid, 25.0, 225.0) && BlockedAt(Grid, 75.0, 275.0));
	TestFalse(TEXT("cell touching the wall's +X edge stays free"), BlockedAt(Grid, 125.0, 250.0));
	TestFalse(TEXT("cell touching the wall's +Y edge stays free"), BlockedAt(Grid, 50.0, 325.0));
	TestTrue(TEXT("thin wall blocks both cells it overlaps"), BlockedAt(Grid, -510.0, -95.0) && BlockedAt(Grid, -490.0, -95.0));
	TestFalse(TEXT("free cell"), BlockedAt(Grid, 500.0, 500.0));

	const auto Again = BakeThalassaNavMap(Input, 50.0f, {0.5});
	TestTrue(TEXT("same input, same map"), Again != nullptr && Again->hash() == Map->hash());

	FString Error;
	TestTrue(TEXT("no bounds: refused"), BakeThalassaNavMap(FThalassaNavBakeInput{}, 50.0f, {}, &Error) == nullptr && !Error.IsEmpty());
	TestTrue(TEXT("zero cell size: refused"), BakeThalassaNavMap(Input, 0.0f, {}) == nullptr);
	TestTrue(TEXT("more than kMaxDimension cells per side: refused"), BakeThalassaNavMap(Input, 0.1f, {}) == nullptr);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaNavBakeFromLevelTest, "Thalassa.Nav.BakeFromLevelRoutesAroundWall", kThalassaTestFlags)
bool FThalassaNavBakeFromLevelTest::RunTest(const FString& Parameters)
{
	const FThalassaNavBakeSettings Settings;  // 50 cm cells, size classes from the GameData's unit radii
	FThalassaTestWorld Test(TEXT("ThalassaNavBakeTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Sim))
	{
		return false;
	}
	TestFalse(TEXT("no tagged floor: no map"), Sim->BakeNavMapFromLevel(Settings));

	(void)Test.SpawnBox(FVector(0.0, 1000.0, -50.0), FVector(3000.0, 3000.0, 50.0), Settings.BoundsTag);
	const FBox2D Wall = MakeBox2D(-1000.0, 900.0, 1000.0, 1100.0);
	(void)Test.SpawnBox(FVector(0.0, 1000.0, 100.0), FVector(1000.0, 100.0, 100.0), Settings.BlockerTag);
	(void)Test.SpawnBox(FVector(0.0, 0.0, 0.0), FVector(5000.0, 5000.0, 10.0), TEXT("Untagged"));  // ignored
	if (!TestTrue(TEXT("baked from the tagged floor and wall"), Sim->BakeNavMapFromLevel(Settings)))
	{
		return false;
	}

	// The creep walks from one side of the wall to the other: with the map it must go around, without it it walks
	// straight through (which proves the check below can fail).
	const FVector Goal(0.0, 2000.0, 0.0);
	const auto Walk = [&](bool& bOutCrossedWall) -> float
	{
		Sim->StartMatch(7);
		const FThalassaEntityHandle Creep = Sim->SpawnUnitFromDef(kMeleeCreep, FVector::ZeroVector, 1, 0);
		Sim->MoveUnitTo(Creep, Goal, 600.0f);
		bOutCrossedWall = false;
		for (int32 T = 0; T < 60 * 20; ++T)
		{
			Sim->StepTicks(1);
			const FVector P = Sim->GetEntityTransform(Creep).GetLocation();
			bOutCrossedWall |= Wall.IsInside(FVector2D(P.X, P.Y));
		}
		return static_cast<float>(FVector::Dist2D(Sim->GetEntityTransform(Creep).GetLocation(), Goal));
	};

	bool bCrossed = true;
	const float Distance = Walk(bCrossed);
	TestFalse(TEXT("with the map the creep never enters the wall"), bCrossed);
	TestTrue(FString::Printf(TEXT("with the map the creep arrives (%.0f cm off)"), Distance), Distance <= 100.0f);

	Sim->ClearNavMap();
	bool bCrossedWithoutMap = false;
	(void)Walk(bCrossedWithoutMap);
	TestTrue(TEXT("without a map the creep walks through the wall"), bCrossedWithoutMap);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
