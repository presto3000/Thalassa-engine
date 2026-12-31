// Unreal automation tests for the minimap (Presentation/ThalassaMinimap.h, UThalassaMinimapWidget,
// UThalassaMinimapIconComponent; design in docs/minimap.md): projection orientation, map square layout and
// widget point -> world, where the bounds come from, terrain raster orientation, unit markers / viewer relations,
// the throttled unit refresh and its icons, actor icon components, the configured Widget Blueprint, element widgets
// (heroes, selection frames, border) and local pings, segment clipping.
// Drawing and mouse input need a window and are not covered here. Run headless:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "Engine/Texture2D.h"
#include "HAL/PlatformTime.h"
#include "UObject/Package.h"

#include "Core/ThalassaNavMapBake.h"
#include "Core/ThalassaSimQueries.h"
#include "Framework/ThalassaPlayerControllerBase.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Net/ThalassaNetPlayerController.h"
#include "Presentation/ThalassaMinimap.h"
#include "Presentation/ThalassaMinimapElementWidget.h"
#include "Presentation/ThalassaMinimapBackground.h"
#include "Presentation/ThalassaMinimapIconComponent.h"
#include "Presentation/ThalassaMinimapWidget.h"
#include "Presentation/ThalassaPresenterComponent.h"
#include "Presentation/ThalassaUnitActor.h"
#include "thalassa/bridge/coordinate_conversion.hpp"
#include "thalassa/sim/nav/nav_grid.hpp"

namespace
{
	bool MinimapNearlyEqual(const FVector2D& A, const FVector2D& B)
	{
		return A.Equals(B, 1e-6);
	}

	bool MinimapBoxNearlyEqual(const FBox2D& A, const FBox2D& B)
	{
		return A.bIsValid && B.bIsValid && A.Min.Equals(B.Min, 1e-3) && A.Max.Equals(B.Max, 1e-3);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMinimapProjectionTest, "Thalassa.Minimap.Projection", kThalassaTestFlags)
bool FThalassaMinimapProjectionTest::RunTest(const FString& Parameters)
{
	// A 1000 x 500 box is padded to a 1000 x 1000 square around its center.
	const FThalassaMinimapProjection P = FThalassaMinimapProjection::FromBounds(FBox2D(FVector2D(0.0, 0.0), FVector2D(1000.0, 500.0)));
	TestTrue(TEXT("valid"), P.IsValid());
	TestTrue(TEXT("padded to a square around the center"),
	         MinimapBoxNearlyEqual(P.WorldBounds, FBox2D(FVector2D(0.0, -250.0), FVector2D(1000.0, 750.0))));

	// Oriented like the camera (looks along +X): +X world is up, +Y world is right.
	TestTrue(TEXT("max X, min Y = top left"), MinimapNearlyEqual(P.WorldToUV(FVector(1000.0, -250.0, 0.0)), FVector2D(0.0, 0.0)));
	TestTrue(TEXT("min X, max Y = bottom right"), MinimapNearlyEqual(P.WorldToUV(FVector(0.0, 750.0, 0.0)), FVector2D(1.0, 1.0)));
	TestTrue(TEXT("center"), MinimapNearlyEqual(P.WorldToUV(FVector(500.0, 250.0, 99.0)), FVector2D(0.5, 0.5)));
	const FVector2D Lower = P.WorldToUV(FVector(100.0, 0.0, 0.0));
	const FVector2D Higher = P.WorldToUV(FVector(900.0, 0.0, 0.0));
	TestTrue(TEXT("larger X is higher up (smaller V)"), Higher.Y < Lower.Y);

	const FVector World(321.0, 123.0, 0.0);
	TestTrue(TEXT("round trip"), P.UVToWorld(P.WorldToUV(World)).Equals(World, 1e-6));
	TestEqual(TEXT("UVToWorld is on the ground"), P.UVToWorld(FVector2D(0.3, 0.7)).Z, 0.0);

	TestFalse(TEXT("invalid box: invalid projection"), FThalassaMinimapProjection::FromBounds(FBox2D(ForceInit)).IsValid());
	TestFalse(TEXT("empty box: invalid projection"),
	          FThalassaMinimapProjection::FromBounds(FBox2D(FVector2D(5.0, 5.0), FVector2D(5.0, 5.0))).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMinimapLayoutTest, "Thalassa.Minimap.LayoutAndInput", kThalassaTestFlags)
bool FThalassaMinimapLayoutTest::RunTest(const FString& Parameters)
{
	using ThalassaMinimap::GetMapRect;
	TestTrue(TEXT("square widget: the whole widget"),
	         MinimapBoxNearlyEqual(GetMapRect(FVector2D(256.0, 256.0), FMargin(0.0f)), FBox2D(FVector2D(0.0, 0.0), FVector2D(256.0, 256.0))));
	TestTrue(TEXT("padding shrinks it"),
	         MinimapBoxNearlyEqual(GetMapRect(FVector2D(256.0, 256.0), FMargin(8.0f)), FBox2D(FVector2D(8.0, 8.0), FVector2D(248.0, 248.0))));
	TestTrue(TEXT("wide widget: a centered square"),
	         MinimapBoxNearlyEqual(GetMapRect(FVector2D(300.0, 200.0), FMargin(0.0f)), FBox2D(FVector2D(50.0, 0.0), FVector2D(250.0, 200.0))));
	// Left 10, top 20, right 30, bottom 0: 160 x 180 inside, a 160 square centered vertically in it.
	TestTrue(TEXT("asymmetric padding"),
	         MinimapBoxNearlyEqual(GetMapRect(FVector2D(200.0, 200.0), FMargin(10.0f, 20.0f, 30.0f, 0.0f)),
	                               FBox2D(FVector2D(10.0, 30.0), FVector2D(170.0, 190.0))));
	TestFalse(TEXT("nothing left: invalid"), GetMapRect(FVector2D(10.0, 10.0), FMargin(6.0f)).bIsValid);

	// Not in a world: no simulation, no tagged actors, so the bounds are FallbackWorldBounds.
	UThalassaMinimapWidget* Minimap = NewObject<UThalassaMinimapWidget>(GetTransientPackage());
	TestEqual(TEXT("default size"), Minimap->Size, 256.0f);
	TestTrue(TEXT("default corner"), Minimap->ScreenCorner == EThalassaMinimapCorner::BottomRight);
	TestTrue(TEXT("takes mouse input"), Minimap->GetVisibility() == ESlateVisibility::Visible);
	Minimap->FallbackWorldBounds = FBox2D(FVector2D(-1000.0, -1000.0), FVector2D(1000.0, 1000.0));
	Minimap->MapPadding = FMargin(10.0f);
	const FVector2D WidgetSize(220.0, 220.0);  // map square (10, 10) - (210, 210)

	FVector World;
	TestTrue(TEXT("center maps"), Minimap->LocalToWorld(FVector2D(110.0, 110.0), WidgetSize, false, World));
	TestTrue(TEXT("center of the map = center of the bounds"), World.Equals(FVector::ZeroVector, 1e-6));
	TestEqual(TEXT("bounds came from the fallback"), static_cast<int32>(Minimap->GetBoundsSource()),
	          static_cast<int32>(ThalassaMinimap::EBoundsSource::Fallback));
	TestTrue(TEXT("top-left corner of the map maps"), Minimap->LocalToWorld(FVector2D(10.0, 10.0), WidgetSize, false, World));
	TestTrue(TEXT("top-left = max X, min Y"), World.Equals(FVector(1000.0, -1000.0, 0.0), 1e-6));
	TestFalse(TEXT("on the frame (padding): no point"), Minimap->LocalToWorld(FVector2D(5.0, 100.0), WidgetSize, false, World));
	TestTrue(TEXT("off the map, clamped (dragging)"), Minimap->LocalToWorld(FVector2D(400.0, -50.0), WidgetSize, true, World));
	TestTrue(TEXT("clamped to the top-right corner"), World.Equals(FVector(1000.0, 1000.0, 0.0), 1e-6));
	TestFalse(TEXT("no cursor over it (no window): not over the minimap"), Minimap->IsCursorOverMinimap());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMinimapBoundsTest, "Thalassa.Minimap.BoundsSources", kThalassaTestFlags)
bool FThalassaMinimapBoundsTest::RunTest(const FString& Parameters)
{
	const FThalassaNavBakeSettings Settings;
	const FBox2D Fallback(FVector2D(-10.0, -10.0), FVector2D(10.0, 10.0));
	FThalassaTestWorld Test(TEXT("ThalassaMinimapBoundsTest"));
	ThalassaMinimap::EBoundsSource Source = ThalassaMinimap::EBoundsSource::None;

	TestTrue(TEXT("nothing in the level: the fallback"),
	         MinimapBoxNearlyEqual(ThalassaMinimap::ResolveWorldBounds(Test.World, nullptr, Settings.BoundsTag, Fallback, Source), Fallback) &&
	         Source == ThalassaMinimap::EBoundsSource::Fallback);
	TestFalse(TEXT("no fallback either: invalid"),
	          ThalassaMinimap::ResolveWorldBounds(Test.World, nullptr, Settings.BoundsTag, FBox2D(ForceInit), Source).bIsValid);
	TestTrue(TEXT("... source None"), Source == ThalassaMinimap::EBoundsSource::None);

	// The arena floor, tagged like in the generated levels.
	(void)Test.SpawnBox(FVector(0.0, 1000.0, -50.0), FVector(3000.0, 3000.0, 50.0), Settings.BoundsTag);
	const FBox2D Floor(FVector2D(-3000.0, -2000.0), FVector2D(3000.0, 4000.0));
	TestTrue(TEXT("tagged floor"),
	         MinimapBoxNearlyEqual(ThalassaMinimap::ResolveWorldBounds(Test.World, nullptr, Settings.BoundsTag, Fallback, Source), Floor) &&
	         Source == ThalassaMinimap::EBoundsSource::TaggedActors);

	// A nav map wins over the tagged actors: here it is baked from the same floor, so it covers the same box.
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestTrue(TEXT("baked"), Sim->BakeNavMapFromLevel(Settings)))
	{
		return false;
	}
	Sim->StartMatch(3);
	const FBox2D FromNav = ThalassaMinimap::ResolveWorldBounds(Test.World, Sim->GetPresentedSim(), TEXT("NoSuchTag"), Fallback, Source);
	TestTrue(TEXT("nav map extent"), MinimapBoxNearlyEqual(FromNav, Floor) && Source == ThalassaMinimap::EBoundsSource::NavMap);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMinimapBackgroundTest, "Thalassa.Minimap.LevelBackground", kThalassaTestFlags)
bool FThalassaMinimapBackgroundTest::RunTest(const FString& Parameters)
{
	FThalassaTestWorld Test(TEXT("ThalassaMinimapBackgroundTest"));
	UThalassaMinimapWidget* Minimap = NewObject<UThalassaMinimapWidget>(Test.World);
	Minimap->FallbackWorldBounds = FBox2D(FVector2D(-2000.0, -2000.0), FVector2D(2000.0, 2000.0));
	Minimap->RefreshProjection();
	TestNull(TEXT("no background in the level"), Minimap->GetBackgroundImage());
	TestFalse(TEXT("... no box"), Minimap->GetBackgroundUV().bIsValid);

	AThalassaMinimapBackground* Painted = Test.World->SpawnActor<AThalassaMinimapBackground>(FVector(1000.0, 0.0, 0.0), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("spawned"), Painted))
	{
		return false;
	}
	Painted->SizeCm = FVector2D(2000.0, 4000.0);
	TestNull(TEXT("without an image it is ignored"), AThalassaMinimapBackground::FindInWorld(Test.World));
	Painted->Image = UTexture2D::CreateTransient(4, 4);
	TestTrue(TEXT("found"), AThalassaMinimapBackground::FindInWorld(Test.World) == Painted);
	TestTrue(TEXT("world box centered on the actor, SizeCm wide"),
	         MinimapBoxNearlyEqual(Painted->GetWorldBox(), FBox2D(FVector2D(0.0, -2000.0), FVector2D(2000.0, 2000.0))));

	// The background is resolved with the bounds (once per world / nav map): a minimap made now picks it up.
	UThalassaMinimapWidget* Later = NewObject<UThalassaMinimapWidget>(Test.World);
	Later->FallbackWorldBounds = Minimap->FallbackWorldBounds;
	Later->RefreshProjection();
	TestTrue(TEXT("the widget uses its image"), Later->GetBackgroundImage() == Painted->Image);
	// The map square is world X -2000..2000 (V: top = max X), Y -2000..2000 (U). The image covers X 0..2000 (the top
	// half) and the whole Y range.
	const FBox2D UV = Later->GetBackgroundUV();
	TestTrue(TEXT("top half of the minimap"), UV.bIsValid && FMath::IsNearlyEqual(UV.Min.Y, 0.0, 1e-3) &&
	         FMath::IsNearlyEqual(UV.Max.Y, 0.5, 1e-3) && FMath::IsNearlyEqual(UV.Min.X, 0.0, 1e-3) && UV.Max.X > 0.999);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMinimapTerrainTest, "Thalassa.Minimap.TerrainRaster", kThalassaTestFlags)
bool FThalassaMinimapTerrainTest::RunTest(const FString& Parameters)
{
	namespace nav = thalassa::sim::nav;
	// 5 x 3 cells of 1 m from (-2 m, 1 m) in Thalassa space, two cells blocked.
	nav::NavGrid Grid(1.0, -2.0, 1.0, 5, 3);
	Grid.set_blocked(nav::Cell{4, 0}, true);
	Grid.set_blocked(nav::Cell{1, 2}, true);

	const FBox2D Bounds = ThalassaMinimap::GetNavGridBounds(Grid);
	TestTrue(TEXT("grid bounds in Unreal cm (Y flips)"),
	         MinimapBoxNearlyEqual(Bounds, FBox2D(FVector2D(-200.0, -400.0), FVector2D(300.0, -100.0))));

	const FColor Free(1, 2, 3);
	const FColor Blocked(200, 100, 50);
	TArray<FColor> Pixels;
	int32 Width = 0;
	int32 Height = 0;
	ThalassaMinimap::RasterizeNavGrid(Grid, Free, Blocked, Pixels, Width, Height);
	TestEqual(TEXT("width = cells along Thalassa Y"), Width, 3);
	TestEqual(TEXT("height = cells along Thalassa X"), Height, 5);
	TestEqual(TEXT("one pixel per cell"), Pixels.Num(), 15);
	if (Pixels.Num() != Width * Height)
	{
		return false;
	}

	// Every pixel drawn over Bounds in minimap orientation (row 0 = max X, column 0 = min Y) shows its cell.
	int32 BlockedPixels = 0;
	for (int32 Row = 0; Row < Height; ++Row)
	{
		for (int32 Col = 0; Col < Width; ++Col)
		{
			const double X = Bounds.Max.X - (Row + 0.5) * 100.0;
			const double Y = Bounds.Min.Y + (Col + 0.5) * 100.0;
			const std::optional<nav::Cell> Cell = Grid.to_cell(thalassa::bridge::to_thalassa(thalassa::bridge::UnrealVector{X, Y, 0.0}));
			const bool bPixelBlocked = Pixels[Row * Width + Col] == Blocked;
			BlockedPixels += bPixelBlocked ? 1 : 0;
			TestTrue(*FString::Printf(TEXT("pixel (%d, %d) matches its cell"), Col, Row),
			         Cell.has_value() && Grid.blocked(*Cell) == bPixelBlocked);
		}
	}
	TestEqual(TEXT("two blocked pixels"), BlockedPixels, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMinimapMarkersTest, "Thalassa.Minimap.UnitMarkersAndRelations", kThalassaTestFlags)
bool FThalassaMinimapMarkersTest::RunTest(const FString& Parameters)
{
	using ThalassaSimQueries::GetViewerRelation;
	TestTrue(TEXT("own"), GetViewerRelation(1, 0, 1, 0) == EThalassaViewerRelation::Own);
	TestTrue(TEXT("ally"), GetViewerRelation(3, 0, 1, 0) == EThalassaViewerRelation::Ally);
	TestTrue(TEXT("enemy"), GetViewerRelation(2, 1, 1, 0) == EThalassaViewerRelation::Enemy);
	TestTrue(TEXT("observer sees teams"), GetViewerRelation(2, 1, -1, -1) == EThalassaViewerRelation::ObservedTeam);
	TestTrue(TEXT("no team: neutral"), GetViewerRelation(-1, -1, 1, 0) == EThalassaViewerRelation::Neutral);

	UThalassaWorldSubsystem* Sim = NewObject<UThalassaWorldSubsystem>(GetTransientPackage());
	Sim->StartMatch(11);
	const FThalassaEntityHandle Archer = Sim->SpawnUnitFromDef(102, FVector(0.0, 0.0, 0.0), 1, 0);    // hero, ranged
	const FThalassaEntityHandle Ally = Sim->SpawnUnitFromDef(104, FVector(0.0, -300.0, 0.0), 3, 0);   // melee creep
	const FThalassaEntityHandle Enemy = Sim->SpawnUnitFromDef(104, FVector(0.0, 450.0, 0.0), 2, 1);
	TestTrue(TEXT("spawned"), Archer.IsValid() && Ally.IsValid() && Enemy.IsValid());

	TArray<FThalassaUnitMarker> Markers;
	ThalassaSimQueries::GetUnitMarkers(Sim->GetPresentedSim(), ThalassaSimQueries::kVisionAll, Markers);
	TestEqual(TEXT("four markers (the hero's courier too)"), Markers.Num(), 4);
	for (const FThalassaUnitMarker& M : Markers)
	{
		const FThalassaEntityInfo Info = Sim->GetEntityInfo(M.Entity);
		TestTrue(TEXT("marker location = entity location"), M.Location.Equals(Info.Location, 1e-3));
		TestEqual(TEXT("marker owner"), M.OwnerPlayer, Info.OwnerPlayer);
		TestEqual(TEXT("marker team"), M.Team, Info.Team);
		TestTrue(TEXT("marker kind"), M.Kind == Info.Kind);
		TestFalse(TEXT("units are not obstacles"), M.bIsObstacle);
	}
	const FThalassaUnitMarker* Hero = Markers.FindByPredicate([&Archer](const FThalassaUnitMarker& M) { return M.Entity == Archer; });
	TestTrue(TEXT("the archer is a hero marker"), Hero && Hero->Kind == EThalassaUnitKind::Hero);

	// Projectiles are not drawn: let the archer shoot and look while an arrow flies.
	Sim->IssueAttack(Archer, Enemy, 0.0f);
	bool bSawProjectile = false;
	for (int32 T = 0; T < 60 * 5 && !bSawProjectile; ++T)
	{
		Sim->StepTicks(1);
		const TArray<FThalassaEntityHandle> All = ThalassaSimQueries::GetAllEntities(Sim->GetPresentedSim());
		for (const FThalassaEntityHandle& E : All)
		{
			bSawProjectile |= Sim->GetEntityInfo(E).bIsProjectile;
		}
		if (bSawProjectile)
		{
			ThalassaSimQueries::GetUnitMarkers(Sim->GetPresentedSim(), ThalassaSimQueries::kVisionAll, Markers);
			TestFalse(TEXT("no marker for a projectile"), Markers.ContainsByPredicate([Sim](const FThalassaUnitMarker& M)
			{
				return Sim->GetEntityInfo(M.Entity).bIsProjectile;
			}));
			TestTrue(TEXT("fewer markers than entities while an arrow flies"), Markers.Num() < All.Num());
		}
	}
	TestTrue(TEXT("the archer shot (otherwise the projectile check proves nothing)"), bSawProjectile);
	ThalassaSimQueries::GetUnitMarkers(nullptr, ThalassaSimQueries::kVisionAll, Markers);
	TestTrue(TEXT("no simulation: no markers (the array is reset)"), Markers.Num() == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMinimapUnitRefreshTest, "Thalassa.Minimap.UnitRefresh", kThalassaTestFlags)
bool FThalassaMinimapUnitRefreshTest::RunTest(const FString& Parameters)
{
	FThalassaTestWorld Test(TEXT("ThalassaMinimapUnitRefreshTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Sim))
	{
		return false;
	}
	Sim->StartMatch(5);
	const int32 Me = Sim->GetLocalPlayerId();
	const int32 MyTeam = Sim->GetLocalTeam();
	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(102, FVector(0.0, 0.0, 0.0), Me, MyTeam);
	const FThalassaEntityHandle Ally = Sim->SpawnUnitFromDef(104, FVector(0.0, -300.0, 0.0), Me + 2, MyTeam);
	const FThalassaEntityHandle Enemy = Sim->SpawnUnitFromDef(104, FVector(0.0, 450.0, 0.0), Me + 1, 1 - MyTeam);
	const FThalassaEntityHandle FarAway = Sim->SpawnUnitFromDef(104, FVector(90000.0, 0.0, 0.0), Me + 1, 1 - MyTeam);
	TestTrue(TEXT("spawned"), Hero.IsValid() && Ally.IsValid() && Enemy.IsValid() && FarAway.IsValid());

	UThalassaMinimapWidget* Minimap = NewObject<UThalassaMinimapWidget>(Test.World);
	Minimap->UnitRefreshRate = 30.0f;
	TestTrue(TEXT("first refresh happens"), Minimap->RefreshUnits(100.0));
	const TArray<FThalassaMinimapBlip>& Blips = Minimap->GetBlips();
	TestEqual(TEXT("one blip per unit on the map (the hero's courier too; the far one is off the fallback box)"), Blips.Num(), 4);
	const auto Find = [&Blips](const FThalassaEntityHandle& E)
	{
		return Blips.FindByPredicate([&E](const FThalassaMinimapBlip& B) { return B.Entity == E; });
	};
	const FThalassaMinimapBlip* HeroBlip = Find(Hero);
	const FThalassaMinimapBlip* AllyBlip = Find(Ally);
	const FThalassaMinimapBlip* EnemyBlip = Find(Enemy);
	if (!TestTrue(TEXT("blips found"), HeroBlip && AllyBlip && EnemyBlip))
	{
		return false;
	}
	TestEqual(TEXT("hero: hero icon (drawn on top)"), Minimap->GetBlipIcon(*HeroBlip).DrawOrder, Minimap->HeroIcon.DrawOrder);
	TestEqual(TEXT("creep: unit icon"), Minimap->GetBlipIcon(*AllyBlip).DrawOrder, Minimap->UnitIcon.DrawOrder);
	TestTrue(TEXT("own color"), HeroBlip->Fill.Equals(Minimap->Style.Relations.Own));
	TestTrue(TEXT("ally color"), AllyBlip->Fill.Equals(Minimap->Style.Relations.Ally));
	TestTrue(TEXT("enemy color"), EnemyBlip->Fill.Equals(Minimap->Style.Relations.Enemy));
	TestTrue(TEXT("hero outline"), HeroBlip->Outline.Equals(Minimap->HeroIcon.OutlineColor));
	TestFalse(TEXT("nothing selected (no actors in this world)"), HeroBlip->bSelected);
	TestTrue(TEXT("UV of the hero = center of the fallback box"), HeroBlip->UV.Equals(FVector2f(0.5f, 0.5f), 1e-4f));

	// Throttling: at most UnitRefreshRate per second, and only when the simulation moved (else 4 per second).
	TestFalse(TEXT("again right away: skipped"), Minimap->RefreshUnits(100.01));
	Sim->StepTicks(1);
	TestFalse(TEXT("simulation moved but within 1/30 s: skipped"), Minimap->RefreshUnits(100.02));
	TestTrue(TEXT("simulation moved and 1/30 s passed: refreshed"), Minimap->RefreshUnits(100.04));
	TestFalse(TEXT("simulation stands still: skipped"), Minimap->RefreshUnits(100.2));
	TestTrue(TEXT("standing still for 0.25 s: refreshed (selection changes)"), Minimap->RefreshUnits(100.3));
	TestEqual(TEXT("same blips after a refresh"), Minimap->GetBlips().Num(), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMinimapActorIconTest, "Thalassa.Minimap.ActorIconAndConfig", kThalassaTestFlags)
bool FThalassaMinimapActorIconTest::RunTest(const FString& Parameters)
{
	// Default looks: heroes are larger, outlined, round and on top; units are plain squares (one Slate batch).
	const FThalassaMinimapIcon HeroLook = FThalassaMinimapIcon::MakeHero();
	const FThalassaMinimapIcon UnitLook = FThalassaMinimapIcon::MakeUnit();
	const FThalassaMinimapIcon BuildingLook = FThalassaMinimapIcon::MakeBuilding();
	TestTrue(TEXT("hero: larger"), HeroLook.Size > UnitLook.Size && HeroLook.OutlineWidth > 0.0f);
	TestTrue(TEXT("draw order: heroes > buildings > units"),
	         HeroLook.DrawOrder > BuildingLook.DrawOrder && BuildingLook.DrawOrder > UnitLook.DrawOrder);
	TestTrue(TEXT("hero: a circle"), HeroLook.Brush.DrawAs == ESlateBrushDrawType::RoundedBox &&
	         HeroLook.Brush.OutlineSettings.RoundingType == ESlateBrushRoundingType::HalfHeightRadius);
	TestTrue(TEXT("unit: a plain image brush without a texture"),
	         UnitLook.Brush.DrawAs == ESlateBrushDrawType::Image && UnitLook.Brush.GetResourceObject() == nullptr);

	// A unit actor finds an icon component that exists before its components are initialized (as a Blueprint's do).
	FThalassaTestWorld Test(TEXT("ThalassaMinimapActorIconTest"));
	Test.World->InitializeActorsForPlay(FURL());  // spawned actors then initialize their components, as in a game
	const AThalassaUnitActor* Plain = Test.World->SpawnActor<AThalassaUnitActor>();
	TestTrue(TEXT("no icon component: null (the widget's default)"), Plain && Plain->GetMinimapIcon() == nullptr);
	AThalassaUnitActor* WithIcon =
		Test.World->SpawnActorDeferred<AThalassaUnitActor>(AThalassaUnitActor::StaticClass(), FTransform::Identity);
	if (!TestNotNull(TEXT("deferred spawn"), WithIcon))
	{
		return false;
	}
	const UThalassaMinimapIconComponent* Icon = NewObject<UThalassaMinimapIconComponent>(WithIcon, TEXT("MinimapIcon"));
	WithIcon->FinishSpawning(FTransform::Identity);
	TestTrue(TEXT("icon component found"), WithIcon->GetMinimapIcon() == Icon);
	TestEqual(TEXT("it starts as the hero look"), Icon->Icon.Size, HeroLook.Size);

	// The configured Widget Blueprint (Config/DefaultGame.ini), also for controller subclasses (config is inherited).
	for (UClass* Controller : {AThalassaPlayerControllerBase::StaticClass(), AThalassaNetPlayerController::StaticClass()})
	{
		UClass* WidgetClass = GetDefault<AThalassaPlayerControllerBase>(Controller)->MinimapWidgetClass.LoadSynchronous();
		TestNotNull(*FString::Printf(TEXT("%s: MinimapWidgetClass is configured and loads"), *Controller->GetName()), WidgetClass);
		TestTrue(*FString::Printf(TEXT("%s: a Widget Blueprint of UThalassaMinimapWidget"), *Controller->GetName()),
		         WidgetClass && WidgetClass != UThalassaMinimapWidget::StaticClass() &&
		         WidgetClass->IsChildOf(UThalassaMinimapWidget::StaticClass()));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMinimapElementWidgetsTest, "Thalassa.Minimap.ElementWidgetsAndPing", kThalassaTestFlags)
bool FThalassaMinimapElementWidgetsTest::RunTest(const FString& Parameters)
{
	// The configured Widget Blueprint with its generated element widgets (Scripts/create_thalassa_assets.py).
	UClass* MinimapClass = GetDefault<AThalassaPlayerControllerBase>()->MinimapWidgetClass.LoadSynchronous();
	if (!TestNotNull(TEXT("configured minimap class"), MinimapClass))
	{
		return false;
	}
	FThalassaTestWorld Test(TEXT("ThalassaMinimapElementWidgetsTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	UThalassaMinimapWidget* Minimap = CreateWidget<UThalassaMinimapWidget>(Test.World, MinimapClass);
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("minimap widget"), Minimap))
	{
		return false;
	}
	TestTrue(TEXT("on the right of the screen by default"), Minimap->ScreenCorner == EThalassaMinimapCorner::BottomRight);
	TestTrue(TEXT("element widget classes set in the Blueprint"), Minimap->HeroWidgetClass && Minimap->SelectionWidgetClass &&
	         Minimap->BorderWidgetClass && Minimap->PingWidgetClass);
	UThalassaMinimapElementWidget* Border = Minimap->GetBorderWidget();
	TestTrue(TEXT("border widget created"), Border && Border->IsA(Minimap->BorderWidgetClass));
	const UThalassaMinimapElementWidget* HeroDefaults = GetDefault<UThalassaMinimapElementWidget>(Minimap->HeroWidgetClass);
	TestTrue(TEXT("hero look is data in its Blueprint (rounded brush, tinted by relation)"),
	         HeroDefaults->Brush.DrawAs == ESlateBrushDrawType::RoundedBox && HeroDefaults->bTintByRelation);

	Sim->StartMatch(9);
	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(102, FVector(0.0, 0.0, 0.0), Sim->GetLocalPlayerId(), Sim->GetLocalTeam());
	const FThalassaEntityHandle Creep = Sim->SpawnUnitFromDef(104, FVector(0.0, 600.0, 0.0), Sim->GetLocalPlayerId() + 1,
	                                                          1 - Sim->GetLocalTeam());
	TestTrue(TEXT("refreshed"), Minimap->RefreshUnits(100.0));
	UThalassaMinimapElementWidget* HeroIcon = Minimap->FindUnitWidget(Hero);
	UThalassaMinimapElementWidget* HeroFrame = Minimap->FindSelectionWidget(Hero);
	if (!TestTrue(TEXT("the hero has an icon and a selection frame widget"), HeroIcon && HeroFrame))
	{
		return false;
	}
	TestTrue(TEXT("icon of the hero widget class"), HeroIcon->IsA(Minimap->HeroWidgetClass));
	TestTrue(TEXT("frame of the selection widget class"), HeroFrame->IsA(Minimap->SelectionWidgetClass));
	TestTrue(TEXT("icon state: its entity, own color, not selected"),
	         HeroIcon->Entity == Hero && HeroIcon->RelationColor.Equals(Minimap->Style.Relations.Own) && !HeroIcon->bSelected);
	TestNull(TEXT("a creep has no widget (painted)"), Minimap->FindUnitWidget(Creep));
	const FThalassaMinimapBlip* HeroBlip = Minimap->GetBlips().FindByPredicate([&Hero](const FThalassaMinimapBlip& B) { return B.Entity == Hero; });
	TestTrue(TEXT("the hero is not painted"), HeroBlip && HeroBlip->bWidget);

	// Portraits (Dota's head icons): a unit drawn without a look that has one (here: no presenter) keeps the plain disc
	// and its frame never gets one; an icon given a look's portrait (the minimap passes AThalassaUnitActor::Portrait;
	// the configured hero looks have one, Scripts/create_thalassa_portraits.py) draws it, and a change of portrait
	// restyles it.
	TestNull(TEXT("no portrait: the plain disc"), HeroIcon->Portrait.Get());
	TestNull(TEXT("frames get no portrait"), HeroFrame->Portrait.Get());
	const FThalassaUnitActorClass* BeastLook = GetDefault<UThalassaPresenterComponent>()->UnitActorClasses.FindByPredicate(
		[](const FThalassaUnitActorClass& Entry) { return Entry.UnitDefId == 101; });
	const UClass* BeastClass = BeastLook ? BeastLook->ActorClass.LoadSynchronous() : nullptr;
	UTexture2D* BeastPortrait = BeastClass ? GetDefault<AThalassaUnitActor>(BeastClass)->Portrait.Get() : nullptr;
	if (TestNotNull(TEXT("the configured Beast look has a portrait"), BeastPortrait))
	{
		UThalassaMinimapElementWidget* Icon = CreateWidget<UThalassaMinimapElementWidget>(Test.World, Minimap->HeroWidgetClass);
		Icon->SetMinimapState(Hero, Minimap->Style.Relations.Own, false, BeastPortrait);
		TestTrue(TEXT("the icon draws the portrait"), Icon->Portrait == BeastPortrait && Icon->bShowPortrait);
		Icon->SetMinimapState(Hero, Minimap->Style.Relations.Own, false, nullptr);
		TestNull(TEXT("and drops it with its look"), Icon->Portrait.Get());
	}

	// Placement: hero in the center of a 256 x 256 minimap, the frame hidden while not selected, the border on the map.
	Minimap->UpdateElements(100.0, FVector2D(256.0, 256.0));
	const double IconSide = static_cast<double>(HeroIcon->Size);
	TestTrue(TEXT("hero icon centered"), HeroIcon->GetRenderTransform().Translation.Equals(FVector2D(128.0 - IconSide * 0.5), 0.01));
	TestTrue(TEXT("hero icon shown"), HeroIcon->GetVisibility() == ESlateVisibility::HitTestInvisible);
	TestTrue(TEXT("frame hidden while not selected"), HeroFrame->GetVisibility() == ESlateVisibility::Collapsed);
	TestTrue(TEXT("border covers the map"), Border && Border->GetRenderTransform().Translation.Equals(FVector2D::ZeroVector, 0.01));

	// A new match without the hero: its widgets go at the next refresh.
	Sim->StartMatch(10);
	TestTrue(TEXT("refreshed after the restart"), Minimap->RefreshUnits(101.0));
	TestNull(TEXT("hero widget removed"), Minimap->FindUnitWidget(Hero));
	TestTrue(TEXT("removed from the canvas"), HeroIcon->GetParent() == nullptr && HeroFrame->GetParent() == nullptr);

	// Local pings: a ring widget each, at most MaxPings, gone after PingDurationSeconds.
	Minimap->AddPing(FVector(100.0, 200.0, 300.0));
	TestEqual(TEXT("one ping"), Minimap->GetActivePingCount(), 1);
	for (int32 I = 0; I < Minimap->MaxPings + 2; ++I)
	{
		Minimap->AddPing(FVector::ZeroVector);
	}
	TestEqual(TEXT("at most MaxPings"), Minimap->GetActivePingCount(), Minimap->MaxPings);
	const double Now = FPlatformTime::Seconds();
	Minimap->UpdateElements(Now + 0.5, FVector2D(256.0, 256.0));
	TestEqual(TEXT("still there half a second later"), Minimap->GetActivePingCount(), Minimap->MaxPings);
	Minimap->UpdateElements(Now + static_cast<double>(Minimap->PingDurationSeconds) + 0.1, FVector2D(256.0, 256.0));
	TestEqual(TEXT("gone after PingDurationSeconds"), Minimap->GetActivePingCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMinimapClipTest, "Thalassa.Minimap.ClipSegment", kThalassaTestFlags)
bool FThalassaMinimapClipTest::RunTest(const FString& Parameters)
{
	const FBox2D Box(FVector2D(0.0, 0.0), FVector2D(10.0, 10.0));
	FVector2D A(2.0, 2.0);
	FVector2D B(8.0, 5.0);
	TestTrue(TEXT("inside: kept"), ThalassaMinimap::ClipSegment(Box, A, B) && MinimapNearlyEqual(A, FVector2D(2.0, 2.0)) &&
	         MinimapNearlyEqual(B, FVector2D(8.0, 5.0)));

	A = FVector2D(-5.0, 5.0);
	B = FVector2D(15.0, 5.0);
	TestTrue(TEXT("crossing: cut at both edges"), ThalassaMinimap::ClipSegment(Box, A, B) &&
	         MinimapNearlyEqual(A, FVector2D(0.0, 5.0)) && MinimapNearlyEqual(B, FVector2D(10.0, 5.0)));

	A = FVector2D(5.0, 5.0);
	B = FVector2D(5.0, 20.0);
	TestTrue(TEXT("leaving: cut at the edge"), ThalassaMinimap::ClipSegment(Box, A, B) &&
	         MinimapNearlyEqual(A, FVector2D(5.0, 5.0)) && MinimapNearlyEqual(B, FVector2D(5.0, 10.0)));

	A = FVector2D(-5.0, -1.0);
	B = FVector2D(15.0, -1.0);
	TestFalse(TEXT("parallel and outside"), ThalassaMinimap::ClipSegment(Box, A, B));
	A = FVector2D(-5.0, 4.0);
	B = FVector2D(4.0, -5.0);
	TestFalse(TEXT("passes the corner outside"), ThalassaMinimap::ClipSegment(Box, A, B));
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
