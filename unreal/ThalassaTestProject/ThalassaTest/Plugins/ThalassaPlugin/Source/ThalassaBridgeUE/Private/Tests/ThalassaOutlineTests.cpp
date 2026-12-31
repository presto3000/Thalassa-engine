// Unreal automation tests for Dota's hover outline (AThalassaUnitOutline, AThalassaUnitActor::SetOutlined) and the
// order markers on the ground (AThalassaPlayerControllerBase::MoveOrderEffect / AttackOrderEffect,
// FThalassaGroundMarkers); docs/selection.md "Hover outline" and "Order markers". What the glow and the markers look like
// needs a window and is not covered here (docs/selection.md says how it was checked). Niagara spawns no components
// where nothing can render (-nullrhi): the marker test then checks the configuration only.
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa.Outline; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "Components/PostProcessComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

#include "Framework/ThalassaPlayerControllerBase.h"
#include "Net/ThalassaNetPlayerController.h"
#include "Presentation/ThalassaGroundMarkers.h"
#include "Presentation/ThalassaUnitActor.h"
#include "Presentation/ThalassaUnitOutline.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaOutlineRectTest, "Thalassa.Outline.ViewportRect", kThalassaTestFlags)
bool FThalassaOutlineRectTest::RunTest(const FString& Parameters)
{
	using ThalassaOutline::ViewportRect;
	const FVector2D Viewport(1000.0, 500.0);
	const FLinearColor Whole(0.0f, 0.0f, 1.0f, 1.0f);
	const FVector2D Corners[] = {{100.0, 50.0}, {300.0, 250.0}, {200.0, 100.0}};
	TestTrue(TEXT("the corners' box widened by the margin, as viewport UV"),
	         ViewportRect(Corners, true, Viewport, 10.0).Equals(FLinearColor(0.09f, 0.08f, 0.31f, 0.52f), 1e-5f));
	const FVector2D Edge[] = {{-50.0, 20.0}, {1200.0, 480.0}};
	TestTrue(TEXT("clamped to the viewport"),
	         ViewportRect(Edge, true, Viewport, 10.0).Equals(FLinearColor(0.0f, 0.02f, 1.0f, 0.98f), 1e-5f));
	TestTrue(TEXT("a corner behind the camera: the whole viewport"),
	         ViewportRect(Corners, false, Viewport, 10.0).Equals(Whole, 1e-6f));
	TestTrue(TEXT("no corners: the whole viewport"), ViewportRect({}, true, Viewport, 10.0).Equals(Whole, 1e-6f));
	TestTrue(TEXT("no viewport: the whole viewport"),
	         ViewportRect(Corners, true, FVector2D::ZeroVector, 10.0).Equals(Whole, 1e-6f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaOutlineMarksMeshesTest, "Thalassa.Outline.MarksMeshes", kThalassaTestFlags)
bool FThalassaOutlineMarksMeshesTest::RunTest(const FString& Parameters)
{
	FThalassaTestWorld Test(TEXT("ThalassaOutlineMarksMeshesTest"));
	AThalassaUnitActor* Unit = Test.World->SpawnActor<AThalassaUnitActor>();
	if (!TestNotNull(TEXT("unit actor"), Unit))
	{
		return false;
	}
	const auto Marked = [](const UStaticMeshComponent& Mesh)
	{
		return Mesh.bRenderCustomDepth && Mesh.CustomDepthStencilValue == AThalassaUnitOutline::kStencilValue;
	};
	Unit->SetOutlined(true, AThalassaUnitOutline::kStencilValue);
	TestTrue(TEXT("outlined"), Unit->IsOutlined());
	TInlineComponentArray<UStaticMeshComponent*> Meshes(Unit);
	int32 Bodies = 0;
	for (const UStaticMeshComponent* Mesh : Meshes)
	{
		if (Mesh->GetFName() == FName(TEXT("SelectionRing")))
		{
			TestFalse(TEXT("the selection ring is not outlined"), Mesh->bRenderCustomDepth);
		}
		else
		{
			++Bodies;
			TestTrue(TEXT("the body draws into custom depth with the outline's stencil"), Marked(*Mesh));
		}
	}
	TestEqual(TEXT("one body mesh"), Bodies, 1);
	Unit->SetOutlined(false, AThalassaUnitOutline::kStencilValue);
	TestFalse(TEXT("outline removed"), Unit->IsOutlined());
	for (const UStaticMeshComponent* Mesh : Meshes)
	{
		TestFalse(TEXT("no mesh draws into custom depth any more"), Mesh->bRenderCustomDepth);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaOutlineHoverTest, "Thalassa.Outline.ShowAndHide", kThalassaTestFlags)
bool FThalassaOutlineHoverTest::RunTest(const FString& Parameters)
{
	// The configured outline (Config/DefaultGame.ini), also for controller subclasses (config is inherited), and the
	// project setting it needs.
	for (UClass* Controller : {AThalassaPlayerControllerBase::StaticClass(), AThalassaNetPlayerController::StaticClass()})
	{
		TestNotNull(*FString::Printf(TEXT("%s: UnitOutlineClass is configured and loads"), *Controller->GetName()),
		            GetDefault<AThalassaPlayerControllerBase>(Controller)->UnitOutlineClass.LoadSynchronous());
	}
	const IConsoleVariable* CustomDepth = IConsoleManager::Get().FindConsoleVariable(TEXT("r.CustomDepth"));
	TestTrue(TEXT("r.CustomDepth=3 (custom depth with stencil)"), CustomDepth && CustomDepth->GetInt() == 3);
	const TSubclassOf<AThalassaUnitOutline> OutlineClass =
		GetDefault<AThalassaPlayerControllerBase>()->UnitOutlineClass.LoadSynchronous();
	if (!OutlineClass || !TestNotNull(TEXT("the outline Blueprint has its material"),
	                                  OutlineClass->GetDefaultObject<AThalassaUnitOutline>()->OutlineMaterial.Get()))
	{
		return false;
	}

	FThalassaTestWorld Test(TEXT("ThalassaOutlineHoverTest"));
	AThalassaUnitOutline* Outline = Test.World->SpawnActor<AThalassaUnitOutline>(OutlineClass);
	APlayerController* Viewer = Test.World->SpawnActor<APlayerController>();
	AThalassaUnitActor* Ally = Test.World->SpawnActor<AThalassaUnitActor>();
	AThalassaUnitActor* Enemy = Test.World->SpawnActor<AThalassaUnitActor>();
	if (!TestNotNull(TEXT("actors"), Outline) || !Viewer || !Ally || !Enemy)
	{
		return false;
	}
	TestFalse(TEXT("nothing outlined: post-process off"), Outline->GetPostProcess()->bEnabled);

	Outline->ShowOutline(*Ally, EThalassaViewerRelation::Ally, 0, *Viewer);
	TestTrue(TEXT("the hovered ally is outlined"), Outline->GetOutlinedUnit() == Ally && Ally->IsOutlined());
	TestTrue(TEXT("allies glow like your own units (Dota: green)"),
	         Outline->GetOutlineColor().Equals(Outline->OutlineColors.Own));
	TestTrue(TEXT("post-process on, with the outline material"),
	         Outline->GetPostProcess()->bEnabled && Outline->GetPostProcess()->Settings.WeightedBlendables.Array.Num() == 1);
	TestTrue(TEXT("no viewport to project to: the whole screen box"),
	         Outline->GetOutlineRect().Equals(FLinearColor(0.0f, 0.0f, 1.0f, 1.0f)));

	Outline->ShowOutline(*Ally, EThalassaViewerRelation::Ally, 0, *Viewer);
	TestTrue(TEXT("shown again every frame: stays outlined"), Ally->IsOutlined());
	TestEqual(TEXT("one material instance, not one per frame"),
	          Outline->GetPostProcess()->Settings.WeightedBlendables.Array.Num(), 1);

	Outline->ShowOutline(*Enemy, EThalassaViewerRelation::Enemy, 1, *Viewer);
	TestTrue(TEXT("the cursor moved to an enemy: only it is outlined"),
	         Outline->GetOutlinedUnit() == Enemy && Enemy->IsOutlined() && !Ally->IsOutlined());
	TestTrue(TEXT("enemies glow red"), Outline->GetOutlineColor().Equals(Outline->OutlineColors.Enemy));
	TestTrue(TEXT("red is not green"), !Outline->OutlineColors.Enemy.Equals(Outline->OutlineColors.Own));

	Outline->HideOutline();
	TestTrue(TEXT("hidden: nothing outlined, post-process off"),
	         Outline->GetOutlinedUnit() == nullptr && !Enemy->IsOutlined() && !Outline->GetPostProcess()->bEnabled);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaOrderMarkerTest, "Thalassa.Outline.OrderMarkers", kThalassaTestFlags)
bool FThalassaOrderMarkerTest::RunTest(const FString& Parameters)
{
	for (UClass* Controller : {AThalassaPlayerControllerBase::StaticClass(), AThalassaNetPlayerController::StaticClass()})
	{
		const AThalassaPlayerControllerBase* Defaults = GetDefault<AThalassaPlayerControllerBase>(Controller);
		TestNotNull(*FString::Printf(TEXT("%s: MoveOrderEffect is configured and loads"), *Controller->GetName()),
		            Defaults->MoveOrderEffect.LoadSynchronous());
		TestNotNull(*FString::Printf(TEXT("%s: AttackOrderEffect is configured and loads"), *Controller->GetName()),
		            Defaults->AttackOrderEffect.LoadSynchronous());
	}
	const AThalassaPlayerControllerBase* Defaults = GetDefault<AThalassaPlayerControllerBase>();
	TestTrue(TEXT("move and attack markers differ (green / red)"),
	         Defaults->MoveOrderEffect.ToSoftObjectPath() != Defaults->AttackOrderEffect.ToSoftObjectPath());
	UNiagaraSystem* System = Defaults->MoveOrderEffect.LoadSynchronous();
	if (!System)
	{
		return false;
	}

	// The markers every order plays through (also the ping's): at most MaxPlaying, the oldest end first.
	FThalassaTestWorld Test(TEXT("ThalassaOrderMarkerTest"));
	FThalassaGroundMarkers Markers;
	TestNull(TEXT("no system: nothing played"), Markers.Play(Test.World, nullptr, FVector::ZeroVector, 3));
	const FVector Ground(500.0, 300.0, 2.0);
	const UNiagaraComponent* First = Markers.Play(Test.World, System, Ground, 3);
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("No rendering (-nullrhi): Niagara spawns no markers; run with rendering to check them."));
		TestNull(TEXT("no rendering: no marker"), First);
		TestEqual(TEXT("no rendering: none counted"), Markers.Num(), 0);
		return true;
	}
	if (TestNotNull(TEXT("a marker"), First))
	{
		TestTrue(TEXT("plays the order system"), First->GetAsset() == System);
		TestTrue(TEXT("at the ground point"), First->GetComponentLocation().Equals(Ground, 1e-3));
	}
	for (int32 I = 0; I < 5; ++I)
	{
		(void)Markers.Play(Test.World, System, Ground + FVector(100.0 * I, 0.0, 0.0), 3);
	}
	TestEqual(TEXT("click spam: at most MaxPlaying markers"), Markers.Num(), 3);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
