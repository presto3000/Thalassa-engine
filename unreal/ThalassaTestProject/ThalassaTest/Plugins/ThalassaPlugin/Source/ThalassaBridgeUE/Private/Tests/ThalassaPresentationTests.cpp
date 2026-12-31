// Unreal automation tests for the presentation defaults: the unit actor Blueprint configured as the presenter's
// default (Config/DefaultGame.ini; assets from Scripts/create_thalassa_assets.py), its body and selection ring
// materials, and the relation rules (own / ally / enemy / team / neutral) that pick them.
// Run headless: UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"

#include "Components/StaticMeshComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "UObject/UObjectHash.h"

#include "Presentation/ThalassaPresenterComponent.h"
#include "Presentation/ThalassaRuneActor.h"
#include "Presentation/ThalassaUnitActor.h"

#include "thalassa/sim/game_data.hpp"

namespace
{
	FThalassaEntityInfo UnitInfo(int32 OwnerPlayer, int32 Team)
	{
		FThalassaEntityInfo Info;
		Info.bValid = true;
		Info.OwnerPlayer = OwnerPlayer;
		Info.Team = Team;
		return Info;
	}

	// The configured default unit actor class (BP_ThalassaUnitActor in the test project) and its defaults.
	const AThalassaUnitActor* LoadDefaultUnitActor(FAutomationTestBase& Test)
	{
		UClass* Class = GetDefault<UThalassaPresenterComponent>()->UnitActorClass.LoadSynchronous();
		if (!Test.TestNotNull(TEXT("presenter UnitActorClass is configured and loads"), Class))
		{
			return nullptr;
		}
		Test.TestTrue(TEXT("it is a Blueprint subclass, not the bare C++ class"), Class != AThalassaUnitActor::StaticClass());
		return GetDefault<AThalassaUnitActor>(Class);
	}

	// A component of the class defaults, by name (BodyMesh / SelectionRing are private to the actor).
	const UStaticMeshComponent* FindMeshComponent(const AThalassaUnitActor* Actor, FName Name)
	{
		const UStaticMeshComponent* Found = nullptr;
		ForEachObjectWithOuter(Actor, [&Found, Name](UObject* Object)
		{
			if (Object->GetFName() == Name)
			{
				Found = Cast<UStaticMeshComponent>(Object);
			}
		}, EGetObjectsFlags::None);
		return Found;
	}

	// An instance of the master material BaseName that sets Color.
	void TestInstanceOf(FAutomationTestBase& Test, const TCHAR* What, const UMaterialInterface* Material, const TCHAR* BaseName)
	{
		const UMaterialInstance* Instance = Cast<UMaterialInstance>(Material);
		if (!Test.TestNotNull(*FString::Printf(TEXT("%s is a material instance"), What), Instance))
		{
			return;
		}
		const UMaterial* Base = Instance->GetMaterial();
		Test.TestTrue(*FString::Printf(TEXT("%s derives from %s"), What, BaseName), Base && Base->GetName() == BaseName);
		FLinearColor Color;
		Test.TestTrue(*FString::Printf(TEXT("%s sets Color"), What),
		              Instance->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("Color")), Color));
	}

	// Own / ally / enemy / neutral are instances of BaseName; your team (own and allied units) shares one look, enemies
	// and neutrals differ from it and from each other (owner's decision 2026-11-08: your team green); two team entries.
	void TestRelationMaterials(FAutomationTestBase& Test, const TCHAR* What, const FThalassaRelationMaterials& M,
	                           const TCHAR* BaseName)
	{
		TestInstanceOf(Test, *FString::Printf(TEXT("%s own"), What), M.Own, BaseName);
		TestInstanceOf(Test, *FString::Printf(TEXT("%s ally"), What), M.Ally, BaseName);
		TestInstanceOf(Test, *FString::Printf(TEXT("%s enemy"), What), M.Enemy, BaseName);
		TestInstanceOf(Test, *FString::Printf(TEXT("%s neutral"), What), M.Neutral, BaseName);
		Test.TestEqual(*FString::Printf(TEXT("%s: one entry per team"), What), M.Teams.Num(), 2);
		Test.TestTrue(*FString::Printf(TEXT("%s: allies look like your own units"), What), M.Ally == M.Own);
		const TSet<const UMaterialInterface*> Distinct = {M.Own, M.Enemy, M.Neutral};
		Test.TestEqual(*FString::Printf(TEXT("%s: your team / enemy / neutral differ"), What), Distinct.Num(), 3);
	}

	// The relation rules, checked through Choose (used for both the body and the selection ring).
	void TestRelationChoice(FAutomationTestBase& Test, const TCHAR* What, const FThalassaRelationMaterials& M)
	{
		if (M.Teams.Num() < 2)
		{
			Test.AddError(FString::Printf(TEXT("%s needs two team entries"), What));
			return;
		}
		const auto Check = [&Test, What](const TCHAR* Case, const UMaterialInterface* Got, const UMaterialInterface* Expected)
		{
			Test.TestTrue(*FString::Printf(TEXT("%s: %s"), What, Case), Got == Expected);
		};
		// Player 1 (team 0) is watching.
		Check(TEXT("own unit"), M.Choose(UnitInfo(1, 0), 1, 0), M.Own);
		Check(TEXT("ally unit"), M.Choose(UnitInfo(3, 0), 1, 0), M.Ally);
		Check(TEXT("enemy unit"), M.Choose(UnitInfo(2, 1), 1, 0), M.Enemy);
		Check(TEXT("unowned"), M.Choose(UnitInfo(-1, -1), 1, 0), M.Neutral);
		// An observer (replay) sees team entries.
		Check(TEXT("observer: team 0"), M.Choose(UnitInfo(1, 0), -1, -1), M.Teams[0]);
		Check(TEXT("observer: team 1"), M.Choose(UnitInfo(2, 1), -1, -1), M.Teams[1]);
		Check(TEXT("observer: team without an entry"), M.Choose(UnitInfo(5, 4), -1, -1), M.Neutral);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaDefaultUnitActorTest, "Thalassa.Presentation.DefaultUnitActor", kThalassaTestFlags)
bool FThalassaDefaultUnitActorTest::RunTest(const FString& Parameters)
{
	const AThalassaUnitActor* Defaults = LoadDefaultUnitActor(*this);
	if (!Defaults)
	{
		return false;
	}

	const UStaticMeshComponent* Body = FindMeshComponent(Defaults, FName(TEXT("BodyMesh")));
	TestTrue(TEXT("body has a mesh"), Body && Body->GetStaticMesh() != nullptr);
	const UStaticMeshComponent* Ring = FindMeshComponent(Defaults, FName(TEXT("SelectionRing")));
	TestTrue(TEXT("selection ring has a mesh"), Ring && Ring->GetStaticMesh() != nullptr);
	if (Ring)
	{
		TestInstanceOf(*this, TEXT("selection ring default material"), Ring->GetMaterial(0), TEXT("M_ThalassaSelectionRing"));
	}

	TestRelationMaterials(*this, TEXT("body"), Defaults->BodyMaterials, TEXT("M_ThalassaBase"));
	TestInstanceOf(*this, TEXT("projectile"), Defaults->ProjectileMaterial, TEXT("M_ThalassaBase"));
	TestFalse(TEXT("projectiles stand out from units"),
	          TSet<const UMaterialInterface*>({Defaults->BodyMaterials.Own, Defaults->BodyMaterials.Ally,
	                                           Defaults->BodyMaterials.Enemy, Defaults->BodyMaterials.Neutral})
	              .Contains(Defaults->ProjectileMaterial));
	TestRelationMaterials(*this, TEXT("selection"), Defaults->SelectionMaterials, TEXT("M_ThalassaSelectionRing"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaRelationMaterialTest, "Thalassa.Presentation.RelationMaterials", kThalassaTestFlags)
bool FThalassaRelationMaterialTest::RunTest(const FString& Parameters)
{
	const AThalassaUnitActor* A = LoadDefaultUnitActor(*this);
	if (!A)
	{
		return false;
	}
	TestRelationChoice(*this, TEXT("body"), A->BodyMaterials);
	TestRelationChoice(*this, TEXT("selection"), A->SelectionMaterials);

	// The actor's choosers: projectiles get their own body material, everything else follows the relation.
	TestTrue(TEXT("body chooser follows the relation"), A->ChooseBodyMaterial(UnitInfo(2, 1), 1, 0) == A->BodyMaterials.Enemy);
	TestTrue(TEXT("selection chooser follows the relation"),
	         A->ChooseSelectionMaterial(UnitInfo(2, 1), 1, 0) == A->SelectionMaterials.Enemy);
	FThalassaEntityInfo Projectile = UnitInfo(-1, -1);
	Projectile.bIsProjectile = true;
	TestTrue(TEXT("projectile"), A->ChooseBodyMaterial(Projectile, 1, 0) == A->ProjectileMaterial);
	TestTrue(TEXT("projectile, observer"), A->ChooseBodyMaterial(Projectile, -1, -1) == A->ProjectileMaterial);
	return true;
}

// The look of items on the ground (docs/shop.md): the presenter's GroundItemActorClass (Config/DefaultGame.ini;
// Scripts/create_thalassa_items.py) loads, is a unit look with a mesh of its own and keeps that mesh's materials.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaGroundItemLookTest, "Thalassa.Presentation.GroundItemLook", kThalassaTestFlags)
bool FThalassaGroundItemLookTest::RunTest(const FString& Parameters)
{
	UClass* Class = GetDefault<UThalassaPresenterComponent>()->GroundItemActorClass.LoadSynchronous();
	if (!TestNotNull(TEXT("presenter GroundItemActorClass is configured and loads"), Class))
	{
		return false;
	}
	const AThalassaUnitActor* Defaults = GetDefault<AThalassaUnitActor>(Class);
	const UStaticMeshComponent* Body = FindMeshComponent(Defaults, FName(TEXT("BodyMesh")));
	TestTrue(TEXT("a body mesh"), Body && Body->GetStaticMesh() != nullptr);
	TestTrue(TEXT("not the default cube look"),
	         Class != GetDefault<UThalassaPresenterComponent>()->UnitActorClass.LoadSynchronous());
	TestNull(TEXT("no relation colors on the body: the chest keeps its materials"), Defaults->ChooseBodyMaterial(UnitInfo(1, 0), 1, 0));
	return true;
}

// The look of runes (docs/runes.md): the presenter's RuneActorClass loads, has a mesh and a color of its own for every
// rune of the built-in data, and puts that color on its material and minimap icon.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaRuneLookTest, "Thalassa.Presentation.RuneLook", kThalassaTestFlags)
bool FThalassaRuneLookTest::RunTest(const FString& Parameters)
{
	UClass* Class = GetDefault<UThalassaPresenterComponent>()->RuneActorClass.LoadSynchronous();
	const AThalassaRuneActor* Defaults = Class ? Cast<AThalassaRuneActor>(Class->GetDefaultObject()) : nullptr;
	if (!TestNotNull(TEXT("presenter RuneActorClass is configured, loads and is a rune actor"), Defaults))
	{
		return false;
	}
	const UStaticMeshComponent* Body = FindMeshComponent(Defaults, FName(TEXT("BodyMesh")));
	TestTrue(TEXT("a body mesh"), Body && Body->GetStaticMesh() != nullptr);
	FLinearColor Parameter;
	TestTrue(TEXT("its material takes the color"), Body && Body->GetMaterial(0) &&
	         Body->GetMaterial(0)->GetVectorParameterValue(FHashedMaterialParameterInfo(Defaults->ColorParameter), Parameter));
	TSet<FString> Colors;
	for (const auto& [Id, Rune] : thalassa::sim::GameData::builtin()->runes())
	{
		const FLinearColor* Color = Defaults->RuneColors.Find(static_cast<int32>(Id));
		TestNotNull(*FString::Printf(TEXT("rune %u has a color"), Id), Color);
		Colors.Add(Color ? Color->ToString() : FString());
	}
	TestEqual(TEXT("all different"), Colors.Num(), static_cast<int32>(thalassa::sim::GameData::builtin()->runes().size()));
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
