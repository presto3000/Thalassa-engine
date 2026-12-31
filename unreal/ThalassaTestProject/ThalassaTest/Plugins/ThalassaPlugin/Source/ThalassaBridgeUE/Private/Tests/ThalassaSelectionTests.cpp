// Unreal automation tests for unit selection (docs/selection.md): the Dota 2 rules (Framework/ThalassaSelection.h:
// drag threshold, box vs ring overlap, group order, click / box / Shift outcomes), the drag box widget's pixel ->
// Slate conversion, the unit actor's selection radius and kind, and the player controller applying a selection
// (rings on / off, fogged units dropped). Mouse input and the drawn box need a window and are not covered here. Run:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "Components/StaticMeshComponent.h"

#include "Framework/ThalassaPlayerControllerBase.h"
#include "Framework/ThalassaSelection.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Presentation/ThalassaPresenterComponent.h"
#include "Presentation/ThalassaSelectionBoxWidget.h"
#include "Presentation/ThalassaMinimapWidget.h"
#include "Presentation/ThalassaUnitActor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSelectionGeometryTest, "Thalassa.Selection.Geometry", kThalassaTestFlags)
bool FThalassaSelectionGeometryTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaSelection;
	const FBox2D Box = MakeScreenBox(FVector2D(300.0, 50.0), FVector2D(100.0, 250.0));
	TestTrue(TEXT("box from any drag direction"), Box.Min.Equals(FVector2D(100.0, 50.0)) && Box.Max.Equals(FVector2D(300.0, 250.0)));

	TestFalse(TEXT("within the threshold: a click"), IsDrag(FVector2D(10.0, 10.0), FVector2D(14.0, 14.0), 6.0));
	TestFalse(TEXT("exactly the threshold: still a click"), IsDrag(FVector2D(10.0, 10.0), FVector2D(16.0, 10.0), 6.0));
	TestTrue(TEXT("past the threshold: a drag"), IsDrag(FVector2D(10.0, 10.0), FVector2D(16.5, 10.0), 6.0));

	TestTrue(TEXT("center inside"), CircleTouchesBox(FVector2D(200.0, 150.0), 0.0, Box));
	TestTrue(TEXT("ring overlaps the left edge"), CircleTouchesBox(FVector2D(90.0, 150.0), 12.0, Box));
	TestFalse(TEXT("ring left of the box"), CircleTouchesBox(FVector2D(80.0, 150.0), 12.0, Box));
	TestTrue(TEXT("ring touches exactly"), CircleTouchesBox(FVector2D(88.0, 150.0), 12.0, Box));
	// Near a corner the ring is round: inside the corner square but outside the circle.
	TestFalse(TEXT("corner: outside the circle"), CircleTouchesBox(FVector2D(92.0, 42.0), 10.0, Box));
	TestTrue(TEXT("corner: inside the circle"), CircleTouchesBox(FVector2D(95.0, 45.0), 10.0, Box));
	TestFalse(TEXT("invalid box touches nothing"), CircleTouchesBox(FVector2D(0.0, 0.0), 100.0, FBox2D(ForceInit)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSelectionPickCapsuleTest, "Thalassa.Selection.PickCapsule", kThalassaTestFlags)
bool FThalassaSelectionPickCapsuleTest::RunTest(const FString& Parameters)
{
	using ThalassaSelection::FPickCapsule;
	using ThalassaSelection::PickCapsule;
	// A top-down camera like the game's: up and behind, looking down at 45 degrees along +X.
	const FVector Camera(-1000.0, 0.0, 1000.0);
	const auto RayTo = [&Camera](const FVector& Target) { return (Target - Camera).GetSafeNormal(); };
	const FPickCapsule Unit{FVector(0.0, 0.0, 0.0), 180.0, 48.0};

	TestEqual(TEXT("aimed at the body's middle: picked"), PickCapsule({Unit}, Camera, RayTo(FVector(0.0, 0.0, 90.0))), 0);
	TestEqual(TEXT("aimed at the feet: picked"), PickCapsule({Unit}, Camera, RayTo(FVector(0.0, 30.0, 0.0))), 0);
	TestEqual(TEXT("aimed just beside the body (a swaying mesh's gap): picked"),
	          PickCapsule({Unit}, Camera, RayTo(FVector(0.0, 40.0, 120.0))), 0);
	TestEqual(TEXT("aimed at the ground a step away: none"),
	          PickCapsule({Unit}, Camera, RayTo(FVector(0.0, 120.0, 0.0))), INDEX_NONE);
	TestEqual(TEXT("aimed over the head: none"), PickCapsule({Unit}, Camera, RayTo(FVector(0.0, 0.0, 400.0))), INDEX_NONE);
	TestEqual(TEXT("no units: none"), PickCapsule({}, Camera, RayTo(FVector::ZeroVector)), INDEX_NONE);

	// Two units on the same line of sight: the one in front (nearer the camera) wins, whatever the order.
	const FPickCapsule Front{FVector(-60.0, 0.0, 0.0), 180.0, 48.0};
	const FVector Ray = RayTo(FVector(-30.0, 0.0, 60.0));
	TestEqual(TEXT("front unit first in the list"), PickCapsule({Front, Unit}, Camera, Ray), 0);
	TestEqual(TEXT("front unit second in the list"), PickCapsule({Unit, Front}, Camera, Ray), 1);

	// Sticky: a hero standing on a shop, the trace alternating between them, must not flip the pick.
	using ThalassaSelection::PickSticky;
	const TArray<FPickCapsule> Both = {Front, Unit};
	TestEqual(TEXT("nothing kept: the trace's unit"), PickSticky(Both, 1, INDEX_NONE, Camera, Ray), 1);
	TestEqual(TEXT("kept unit still under the cursor: kept, whatever the trace hit"), PickSticky(Both, 0, 1, Camera, Ray), 1);
	TestEqual(TEXT("kept unit still under the cursor, trace missed: kept"), PickSticky(Both, INDEX_NONE, 1, Camera, Ray), 1);
	const FVector Away = RayTo(FVector(-60.0, 300.0, 0.0));  // the cursor moved off both
	TestEqual(TEXT("cursor left the kept unit: the trace's unit"), PickSticky(Both, 0, 1, Camera, Away), 0);
	TestEqual(TEXT("cursor left everything: none"), PickSticky(Both, INDEX_NONE, 1, Camera, Away), INDEX_NONE);
	TestEqual(TEXT("no trace, nothing kept: the capsule pick (front)"), PickSticky(Both, INDEX_NONE, INDEX_NONE, Camera, Ray), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSelectionRingHeightTest, "Thalassa.Selection.RingAboveGround", kThalassaTestFlags)
bool FThalassaSelectionRingHeightTest::RunTest(const FString& Parameters)
{
	// Every configured look's selection ring lies clearly above the ground layers of the generated levels (the Dota
	// map draws its layers up to 1 cm above the ground; a ring level with the lanes z-fought and flickered there).
	constexpr double kHighestGroundLayerCm = 1.0;
	constexpr double kClearanceCm = 2.0;
	const UThalassaPresenterComponent* Presenter = GetDefault<UThalassaPresenterComponent>();
	TArray<TSoftClassPtr<AThalassaUnitActor>> Looks = {Presenter->UnitActorClass};
	for (const FThalassaUnitActorClass& Entry : Presenter->UnitActorClasses)
	{
		Looks.Add(Entry.ActorClass);
	}
	for (const TSoftClassPtr<AThalassaUnitActor>& Look : Looks)
	{
		const UClass* Class = Look.LoadSynchronous();
		if (!TestNotNull(*FString::Printf(TEXT("%s loads"), *Look.ToString()), Class))
		{
			continue;
		}
		const UStaticMeshComponent* Ring = Class->GetDefaultObject<AThalassaUnitActor>()->GetSelectionRing();
		if (TestNotNull(*FString::Printf(TEXT("%s has a ring"), *Class->GetName()), Ring))
		{
			TestTrue(*FString::Printf(TEXT("%s: ring at %.1f cm, above the ground layers"), *Class->GetName(),
			                          Ring->GetRelativeLocation().Z),
			         Ring->GetRelativeLocation().Z >= kHighestGroundLayerCm + kClearanceCm);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSelectionTeamGreenTest, "Thalassa.Selection.TeamIsGreen", kThalassaTestFlags)
bool FThalassaSelectionTeamGreenTest::RunTest(const FString& Parameters)
{
	// Owner's decision (2026-11-08): your team is green everywhere, own and allied units alike (StarCraft); enemies red.
	const FThalassaRelationColors Defaults;
	TestTrue(TEXT("relation colors: allies like your own units"), Defaults.Ally.Equals(Defaults.Own));
	TestTrue(TEXT("relation colors: your team green"), Defaults.Own.G > Defaults.Own.R && Defaults.Own.G > Defaults.Own.B);
	const TSubclassOf<UThalassaMinimapWidget> Minimap = GetDefault<AThalassaPlayerControllerBase>()->MinimapWidgetClass.LoadSynchronous();
	if (TestNotNull(TEXT("configured minimap loads"), Minimap.Get()))
	{
		const FThalassaRelationColors& Relations = Minimap->GetDefaultObject<UThalassaMinimapWidget>()->Style.Relations;
		TestTrue(TEXT("minimap: allies like your own units"), Relations.Ally.Equals(Relations.Own));
	}
	const UThalassaPresenterComponent* Presenter = GetDefault<UThalassaPresenterComponent>();
	TArray<TSoftClassPtr<AThalassaUnitActor>> Looks = {Presenter->UnitActorClass};
	for (const FThalassaUnitActorClass& Entry : Presenter->UnitActorClasses)
	{
		Looks.Add(Entry.ActorClass);
	}
	for (const TSoftClassPtr<AThalassaUnitActor>& Look : Looks)
	{
		const UClass* Class = Look.LoadSynchronous();
		if (!Class)
		{
			continue;  // RingAboveGround reports it
		}
		const AThalassaUnitActor* Actor = Class->GetDefaultObject<AThalassaUnitActor>();
		TestTrue(*FString::Printf(TEXT("%s: ally ring like your own"), *Class->GetName()),
		         Actor->SelectionMaterials.Ally == Actor->SelectionMaterials.Own);
		TestTrue(*FString::Printf(TEXT("%s: ally body like your own"), *Class->GetName()),
		         Actor->BodyMaterials.Ally == Actor->BodyMaterials.Own);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSelectionRulesTest, "Thalassa.Selection.DotaRules", kThalassaTestFlags)
bool FThalassaSelectionRulesTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaSelection;
	// Box: only commandable units; heroes first, then by entity index.
	TArray<FBoxCandidate> Candidates;
	const auto Add = [&Candidates](double X, bool bCommandable, bool bHero, int32 Entity)
	{
		FBoxCandidate& C = Candidates.AddDefaulted_GetRef();
		C.ScreenCenter = FVector2D(X, 100.0);
		C.ScreenRadius = 5.0;
		C.bCommandable = bCommandable;
		C.bHero = bHero;
		C.EntityIndex = Entity;
	};
	Add(110.0, true, false, 7);   // 0: own creep
	Add(120.0, false, false, 3);  // 1: enemy creep
	Add(130.0, true, true, 9);    // 2: own hero
	Add(140.0, true, false, 2);   // 3: own creep, lower index
	Add(900.0, true, true, 1);    // 4: own hero outside the box
	const FBox2D Box(FVector2D(100.0, 50.0), FVector2D(200.0, 150.0));
	TestEqual(TEXT("own units in the box, hero first, then by index"), PickInBox(Candidates, Box), TArray<int32>{2, 3, 0});
	TestEqual(TEXT("a box over enemies only picks nothing"),
	          PickInBox(Candidates, FBox2D(FVector2D(118.0, 90.0), FVector2D(122.0, 110.0))), TArray<int32>{});

	// Box outcomes (units as ints).
	const TArray<int32> Group{1, 2};
	TestEqual(TEXT("box replaces"), AfterBox(Group, true, TArray<int32>{3, 4}, false), TArray<int32>{3, 4});
	TestEqual(TEXT("empty box keeps the selection"), AfterBox(Group, true, TArray<int32>{}, false), Group);
	TestEqual(TEXT("empty Shift box keeps it too"), AfterBox(Group, true, TArray<int32>{}, true), Group);
	TestEqual(TEXT("Shift box appends new units"), AfterBox(Group, true, TArray<int32>{2, 5}, true), (TArray<int32>{1, 2, 5}));
	TestEqual(TEXT("Shift box over an inspected enemy replaces it"), AfterBox(TArray<int32>{8}, false, TArray<int32>{3}, true),
	          TArray<int32>{3});

	// Click outcomes.
	TestEqual(TEXT("click selects only that unit"), AfterUnitClick(Group, true, 5, true, false), TArray<int32>{5});
	TestEqual(TEXT("click on an enemy inspects it"), AfterUnitClick(Group, true, 8, false, false), TArray<int32>{8});
	TestEqual(TEXT("Shift click adds"), AfterUnitClick(Group, true, 5, true, true), (TArray<int32>{1, 2, 5}));
	TestEqual(TEXT("Shift click removes"), AfterUnitClick(Group, true, 1, true, true), TArray<int32>{2});
	TestEqual(TEXT("Shift click never empties the selection"), AfterUnitClick(TArray<int32>{2}, true, 2, true, true),
	          TArray<int32>{2});
	TestEqual(TEXT("Shift click on an enemy leaves the group"), AfterUnitClick(Group, true, 8, false, true), Group);
	TestEqual(TEXT("Shift click while inspecting: select it"), AfterUnitClick(TArray<int32>{8}, false, 5, true, true),
	          TArray<int32>{5});
	TestEqual(TEXT("Shift click with nothing selected: select it"), AfterUnitClick(TArray<int32>{}, false, 8, false, true),
	          TArray<int32>{8});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSelectionBoxWidgetTest, "Thalassa.Selection.BoxWidget", kThalassaTestFlags)
bool FThalassaSelectionBoxWidgetTest::RunTest(const FString& Parameters)
{
	// Viewport pixels -> Slate units: a 1920 x 1080 viewport drawn at DPI scale 1.5 is 1280 x 720 local.
	const FBox2D Local = UThalassaSelectionBoxWidget::ViewportToLocal(FBox2D(FVector2D(300.0, 150.0), FVector2D(600.0, 450.0)),
	                                                                  FVector2D(1920.0, 1080.0), FVector2D(1280.0, 720.0));
	TestTrue(TEXT("scaled by the DPI"), Local.bIsValid && Local.Min.Equals(FVector2D(200.0, 100.0)) && Local.Max.Equals(FVector2D(400.0, 300.0)));
	TestFalse(TEXT("empty viewport: no box"),
	          UThalassaSelectionBoxWidget::ViewportToLocal(FBox2D(FVector2D(0.0, 0.0), FVector2D(1.0, 1.0)), FVector2D::ZeroVector,
	                                                       FVector2D(100.0, 100.0)).bIsValid);

	// The default widget class of the controller is the native box (no asset needed).
	TestTrue(TEXT("controller default box class"),
	         GetDefault<AThalassaPlayerControllerBase>()->SelectionBoxWidgetClass.Get() == UThalassaSelectionBoxWidget::StaticClass());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSelectionUnitActorTest, "Thalassa.Selection.UnitActor", kThalassaTestFlags)
bool FThalassaSelectionUnitActorTest::RunTest(const FString& Parameters)
{
	// The configured unit Blueprint: the box picks by its ring (a 120 cm plane: radius 60).
	UClass* Class = GetDefault<UThalassaPresenterComponent>()->UnitActorClass.LoadSynchronous();
	if (!TestNotNull(TEXT("presenter UnitActorClass is configured and loads"), Class))
	{
		return false;
	}
	FThalassaTestWorld Test(TEXT("ThalassaSelectionUnitActorTest"));
	AThalassaUnitActor* Configured = Test.World->SpawnActor<AThalassaUnitActor>(Class, FTransform(FVector(500.0, 0.0, 0.0)));
	AThalassaUnitActor* Native = Test.World->SpawnActor<AThalassaUnitActor>(AThalassaUnitActor::StaticClass(), FTransform::Identity);
	if (!TestNotNull(TEXT("spawned"), Configured) || !TestNotNull(TEXT("spawned native"), Native))
	{
		return false;
	}
	TestTrue(TEXT("ring radius from the Blueprint's ring"), FMath::IsNearlyEqual(Configured->GetSelectionRadius(), 60.0, 1.0));
	TestEqual(TEXT("no ring mesh: the fallback"), Native->GetSelectionRadius(), static_cast<double>(Native->FallbackSelectionRadius));

	FThalassaEntityInfo Hero;
	Hero.Kind = EThalassaUnitKind::Hero;
	Native->InitializeFromInfo(Hero, 0, 0);
	TestEqual(TEXT("kind taken from the entity"), Native->UnitKind, EThalassaUnitKind::Hero);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSelectionControllerTest, "Thalassa.Selection.Controller", kThalassaTestFlags)
bool FThalassaSelectionControllerTest::RunTest(const FString& Parameters)
{
	// The base controller commands nothing (replay viewer): every click inspects one unit.
	FThalassaTestWorld Test(TEXT("ThalassaSelectionControllerTest"));
	AThalassaPlayerControllerBase* PC = Test.World->SpawnActor<AThalassaPlayerControllerBase>();
	AThalassaUnitActor* A = Test.World->SpawnActor<AThalassaUnitActor>();
	AThalassaUnitActor* B = Test.World->SpawnActor<AThalassaUnitActor>();
	AThalassaUnitActor* Shot = Test.World->SpawnActor<AThalassaUnitActor>();
	if (!TestNotNull(TEXT("controller"), PC) || !A || !B || !Shot)
	{
		return false;
	}
	Shot->bIsProjectile = true;

	PC->SetSelection({A, B, Shot, A});
	TestEqual(TEXT("set: projectiles and duplicates skipped"), PC->GetSelectedUnits(), (TArray<AThalassaUnitActor*>{A, B}));
	TestTrue(TEXT("rings on"), A->IsSelected() && B->IsSelected() && !Shot->IsSelected());

	PC->ClickSelect(B, /*bShift=*/false);
	TestEqual(TEXT("click: only that unit"), PC->GetSelectedUnits(), TArray<AThalassaUnitActor*>{B});
	TestTrue(TEXT("the other ring off"), !A->IsSelected() && B->IsSelected());

	PC->ClickSelect(A, /*bShift=*/true);
	TestEqual(TEXT("Shift click without a group: inspect the clicked unit"), PC->GetSelectedUnits(), TArray<AThalassaUnitActor*>{A});

	PC->ClickSelect(Shot, /*bShift=*/false);
	TestEqual(TEXT("a projectile cannot be clicked"), PC->GetSelectedUnits(), TArray<AThalassaUnitActor*>{A});

	// A selected unit that goes into the fog leaves the selection and loses its ring (it must not come back lit).
	A->SetFogged(true);
	PC->ClickSelect(B, /*bShift=*/true);
	TestEqual(TEXT("fogged unit dropped"), PC->GetSelectedUnits(), TArray<AThalassaUnitActor*>{B});
	TestFalse(TEXT("fogged unit's ring off"), A->IsSelected());
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
