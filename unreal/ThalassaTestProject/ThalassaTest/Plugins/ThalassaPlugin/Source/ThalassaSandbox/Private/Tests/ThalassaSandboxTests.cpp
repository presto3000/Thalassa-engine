// Unreal automation tests for the ThalassaSandbox module: every built-in scenario (also the nav grid level's) sets up and runs, a scenario
// (including its per-tick script) is deterministic and records exactly, the attack-move key's aiming and the HUD's
// orders (sandbox controller: it may command units). Run headless:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#include "Components/BoxComponent.h"
#include "Core/ThalassaMapContent.h"
#include "Core/ThalassaSimQueries.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "ThalassaDotaMapGameMode.h"
#include "Presentation/ThalassaUnitActor.h"
#include "ThalassaSandboxIds.h"
#include "ThalassaSandboxPlayerController.h"
#include "ThalassaNavScenarios.h"
#include "ThalassaSandboxScenario.h"

namespace
{
	constexpr EAutomationTestFlags kFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
		EAutomationTestFlags::ProductFilter;

	const TSubclassOf<UThalassaSandboxScenario> kBuiltIns[] = {
		UThalassaScenario_Empty::StaticClass(), UThalassaScenario_AbilityLab::StaticClass(),
		UThalassaScenario_Lane::StaticClass(), UThalassaScenario_TeamFight::StaticClass(),
		UThalassaScenario_Stress::StaticClass(), UThalassaScenario_Beast::StaticClass(),
		UThalassaScenario_Wizard::StaticClass(), UThalassaScenario_Assassin::StaticClass(),
		UThalassaScenario_Courier::StaticClass(), UThalassaScenario_Runes::StaticClass(), UThalassaScenario_Fountain::StaticClass(),
		// The nav grid level's scenarios; here without a nav map (their routing is covered by Thalassa.Nav.* and the
		// headless run of Lvl_ThalassaNavGrid in docs/unreal_sandbox.md).
		UThalassaScenario_NavDetour::StaticClass(), UThalassaScenario_NavChoke::StaticClass(),
		UThalassaScenario_NavUnreachable::StaticClass()};

	// Runs a scenario the way AThalassaSandboxGameMode does (Setup on tick 0, OnSimTick after every tick).
	UThalassaWorldSubsystem* RunScenario(TSubclassOf<UThalassaSandboxScenario> Class, int32 Ticks, bool bRecord,
	                                     int32* OutEntitiesAfterSetup = nullptr)
	{
		UThalassaSandboxScenario* Scenario = NewObject<UThalassaSandboxScenario>(GetTransientPackage(), Class);
		UThalassaWorldSubsystem* Sim = NewObject<UThalassaWorldSubsystem>(GetTransientPackage());
		if (bRecord)
		{
			Sim->StartRecordedMatch(Scenario->Seed);
		}
		else
		{
			Sim->StartMatch(Scenario->Seed);
		}
		Scenario->Setup(Sim);
		if (OutEntitiesAfterSetup)
		{
			*OutEntitiesAfterSetup = Sim->GetAllEntities().Num();
		}
		for (int32 T = 0; T < Ticks; ++T)
		{
			Sim->StepTicks(1);
			Scenario->OnSimTick(Sim, Sim->GetCurrentTick());
		}
		return Sim;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxScenariosTest, "Thalassa.Sandbox.BuiltInScenarios", kFlags)
bool FThalassaSandboxScenariosTest::RunTest(const FString& Parameters)
{
	const int32 MinEntities[] = {0, 6, 10, 6, 300, 2, 2, 2, 4, 7, 4, 3, 12, 2};  // Courier: hero, courier, shop, creep
	static_assert(UE_ARRAY_COUNT(MinEntities) == UE_ARRAY_COUNT(kBuiltIns));
	for (int32 I = 0; I < static_cast<int32>(UE_ARRAY_COUNT(kBuiltIns)); ++I)
	{
		const FString Name = kBuiltIns[I]->GetDefaultObject<UThalassaSandboxScenario>()->DisplayName;
		int32 Spawned = 0;
		const UThalassaWorldSubsystem* Sim = RunScenario(kBuiltIns[I], 600, false, &Spawned);  // 10 s
		TestTrue(FString::Printf(TEXT("%s spawns its units"), *Name), Spawned >= MinEntities[I]);
		TestEqual(FString::Printf(TEXT("%s ran 10 s"), *Name), Sim->GetCurrentTick(), static_cast<int64>(600));
	}
	return true;
}

namespace
{
	// Runs a hero kit scenario (enemy casting its kit at yours) for Seconds: which abilities were cast, how many
	// projectiles flew; refused casts are reported as test info.
	struct FKitRun
	{
		UThalassaWorldSubsystem* Sim = nullptr;
		TSet<int32> Cast;
		int32 Launched = 0;
	};
	FKitRun RunKitScenario(FAutomationTestBase& Test, TSubclassOf<UThalassaSandboxScenario> Class, int32 Seconds)
	{
		FKitRun Run;
		UThalassaSandboxScenario* Scenario = NewObject<UThalassaSandboxScenario>(GetTransientPackage(), Class);
		Run.Sim = NewObject<UThalassaWorldSubsystem>(GetTransientPackage());
		Run.Sim->StartMatch(Scenario->Seed);
		Scenario->Setup(Run.Sim);
		for (int32 T = 0; T < Seconds * UThalassaWorldSubsystem::kTicksPerSecond; ++T)
		{
			Run.Sim->StepTicks(1);
			Scenario->OnSimTick(Run.Sim, Run.Sim->GetCurrentTick());
			for (const FThalassaSimEvent& Event : Run.Sim->DrainSimEvents())
			{
				if (Event.Type == EThalassaSimEventType::AbilityCast)
				{
					Run.Cast.Add(FMath::RoundToInt32(Event.Value));
				}
				else if (Event.Type == EThalassaSimEventType::AbilityFailed)
				{
					Test.AddInfo(FString::Printf(TEXT("tick %lld: %s (result %d)"), Run.Sim->GetCurrentTick(),
					                             *ThalassaSimQueries::DescribeEvent(Run.Sim->GetPresentedSim(), Event),
					                             FMath::RoundToInt32(Event.Value)));
				}
				Run.Launched += Event.Type == EThalassaSimEventType::ProjectileLaunched ? 1 : 0;
			}
		}
		return Run;
	}

	// The heroes of DefId in the run's world.
	TArray<FThalassaEntityInfo> HeroesOf(const UThalassaWorldSubsystem& Sim, int32 DefId)
	{
		TArray<FThalassaEntityInfo> Heroes;
		for (const FThalassaEntityHandle& Entity : Sim.GetAllEntities())
		{
			const FThalassaEntityInfo Info = Sim.GetEntityInfo(Entity);
			if (Info.DefId == DefId)
			{
				Heroes.Add(Info);
			}
		}
		return Heroes;
	}
}

// The Wizard scenario plays the whole kit (docs/wizard_abilities.md): by 13 s the enemy Wizard has cast all four
// abilities (its blink moved it next to yours) and both Wizards were hurt by bolts and spells.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxWizardKitTest, "Thalassa.Sandbox.WizardKit", kFlags)
bool FThalassaSandboxWizardKitTest::RunTest(const FString& Parameters)
{
	const FKitRun Run = RunKitScenario(*this, UThalassaScenario_Wizard::StaticClass(), 13);
	for (const int32 Ability : {214, 215, 216, 217})
	{
		TestTrue(FString::Printf(TEXT("ability %d was cast"), Ability), Run.Cast.Contains(Ability));
	}
	TestTrue(TEXT("bolts were fired"), Run.Launched >= 4);
	const TArray<FThalassaEntityInfo> Wizards = HeroesOf(*Run.Sim, ThalassaSandboxIds::kWizard);
	TestEqual(TEXT("both wizards alive"), Wizards.Num(), 2);
	for (const FThalassaEntityInfo& Info : Wizards)
	{
		TestTrue(FString::Printf(TEXT("wizard of team %d was hurt"), Info.Team), Info.Health < Info.MaxHealth);
		if (Info.Team == 1)
		{
			TestTrue(TEXT("the enemy blinked next to yours"), Info.Location.Y < 400.0);
		}
	}
	return true;
}

// The Assassin scenario plays the whole kit (docs/assassin_abilities.md): by 13 s the enemy Assassin has cast all four
// abilities (its leap brought it into melee range) at yours, which has god mode (untouched), and was hurt itself.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxAssassinKitTest, "Thalassa.Sandbox.AssassinKit", kFlags)
bool FThalassaSandboxAssassinKitTest::RunTest(const FString& Parameters)
{
	const FKitRun Run = RunKitScenario(*this, UThalassaScenario_Assassin::StaticClass(), 13);
	for (const int32 Ability : {218, 219, 220, 221})
	{
		TestTrue(FString::Printf(TEXT("ability %d was cast"), Ability), Run.Cast.Contains(Ability));
	}
	const TArray<FThalassaEntityInfo> Assassins = HeroesOf(*Run.Sim, ThalassaSandboxIds::kAssassin);
	TestEqual(TEXT("both assassins alive"), Assassins.Num(), 2);
	for (const FThalassaEntityInfo& Info : Assassins)
	{
		if (Info.Team == 0)
		{
			TestTrue(TEXT("yours has god mode and is untouched"), Info.bGodMode && Info.Health == Info.MaxHealth);
		}
		else
		{
			TestTrue(TEXT("the enemy was hurt"), Info.Health < Info.MaxHealth);
			TestTrue(TEXT("the enemy leapt into melee range"), Info.Location.Y < 300.0);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxDeterminismTest, "Thalassa.Sandbox.ScenarioDeterminism", kFlags)
bool FThalassaSandboxDeterminismTest::RunTest(const FString& Parameters)
{
	// Lane for 35 s: covers the scripted second creep wave (OnSimTick) as well as the setup.
	const TSubclassOf<UThalassaSandboxScenario> Lane = UThalassaScenario_Lane::StaticClass();
	// Only the module's exported Unreal API is used here: the Thalassa static libraries live in ThalassaBridgeUE.
	const int64 First = RunScenario(Lane, 2100, false)->GetStateChecksum();
	const int64 Second = RunScenario(Lane, 2100, false)->GetStateChecksum();
	const int64 Recorded = RunScenario(Lane, 2100, true)->GetStateChecksum();
	TestEqual(TEXT("same scenario + seed, same state"), First, Second);
	TestEqual(TEXT("recording does not change the match"), First, Recorded);
	TestNotEqual(TEXT("checksum is set"), First, static_cast<int64>(0));
	return true;
}

// The attack-move key (Dota's A; docs/chase_and_group_moves.md): aiming starts only with a commandable selection, shows
// the crosshair, and ends on cancel or on the aiming click. Default keys: A and Space; select all moved to F2.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxAttackMoveKeyTest, "Thalassa.Sandbox.AttackMoveKey", kFlags)
bool FThalassaSandboxAttackMoveKeyTest::RunTest(const FString& Parameters)
{
	const AThalassaPlayerControllerBase* Defaults = GetDefault<AThalassaPlayerControllerBase>();
	TestTrue(TEXT("A and Space start an attack-move"),
	         Defaults->AttackMoveKeys.Contains(EKeys::A) && Defaults->AttackMoveKeys.Contains(EKeys::SpaceBar));
	TestEqual(TEXT("select all is F2"), Defaults->SelectAllKey, EKeys::F2);

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, TEXT("ThalassaAttackMoveKeyTest"));
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(/*bInformEngineOfWorld=*/false);
	};
	UThalassaWorldSubsystem* Sim = World->GetSubsystem<UThalassaWorldSubsystem>();
	AThalassaSandboxPlayerController* PC = World->SpawnActor<AThalassaSandboxPlayerController>();
	AThalassaUnitActor* HeroActor = World->SpawnActor<AThalassaUnitActor>();
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("controller"), PC) || !HeroActor)
	{
		return false;
	}
	Sim->StartMatch(5);
	HeroActor->EntityHandle = Sim->SpawnUnitFromDef(ThalassaSandboxIds::kFootman, FVector::ZeroVector, ThalassaSandboxIds::kPlayer, 0);

	PC->BeginAttackMove();
	TestFalse(TEXT("no selection: no aiming"), PC->IsAimingAttackMove());

	PC->SetSelection({HeroActor});
	PC->BeginAttackMove();
	TestTrue(TEXT("aiming"), PC->IsAimingAttackMove());
	TestEqual(TEXT("crosshair cursor"), static_cast<int32>(PC->CurrentMouseCursor), static_cast<int32>(EMouseCursor::Crosshairs));
	PC->CancelAim();
	TestFalse(TEXT("cancelled"), PC->IsAimingAttackMove());
	TestEqual(TEXT("cursor back"), PC->CurrentMouseCursor, PC->DefaultMouseCursor);

	// The aiming click (no viewport here, so no ground point under the cursor: no order) ends the aiming either way.
	PC->BeginAttackMove();
	TestFalse(TEXT("no point under the cursor: no order"), PC->AttackMoveAtCursor());
	TestFalse(TEXT("the click ended the aiming"), PC->IsAimingAttackMove());
	return true;
}

// The HUD's buttons through the controller (docs/hud.md): the panel unit is the selection's first unit; an ability or
// item without a target acts at once, one with a target starts aiming (ended by the aiming click or a cancel); "+"
// learns; a drag moves an item. The orders reach the local match like keyboard orders.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxHudOrdersTest, "Thalassa.Sandbox.HudOrders", kFlags)
bool FThalassaSandboxHudOrdersTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, TEXT("ThalassaHudOrdersTest"));
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(/*bInformEngineOfWorld=*/false);
	};
	UThalassaWorldSubsystem* Sim = World->GetSubsystem<UThalassaWorldSubsystem>();
	AThalassaSandboxPlayerController* PC = World->SpawnActor<AThalassaSandboxPlayerController>();
	AThalassaUnitActor* HeroActor = World->SpawnActor<AThalassaUnitActor>();
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("controller"), PC) || !HeroActor)
	{
		return false;
	}
	Sim->StartMatch(6);
	const FThalassaEntityHandle Hero =
		Sim->SpawnUnitFromDef(ThalassaSandboxIds::kFootman, FVector::ZeroVector, ThalassaSandboxIds::kPlayer, 0);
	HeroActor->EntityHandle = Hero;
	(void)Sim->SpawnShop(FVector(200.0f, 0.0f, 0.0f), 3, 700.0f, -1);
	Sim->GrantExperience(Hero, 640);  // hero level 3: three skill points
	Sim->BuyItem(Hero, 301);          // healing potion (no target)

	PC->RefreshPanelUnit();
	TestFalse(TEXT("nothing selected, no presenter: no panel unit"), PC->GetPanelUnit().IsValid());
	TestFalse(TEXT("no panel unit: no order"), PC->ActivateAbility(0));

	PC->SetSelection({HeroActor});
	PC->RefreshPanelUnit();
	TestTrue(TEXT("the selection is the panel unit"), PC->GetPanelUnit() == Hero && PC->IsPanelUnitCommandable());

	TestTrue(TEXT("'+' on Q"), PC->LearnAbility(0));
	TestTrue(TEXT("'+' on E"), PC->LearnAbility(2));
	FThalassaEntityInfo Info = Sim->GetEntityInfo(Hero);
	TestTrue(TEXT("learned"), Info.Abilities.Num() == 4 && Info.Abilities[0].Level == 1 && Info.Abilities[2].Level == 1);

	// Q (savage roar, no target): cast at once.
	TestTrue(TEXT("Q ordered"), PC->ActivateAbility(0));
	TestTrue(TEXT("no aiming for a no-target ability"), PC->GetAimMode() == EThalassaAimMode::None);
	Sim->StepTicks(60);
	TestTrue(TEXT("Q cast: on cooldown"), Sim->GetEntityInfo(Hero).Abilities[0].CooldownRemainingSeconds > 0.0f);

	// E (pounce, a point): aim; the aiming click without a viewport finds no point, orders nothing and ends the aiming.
	TestTrue(TEXT("E ordered"), PC->ActivateAbility(2));
	TestTrue(TEXT("aiming E"), PC->GetAimMode() == EThalassaAimMode::Ability && PC->GetAimSlot() == 2);
	TestEqual(TEXT("crosshair"), static_cast<int32>(PC->CurrentMouseCursor), static_cast<int32>(EMouseCursor::Crosshairs));
	TestFalse(TEXT("no point under the cursor: no order"), PC->AimedOrderAtCursor());
	TestTrue(TEXT("aiming ended"), PC->GetAimMode() == EThalassaAimMode::None && PC->GetAimSlot() == -1);
	TestTrue(TEXT("aim again"), PC->ActivateAbility(2));
	PC->CancelAim();
	TestTrue(TEXT("cancelled"), PC->GetAimMode() == EThalassaAimMode::None);
	TestEqual(TEXT("cursor back"), PC->CurrentMouseCursor, PC->DefaultMouseCursor);
	TestFalse(TEXT("an empty slot orders nothing"), PC->ActivateItem(3));

	// The potion (no target): used at once; then moved by a drag into the backpack.
	TestTrue(TEXT("potion used"), PC->ActivateItem(0));
	Info = Sim->GetEntityInfo(Hero);
	TestTrue(TEXT("one charge less: the stack of one is gone"), Info.Items.Num() == 9 && Info.Items[0].ItemId == 0);
	Sim->BuyItem(Hero, 301);
	TestTrue(TEXT("drag to the backpack"), PC->MoveItem(0, 7));
	Info = Sim->GetEntityInfo(Hero);
	TestTrue(TEXT("moved"), Info.Items.Num() == 9 && Info.Items[0].ItemId == 0 && Info.Items[7].ItemId == 301);
	TestFalse(TEXT("a drag onto itself orders nothing"), PC->MoveItem(7, 7));
	return true;
}

// The courier from the controller (docs/courier.md): F3's SelectCourier selects it, F4's OrderCourier delivers the stash's
// items to the hero, Shift+F4's sends it home; select all (F2) leaves it out; a dead courier can be neither selected nor
// ordered.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxCourierOrdersTest, "Thalassa.Sandbox.CourierOrders", kFlags)
bool FThalassaSandboxCourierOrdersTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, TEXT("ThalassaCourierOrdersTest"));
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(/*bInformEngineOfWorld=*/false);
	};
	UThalassaWorldSubsystem* Sim = World->GetSubsystem<UThalassaWorldSubsystem>();
	AThalassaSandboxPlayerController* PC = World->SpawnActor<AThalassaSandboxPlayerController>();
	AThalassaUnitActor* HeroActor = World->SpawnActor<AThalassaUnitActor>();
	AThalassaUnitActor* CourierActor = World->SpawnActor<AThalassaUnitActor>();
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("controller"), PC) || !HeroActor || !CourierActor)
	{
		return false;
	}
	using namespace ThalassaSandboxIds;
	Sim->StartMatch(8);
	Sim->SetLocalPlayer(kPlayer, 0);
	TestFalse(TEXT("no courier yet: nothing to select"), PC->SelectCourier());
	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(kWizard, FVector::ZeroVector, kPlayer, 0);
	const FThalassaEntityHandle Courier = Sim->GetPlayerStatus(kPlayer).Courier;
	if (!TestTrue(TEXT("the hero brought its courier"), Courier.IsValid()))
	{
		return false;
	}
	HeroActor->EntityHandle = Hero;
	HeroActor->UnitKind = EThalassaUnitKind::Hero;
	CourierActor->EntityHandle = Courier;
	CourierActor->UnitKind = EThalassaUnitKind::Courier;

	PC->SelectAll();
	TestTrue(TEXT("select all: the hero, not the courier"), PC->GetSelectedUnits().Num() == 1 && PC->GetSelectedUnits()[0] == HeroActor);
	TestTrue(TEXT("F3 selects the courier"), PC->SelectCourier());
	TestTrue(TEXT("... only it"), PC->GetSelectedUnits().Num() == 1 && PC->GetSelectedUnits()[0] == CourierActor);

	// The hero walks 30 m away and buys there (the stash), the courier brings it.
	Sim->MoveUnitTo(Hero, FVector(0.0, 3000.0, 0.0), kSpeed);
	Sim->StepTicks(6 * UThalassaWorldSubsystem::kTicksPerSecond);
	Sim->BuyItem(Hero, 301);  // healing potion
	TestEqual(TEXT("bought into the stash"), Sim->GetPlayerStatus(kPlayer).Stash[0].ItemId, 301);
	TestEqual(TEXT("stash slot named"), Sim->GetPlayerStatus(kPlayer).Stash[0].Name, FString(TEXT("healing potion")));
	TestTrue(TEXT("F4 orders the delivery"), PC->OrderCourier(EThalassaCourierOrder::Deliver));
	Sim->StepTicks(1);
	TestTrue(TEXT("delivering"), Sim->GetPlayerStatus(kPlayer).CourierState == EThalassaCourierState::ToHero);
	TestEqual(TEXT("the courier carries it"), Sim->GetPlayerStatus(kPlayer).CourierItems[0].ItemId, 301);
	int32 Steps = 0;
	while (Sim->GetEntityInfo(Hero).Items[0].ItemId != 301 && Steps++ < 10 * UThalassaWorldSubsystem::kTicksPerSecond)
	{
		Sim->StepTicks(1);
	}
	TestEqual(TEXT("handed to the hero"), Sim->GetEntityInfo(Hero).Items[0].ItemId, 301);
	TestTrue(TEXT("Shift+F4 sends it home"), PC->OrderCourier(EThalassaCourierOrder::Return));
	Sim->StepTicks(1);
	TestTrue(TEXT("returning"), Sim->GetPlayerStatus(kPlayer).CourierState == EThalassaCourierState::Returning);

	Steps = 0;
	while (Sim->GetPlayerStatus(kPlayer).CourierState != EThalassaCourierState::Idle &&
	       Steps++ < 10 * UThalassaWorldSubsystem::kTicksPerSecond)
	{
		Sim->StepTicks(1);
	}
	TestTrue(TEXT("home"), Sim->GetPlayerStatus(kPlayer).CourierState == EThalassaCourierState::Idle);

	// Shot down at home by an enemy Wizard: neither selected nor ordered until it respawns.
	const FThalassaEntityHandle Foe = Sim->SpawnUnitFromDef(kWizard, FVector(300.0, 0.0, 0.0), kEnemy, 1);
	Sim->IssueAttack(Foe, Courier, kSpeed);
	Steps = 0;
	while (!Sim->GetPlayerStatus(kPlayer).bCourierDead && Steps++ < 30 * UThalassaWorldSubsystem::kTicksPerSecond)
	{
		Sim->StepTicks(1);
	}
	TestTrue(TEXT("the courier was shot down"), Sim->GetPlayerStatus(kPlayer).bCourierDead);
	TestFalse(TEXT("a dead courier cannot be selected"), PC->SelectCourier());
	TestFalse(TEXT("... nor ordered"), PC->OrderCourier(EThalassaCourierOrder::Deliver));
	return true;
}

// The shop window's orders from the controller (docs/shop.md): BuyItem / SellItem go to the shopper (the selected hero
// you command, else your hero, also while it waits to respawn); at a shop items reach the hero, away from one (or dead)
// they go to the stash, which sells from anywhere.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxShopOrdersTest, "Thalassa.Sandbox.ShopOrders", kFlags)
bool FThalassaSandboxShopOrdersTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, TEXT("ThalassaShopOrdersTest"));
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(/*bInformEngineOfWorld=*/false);
	};
	UThalassaWorldSubsystem* Sim = World->GetSubsystem<UThalassaWorldSubsystem>();
	AThalassaSandboxPlayerController* PC = World->SpawnActor<AThalassaSandboxPlayerController>();
	AThalassaUnitActor* HeroActor = World->SpawnActor<AThalassaUnitActor>();
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("controller"), PC) || !HeroActor)
	{
		return false;
	}
	using namespace ThalassaSandboxIds;
	constexpr int32 kShortBlade = 302;
	constexpr int32 kChainVest = 303;
	Sim->StartMatch(10);
	Sim->SetLocalPlayer(kPlayer, 0);
	TestFalse(TEXT("no hero: no shopper"), PC->GetShopper().IsValid());
	TestFalse(TEXT("... no purchase"), PC->BuyItem(kShortBlade));
	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(kWizard, FVector::ZeroVector, kPlayer, 0);
	HeroActor->EntityHandle = Hero;
	HeroActor->UnitKind = EThalassaUnitKind::Hero;
	(void)Sim->SpawnShop(FVector::ZeroVector, 1, 700.0f, 0);  // the base shop where the hero stands

	PC->RefreshPanelUnit();
	TestTrue(TEXT("nothing selected: the player's hero shops"), PC->GetShopper() == Hero);
	PC->SetSelection({HeroActor});
	PC->RefreshPanelUnit();
	TestTrue(TEXT("the selected hero shops"), PC->GetShopper() == Hero);
	TestTrue(TEXT("buy"), PC->BuyItem(kShortBlade));
	TestEqual(TEXT("at the shop: into the inventory"), Sim->GetEntityInfo(Hero).Items[0].ItemId, kShortBlade);
	const int32 GoldBefore = Sim->GetPlayerStatus(kPlayer).Gold;
	TestTrue(TEXT("sell"), PC->SellItem(0));
	TestEqual(TEXT("sold"), Sim->GetEntityInfo(Hero).Items[0].ItemId, 0);
	TestEqual(TEXT("within the refund window: all of it back"), Sim->GetPlayerStatus(kPlayer).Gold, GoldBefore + 450);

	// Away from the shop: into the stash, which sells from there too.
	Sim->MoveUnitTo(Hero, FVector(0.0, 3000.0, 0.0), kSpeed);
	Sim->StepTicks(6 * UThalassaWorldSubsystem::kTicksPerSecond);
	TestTrue(TEXT("buy away"), PC->BuyItem(kChainVest));
	TestEqual(TEXT("into the stash"), Sim->GetPlayerStatus(kPlayer).Stash[0].ItemId, kChainVest);
	TestEqual(TEXT("its sell value"), Sim->GetPlayerStatus(kPlayer).Stash[0].SellValue, 550);
	TestTrue(TEXT("sell the stash's first slot"), PC->SellItem(9));
	TestEqual(TEXT("the stash sold it"), Sim->GetPlayerStatus(kPlayer).Stash[0].ItemId, 0);

	// Item orders (the item menu, a drag out onto the world): drop where the hero stands, pick it up, give it to the
	// courier (which flies over).
	Sim->BuyItem(Hero, kShortBlade);  // away: the stash; walk back to take it
	Sim->MoveUnitTo(Hero, FVector::ZeroVector, kSpeed);
	Sim->StepTicks(6 * UThalassaWorldSubsystem::kTicksPerSecond);
	if (!TestEqual(TEXT("the blade taken from the stash at the shop"), Sim->GetEntityInfo(Hero).Items[0].ItemId, kShortBlade))
	{
		return false;
	}
	TestTrue(TEXT("drop"), PC->DropItem(0, Sim->GetEntityInfo(Hero).Location));
	Sim->StepTicks(1);
	FThalassaEntityHandle Lying;
	for (const FThalassaEntityHandle& Entity : Sim->GetAllEntities())
	{
		if (Sim->GetEntityInfo(Entity).bIsGroundItem)
		{
			Lying = Entity;
		}
	}
	const FThalassaEntityInfo LyingInfo = Sim->GetEntityInfo(Lying);
	TestTrue(TEXT("on the ground: named, owned"), LyingInfo.bIsGroundItem && LyingInfo.GroundItemId == kShortBlade &&
	         LyingInfo.Name == TEXT("short blade") && LyingInfo.OwnerPlayer == kPlayer);
	TestEqual(TEXT("no longer carried"), Sim->GetEntityInfo(Hero).Items[0].ItemId, 0);
	TestFalse(TEXT("a hero is no item on the ground"), PC->PickUpItem(Hero));
	TestTrue(TEXT("pick it up"), PC->PickUpItem(Lying));
	Sim->StepTicks(1);
	TestEqual(TEXT("carried again"), Sim->GetEntityInfo(Hero).Items[0].ItemId, kShortBlade);
	TestFalse(TEXT("gone from the ground"), Sim->GetEntityInfo(Lying).bValid);

	Sim->MoveUnitTo(Hero, FVector(0.0, 2000.0, 0.0), kSpeed);
	Sim->StepTicks(4 * UThalassaWorldSubsystem::kTicksPerSecond);
	const FVector Stand = Sim->GetEntityInfo(Hero).Location;
	TestTrue(TEXT("give to the courier"), PC->GiveItemToCourier(0));
	TestTrue(TEXT("it comes for it"), Sim->GetPlayerStatus(kPlayer).CourierState == EThalassaCourierState::Collect);
	int32 Steps = 0;
	while (Sim->GetPlayerStatus(kPlayer).CourierItems[0].ItemId == 0 && Steps++ < 10 * UThalassaWorldSubsystem::kTicksPerSecond)
	{
		Sim->StepTicks(1);
	}
	TestEqual(TEXT("the courier came over and carries it"), Sim->GetPlayerStatus(kPlayer).CourierItems[0].ItemId, kShortBlade);
	TestTrue(TEXT("the hero stood where it was"), Sim->GetEntityInfo(Hero).Location.Equals(Stand, 1.0));
	PC->SetSelection({});
	PC->RefreshPanelUnit();
	TestTrue(TEXT("the courier is never the shopper"), PC->GetShopper() == Hero);
	TestEqual(TEXT("the hero gave it away"), Sim->GetEntityInfo(Hero).Items[0].ItemId, 0);
	return true;
}

// The Fountain scenario: the diving Beast is shot, the Wizard dies at the enemy's fountain and buys back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxFountainTest, "Thalassa.Sandbox.Fountain", kFlags)
bool FThalassaSandboxFountainTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaSandboxIds;
	UThalassaSandboxScenario* Scenario = NewObject<UThalassaScenario_Fountain>(GetTransientPackage());
	UThalassaWorldSubsystem* Sim = NewObject<UThalassaWorldSubsystem>(GetTransientPackage());
	Sim->StartMatch(Scenario->Seed);
	Scenario->Setup(Sim);
	TArray<EThalassaSimEventType> Story;
	bool bEnemyDied = false;
	for (int32 T = 0; T < 30 * UThalassaWorldSubsystem::kTicksPerSecond; ++T)
	{
		Sim->StepTicks(1);
		Scenario->OnSimTick(Sim, Sim->GetCurrentTick());
		for (const FThalassaSimEvent& Event : Sim->DrainSimEvents())
		{
			const bool bMine = Event.Target == Sim->GetPlayerStatus(kPlayer).Hero;
			if (Event.Type == EThalassaSimEventType::HeroDied || Event.Type == EThalassaSimEventType::HeroBoughtBack)
			{
				bEnemyDied |= !bMine;
				if (bMine)
				{
					Story.Add(Event.Type);
				}
			}
		}
	}
	TestTrue(TEXT("the fountain shot the diver"), bEnemyDied);
	TestTrue(TEXT("the Wizard died once and bought back"),
	         Story == TArray<EThalassaSimEventType>({EThalassaSimEventType::HeroDied, EThalassaSimEventType::HeroBoughtBack}));
	const FThalassaPlayerStatus Player = Sim->GetPlayerStatus(kPlayer);
	TestTrue(TEXT("alive, on cooldown"), Player.bHeroAlive && Player.BuybackCooldownSeconds > 400.0f);
	return true;
}

// The controller's BuyBack, which the HUD's button calls: nothing for a living hero, the order for the viewer's dead one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxBuybackOrderTest, "Thalassa.Sandbox.BuybackOrder", kFlags)
bool FThalassaSandboxBuybackOrderTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, TEXT("ThalassaBuybackOrderTest"));
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(/*bInformEngineOfWorld=*/false);
	};
	UThalassaWorldSubsystem* Sim = World->GetSubsystem<UThalassaWorldSubsystem>();
	AThalassaSandboxPlayerController* PC = World->SpawnActor<AThalassaSandboxPlayerController>();
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("controller"), PC))
	{
		return false;
	}
	using namespace ThalassaSandboxIds;
	Sim->StartMatch(11);
	Sim->SetLocalPlayer(kPlayer, 0);
	(void)Sim->SpawnUnitFromDef(kWizard, FVector::ZeroVector, kPlayer, 0);
	TestFalse(TEXT("alive: nothing to buy"), PC->BuyBack());
	(void)Sim->SpawnUnitFromDef(kFountainUnit, FVector(600.0, 0.0, 0.0), kNeutralPlayer, 1);
	for (int32 T = 0; T < 300 && !Sim->GetPlayerStatus(kPlayer).bHeroDead; ++T)
	{
		Sim->StepTicks(1);
	}
	TestTrue(TEXT("the enemy's fountain killed it"), Sim->GetPlayerStatus(kPlayer).bHeroDead);
	TestTrue(TEXT("dead: the order goes out"), PC->BuyBack());
	Sim->StepTicks(1);
	TestTrue(TEXT("back, on cooldown"), Sim->GetPlayerStatus(kPlayer).bHeroAlive && Sim->GetPlayerStatus(kPlayer).BuybackCooldownSeconds > 470.0f);
	return true;
}

// The Runes scenario: the Wizard takes all six; what each gives reaches the entity info the HUD shows, and the queries
// name and describe them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxRunesTest, "Thalassa.Sandbox.Runes", kFlags)
bool FThalassaSandboxRunesTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaSandboxIds;
	UThalassaSandboxScenario* Scenario = NewObject<UThalassaScenario_Runes>(GetTransientPackage());
	UThalassaWorldSubsystem* Sim = NewObject<UThalassaWorldSubsystem>(GetTransientPackage());
	Sim->StartMatch(Scenario->Seed);
	Scenario->Setup(Sim);
	int32 RunesOnMap = 0;
	FThalassaEntityHandle Hero;
	for (const FThalassaEntityHandle& Entity : Sim->GetAllEntities())
	{
		const FThalassaEntityInfo Info = Sim->GetEntityInfo(Entity);
		RunesOnMap += Info.bIsRune ? 1 : 0;
		if (Info.Kind == EThalassaUnitKind::Hero)
		{
			Hero = Entity;
		}
		if (Info.RuneId == kRunes[0])
		{
			TestEqual(TEXT("named"), Info.Name, FString(TEXT("haste")));
		}
	}
	TestEqual(TEXT("six runes, the spots are no entities to draw"), RunesOnMap, 6);
	const thalassa::sim::SimWorld* World = Sim->GetPresentedSim();
	TestEqual(TEXT("haste"), ThalassaSimQueries::DescribeRune(World, 601), FString(TEXT("+80% move speed for 22 s")));
	TestTrue(TEXT("bounty"), ThalassaSimQueries::DescribeRune(World, 610).StartsWith(TEXT("36 gold")));
	TestTrue(TEXT("unknown"), ThalassaSimQueries::DescribeRune(World, 9).IsEmpty());
	TArray<FThalassaUnitMarker> Markers;
	ThalassaSimQueries::GetUnitMarkers(World, ThalassaSimQueries::kVisionAll, Markers);
	TestEqual(TEXT("on the minimap"), Markers.FilterByPredicate([](const FThalassaUnitMarker& M) { return M.bIsRune; }).Num(), 6);

	TArray<int32> Taken;
	TSet<FString> Buffs;
	for (int32 T = 0; T < 40 * UThalassaWorldSubsystem::kTicksPerSecond; ++T)
	{
		Sim->StepTicks(1);
		Scenario->OnSimTick(Sim, Sim->GetCurrentTick());
		for (const FThalassaSimEvent& Event : Sim->DrainSimEvents())
		{
			if (Event.Type == EThalassaSimEventType::RuneTaken)
			{
				Taken.Add(FMath::RoundToInt32(Event.Value));
			}
		}
		for (const FThalassaModifierInfo& Mod : Sim->GetEntityInfo(Hero).Modifiers)
		{
			Buffs.Add(Mod.Name);
		}
	}
	TestTrue(TEXT("all six taken in order"), Taken == TArray<int32>(kRunes, UE_ARRAY_COUNT(kRunes)));
	TestTrue(TEXT("their buffs"), Buffs.Contains(TEXT("haste rune")) && Buffs.Contains(TEXT("double damage rune")) && Buffs.Contains(TEXT("arcane rune")));
	return true;
}

// The book panel's order (docs/arcanist_abilities.md): PutSpellInSlot on the panel's spellbook hero, as hovering a spell
// and pressing Q W E R (or dropping it on an ability button) does. In the base it applies at once; a spell already in
// a slot trades places; slot rules refuse without a command; away it is queued and applies back at the base.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxSpellbookOrdersTest, "Thalassa.Sandbox.SpellbookOrders", kFlags)
bool FThalassaSandboxSpellbookOrdersTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, TEXT("ThalassaSpellbookOrdersTest"));
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(/*bInformEngineOfWorld=*/false);
	};
	UThalassaWorldSubsystem* Sim = World->GetSubsystem<UThalassaWorldSubsystem>();
	AThalassaSandboxPlayerController* PC = World->SpawnActor<AThalassaSandboxPlayerController>();
	AThalassaUnitActor* WizardActor = World->SpawnActor<AThalassaUnitActor>();
	AThalassaUnitActor* HeroActor = World->SpawnActor<AThalassaUnitActor>();
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("controller"), PC) || !WizardActor || !HeroActor)
	{
		return false;
	}
	using namespace ThalassaSandboxIds;
	constexpr int32 kArcanist = 108;
	// Its book: 0 missile, 1 nova, 2 seal, 3 ward, 4 thunderbolt, 5 icicle, 6 blizzard, 7 starfall (223-230).
	const auto SpellIn = [&](const FThalassaEntityHandle& Unit, int32 Slot)
	{
		const FThalassaEntityInfo Info = Sim->GetEntityInfo(Unit);
		return Info.Abilities.IsValidIndex(Slot) ? Info.Abilities[Slot].AbilityId : 0;
	};
	Sim->StartMatch(10);
	Sim->SetLocalPlayer(kPlayer, 0);
	WizardActor->EntityHandle = Sim->SpawnUnitFromDef(kWizard, FVector(0.0, 600.0, 0.0), kPlayer, 0);
	WizardActor->UnitKind = EThalassaUnitKind::Hero;
	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(kArcanist, FVector::ZeroVector, kPlayer, 0);
	HeroActor->EntityHandle = Hero;
	HeroActor->UnitKind = EThalassaUnitKind::Hero;
	(void)Sim->SpawnShop(FVector::ZeroVector, 1, 700.0f, 0);  // its base shop where it stands
	PC->SetSelection({WizardActor});
	PC->RefreshPanelUnit();
	TestFalse(TEXT("a hero without a book: nothing to put"), PC->PutSpellInSlot(3, 0));
	PC->SetSelection({HeroActor});
	PC->RefreshPanelUnit();

	TestTrue(TEXT("the ward into Q"), PC->PutSpellInSlot(3, 0));
	Sim->StepTicks(1);
	TestEqual(TEXT("in the base: at once"), SpellIn(Hero, 0), 226);
	TestTrue(TEXT("the nova (in W) into Q: they trade places"), PC->PutSpellInSlot(1, 0));
	Sim->StepTicks(1);
	TestTrue(TEXT("Q nova, W ward"), SpellIn(Hero, 0) == 224 && SpellIn(Hero, 1) == 226);
	TestFalse(TEXT("an ultimate never into Q"), PC->PutSpellInSlot(6, 0));
	TestTrue(TEXT("the blizzard into R"), PC->PutSpellInSlot(6, 3));
	Sim->StepTicks(1);
	TestEqual(TEXT("R blizzard"), SpellIn(Hero, 3), 229);

	// Away from the base: queued, the bar unchanged until the hero is back.
	Sim->MoveUnitTo(Hero, FVector(0.0, -3000.0, 0.0), kSpeed);
	Sim->StepTicks(6 * UThalassaWorldSubsystem::kTicksPerSecond);
	TestTrue(TEXT("the thunderbolt into E, away"), PC->PutSpellInSlot(4, 2));
	Sim->StepTicks(1);
	TestTrue(TEXT("queued: E keeps the seal"), SpellIn(Hero, 2) == 225 && Sim->GetEntityInfo(Hero).Spellbook.bQueued);
	TestTrue(TEXT("a second change adds to the queued one"), PC->PutSpellInSlot(5, 0));
	Sim->StepTicks(1);
	Sim->MoveUnitTo(Hero, FVector::ZeroVector, kSpeed);
	Sim->StepTicks(8 * UThalassaWorldSubsystem::kTicksPerSecond);
	TestTrue(TEXT("back in the base: Q icicle, E thunderbolt"), SpellIn(Hero, 0) == 228 && SpellIn(Hero, 2) == 227 &&
	         !Sim->GetEntityInfo(Hero).Spellbook.bQueued);
	return true;
}

// The sandbox's cheat and level keys (docs/cheats.md) on the selection: L +1 level, Shift+L the last level, G god mode
// (no damage), C free spells (no mana, no cooldowns), each toggled for the whole selection; a second press turns it off.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxCheatKeysTest, "Thalassa.Sandbox.CheatKeys", kFlags)
bool FThalassaSandboxCheatKeysTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, TEXT("ThalassaCheatKeysTest"));
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(/*bInformEngineOfWorld=*/false);
	};
	UThalassaWorldSubsystem* Sim = World->GetSubsystem<UThalassaWorldSubsystem>();
	AThalassaSandboxPlayerController* PC = World->SpawnActor<AThalassaSandboxPlayerController>();
	AThalassaUnitActor* HeroActor = World->SpawnActor<AThalassaUnitActor>();
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("controller"), PC) || !HeroActor)
	{
		return false;
	}
	Sim->StartMatch(7);
	const FThalassaEntityHandle Hero =
		Sim->SpawnUnitFromDef(ThalassaSandboxIds::kWizard, FVector::ZeroVector, ThalassaSandboxIds::kPlayer, 0);
	const FThalassaEntityHandle Foe =
		Sim->SpawnUnitFromDef(ThalassaSandboxIds::kFootman, FVector(200.0f, 0.0f, 0.0f), ThalassaSandboxIds::kEnemy, 1);
	HeroActor->EntityHandle = Hero;
	PC->SetSelection({HeroActor});

	PC->LevelUpSelection(/*bToMax=*/false);
	TestEqual(TEXT("L: one level"), Sim->GetEntityInfo(Hero).Level, 2);
	PC->LevelUpSelection(/*bToMax=*/true);
	FThalassaEntityInfo Info = Sim->GetEntityInfo(Hero);
	TestEqual(TEXT("Shift+L: the last level"), Info.Level, 30);
	TestEqual(TEXT("with a skill point per level"), Info.SkillPoints, 30);
	PC->LevelUpSelection(/*bToMax=*/false);
	TestEqual(TEXT("no level past the last"), Sim->GetEntityInfo(Hero).Level, 30);

	PC->ToggleSelectionCheat(/*bGodMode=*/true);
	PC->ToggleSelectionCheat(/*bGodMode=*/false);
	Info = Sim->GetEntityInfo(Hero);
	TestTrue(TEXT("G and C: god mode and free spells"), Info.bGodMode && Info.bFreeSpells);
	const float Health = Info.Health;
	Sim->SetCheats(Foe, /*bGodMode=*/true, /*bFreeSpells=*/false);  // the level 30 Wizard shoots back: keep the Beast up
	Sim->IssueAttack(Foe, Hero, 600.0f);
	Sim->StepTicks(180);
	TestEqual(TEXT("god mode: the Beast's attacks do nothing"), Sim->GetEntityInfo(Hero).Health, Health);

	Sim->LearnAbility(Hero, 1);  // glacial burst
	for (int32 Cast = 0; Cast < 2; ++Cast)
	{
		Sim->CastAbility(Hero, 1, FThalassaEntityHandle{}, FVector(-600.0f, 0.0f, 0.0f));  // away from the Beast
		Sim->StepTicks(30);
	}
	Info = Sim->GetEntityInfo(Hero);
	TestTrue(TEXT("free spells: no cooldown after two casts"), Info.Abilities.Num() == 4 && Info.Abilities[1].CooldownRemainingSeconds == 0.0f);
	TestTrue(TEXT("and no mana paid"), Info.Mana >= Info.MaxMana - 1.0f);

	PC->ToggleSelectionCheat(/*bGodMode=*/true);
	Info = Sim->GetEntityInfo(Hero);
	TestTrue(TEXT("G again: god mode off, free spells kept"), !Info.bGodMode && Info.bFreeSpells);
	Sim->StepTicks(120);
	TestTrue(TEXT("hurt again"), Sim->GetEntityInfo(Hero).Health < Health);
	return true;
}

// The Dota map's match scenario (docs/dota_map.md) on a small level of its own: the level's towers spawn, both heroes
// stand at their starts, a creep wave per lane and team spawns every 30 s and walks its lane's waypoints (attack-move),
// and the creeps of the two teams meet and fight in the middle.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxDotaMatchTest, "Thalassa.Sandbox.DotaMatch", kFlags)
bool FThalassaSandboxDotaMatchTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, TEXT("ThalassaDotaMatchTest"));
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(/*bInformEngineOfWorld=*/false);
	};
	AActor* Floor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(FVector(0.0, 0.0, -50.0)));
	UBoxComponent* Box = NewObject<UBoxComponent>(Floor, TEXT("Box"));
	Box->SetBoxExtent(FVector(4000.0, 4000.0, 50.0), /*bUpdateOverlaps=*/false);
	Floor->SetRootComponent(Box);
	Box->RegisterComponent();
	Floor->Tags.Add(TEXT("ThalassaNavBounds"));
	const auto Spawn = [World](EThalassaMapMarkerKind Kind, const FVector& Location, int32 Team, int32 UnitDef)
	{
		AThalassaMapMarker* Marker = World->SpawnActor<AThalassaMapMarker>(AThalassaMapMarker::StaticClass(), FTransform(Location));
		Marker->Kind = Kind;
		Marker->Team = Team;
		Marker->UnitDefId = UnitDef;
		return Marker;
	};
	(void)Spawn(EThalassaMapMarkerKind::HeroStart, FVector(-3500.0, -3500.0, 0.0), 0, 0);
	(void)Spawn(EThalassaMapMarkerKind::HeroStart, FVector(3500.0, 3500.0, 0.0), 1, 0);
	(void)Spawn(EThalassaMapMarkerKind::Shop, FVector(-3500.0, -3500.0, 0.0), 0, 0);
	(void)Spawn(EThalassaMapMarkerKind::Unit, FVector(-2500.0, 250.0, 0.0), 0, 120);
	(void)Spawn(EThalassaMapMarkerKind::Unit, FVector(2500.0, -250.0, 0.0), 1, 120);
	for (int32 Team = 0; Team < 2; ++Team)
	{
		AThalassaLanePath* Lane = World->SpawnActor<AThalassaLanePath>(AThalassaLanePath::StaticClass(), FTransform::Identity);
		const double Sign = Team == 0 ? 1.0 : -1.0;
		Lane->Team = Team;
		Lane->Points = {FVector(-3000.0 * Sign, 0.0, 0.0), FVector(-1000.0 * Sign, -600.0 * Sign, 0.0),
		                FVector(1000.0 * Sign, 600.0 * Sign, 0.0), FVector(3000.0 * Sign, 0.0, 0.0)};
	}

	UThalassaWorldSubsystem* Sim = World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestTrue(TEXT("nav map"), Sim->BakeNavMapFromLevel(FThalassaNavBakeSettings())))
	{
		return false;
	}
	UThalassaScenario_DotaMatch* Scenario = NewObject<UThalassaScenario_DotaMatch>(GetTransientPackage());
	Sim->StartMatch(Scenario->Seed);
	Scenario->Setup(Sim);
	const auto CountOf = [Sim](EThalassaUnitKind Kind, int32 Team)
	{
		TArray<FThalassaUnitMarker> Units;
		ThalassaSimQueries::GetUnitMarkers(Sim->GetPresentedSim(), ThalassaSimQueries::kVisionAll, Units);
		return Units.FilterByPredicate([Kind, Team](const FThalassaUnitMarker& U) { return U.Kind == Kind && U.Team == Team; }).Num();
	};
	TestEqual(TEXT("a tower per team"), CountOf(EThalassaUnitKind::Building, 0) + CountOf(EThalassaUnitKind::Building, 1), 2);
	TestEqual(TEXT("both heroes"), CountOf(EThalassaUnitKind::Hero, 0) + CountOf(EThalassaUnitKind::Hero, 1), 2);
	int32 Fights = 0;
	for (int32 T = 0; T < 31 * UThalassaWorldSubsystem::kTicksPerSecond; ++T)
	{
		Sim->StepTicks(1);
		Scenario->OnSimTick(Sim, Sim->GetCurrentTick());
		for (const FThalassaSimEvent& Event : Sim->DrainSimEvents())
		{
			Fights += Event.Type == EThalassaSimEventType::AttackStarted ? 1 : 0;
		}
	}
	TestTrue(TEXT("the second wave spawned"), Scenario->GetProgress(Sim).StartsWith(TEXT("wave 2")));
	TestTrue(FString::Printf(TEXT("creeps fought (%d attacks)"), Fights), Fights > 20);
	TestTrue(TEXT("creeps of both teams alive"), CountOf(EThalassaUnitKind::LaneCreep, 0) > 0 && CountOf(EThalassaUnitKind::LaneCreep, 1) > 0);
	return true;
}

// Who you command: any unit in the sandbox (both sides of a test), only your own on the Dota map (a real match).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSandboxControlRulesTest, "Thalassa.Sandbox.ControlRules", kFlags)
bool FThalassaSandboxControlRulesTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("sandbox: any unit"), GetDefault<AThalassaSandboxGameMode>()->bControlAnyUnit);
	TestFalse(TEXT("Dota map: own units only"), GetDefault<AThalassaDotaMapGameMode>()->bControlAnyUnit);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
