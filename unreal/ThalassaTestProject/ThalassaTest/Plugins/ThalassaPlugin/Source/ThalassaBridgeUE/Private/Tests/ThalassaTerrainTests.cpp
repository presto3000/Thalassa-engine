// Unreal automation tests of high ground in a level (Core/ThalassaTerrain.h, docs/fog_of_war.md F1c-2b): the height
// field, the terrain actor and its mesh, the nav bake's terrain levels and cliffs, the presenter standing units on the
// drawn ground. Run headless:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa.Terrain; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include <cmath>
#include <optional>
#include <queue>
#include <vector>

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "Core/ThalassaNavMapBake.h"
#include "Core/ThalassaTerrain.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "EngineUtils.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Presentation/ThalassaCameraPawn.h"
#include "Presentation/ThalassaDayNightLighting.h"
#include "Presentation/ThalassaPresenterComponent.h"
#include "Presentation/ThalassaUnitActor.h"
#include "thalassa/bridge/coordinate_conversion.hpp"

namespace ThalassaTerrainTests
{
	// A 40 x 20 m field (50 cm samples, Unreal X from -2000 to 2000, Y from -1000 to 1000): low ground (0) in the west,
	// a plateau (150 cm, one level) in the east behind a 150 cm wide cliff (45 degrees), and a ramp (15 degrees, 10 m
	// long) in the middle rows |Y| < 300 where the cliff is not.
	double ShapeAt(double X, double Y)
	{
		if (std::abs(Y) < 300.0)
		{
			return 150.0 * FMath::Clamp((X + 500.0) / 1000.0, 0.0, 1.0);
		}
		return 150.0 * FMath::Clamp((X - 300.0) / 150.0, 0.0, 1.0);
	}

	FThalassaHeightField MakeField()
	{
		FThalassaHeightField Field;
		Field.OriginCm = FVector2D(-2000.0, -1000.0);
		Field.SpacingCm = 50.0f;
		Field.Columns = 81;
		Field.Rows = 41;
		Field.LevelHeightCm = 150.0f;
		Field.MaxWalkableSlopeDeg = 40.0f;
		for (int32 J = 0; J < Field.Rows; ++J)
		{
			for (int32 I = 0; I < Field.Columns; ++I)
			{
				Field.Heights.Add(static_cast<float>(ShapeAt(-2000.0 + 50.0 * I, -1000.0 + 50.0 * J)));
			}
		}
		return Field;
	}

	AThalassaTerrain* SpawnTerrain(FThalassaTestWorld& Test, FName Tag = NAME_None)
	{
		AThalassaTerrain* Terrain = Test.World->SpawnActor<AThalassaTerrain>(AThalassaTerrain::StaticClass(), FTransform::Identity);
		if (Terrain)
		{
			Terrain->Field = MakeField();
			Terrain->RebuildMesh();
			if (!Tag.IsNone())
			{
				Terrain->Tags.Add(Tag);
			}
		}
		return Terrain;
	}

	std::optional<thalassa::sim::nav::Cell> CellAt(const thalassa::sim::nav::NavGrid& Grid, double X, double Y)
	{
		return Grid.to_cell(thalassa::bridge::to_thalassa(thalassa::bridge::UnrealVector{X, Y, 0.0}));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHeightFieldTest, "Thalassa.Terrain.HeightField", kThalassaTestFlags)
bool FThalassaHeightFieldTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaTerrainTests;
	const FThalassaHeightField Field = MakeField();
	if (!TestTrue(TEXT("valid"), Field.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("bounds"), Field.GetBounds(), FBox2D(FVector2D(-2000.0, -1000.0), FVector2D(2000.0, 1000.0)));
	TestEqual(TEXT("a sample's height"), Field.HeightAt(1000.0, 500.0), 150.0);
	TestEqual(TEXT("low ground"), Field.HeightAt(-1500.0, 500.0), 0.0);
	TestEqual(TEXT("between samples on the ramp (linear there)"), Field.HeightAt(10.0, 0.0), 76.5, 1.0e-9);
	TestEqual(TEXT("beyond the grid the edge continues"), Field.HeightAt(5000.0, 5000.0), 150.0);
	// Inside one quad the surface is its two triangles: a point over the diagonal of a quad with one raised corner.
	FThalassaHeightField Quad;
	Quad.Columns = Quad.Rows = 2;
	Quad.SpacingCm = 100.0f;
	Quad.Heights = {0.0f, 0.0f, 0.0f, 100.0f};  // (1, 1) raised
	TestEqual(TEXT("on the diagonal"), Quad.HeightAt(50.0, 50.0), 50.0, 1.0e-9);
	TestEqual(TEXT("in the lower triangle"), Quad.HeightAt(75.0, 25.0), 25.0, 1.0e-9);
	TestEqual(TEXT("in the upper triangle"), Quad.HeightAt(25.0, 75.0), 25.0, 1.0e-9);

	TestEqual(TEXT("ramp slope"), Field.SlopeAt(0.0, 0.0, 50.0), 0.15, 1.0e-9);
	TestEqual(TEXT("cliff slope"), Field.SlopeAt(375.0, 600.0, 50.0), 1.0, 1.0e-9);
	TestEqual(TEXT("flat"), Field.SlopeAt(-1500.0, 600.0, 50.0), 0.0);
	TestEqual(TEXT("low ground is level 0"), Field.LevelAt(-1500.0, 0.0), 0);
	TestEqual(TEXT("the plateau is level 1"), Field.LevelAt(1500.0, 0.0), 1);
	TestEqual(TEXT("the ramp's upper half counts as up"), Field.LevelAt(100.0, 0.0), 1);
	TestEqual(TEXT("its lower half as down"), Field.LevelAt(-100.0, 0.0), 0);

	// A camera ray looking down at 50 degrees hits the plateau where HeightAt says the ground is.
	AThalassaTerrain* Probe = NewObject<AThalassaTerrain>();
	Probe->Field = Field;
	const FVector Target(1200.0, 400.0, 150.0);
	const FVector Direction = FVector(1.0, 0.0, -FMath::Tan(FMath::DegreesToRadians(50.0))).GetSafeNormal();
	FVector Hit;
	TestTrue(TEXT("the ray hits"), Probe->IntersectRay(Target - Direction * 3000.0, Direction, Hit));
	TestTrue(FString::Printf(TEXT("where it aims (%s)"), *Hit.ToString()), Hit.Equals(Target, 0.01));
	TestEqual(TEXT("on the surface"), Hit.Z, Field.HeightAt(Hit.X, Hit.Y), 0.01);
	// A low ray from the west meets the cliff's face (its height grows 1 cm per cm from X = 300 to 450).
	const FVector Low = FVector(1.0, 0.0, -0.01).GetSafeNormal();
	TestTrue(TEXT("a low ray hits too"), Probe->IntersectRay(FVector(-1000.0, 600.0, 120.0), Low, Hit));
	TestTrue(FString::Printf(TEXT("on the cliff's face (%s)"), *Hit.ToString()), FMath::IsNearlyEqual(Hit.X, 406.0, 1.0));
	TestFalse(TEXT("a ray pointing up misses"), Probe->IntersectRay(FVector::ZeroVector, FVector(0.0, 0.0, 1.0), Hit));

	const FThalassaHeightField Empty;
	TestFalse(TEXT("an empty field is not valid"), Empty.IsValid());
	TestEqual(TEXT("and flat"), Empty.HeightAt(10.0, 10.0), 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaTerrainActorTest, "Thalassa.Terrain.ActorLiftsAndPicks", kThalassaTestFlags)
bool FThalassaTerrainActorTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaTerrainTests;
	{
		FThalassaTestWorld Flat(TEXT("ThalassaFlatTerrainTest"));
		FVector Point;
		TestNull(TEXT("a flat level has no terrain"), AThalassaTerrain::Find(Flat.World));
		TestEqual(TEXT("nothing is lifted"), ThalassaTerrain::Lift(Flat.World, FVector(1.0, 2.0, 3.0)), FVector(1.0, 2.0, 3.0));
		TestFalse(TEXT("clicks use the old ways"),
		          ThalassaTerrain::IntersectGround(Flat.World, FVector(0.0, 0.0, 1000.0), FVector(0.0, 0.0, -1.0), Point));
	}
	FThalassaTestWorld Test(TEXT("ThalassaTerrainActorTest"));
	AThalassaTerrain* Terrain = SpawnTerrain(Test);
	if (!TestNotNull(TEXT("terrain"), Terrain))
	{
		return false;
	}
	TestEqual(TEXT("found"), AThalassaTerrain::Find(Test.World), Terrain);
	TestEqual(TEXT("80 x 40 quads in 64-quad tiles: 2 x 1 sections"), Terrain->GetMeshSectionCount(), 2);
	Terrain->TileQuads = 16;
	Terrain->RebuildMesh();
	TestEqual(TEXT("16-quad tiles: 5 x 3 sections"), Terrain->GetMeshSectionCount(), 15);
	TestEqual(TEXT("a ground point lifted onto the plateau"), ThalassaTerrain::Lift(Test.World, FVector(1500.0, 0.0, 0.0)),
	          FVector(1500.0, 0.0, 150.0));
	TestEqual(TEXT("an offset above the ground stays"), ThalassaTerrain::Lift(Test.World, FVector(-1500.0, 0.0, 30.0)).Z, 30.0);
	FVector Ground;
	TestTrue(TEXT("a click hits the terrain"),
	         ThalassaTerrain::IntersectGround(Test.World, FVector(1500.0, 200.0, 2000.0), FVector(0.0, 0.0, -1.0), Ground));
	TestEqual(TEXT("the simulation's ground point (Z = 0)"), Ground, FVector(1500.0, 200.0, 0.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaNavBakeTerrainTest, "Thalassa.Nav.BakeTerrainLevelsAndCliffs", kThalassaTestFlags)
bool FThalassaNavBakeTerrainTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaTerrainTests;
	using thalassa::sim::nav::Cell;
	FThalassaNavBakeInput Input;
	Input.Terrain = MakeField();
	Input.Bounds = Input.Terrain.GetBounds();
	const auto Map = BakeThalassaNavMap(Input, 50.0f, {});
	if (!TestTrue(TEXT("baked"), Map != nullptr) || !TestTrue(TEXT("with terrain levels"), Map->has_levels()))
	{
		return false;
	}
	const thalassa::sim::nav::NavGrid& Grid = Map->base();
	const auto LevelAt = [&](double X, double Y) { const auto C = CellAt(Grid, X, Y); return C ? static_cast<int32>(Map->level(*C)) : -1; };
	const auto FreeAt = [&](double X, double Y) { const auto C = CellAt(Grid, X, Y); return C && Grid.free(*C); };
	TestEqual(TEXT("low ground: level 0"), LevelAt(-1500.0, 600.0), 0);
	TestEqual(TEXT("plateau: level 1"), LevelAt(1500.0, 600.0), 1);
	TestFalse(TEXT("the cliff is blocked"), FreeAt(375.0, 600.0));
	TestTrue(TEXT("the ramp is walkable"), FreeAt(0.0, 0.0) && FreeAt(-400.0, 100.0) && FreeAt(400.0, -100.0));
	TestTrue(TEXT("the flat ground too"), FreeAt(-1500.0, 600.0) && FreeAt(1500.0, 600.0));

	// The ramp is the only way up: a flood fill from the low ground reaches the plateau, and does not once the ramp's
	// cells are blocked.
	const auto Reaches = [&](const thalassa::sim::nav::NavGrid& G)
	{
		const std::optional<Cell> Start = CellAt(G, -1800.0, 800.0);
		const std::optional<Cell> Goal = CellAt(G, 1800.0, 800.0);
		std::vector<uint8> Seen(G.cell_count(), 0);
		std::queue<Cell> Open;
		Open.push(*Start);
		Seen[G.index_of(*Start)] = 1;
		while (!Open.empty())
		{
			const Cell C = Open.front();
			Open.pop();
			if (C == *Goal)
			{
				return true;
			}
			for (const Cell N : {Cell{C.x + 1, C.y}, Cell{C.x - 1, C.y}, Cell{C.x, C.y + 1}, Cell{C.x, C.y - 1}})
			{
				if (G.free(N) && !Seen[G.index_of(N)])
				{
					Seen[G.index_of(N)] = 1;
					Open.push(N);
				}
			}
		}
		return false;
	};
	TestTrue(TEXT("up the ramp"), Reaches(Grid));
	thalassa::sim::nav::NavGrid NoRamp = Grid;
	(void)NoRamp.block_rect(-10.0, -3.0, 10.0, 3.0);  // Thalassa meters: the ramp's rows
	TestFalse(TEXT("no way up without the ramp"), Reaches(NoRamp));

	// From the level: the terrain actor tagged as bounds gives the same map.
	FThalassaTestWorld Test(TEXT("ThalassaNavBakeTerrainTest"));
	const FThalassaNavBakeSettings Settings;
	(void)SpawnTerrain(Test, Settings.BoundsTag);
	const FThalassaNavBakeInput Collected = CollectThalassaNavBakeInput(*Test.World, Settings);
	TestTrue(TEXT("collected the terrain"), Collected.Terrain.IsValid());
	TestEqual(TEXT("its field is the bounds"), Collected.Bounds, Input.Bounds);
	const auto FromLevel = BakeThalassaNavMap(Collected, 50.0f, {});
	TestTrue(TEXT("same map as from the input"), FromLevel && FromLevel->hash() == Map->hash());

	// Without terrain the bake is the flat one.
	FThalassaNavBakeInput FlatInput;
	FlatInput.Bounds = Input.Bounds;
	const auto Flat = BakeThalassaNavMap(FlatInput, 50.0f, {});
	TestTrue(TEXT("flat without terrain"), Flat && !Flat->has_levels() && Flat->hash() != Map->hash());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaTerrainPresenterTest, "Thalassa.Terrain.PresenterStandsUnitsOnTheGround", kThalassaTestFlags)
bool FThalassaTerrainPresenterTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaTerrainTests;
	FThalassaTestWorld Test(TEXT("ThalassaTerrainPresenterTest"));
	const AThalassaTerrain* Terrain = SpawnTerrain(Test);
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("terrain"), Terrain) || !TestNotNull(TEXT("world subsystem"), Local))
	{
		return false;
	}
	AActor* Owner = Test.World->SpawnActor<AActor>();
	UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);
	Presenter->RegisterComponent();
	Local->StartMatch(5);
	// A melee creep on the plateau walks down the ramp (no nav map: straight there).
	const FThalassaEntityHandle Creep = Local->SpawnUnitFromDef(104, FVector(1500.0, 0.0, 0.0), 0, 0);
	Presenter->Present(*Local);
	const AThalassaUnitActor* Actor = Presenter->FindActor(Creep);
	if (!TestNotNull(TEXT("drawn"), Actor))
	{
		return false;
	}
	TestEqual(TEXT("spawned on the plateau"), Actor->GetActorLocation().Z, 150.0, 0.01);
	Local->MoveUnitTo(Creep, FVector(-1500.0, 0.0, 0.0), 600.0f);
	bool bOnTheGround = true;
	bool bSeenHalfway = false;
	for (int32 Frame = 0; Frame < 60 * 15; ++Frame)
	{
		Local->AdvanceTime(1.0f / 60.0f);
		Presenter->Present(*Local);
		const FVector At = Actor->GetActorLocation();
		// The drawn height eases after the ground (GroundFollowSpeed): a few cm behind on a 15 % slope.
		bOnTheGround &= FMath::IsNearlyEqual(At.Z, Terrain->Field.HeightAt(At.X, At.Y), 5.0);
		bSeenHalfway |= At.Z > 30.0 && At.Z < 120.0;
	}
	TestTrue(TEXT("every frame on the drawn ground (within 5 cm)"), bOnTheGround);
	TestTrue(TEXT("walked down the slope"), bSeenHalfway);
	TestEqual(TEXT("arrived on the low ground"), Actor->GetActorLocation().Z, 0.0, 0.01);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaTerrainProjectileTest, "Thalassa.Terrain.ProjectilesArcOffTheHighGround", kThalassaTestFlags)
bool FThalassaTerrainProjectileTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaTerrainTests;
	FThalassaTestWorld Test(TEXT("ThalassaTerrainProjectileTest"));
	const AThalassaTerrain* Terrain = SpawnTerrain(Test);
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("terrain"), Terrain) || !TestNotNull(TEXT("world subsystem"), Local))
	{
		return false;
	}
	AActor* Owner = Test.World->SpawnActor<AActor>();
	UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);
	Presenter->RegisterComponent();
	Local->StartMatch(6);
	// A shooter on the plateau (behind the cliff at X 300..450) and a target that never dies on the low ground below.
	(void)Local->SpawnUnit(FVector(900.0, 600.0, 0.0), 0, 0, 1000.0f, 1.0f, 1500.0f, 0.5f);
	(void)Local->SpawnUnit(FVector(-300.0, 600.0, 0.0), 1, 1, 1.0e6f, 0.0f, 0.0f, 1.0f);
	bool bSeenPastTheCliff = false;
	bool bAlwaysBetween = true;
	for (int32 Frame = 0; Frame < 60 * 2; ++Frame)
	{
		Local->AdvanceTime(1.0f / 60.0f);
		Presenter->Present(*Local);
		for (TActorIterator<AThalassaUnitActor> It(Test.World); It; ++It)
		{
			if (!It->bIsProjectile || It->IsHidden())
			{
				continue;
			}
			const FVector At = It->GetActorLocation();
			bAlwaysBetween &= At.Z >= -0.01 && At.Z <= 150.01;
			// Over the low ground, still far from the target: on its way down, not dropped to the ground at the cliff.
			bSeenPastTheCliff |= At.X < 250.0 && At.X > 0.0 && At.Z > 20.0;
		}
	}
	TestTrue(TEXT("between the shooter's and the target's heights"), bAlwaysBetween);
	TestTrue(TEXT("a shot past the cliff is still in the air"), bSeenPastTheCliff);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaTerrainCameraTest, "Thalassa.Terrain.CameraFollowsTheGround", kThalassaTestFlags)
bool FThalassaTerrainCameraTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaTerrainTests;
	FThalassaTestWorld Test(TEXT("ThalassaTerrainCameraTest"));
	(void)SpawnTerrain(Test);
	AThalassaCameraPawn* Camera = Test.World->SpawnActor<AThalassaCameraPawn>(FVector(1500.0, 0.0, 0.0), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("camera"), Camera))
	{
		return false;
	}
	for (int32 Frame = 0; Frame < 120; ++Frame)
	{
		Camera->FollowGround(1.0f / 60.0f);
	}
	TestEqual(TEXT("over the plateau the focus rises to it"), Camera->GetActorLocation().Z, 150.0, 1.0);
	Camera->FocusOn(FVector(-1500.0, 0.0, 0.0));
	Camera->FollowGround(1.0f / 60.0f);
	const double Easing = Camera->GetActorLocation().Z;
	TestTrue(FString::Printf(TEXT("then eases down, not in one frame (%.1f)"), Easing), Easing > 50.0 && Easing < 150.0);
	for (int32 Frame = 0; Frame < 120; ++Frame)
	{
		Camera->FollowGround(1.0f / 60.0f);
	}
	TestEqual(TEXT("down on the low ground"), Camera->GetActorLocation().Z, 0.0, 1.0);
	Camera->GroundFollowSpeed = 0.0f;
	Camera->FocusOn(FVector(1500.0, 0.0, 0.0));
	Camera->FollowGround(1.0f);
	TestEqual(TEXT("following off: stays"), Camera->GetActorLocation().Z, 0.0, 1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaTerrainStepsTest, "Thalassa.Terrain.UnitsWalkUpTheSteps", kThalassaTestFlags)
bool FThalassaTerrainStepsTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaTerrainTests;
	FThalassaTestWorld Test(TEXT("ThalassaTerrainStepsTest"));
	AThalassaTerrain* Terrain = SpawnTerrain(Test);
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("terrain"), Terrain) || !TestNotNull(TEXT("world subsystem"), Local))
	{
		return false;
	}
	// Ten steps over the test field's ramp (X -500..500 rises 0..150 cm), going down towards -X: step K's top is the
	// slope's height at its upper edge.
	for (int32 K = 0; K < 10; ++K)
	{
		FThalassaTerrainStep Step;
		Step.CenterCm = FVector2D(450.0 - 100.0 * K, 0.0);
		Step.YawDeg = 180.0f;  // X points down the ramp (-X)
		Step.HalfSizeCm = FVector2D(50.0, 280.0);
		Step.TopCm = 150.0f - 15.0f * K;
		Step.DepthCm = 40.0f;
		Terrain->Steps.Add(Step);
	}
	Terrain->StepMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Terrain->RebuildMesh();
	TestEqual(TEXT("ten steps drawn"), Terrain->GetDrawnStepCount(), 10);
	TestEqual(TEXT("on a step: its top"), Terrain->GroundAt(-140.0, 100.0), 60.0, 1.0e-6);  // step 6: X -200..-100
	TestEqual(TEXT("the slope under it is lower"), Terrain->Field.HeightAt(-140.0, 100.0), 54.0, 1.0e-6);
	TestEqual(TEXT("beside the steps: the field"), Terrain->GroundAt(-140.0, 600.0), Terrain->Field.HeightAt(-140.0, 600.0));
	TestTrue(TEXT("a rotated step covers its own box only"),
	         Terrain->Steps[0].Covers(450.0, 270.0) && !Terrain->Steps[0].Covers(450.0, 290.0) && !Terrain->Steps[0].Covers(390.0, 0.0));

	AActor* Owner = Test.World->SpawnActor<AActor>();
	UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);
	Presenter->RegisterComponent();
	Local->StartMatch(8);
	const FThalassaEntityHandle Creep = Local->SpawnUnitFromDef(104, FVector(-900.0, 0.0, 0.0), 0, 0);
	Presenter->Present(*Local);
	const AThalassaUnitActor* Actor = Presenter->FindActor(Creep);
	if (!TestNotNull(TEXT("drawn"), Actor))
	{
		return false;
	}
	Local->MoveUnitTo(Creep, FVector(-150.0, 0.0, 0.0), 300.0f);  // up four steps, stops on step 6 (top 60 cm)
	bool bNeverUnderTheSlope = true;
	for (int32 Frame = 0; Frame < 60 * 6; ++Frame)
	{
		Local->AdvanceTime(1.0f / 60.0f);
		Presenter->Present(*Local);
		const FVector At = Actor->GetActorLocation();
		bNeverUnderTheSlope &= At.Z >= Terrain->Field.HeightAt(At.X, At.Y) - 5.0;
	}
	TestTrue(TEXT("never below the slope"), bNeverUnderTheSlope);
	TestEqual(TEXT("standing on the step's top, not on the slope under it"), Actor->GetActorLocation().Z, 60.0, 0.5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaDayNightLightingTest, "Thalassa.Presentation.DayNightLighting", kThalassaTestFlags)
bool FThalassaDayNightLightingTest::RunTest(const FString& Parameters)
{
	FThalassaTestWorld Test(TEXT("ThalassaDayNightLightingTest"));
	AThalassaDayNightLighting* Lighting = Test.World->SpawnActor<AThalassaDayNightLighting>();
	if (!TestNotNull(TEXT("lighting"), Lighting))
	{
		return false;
	}
	Lighting->Sun = Test.World->SpawnActor<ADirectionalLight>();
	Lighting->Sky = Test.World->SpawnActor<ASkyLight>();
	Lighting->Fog = Test.World->SpawnActor<AExponentialHeightFog>();
	Lighting->PostProcess = Test.World->SpawnActor<APostProcessVolume>();
	if (!TestTrue(TEXT("lights"), Lighting->Sun && Lighting->Sky && Lighting->Fog && Lighting->PostProcess))
	{
		return false;
	}
	const auto SunIntensity = [&] { return Lighting->Sun->GetLightComponent()->Intensity; };
	Lighting->Update(false, 0.0f);
	TestEqual(TEXT("day: the day's sun"), SunIntensity(), Lighting->Day.SunIntensity, 1.0e-4f);
	TestEqual(TEXT("day: its exposure"), Lighting->PostProcess->Settings.AutoExposureBias, Lighting->Day.ExposureBias, 1.0e-4f);
	Lighting->Update(true, Lighting->TransitionSeconds * 0.5f);
	TestEqual(TEXT("halfway into the night"), Lighting->GetNightAlpha(), 0.5f, 1.0e-4f);
	TestTrue(TEXT("the sun dims on the way"), SunIntensity() < Lighting->Day.SunIntensity && SunIntensity() > Lighting->Night.SunIntensity);
	Lighting->Update(true, Lighting->TransitionSeconds);
	TestEqual(TEXT("night: the moon"), SunIntensity(), Lighting->Night.SunIntensity, 1.0e-4f);
	TestEqual(TEXT("night: its fog"), Lighting->Fog->GetComponent()->FogDensity, Lighting->Night.FogDensity, 1.0e-4f);
	TestEqual(TEXT("night: its tint"), Lighting->PostProcess->Settings.SceneColorTint, Lighting->Night.SceneTint);
	Lighting->Update(false, Lighting->TransitionSeconds * 2.0f);
	TestEqual(TEXT("and back to day"), Lighting->GetNightAlpha(), 0.0f);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
