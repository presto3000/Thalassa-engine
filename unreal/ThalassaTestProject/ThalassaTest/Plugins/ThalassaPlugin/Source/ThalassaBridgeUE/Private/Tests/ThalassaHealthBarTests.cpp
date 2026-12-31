// Unreal automation tests for the world-space health bars (AThalassaHealthBars, ThalassaSimQueries::GetHealthBars;
// design and measurements in docs/health_bars.md): the bar data per entity, the instances (count, place, size,
// custom data, color per relation), updates only when something changed, the configured Blueprint spawned by the
// presenter and its overlay material settings. Drawing needs a window and is not covered here. Run headless:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Materials/Material.h"
#include "UObject/Package.h"

#include "Core/ThalassaSimQueries.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Presentation/ThalassaHealthBars.h"
#include "Presentation/ThalassaPresenterComponent.h"

namespace
{
	// The custom data float Index of bar instance Instance.
	float HealthBarCustomData(const UInstancedStaticMeshComponent& Bars, int32 Instance, int32 Index)
	{
		return Bars.PerInstanceSMCustomData[Instance * AThalassaHealthBars::kCustomDataFloats + Index];
	}

	// The bar instance whose lower edge is Shape.HeightAboveGround above Ground (INDEX_NONE if none): the bar's center
	// is half its drawn height further along the camera's up (Up).
	int32 FindHealthBarAbove(const UInstancedStaticMeshComponent& Bars, const FVector& Ground,
	                         const FThalassaHealthBarShape& Shape, const FVector& Up, double MeshSize)
	{
		for (int32 I = 0; I < Bars.GetInstanceCount(); ++I)
		{
			FTransform Transform;
			if (!Bars.GetInstanceTransform(I, Transform, /*bWorldSpace=*/true))
			{
				continue;
			}
			const FVector LowerEdge = Ground + FVector(0.0, 0.0, static_cast<double>(Shape.HeightAboveGround));
			const double HalfHeight = Transform.GetScale3D().Y * MeshSize * 0.5;
			if (Transform.GetLocation().Equals(LowerEdge + Up * HalfHeight, 0.1))
			{
				return I;
			}
		}
		return INDEX_NONE;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHealthBarQueryTest, "Thalassa.HealthBars.Query", kThalassaTestFlags)
bool FThalassaHealthBarQueryTest::RunTest(const FString& Parameters)
{
	UThalassaWorldSubsystem* Sim = NewObject<UThalassaWorldSubsystem>(GetTransientPackage());
	Sim->StartMatch(21);
	const FThalassaEntityHandle Archer = Sim->SpawnUnitFromDef(102, FVector(0.0, 0.0, 0.0), 1, 0);   // hero, ranged
	const FThalassaEntityHandle Creep = Sim->SpawnUnitFromDef(104, FVector(0.0, 500.0, 0.0), 2, 1);  // melee creep
	TestTrue(TEXT("spawned"), Archer.IsValid() && Creep.IsValid());

	TArray<FThalassaHealthBarData> Bars;
	ThalassaSimQueries::GetHealthBars(Sim->GetPresentedSim(), ThalassaSimQueries::kVisionAll, Bars);
	TestEqual(TEXT("one bar per unit (the hero's courier too)"), Bars.Num(), 3);
	for (const FThalassaHealthBarData& Bar : Bars)
	{
		const FThalassaEntityInfo Info = Sim->GetEntityInfo(Bar.Entity);
		TestTrue(TEXT("location"), Bar.Location.Equals(Info.Location, 1e-3));
		TestTrue(TEXT("health fraction"), FMath::IsNearlyEqual(Bar.HealthFraction, Info.Health / Info.MaxHealth, 1e-5f));
		const float Mana = Info.MaxMana > 0.0f ? Info.Mana / Info.MaxMana : -1.0f;
		TestTrue(TEXT("mana fraction (-1 without a pool)"), FMath::IsNearlyEqual(Bar.ManaFraction, Mana, 1e-5f));
		TestTrue(TEXT("owner, team, kind"), Bar.OwnerPlayer == Info.OwnerPlayer && Bar.Team == Info.Team && Bar.Kind == Info.Kind);
	}
	const FThalassaHealthBarData* HeroBar = Bars.FindByPredicate([&Archer](const FThalassaHealthBarData& B) { return B.Entity == Archer; });
	TestTrue(TEXT("the hero has a mana bar"), HeroBar && HeroBar->ManaFraction >= 0.0f && HeroBar->Kind == EThalassaUnitKind::Hero);

	// The archer shoots the creep: no bar for the arrow, the creep's bar drops.
	Sim->IssueAttack(Archer, Creep, 0.0f);
	bool bSawProjectile = false;
	for (int32 T = 0; T < 60 * 5; ++T)
	{
		Sim->StepTicks(1);
		for (const FThalassaEntityHandle& E : ThalassaSimQueries::GetAllEntities(Sim->GetPresentedSim()))
		{
			bSawProjectile |= Sim->GetEntityInfo(E).bIsProjectile;
		}
		ThalassaSimQueries::GetHealthBars(Sim->GetPresentedSim(), ThalassaSimQueries::kVisionAll, Bars);
		if (bSawProjectile)
		{
			TestTrue(TEXT("no bar for a projectile"), Bars.Num() <= 3);
		}
	}
	TestTrue(TEXT("the archer shot"), bSawProjectile);
	const FThalassaHealthBarData* CreepBar = Bars.FindByPredicate([&Creep](const FThalassaHealthBarData& B) { return B.Entity == Creep; });
	TestTrue(TEXT("the creep's bar dropped (or it died)"), !CreepBar || CreepBar->HealthFraction < 1.0f);

	ThalassaSimQueries::GetHealthBars(nullptr, ThalassaSimQueries::kVisionAll, Bars);
	TestEqual(TEXT("no simulation: no bars (the array is reset)"), Bars.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHealthBarInstancesTest, "Thalassa.HealthBars.Instances", kThalassaTestFlags)
bool FThalassaHealthBarInstancesTest::RunTest(const FString& Parameters)
{
	FThalassaTestWorld Test(TEXT("ThalassaHealthBarInstancesTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	AThalassaHealthBars* Bars = Test.World->SpawnActor<AThalassaHealthBars>();
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("bars actor"), Bars))
	{
		return false;
	}
	Sim->StartMatch(22);
	const FVector HeroAt(0.0, 0.0, 0.0);
	const FVector CreepAt(300.0, 800.0, 0.0);
	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(101, HeroAt, Sim->GetLocalPlayerId(), Sim->GetLocalTeam());  // own hero
	(void)Sim->SpawnUnitFromDef(104, CreepAt, Sim->GetLocalPlayerId() + 1, 1 - Sim->GetLocalTeam());  // enemy creep

	const FRotator Camera(-60.0, 0.0, 0.0);
	const FVector CameraAt(-1600.0, 0.0, 2770.0);
	Bars->ConstantScreenSizeDistance = 0.0f;  // world sizes here; the screen-size scaling is checked below
	TestTrue(TEXT("first update"), Bars->UpdateBars(Sim, CameraAt, Camera, 0.0));
	TestEqual(TEXT("one bar per unit (the hero's courier too)"), Bars->GetBarCount(), 3);
	const UInstancedStaticMeshComponent& Mesh = *Bars->GetBarsComponent();
	const double MeshSize = static_cast<double>(Bars->MeshSize);
	const FVector Up = FRotationMatrix(Camera).GetScaledAxis(EAxis::Z);
	const int32 HeroBar = FindHealthBarAbove(Mesh, HeroAt, Bars->HeroBar, Up, MeshSize);
	const int32 CreepBar = FindHealthBarAbove(Mesh, CreepAt, Bars->CreepBar, Up, MeshSize);
	if (!TestTrue(TEXT("bars above their units (lower edge at the kind's height)"), HeroBar != INDEX_NONE && CreepBar != INDEX_NONE))
	{
		return false;
	}
	FTransform HeroTransform;
	Mesh.GetInstanceTransform(HeroBar, HeroTransform, true);
	TestTrue(TEXT("hero bar size"), HeroTransform.GetScale3D().Equals(
		FVector(Bars->HeroBar.Size.X / MeshSize, Bars->HeroBar.Size.Y / MeshSize, 1.0), 1e-4));
	TestTrue(TEXT("hero bar's lower edge clears a 1.9 m model"), Bars->HeroBar.HeightAboveGround > 190.0f);
	FTransform CreepTransform;
	Mesh.GetInstanceTransform(CreepBar, CreepTransform, true);
	TestTrue(TEXT("creep bar size: narrower"), CreepTransform.GetScale3D().Equals(
		FVector(Bars->CreepBar.Size.X / MeshSize, Bars->CreepBar.Size.Y / MeshSize, 1.0), 1e-4) &&
		Bars->CreepBar.Size.X < Bars->UnitBar.Size.X);
	const FVector Normal = HeroTransform.GetRotation().GetAxisZ();
	TestTrue(TEXT("faces the camera"), Normal.Equals(-Camera.Vector(), 1e-3));
	TestEqual(TEXT("full health"), HealthBarCustomData(Mesh, HeroBar, 0), 1.0f);
	TestEqual(TEXT("no lost health yet"), HealthBarCustomData(Mesh, HeroBar, 1), 1.0f);
	TestTrue(TEXT("hero has mana"), HealthBarCustomData(Mesh, HeroBar, 2) >= 0.0f);
	TestTrue(TEXT("creep has no mana"), HealthBarCustomData(Mesh, CreepBar, 2) < 0.0f);
	const FLinearColor HeroColor(HealthBarCustomData(Mesh, HeroBar, 3), HealthBarCustomData(Mesh, HeroBar, 4),
	                             HealthBarCustomData(Mesh, HeroBar, 5));
	const FLinearColor CreepColor(HealthBarCustomData(Mesh, CreepBar, 3), HealthBarCustomData(Mesh, CreepBar, 4),
	                              HealthBarCustomData(Mesh, CreepBar, 5));
	TestTrue(TEXT("own color"), HeroColor.Equals(Bars->Colors.Own.CopyWithNewOpacity(1.0f)));
	TestTrue(TEXT("enemy color"), CreepColor.Equals(Bars->Colors.Enemy.CopyWithNewOpacity(1.0f)));

	// Updates only when something a bar shows can have changed.
	TestFalse(TEXT("same tick, same camera: skipped"), Bars->UpdateBars(Sim, CameraAt, Camera, 0.0));

	// A moving unit's bar keeps its instance and moves with it.
	Sim->MoveUnitTo(Hero, FVector(0.0, 2000.0, 0.0), 600.0f);
	Sim->StepTicks(10);
	TestTrue(TEXT("simulation advanced: updated"), Bars->UpdateBars(Sim, CameraAt, Camera, 0.0));
	TestEqual(TEXT("still one instance per unit"), Bars->GetBarCount(), 3);
	const FVector HeroNow = Sim->GetEntityInfo(Hero).Location;
	TestFalse(TEXT("the hero moved"), HeroNow.Equals(HeroAt, 1.0));
	TestTrue(TEXT("hero bar moved with the hero"), FindHealthBarAbove(Mesh, HeroNow, Bars->HeroBar, Up, MeshSize) != INDEX_NONE);
	TestFalse(TEXT("next frame, nothing changed: no rewrite"), Bars->UpdateBars(Sim, CameraAt, Camera, 0.0));
	// Constant screen size: a bar twice as far from the camera is twice as large; its lower edge stays put.
	Bars->ConstantScreenSizeDistance = 1000.0f;
	const FVector HeroGround = Sim->GetEntityInfo(Hero).Location;
	const FVector HeroEdgeAt = HeroGround + FVector(0.0, 0.0, static_cast<double>(Bars->HeroBar.HeightAboveGround));
	for (const double Distance : {1000.0, 2000.0})
	{
		TestTrue(TEXT("camera moved: updated"), Bars->UpdateBars(Sim, HeroEdgeAt - Camera.Vector() * Distance, Camera, 0.0));
		const int32 Scaled = FindHealthBarAbove(Mesh, HeroGround, Bars->HeroBar, Up, MeshSize);
		FTransform ScaledTransform;
		TestTrue(*FString::Printf(TEXT("hero bar's lower edge kept at %.0f from the camera"), Distance),
		         Scaled != INDEX_NONE && Mesh.GetInstanceTransform(Scaled, ScaledTransform, true));
		TestTrue(*FString::Printf(TEXT("hero bar at %.0f from the camera"), Distance), FMath::IsNearlyEqual(
			ScaledTransform.GetScale3D().X, Bars->HeroBar.Size.X / MeshSize * Distance / 1000.0, 1e-3));
	}
	Bars->ConstantScreenSizeDistance = 0.0f;
	TestTrue(TEXT("camera turned: updated"), Bars->UpdateBars(Sim, CameraAt, FRotator(-60.0, 30.0, 0.0), 0.0));

	// Units gone: their bars go.
	Sim->StartMatch(23);
	(void)Sim->SpawnUnitFromDef(104, CreepAt, 2, 1);
	TestTrue(TEXT("new match: updated"), Bars->UpdateBars(Sim, CameraAt, Camera, 0.0));
	TestEqual(TEXT("one bar left"), Bars->GetBarCount(), 1);
	TestTrue(TEXT("no simulation: updated"), Bars->UpdateBars(nullptr, CameraAt, Camera, 0.0));
	TestEqual(TEXT("no bars"), Bars->GetBarCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHealthBarLostHealthTest, "Thalassa.HealthBars.LostHealth", kThalassaTestFlags)
bool FThalassaHealthBarLostHealthTest::RunTest(const FString& Parameters)
{
	FThalassaTestWorld Test(TEXT("ThalassaHealthBarLostHealthTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	AThalassaHealthBars* Bars = Test.World->SpawnActor<AThalassaHealthBars>();
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("bars actor"), Bars))
	{
		return false;
	}
	Sim->StartMatch(25);
	const FThalassaEntityHandle Archer = Sim->SpawnUnitFromDef(102, FVector(0.0, 0.0, 0.0), 1, 0);
	const FThalassaEntityHandle Victim = Sim->SpawnUnitFromDef(101, FVector(0.0, 500.0, 0.0), 2, 1);  // a hero
	const FThalassaEntityHandle Creep = Sim->SpawnUnitFromDef(104, FVector(0.0, -500.0, 0.0), 2, 1);
	const FRotator Camera(-60.0, 0.0, 0.0);
	const FVector CameraAt(-1600.0, 0.0, 2770.0);
	double Now = 100.0;
	Bars->UpdateBars(Sim, CameraAt, Camera, Now);
	TestEqual(TEXT("full bar: no white part"), Bars->GetLostHealthEnd(Victim), 1.0f);

	// The archer hits the hero: the lost part stays white, then shrinks to the bar's health.
	const auto HitUntilHurt = [&](const FThalassaEntityHandle& Target)
	{
		Sim->IssueAttack(Archer, Target, 0.0f);
		float Fraction = 1.0f;
		for (int32 T = 0; T < 60 * 5 && Fraction >= 1.0f; ++T)
		{
			Sim->StepTicks(1);
			Now += 1.0 / 60.0;
			Bars->UpdateBars(Sim, CameraAt, Camera, Now);
			Fraction = Sim->GetEntityInfo(Target).Health / Sim->GetEntityInfo(Target).MaxHealth;
		}
		return Fraction;
	};
	const float Health = HitUntilHurt(Victim);
	if (!TestTrue(TEXT("the hero was hit"), Health < 1.0f))
	{
		return false;
	}
	const double HitAt = Now;
	TestEqual(TEXT("right after the hit: white up to the old health"), Bars->GetLostHealthEnd(Victim), 1.0f);
	Bars->UpdateBars(Sim, CameraAt, Camera, HitAt + Bars->LostHealthHoldSeconds * 0.5);
	TestEqual(TEXT("held for LostHealthHoldSeconds"), Bars->GetLostHealthEnd(Victim), 1.0f);
	Bars->UpdateBars(Sim, CameraAt, Camera, HitAt + Bars->LostHealthHoldSeconds + 0.01);  // a small hit: shrinks away fast
	const float Shrinking = Bars->GetLostHealthEnd(Victim);
	TestTrue(*FString::Printf(TEXT("then shrinking (white end %.3f, health %.3f)"), Shrinking, Health), Shrinking < 1.0f && Shrinking > Health);
	Bars->UpdateBars(Sim, CameraAt, Camera, HitAt + Bars->LostHealthHoldSeconds + 10.0);
	TestTrue(TEXT("gone: down to the health"), FMath::IsNearlyEqual(Bars->GetLostHealthEnd(Victim), Health, 1e-5f));

	// A creep's bar just drops (bCreepLostHealth off).
	const float CreepHealth = HitUntilHurt(Creep);
	if (!TestTrue(TEXT("the creep was hit"), CreepHealth < 1.0f))
	{
		return false;
	}
	TestTrue(TEXT("creep: no white part"), FMath::IsNearlyEqual(Bars->GetLostHealthEnd(Creep), CreepHealth, 1e-5f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHealthBarBlueprintTest, "Thalassa.HealthBars.ConfiguredBlueprint", kThalassaTestFlags)
bool FThalassaHealthBarBlueprintTest::RunTest(const FString& Parameters)
{
	// The configured Blueprint (Config/DefaultGame.ini) carries the look: a mesh and a material.
	UClass* Class = GetDefault<UThalassaPresenterComponent>()->HealthBarsClass.LoadSynchronous();
	if (!TestNotNull(TEXT("presenter HealthBarsClass is configured and loads"), Class))
	{
		return false;
	}
	TestTrue(TEXT("a Blueprint subclass"), Class != AThalassaHealthBars::StaticClass() && Class->IsChildOf<AThalassaHealthBars>());
	const UInstancedStaticMeshComponent* DefaultsMesh = GetDefault<AThalassaHealthBars>(Class)->GetBarsComponent();
	TestTrue(TEXT("mesh and material set"), DefaultsMesh && DefaultsMesh->GetStaticMesh() && DefaultsMesh->GetMaterial(0));
	TestEqual(TEXT("custom data floats"), DefaultsMesh ? DefaultsMesh->NumCustomDataFloats : 0, AThalassaHealthBars::kCustomDataFloats);
	// Always visible like Dota's bars: an overlay drawn after TSR that nothing in the world hides (class comment).
	const UMaterialInterface* BarMaterial = DefaultsMesh ? DefaultsMesh->GetMaterial(0) : nullptr;
	const UMaterial* BaseMaterial = BarMaterial ? BarMaterial->GetMaterial() : nullptr;
	if (TestNotNull(TEXT("bar material"), BaseMaterial))
	{
		TestEqual(TEXT("translucent"), static_cast<int32>(BarMaterial->GetBlendMode()), static_cast<int32>(BLEND_Translucent));
		TestTrue(TEXT("depth test off: walls and units do not hide the bars"), BaseMaterial->bDisableDepthTest != 0);
		TestEqual(TEXT("After Motion Blur pass: composited after TSR"),
		          static_cast<int32>(BaseMaterial->TranslucencyPass.GetValue()), static_cast<int32>(MTP_AfterMotionBlur));
	}

	// The presenter spawns it on its first update and keeps it in step with the units.
	FThalassaTestWorld Test(TEXT("ThalassaHealthBarBlueprintTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	AActor* Owner = Test.World->SpawnActor<AActor>();
	UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);
	Presenter->RegisterComponent();
	Sim->StartMatch(24);
	for (int32 I = 0; I < 3; ++I)
	{
		(void)Sim->SpawnUnitFromDef(104, FVector(I * 200.0, 0.0, 0.0), 2, 1);
	}
	Presenter->Present(*Sim);
	const AThalassaHealthBars* Spawned = Presenter->GetHealthBars();
	TestTrue(TEXT("presenter spawned the configured bars"), Spawned && Spawned->IsA(Class));
	TestEqual(TEXT("one bar per unit"), Spawned ? Spawned->GetBarCount() : -1, 3);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
