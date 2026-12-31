// Unreal automation tests for the fog of war in the presentation (docs/fog_of_war.md, stages F2a / F2b): the
// visibility queries (ThalassaSimQueries::IsVisibleToTeam & co., health bar and minimap data filtered by the view's
// team), the event rule (IsEventVisible), the fog view of the local match and replays (GetVisionTeam / SetVisionTeam),
// the presenter hiding the actors of unseen entities, and the drawn fog (AThalassaFogOfWar: texture, fades, the
// configured Blueprint and material; the minimap's overlay). The fog itself (who sees what) is the simulation's and is tested in
// tests/thalassa_sim/vision_tests.cpp. Drawing needs a window and is not covered here. Run headless:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "UObject/Package.h"

#include "Core/ThalassaNavMapBake.h"
#include "Components/PostProcessComponent.h"
#include "Engine/Texture2D.h"

#include "Core/ThalassaSimQueries.h"
#include "Framework/ThalassaPlayerControllerBase.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Presentation/ThalassaFogOfWar.h"
#include "Presentation/ThalassaMinimapWidget.h"
#include "Presentation/ThalassaHealthBars.h"
#include "Presentation/ThalassaPresenterComponent.h"
#include "Presentation/ThalassaUnitActor.h"
#include "Replay/ThalassaReplaySubsystem.h"
#include "thalassa/sim/vision.hpp"

namespace ThalassaFogTests
{
	constexpr int32 kHeroDef = 101;       // melee hero: sees 18 m by day
	constexpr int32 kArcherDef = 102;     // ranged hero
	constexpr int32 kCreepDef = 104;      // melee lane creep: sees 7.5 m

	// A 100 x 100 m floor baked into a nav map, so the next match has fog of war. False if the bake failed.
	bool BakeFogFloor(const FThalassaTestWorld& Test, UThalassaWorldSubsystem& Sim)
	{
		const FThalassaNavBakeSettings Settings;
		(void)Test.SpawnBox(FVector(0.0, 0.0, -50.0), FVector(5000.0, 5000.0, 50.0), Settings.BoundsTag);
		return Sim.BakeNavMapFromLevel(Settings);
	}

	// Player 1's hero (team 0) at the origin, an enemy creep 10 m away (inside the hero's 18 m) and one 40 m away
	// (outside it); one tick so the units light their vision.
	struct FFogScene
	{
		FThalassaEntityHandle Hero;
		FThalassaEntityHandle Near;
		FThalassaEntityHandle Far;
	};

	FFogScene StartFogScene(UThalassaWorldSubsystem& Sim, int64 Seed)
	{
		Sim.StartMatch(Seed);
		Sim.SetLocalPlayer(1, 0);
		FFogScene Scene;
		Scene.Hero = Sim.SpawnUnitFromDef(kHeroDef, FVector(0.0, 0.0, 0.0), 1, 0);
		Scene.Near = Sim.SpawnUnitFromDef(kCreepDef, FVector(0.0, 1000.0, 0.0), 2, 1);
		Scene.Far = Sim.SpawnUnitFromDef(kCreepDef, FVector(0.0, 4000.0, 0.0), 2, 1);
		Sim.StepTicks(1);  // a unit sees from the end of the tick it appeared in
		return Scene;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaFogQueriesTest, "Thalassa.Fog.Queries", kThalassaTestFlags)
bool FThalassaFogQueriesTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaFogTests;
	using ThalassaSimQueries::kVisionAll;
	FThalassaTestWorld Test(TEXT("ThalassaFogQueriesTest"));
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Local) || !TestTrue(TEXT("nav map baked"), BakeFogFloor(Test, *Local)))
	{
		return false;
	}
	const FFogScene Scene = StartFogScene(*Local, 31);
	const thalassa::sim::SimWorld* Sim = Local->GetPresentedSim();
	TestTrue(TEXT("fog is active with a nav map"), ThalassaSimQueries::IsFogActive(Sim));
	TestFalse(TEXT("the match starts by day"), ThalassaSimQueries::IsNight(Sim));

	// Entities.
	TestTrue(TEXT("team 0 sees its hero"), ThalassaSimQueries::IsVisibleToTeam(Sim, Scene.Hero, 0));
	TestTrue(TEXT("team 0 sees the enemy 10 m away"), ThalassaSimQueries::IsVisibleToTeam(Sim, Scene.Near, 0));
	TestFalse(TEXT("team 0 does not see the enemy 40 m away"), ThalassaSimQueries::IsVisibleToTeam(Sim, Scene.Far, 0));
	TestTrue(TEXT("team 1 sees its own creep"), ThalassaSimQueries::IsVisibleToTeam(Sim, Scene.Far, 1));
	TestFalse(TEXT("team 1's creeps (7.5 m) do not see the hero"), ThalassaSimQueries::IsVisibleToTeam(Sim, Scene.Hero, 1));
	TestTrue(TEXT("the all view sees everything"), ThalassaSimQueries::IsVisibleToTeam(Sim, Scene.Far, kVisionAll));
	TestFalse(TEXT("an unknown entity is not visible"),
	          ThalassaSimQueries::IsVisibleToTeam(Sim, FThalassaEntityHandle(), kVisionAll));
	TestTrue(TEXT("point near the hero"), ThalassaSimQueries::IsPointVisibleToTeam(Sim, FVector(0.0, 500.0, 0.0), 0));
	TestFalse(TEXT("point at the far creep"), ThalassaSimQueries::IsPointVisibleToTeam(Sim, FVector(0.0, 4000.0, 0.0), 0));

	// Health bars and minimap markers follow the view's team.
	TArray<FThalassaHealthBarData> Bars;
	TArray<FThalassaUnitMarker> Markers;
	const auto Count = [&](int32 VisionTeam, int32 Expected, const TCHAR* What)
	{
		ThalassaSimQueries::GetHealthBars(Sim, VisionTeam, Bars);
		ThalassaSimQueries::GetUnitMarkers(Sim, VisionTeam, Markers);
		TestEqual(*FString::Printf(TEXT("%s: health bars"), What), Bars.Num(), Expected);
		TestEqual(*FString::Printf(TEXT("%s: minimap markers"), What), Markers.Num(), Expected);
		TestFalse(*FString::Printf(TEXT("%s: no bar for an unseen unit"), What),
		          Bars.ContainsByPredicate([&](const FThalassaHealthBarData& B)
		          {
			          return !ThalassaSimQueries::IsVisibleToTeam(Sim, B.Entity, VisionTeam);
		          }));
	};
	Count(0, 3, TEXT("team 0's view"));  // the hero, its courier (docs/courier.md) and the near enemy
	Count(1, 2, TEXT("team 1's view"));
	Count(kVisionAll, 4, TEXT("all view"));

	// The view switch cycles through "all" and the teams with vision.
	TestEqual(TEXT("all -> team 0"), ThalassaSimQueries::GetNextVisionTeam(Sim, kVisionAll), 0);
	TestEqual(TEXT("team 0 -> team 1"), ThalassaSimQueries::GetNextVisionTeam(Sim, 0), 1);
	TestEqual(TEXT("team 1 -> all"), ThalassaSimQueries::GetNextVisionTeam(Sim, 1), kVisionAll);
	TestTrue(TEXT("status line names the team"), ThalassaSimQueries::DescribeVisionView(Sim, 1).Contains(TEXT("team 1")));

	// Fog views of the sources: the local match follows its player's team unless switched; replays show everything.
	TestEqual(TEXT("local view = local team"), Local->GetVisionTeam(), 0);
	Local->SetVisionTeam(-7);
	TestEqual(TEXT("any negative team = all"), Local->GetVisionTeam(), kVisionAll);
	Local->SetLocalPlayer(2, 1);
	TestEqual(TEXT("a new local player resets the view to their team"), Local->GetVisionTeam(), 1);
	UThalassaReplaySubsystem* Replay = NewObject<UThalassaReplaySubsystem>(GetTransientPackage());
	TestEqual(TEXT("a replay shows everything by default"), Replay->GetVisionTeam(), kVisionAll);
	Replay->SetVisionTeam(1);
	TestEqual(TEXT("a replay can show one team's view"), Replay->GetVisionTeam(), 1);

	// Projectiles: the shooter's team sees its own everywhere, the other team only inside its vision.
	Local->StartMatch(32);
	const FThalassaEntityHandle Archer = Local->SpawnUnitFromDef(kArcherDef, FVector(0.0, -4000.0, 0.0), 2, 1);
	const FThalassaEntityHandle Target = Local->SpawnUnitFromDef(kCreepDef, FVector(0.0, -3000.0, 0.0), 1, 0);
	Local->StepTicks(1);
	Local->IssueAttack(Archer, Target, 0.0f);
	const thalassa::sim::SimWorld* Shot = Local->GetPresentedSim();  // a new match: a new world
	int32 ProjectileTicks = 0;
	for (int32 T = 0; T < 60 * 5; ++T)
	{
		Local->StepTicks(1);
		for (const FThalassaEntityHandle& E : Local->GetAllEntities())
		{
			if (!Local->GetEntityInfo(E).bIsProjectile)
			{
				continue;
			}
			++ProjectileTicks;
			const FVector At = Local->GetEntityTransform(E).GetLocation();
			TestTrue(TEXT("the shooter's team sees its projectile"), ThalassaSimQueries::IsVisibleToTeam(Shot, E, 1));
			TestEqual(TEXT("the other team sees it where it sees the ground"), ThalassaSimQueries::IsVisibleToTeam(Shot, E, 0),
			          ThalassaSimQueries::IsPointVisibleToTeam(Shot, At, 0));
		}
	}
	TestTrue(TEXT("the archer shot"), ProjectileTicks > 0);

	// Without a nav map there is no fog: everything is visible to everyone, the only view is "all".
	Local->ClearNavMap();
	const FFogScene Open = StartFogScene(*Local, 33);
	TestFalse(TEXT("no nav map: no fog"), ThalassaSimQueries::IsFogActive(Local->GetPresentedSim()));
	TestTrue(TEXT("no fog: the far enemy is visible"), ThalassaSimQueries::IsVisibleToTeam(Local->GetPresentedSim(), Open.Far, 0));
	TestEqual(TEXT("no fog: the cycle stays on all"), ThalassaSimQueries::GetNextVisionTeam(Local->GetPresentedSim(), 0), kVisionAll);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaFogEventRuleTest, "Thalassa.Fog.EventRule", kThalassaTestFlags)
bool FThalassaFogEventRuleTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaFogTests;
	FThalassaTestWorld Test(TEXT("ThalassaFogEventRuleTest"));
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Local) || !TestTrue(TEXT("nav map baked"), BakeFogFloor(Test, *Local)))
	{
		return false;
	}
	const FFogScene Scene = StartFogScene(*Local, 34);
	const thalassa::sim::SimWorld* Sim = Local->GetPresentedSim();
	const FVector InFog(0.0, 4000.0, 0.0);
	const FVector InVision(0.0, 500.0, 0.0);
	const auto Event = [](EThalassaSimEventType Type, const FThalassaEntityHandle& Source, const FThalassaEntityHandle& Target,
	                      const FVector& Location)
	{
		FThalassaSimEvent E;
		E.Type = Type;
		E.Source = Source;
		E.Target = Target;
		E.Location = Location;
		return E;
	};
	const auto NothingDrawn = [](const FThalassaEntityHandle&) { return false; };
	const auto FarDrawn = [&Scene](const FThalassaEntityHandle& H) { return H == Scene.Far; };
	const auto Visible = [&](const FThalassaSimEvent& E, int32 Team, TFunctionRef<bool(const FThalassaEntityHandle&)> Drawn)
	{
		return ThalassaSimQueries::IsEventVisible(Sim, E, Team, Drawn);
	};

	const FThalassaSimEvent FarAttack = Event(EThalassaSimEventType::AttackStarted, Scene.Far, FThalassaEntityHandle(), InFog);
	TestFalse(TEXT("an attack deep in the fog is hidden"), Visible(FarAttack, 0, NothingDrawn));
	TestTrue(TEXT("... unless its unit is still drawn (it was seen last frame)"), Visible(FarAttack, 0, FarDrawn));
	TestTrue(TEXT("... the attacker's own team sees it"), Visible(FarAttack, 1, NothingDrawn));
	TestTrue(TEXT("... the all view sees it"), Visible(FarAttack, ThalassaSimQueries::kVisionAll, NothingDrawn));
	TestTrue(TEXT("a hit on a seen unit from the fog is shown"),
	         Visible(Event(EThalassaSimEventType::MeleeHit, Scene.Far, Scene.Hero, InFog), 0, NothingDrawn));
	TestTrue(TEXT("something unseen happening in vision is shown"),
	         Visible(Event(EThalassaSimEventType::AbilityCast, Scene.Far, FThalassaEntityHandle(), InVision), 0, NothingDrawn));
	TestFalse(TEXT("an event without a place needs a seen entity (its zero location is in vision here)"),
	          Visible(Event(EThalassaSimEventType::LevelUp, FThalassaEntityHandle(), Scene.Far, FVector::ZeroVector), 0, NothingDrawn));

	FThalassaSimEvent Gold = Event(EThalassaSimEventType::GoldEarned, FThalassaEntityHandle(), FThalassaEntityHandle(),
	                               FVector(0.0, -3000.0, 0.0));
	Gold.Value2 = 1.0f;  // player 1: the hero's owner, team 0
	TestTrue(TEXT("a team's own gold is shown wherever it was earned"), Visible(Gold, 0, NothingDrawn));
	TestFalse(TEXT("an enemy's gold in the fog is hidden"), Visible(Gold, 1, NothingDrawn));

	Local->ClearNavMap();
	(void)StartFogScene(*Local, 35);
	TestTrue(TEXT("no fog: every event is shown"),
	         ThalassaSimQueries::IsEventVisible(Local->GetPresentedSim(), FarAttack, 0, NothingDrawn));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaFogPresenterTest, "Thalassa.Fog.Presenter", kThalassaTestFlags)
bool FThalassaFogPresenterTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaFogTests;
	FThalassaTestWorld Test(TEXT("ThalassaFogPresenterTest"));
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Local) || !TestTrue(TEXT("nav map baked"), BakeFogFloor(Test, *Local)))
	{
		return false;
	}
	AActor* Owner = Test.World->SpawnActor<AActor>();
	UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);
	Presenter->RegisterComponent();
	const FFogScene Scene = StartFogScene(*Local, 36);

	// Team 0's view: the far enemy has never been seen, so it has no actor.
	Presenter->Present(*Local);
	const AThalassaUnitActor* Hero = Presenter->FindActor(Scene.Hero);
	const AThalassaUnitActor* Near = Presenter->FindActor(Scene.Near);
	if (!TestTrue(TEXT("seen units have actors"), Hero && Near))
	{
		return false;
	}
	TestNull(TEXT("an enemy never seen has no actor"), Presenter->FindActor(Scene.Far));
	// The hero, its courier (docs/courier.md) and the near enemy.
	TestEqual(TEXT("three visible actors"), Presenter->GetVisibleActors().Num(), 3);
	const AThalassaHealthBars* Bars = Presenter->GetHealthBars();
	TestEqual(TEXT("three health bars"), Bars ? Bars->GetBarCount() : -1, 3);

	// The all view shows it; back to team 0 it is hidden, not clickable, and keeps its actor.
	Local->SetVisionTeam(ThalassaSimQueries::kVisionAll);
	Presenter->Present(*Local);
	AThalassaUnitActor* Far = Presenter->FindActor(Scene.Far);
	if (!TestNotNull(TEXT("the all view spawns the far enemy"), Far))
	{
		return false;
	}
	TestTrue(TEXT("... shown"), !Far->IsFogged() && !Far->IsHidden());
	TestEqual(TEXT("... with a bar"), Bars ? Bars->GetBarCount() : -1, 4);
	Local->SetVisionTeam(0);
	Presenter->Present(*Local);
	TestTrue(TEXT("back in the fog: same actor"), Presenter->FindActor(Scene.Far) == Far);
	TestTrue(TEXT("... fogged and hidden"), Far->IsFogged() && Far->IsHidden());
	TestFalse(TEXT("... ignores click traces"), Far->GetActorEnableCollision());
	TestEqual(TEXT("... not among the visible actors"), Presenter->GetVisibleActors().Num(), 3);
	TestEqual(TEXT("... no bar"), Bars ? Bars->GetBarCount() : -1, 3);

	// Team 1's view: the hero is fogged and stays where it was last seen while it walks away; seen again, it moves.
	Local->SetVisionTeam(1);
	Presenter->Present(*Local);
	TestTrue(TEXT("team 1's view: hero fogged, own creeps shown"), Hero->IsFogged() && !Near->IsFogged() && !Far->IsFogged());
	const FVector LastSeen = Hero->GetActorLocation();
	Local->MoveUnitTo(Scene.Hero, FVector(-1000.0, 0.0, 0.0), 0.0f);
	Local->StepTicks(60);
	Presenter->Present(*Local);
	const FVector HeroNow = Local->GetEntityTransform(Scene.Hero).GetLocation();
	TestTrue(TEXT("the hero walked"), FVector::Dist2D(HeroNow, LastSeen) > 100.0);
	TestTrue(TEXT("its fogged actor stays where it was last seen"), Hero->GetActorLocation().Equals(LastSeen, 0.1));
	Local->SetVisionTeam(0);
	Presenter->Present(*Local);
	TestTrue(TEXT("seen again: shown at its real place"), !Hero->IsFogged() && Hero->GetActorLocation().Equals(HeroNow, 0.1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaFogTextureTest, "Thalassa.Fog.TextureRaster", kThalassaTestFlags)
bool FThalassaFogTextureTest::RunTest(const FString& Parameters)
{
	// A 3 x 2 grid of 0.5 m cells from (1, 2) m; only cell (2, 0) is seen. Its center (2.25, 2.25) m is Unreal
	// (225, -225) cm.
	const std::uint8_t Cells[6] = {0, 0, 1, 0, 0, 0};
	thalassa::sim::VisionGridView Grid;
	Grid.origin_x = 1.0;
	Grid.origin_y = 2.0;
	Grid.cell_size = 0.5;
	Grid.width = 3;
	Grid.height = 2;
	Grid.cells = std::span<const std::uint8_t>(Cells, 6);

	const FBox2D Bounds = ThalassaFog::GetVisionGridBounds(Grid);
	TestTrue(TEXT("bounds X 100..250, Y -300..-200 (Thalassa Y flips)"),
	         Bounds.Min.Equals(FVector2D(100.0, -300.0)) && Bounds.Max.Equals(FVector2D(250.0, -200.0)));
	TArray<uint8> Pixels;
	int32 Width = 0;
	int32 Height = 0;
	ThalassaFog::RasterizeVisionGrid(Grid, Pixels, Width, Height);
	TestTrue(TEXT("minimap orientation: width = grid height, height = grid width"), Width == 2 && Height == 3);
	// The seen cell's center in minimap orientation: column along +Y, row along -X.
	const int32 Col = FMath::FloorToInt32((-225.0 - Bounds.Min.Y) / Bounds.GetSize().Y * Width);
	const int32 Row = FMath::FloorToInt32((Bounds.Max.X - 225.0) / Bounds.GetSize().X * Height);
	TestTrue(TEXT("the seen cell lands at (row 0, column 1)"), Row == 0 && Col == 1);
	for (int32 I = 0; I < Pixels.Num(); ++I)
	{
		TestEqual(*FString::Printf(TEXT("pixel %d"), I), static_cast<int32>(Pixels[I]), I == Row * Width + Col ? 255 : 0);
	}

	// Fades ease: each step covers the fraction Alpha of what is left; the last level snaps.
	TArray<float> Current = {0.0f, 255.0f, 100.0f, 200.5f};
	const TArray<uint8> Target = {255, 0, 100, 200};
	TestTrue(TEXT("a half step: still on the way"), ThalassaFog::FadeTowards(Current, Target, 0.5f));
	TestTrue(TEXT("... half of what was left; within one level: snapped"),
	         Current == TArray<float>({127.5f, 127.5f, 100.0f, 200.0f}));
	TestFalse(TEXT("a full step arrives"), ThalassaFog::FadeTowards(Current, Target, 1.0f));
	TestTrue(TEXT("... at the target"), Current == TArray<float>({255.0f, 0.0f, 100.0f, 200.0f}));
	TestFalse(TEXT("at the target nothing moves"), ThalassaFog::FadeTowards(Current, Target, 0.5f));

	// Blur: a 12 x 12 image, left half fog, right half seen. Two box blurs of radius 1 = the kernel [1 2 3 2 1] / 9:
	// a hard edge becomes a ramp 4 pixels wide; areas farther than 2 pixels from an edge keep their value.
	constexpr int32 Side = 12;
	TArray<uint8> Image;
	Image.SetNumZeroed(Side * Side);
	for (int32 Y = 0; Y < Side; ++Y)
	{
		for (int32 X = Side / 2; X < Side; ++X)
		{
			Image[Y * Side + X] = 255;
		}
	}
	TArray<uint8> Scratch;
	TArray<uint8> Unblurred = Image;
	ThalassaFog::BlurImage(Unblurred, Side, Side, 0, Scratch);
	TestTrue(TEXT("radius 0: unchanged"), Unblurred == Image);
	ThalassaFog::BlurImage(Image, Side, Side, 1, Scratch);
	const uint8* Middle = Image.GetData() + (Side / 2) * Side;  // a row away from the top and bottom borders
	TestTrue(TEXT("fog far from the edge stays fog"), Middle[0] == 0 && Middle[3] == 0);
	TestTrue(TEXT("seen far from the edge stays seen"), Middle[8] == 255 && Middle[9] == 255);
	TestTrue(*FString::Printf(TEXT("the edge is a ramp: %d %d %d %d"), Middle[4], Middle[5], Middle[6], Middle[7]),
	         0 < Middle[4] && Middle[4] < Middle[5] && Middle[5] < Middle[6] && Middle[6] < Middle[7] && Middle[7] < 255);
	TestTrue(TEXT("symmetric around the edge"), FMath::Abs(static_cast<int32>(Middle[5]) + Middle[6] - 255) <= 2);
	TestTrue(TEXT("outside the image counts as fog (the right border darkens)"), Middle[Side - 1] < 255);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaFogDrawnTest, "Thalassa.Fog.Drawn", kThalassaTestFlags)
bool FThalassaFogDrawnTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaFogTests;
	FThalassaTestWorld Test(TEXT("ThalassaFogDrawnTest"));
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Local) || !TestTrue(TEXT("nav map baked"), BakeFogFloor(Test, *Local)))
	{
		return false;
	}
	(void)StartFogScene(*Local, 37);
	AThalassaFogOfWar* Fog = Test.World->SpawnActor<AThalassaFogOfWar>();
	if (!TestNotNull(TEXT("fog actor"), Fog))
	{
		return false;
	}
	Fog->FadeSeconds = 0.5f;
	TestEqual(TEXT("updates every frame by default (smooth)"), Fog->MaxUpdatesPerSecond, 0.0f);

	// Team 0's view: the texture covers the map, seen around the hero, fog at the far enemy.
	TestTrue(TEXT("first update draws"), Fog->UpdateFog(Local, 10.0));
	const UTexture2D* Texture = Fog->GetFogTexture();
	TestTrue(TEXT("a texture of one pixel per vision cell (100 m / 0.5 m)"),
	         Texture && Texture->GetSizeX() == 200 && Texture->GetSizeY() == 200);
	TestTrue(TEXT("covers the floor"),
	         Fog->GetFogWorldBounds().Min.Equals(FVector2D(-5000.0, -5000.0), 1.0) &&
	         Fog->GetFogWorldBounds().Max.Equals(FVector2D(5000.0, 5000.0), 1.0));
	TestEqual(TEXT("seen at the hero"), Fog->GetVisibilityAt(FVector(0.0, 0.0, 0.0)), 1.0f);
	TestEqual(TEXT("fog at the far enemy"), Fog->GetVisibilityAt(FVector(0.0, 4000.0, 0.0)), 0.0f);
	TestEqual(TEXT("fog outside the map"), Fog->GetVisibilityAt(FVector(0.0, 9000.0, 0.0)), 0.0f);
	TestFalse(TEXT("no material: no post-process"), Fog->GetPostProcess()->bEnabled);
	TestFalse(TEXT("nothing changed: no rewrite"), Fog->UpdateFog(Local, 10.01));

	// A new own unit lights cells: they ease in over FadeSeconds, frame by frame (no simulation tick needed in between).
	const FVector Ward(0.0, -4000.0, 0.0);
	(void)Local->SpawnUnitFromDef(kCreepDef, Ward, 1, 0);
	Local->StepTicks(1);
	(void)Fog->UpdateFog(Local, 10.1);
	TestEqual(TEXT("the fade starts at the tick that lit the cell"), Fog->GetVisibilityAt(Ward), 0.0f);
	TestTrue(TEXT("a frame later (same tick): rewritten"), Fog->UpdateFog(Local, 10.11));
	const float Early = Fog->GetVisibilityAt(Ward);
	TestTrue(*FString::Printf(TEXT("a little on its way (%.3f)"), Early), Early > 0.0f && Early < 0.2f);
	(void)Fog->UpdateFog(Local, 10.35);
	const float Half = Fog->GetVisibilityAt(Ward);
	TestTrue(*FString::Printf(TEXT("half the fade time: most of the way, eased (%.2f)"), Half), Half > 0.5f && Half < 0.95f);
	(void)Fog->UpdateFog(Local, 11.1);
	TestEqual(TEXT("fully seen after the fade"), Fog->GetVisibilityAt(Ward), 1.0f);
	TestFalse(TEXT("settled: no more rewrites"), Fog->UpdateFog(Local, 11.2));

	// Soft edge (EdgeSoftness 1 m by default) around the hero's 18 m day vision: fully seen 3 m inside, fog 3 m outside,
	// in between at the edge itself.
	TestEqual(TEXT("seen 3 m inside the vision edge"), Fog->GetVisibilityAt(FVector(1500.0, 0.0, 0.0)), 1.0f);
	TestEqual(TEXT("fog 3 m outside the vision edge"), Fog->GetVisibilityAt(FVector(2100.0, 0.0, 0.0)), 0.0f);
	const float AtEdge = Fog->GetVisibilityAt(FVector(1800.0, 0.0, 0.0));
	TestTrue(*FString::Printf(TEXT("soft at the edge (%.2f)"), AtEdge), AtEdge > 0.05f && AtEdge < 0.95f);

	// A view switch is shown at once; the "all" view and no simulation draw nothing.
	Local->SetVisionTeam(1);
	TestTrue(TEXT("view switch redraws"), Fog->UpdateFog(Local, 10.71));
	TestEqual(TEXT("team 1 sees its far creep at once"), Fog->GetVisibilityAt(FVector(0.0, 4000.0, 0.0)), 1.0f);
	// The hero stands 2.5 m outside the near creep's 7.5 m vision: in the fog, at most the soft edge's last tail.
	TestTrue(TEXT("... and not the hero"), Fog->GetVisibilityAt(FVector(0.0, 0.0, 0.0)) < 0.05f);
	Local->SetVisionTeam(ThalassaSimQueries::kVisionAll);
	(void)Fog->UpdateFog(Local, 10.72);
	TestTrue(TEXT("all view: no fog drawn"), !Fog->IsFogShown() && !Fog->GetFogTexture() &&
	         Fog->GetVisibilityAt(FVector(0.0, 4000.0, 0.0)) == 1.0f);
	(void)Fog->UpdateFog(nullptr, 10.73);
	TestFalse(TEXT("no simulation: no fog drawn"), Fog->IsFogShown());

	// The configured Blueprint (Config/DefaultGame.ini) carries the post-process material; the presenter spawns it.
	Local->SetVisionTeam(0);
	AActor* Owner = Test.World->SpawnActor<AActor>();
	UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);
	Presenter->RegisterComponent();
	Presenter->Present(*Local);
	const AThalassaFogOfWar* Configured = Presenter->GetFogOfWar();
	UClass* ConfiguredClass = GetDefault<UThalassaPresenterComponent>()->FogOfWarClass.LoadSynchronous();
	if (!TestTrue(TEXT("presenter spawned the configured fog Blueprint"),
	              Configured && ConfiguredClass && Configured->IsA(ConfiguredClass) &&
	              ConfiguredClass != AThalassaFogOfWar::StaticClass()))
	{
		return false;
	}
	TestNotNull(TEXT("with a fog material"), Configured->FogMaterial.Get());
	TestTrue(TEXT("its post-process is on, with one blendable"), Configured->GetPostProcess()->bEnabled &&
	         Configured->GetPostProcess()->Settings.WeightedBlendables.Array.Num() == 1);

	// The minimap draws the same texture over the map (its configured Widget Blueprint names the UI material).
	UClass* MinimapClass = GetDefault<AThalassaPlayerControllerBase>()->MinimapWidgetClass.LoadSynchronous();
	const UThalassaMinimapWidget* MinimapDefaults = MinimapClass ? GetDefault<UThalassaMinimapWidget>(MinimapClass) : nullptr;
	if (!TestTrue(TEXT("the configured minimap has a fog material"), MinimapDefaults && MinimapDefaults->FogMaterial))
	{
		return false;
	}
	UThalassaMinimapWidget* Minimap = NewObject<UThalassaMinimapWidget>(Test.World);
	Minimap->FogMaterial = MinimapDefaults->FogMaterial;
	(void)Minimap->RefreshProjection();
	TestTrue(TEXT("the minimap takes the fog"), Minimap->RefreshFogFrom(Configured));
	TestTrue(TEXT("over the whole map square (the map is square)"),
	         Minimap->GetFogUV().Min.Equals(FVector2D(0.0, 0.0), 1e-3) && Minimap->GetFogUV().Max.Equals(FVector2D(1.0, 1.0), 1e-3));
	TestFalse(TEXT("no fog actor: no overlay"), Minimap->RefreshFogFrom(nullptr) || Minimap->GetFogUV().bIsValid);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
