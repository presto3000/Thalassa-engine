// Unreal automation tests for ThalassaBridgeUE's runtime code (local match, queries, recording, replay).
// The sandbox scenarios have their own tests in ThalassaSandbox/Private/Tests.
// Run headless:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound
// or in the editor: Tools > Session Frontend > Automation, filter "Thalassa".
// The simulation itself is covered by the CMake/Catch2 suites; these check the Unreal-side glue on top of it.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"

#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

#include "Replay/ThalassaReplaySubsystem.h"
#include "Core/ThalassaOrders.h"
#include "Core/ThalassaSimQueries.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "thalassa/sim/replay_recording.hpp"

namespace
{
	// The subsystem's match API does not need a UWorld (only Tick() is driven by one), so tests use a plain object.
	UThalassaWorldSubsystem* NewLocalMatch(int64 Seed, bool bRecord = false)
	{
		UThalassaWorldSubsystem* Sim = NewObject<UThalassaWorldSubsystem>(GetTransientPackage());
		if (bRecord)
		{
			Sim->StartRecordedMatch(Seed);
		}
		else
		{
			Sim->StartMatch(Seed);
		}
		return Sim;
	}

	bool HasEvent(const TArray<FThalassaSimEvent>& Events, EThalassaSimEventType Type)
	{
		return Events.ContainsByPredicate([Type](const FThalassaSimEvent& E) { return E.Type == Type; });
	}
}

// Core/ThalassaOrders.h: the one translation from Unreal arguments to commands, for the local match and the network.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaOrderBuildersTest, "Thalassa.LocalMatch.OrderBuilders", kThalassaTestFlags)
bool FThalassaOrderBuildersTest::RunTest(const FString& Parameters)
{
	using ECommand = thalassa::sim::Command::Type;
	UThalassaWorldSubsystem* Sim = NewLocalMatch(1);
	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(101, FVector::ZeroVector, 1, 0);
	const FThalassaEntityHandle Enemy = Sim->SpawnUnitFromDef(102, FVector(500.0, 0.0, 0.0), 2, 1);

	const ThalassaOrders::FOrder Move = ThalassaOrders::Move(Hero, FVector(200.0, 100.0, 0.0), 300.0f);
	TestTrue(TEXT("move: this unit, meters, Y flipped"),
	         Move && Move->type == ECommand::MoveTo && Move->entity == Hero.ToEntity() && Move->position.x == 2.0 &&
	             Move->position.y == -1.0 && Move->speed == 3.0 && Move->unit_type == thalassa::sim::Command::kMove);
	const ThalassaOrders::FOrder AttackMove = ThalassaOrders::Move(Hero, FVector::ZeroVector, 300.0f, true);
	TestTrue(TEXT("attack-move"), AttackMove && AttackMove->unit_type == thalassa::sim::Command::kAttackMove);
	const ThalassaOrders::FOrder Cast = ThalassaOrders::Cast(Hero, 2, Enemy, FVector::ZeroVector);
	TestTrue(TEXT("cast: slot and target"), Cast && Cast->type == ECommand::CastAbility && Cast->unit_type == 2u &&
	                                            Cast->target == Enemy.ToEntity());
	const ThalassaOrders::FOrder Swap = ThalassaOrders::MoveItem(Hero, 1, 7);
	TestTrue(TEXT("move item: both slots"), Swap && thalassa::sim::Command::moved_item_from(Swap->unit_type) == 1u &&
	                                            thalassa::sim::Command::moved_item_to(Swap->unit_type) == 7u);

	TestFalse(TEXT("no slot, no cast"), ThalassaOrders::Cast(Hero, -1, Enemy, FVector::ZeroVector).has_value());
	TestFalse(TEXT("no slot, no use"), ThalassaOrders::UseItem(Hero, -1, Enemy, FVector::ZeroVector).has_value());
	TestFalse(TEXT("no item id"), ThalassaOrders::BuyItem(Hero, 0).has_value());
	TestFalse(TEXT("a slot past a byte"), ThalassaOrders::MoveItem(Hero, 0, 256).has_value());
	const ThalassaOrders::FOrder Back = ThalassaOrders::BuyBack(Hero);
	TestTrue(TEXT("buyback"), Back && Back->type == ECommand::BuyBack && Back->entity == Hero.ToEntity());
	TestFalse(TEXT("no hero, no buyback"), ThalassaOrders::BuyBack(FThalassaEntityHandle()).has_value());
	TestFalse(TEXT("no loadout"), ThalassaOrders::SetLoadout(Hero, -1).has_value());

	Sim->SubmitOrder(ThalassaOrders::FOrder());  // nothing: changes nothing
	TestFalse(TEXT("no order yet"), Sim->GetPresentedSim()->world().has<thalassa::sim::components::Destination>(Hero.ToEntity()));
	Sim->SubmitOrder(Move);
	TestTrue(TEXT("the order reaches the unit"),
	         Sim->GetPresentedSim()->world().has<thalassa::sim::components::Destination>(Hero.ToEntity()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaSpawnFromDefTest, "Thalassa.LocalMatch.SpawnFromDef", kThalassaTestFlags)
bool FThalassaSpawnFromDefTest::RunTest(const FString& Parameters)
{
	UThalassaWorldSubsystem* Sim = NewLocalMatch(1);
	const FThalassaEntityHandle Archer = Sim->SpawnUnitFromDef(102, FVector::ZeroVector, 1, 0);
	TestTrue(TEXT("spawn from a UnitDef works (needs the CommandContext)"), Archer.IsValid());

	const FThalassaEntityInfo Info = Sim->GetEntityInfo(Archer);
	TestTrue(TEXT("info valid"), Info.bValid);
	TestEqual(TEXT("def id"), Info.DefId, 102);
	TestEqual(TEXT("name"), Info.Name, FString(TEXT("archer")));
	TestEqual(TEXT("kind"), Info.Kind, EThalassaUnitKind::Hero);
	TestEqual(TEXT("max mana from the def"), Info.MaxMana, 150.0f);
	TestEqual(TEXT("four ability slots"), Info.Abilities.Num(), 4);
	if (Info.Abilities.Num() == 4)
	{
		TestEqual(TEXT("slot 1 name"), Info.Abilities[0].Name, FString(TEXT("fire bolt")));
		TestTrue(TEXT("slot 1 learnable at level 1"), Info.Abilities[0].bLearnable);
	}

	const FThalassaPlayerStatus Player = Sim->GetPlayerStatus(1);
	TestTrue(TEXT("hero gets a wallet"), Player.bHasWallet);
	TestEqual(TEXT("start gold"), Player.Gold, 600);
	TestTrue(TEXT("hero alive"), Player.bHeroAlive);
	TestEqual(TEXT("one skill point"), Player.SkillPoints, 1);

	// The player's first hero brought its courier (docs/courier.md): one unit of kind Courier, the player's, at the hero.
	int32 Couriers = 0;
	for (const FThalassaEntityHandle& E : ThalassaSimQueries::GetAllEntities(Sim->GetPresentedSim()))
	{
		const FThalassaEntityInfo Unit = Sim->GetEntityInfo(E);
		if (Unit.Kind == EThalassaUnitKind::Courier)
		{
			++Couriers;
			TestEqual(TEXT("the courier is the player's"), Unit.OwnerPlayer, 1);
			TestTrue(TEXT("the courier waits where the hero spawned"), Unit.Location.Equals(Info.Location, 1.0));
		}
	}
	TestEqual(TEXT("one courier"), Couriers, 1);

	TestFalse(TEXT("unknown def spawns nothing"), Sim->SpawnUnitFromDef(9999, FVector::ZeroVector, 1, 0).IsValid());
	TestEqual(TEXT("seventeen built-in unit defs (8 units, the courier, 4 towers, the ancient, the fountain, 2 neutral creeps)"), Sim->GetUnitDefs().Num(), 17);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaTimeControlTest, "Thalassa.LocalMatch.TimeControl", kThalassaTestFlags)
bool FThalassaTimeControlTest::RunTest(const FString& Parameters)
{
	UThalassaWorldSubsystem* Sim = NewLocalMatch(2);
	const float Tick = 1.0f / 60.0f;
	TestEqual(TEXT("3 ticks of time run 3 ticks"), Sim->AdvanceTime(Tick * 3.0f + 0.0001f), 3);
	TestEqual(TEXT("tick counter"), Sim->GetCurrentTick(), static_cast<int64>(3));
	TestEqual(TEXT("a long hitch is capped"), Sim->AdvanceTime(1.0f), UThalassaWorldSubsystem::kMaxTicksPerFrame);

	Sim->SetPaused(true);
	const int64 Before = Sim->GetCurrentTick();
	TestEqual(TEXT("paused: no ticks"), Sim->AdvanceTime(0.5f), 0);
	Sim->StepTicks(5);
	TestEqual(TEXT("stepping while paused"), Sim->GetCurrentTick(), Before + 5);

	Sim->SetPaused(false);
	Sim->SetTimeScale(2.0f);
	TestEqual(TEXT("double speed"), Sim->AdvanceTime(Tick * 2.0f + 0.0001f), 4);
	Sim->SetTimeScale(100.0f);
	TestEqual(TEXT("time scale clamped"), Sim->GetTimeScale(), 8.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaOrdersTest, "Thalassa.LocalMatch.Orders", kThalassaTestFlags)
bool FThalassaOrdersTest::RunTest(const FString& Parameters)
{
	UThalassaWorldSubsystem* Sim = NewLocalMatch(3);
	const FThalassaEntityHandle Footman = Sim->SpawnUnitFromDef(101, FVector::ZeroVector, 1, 0);
	Sim->MoveUnitTo(Footman, FVector(1000.0f, 0.0f, 0.0f), 600.0f);
	Sim->StepTicks(60);
	const FVector At = Sim->GetEntityTransform(Footman).GetLocation();
	// footman move speed 6 m/s: about 600 cm after one second.
	TestTrue(TEXT("moved toward the destination"), At.X > 400.0f && At.X <= 1000.0f);

	// Learn and cast fire bolt at an enemy creep 5 m away. (Player 3: player 1's hero is the footman.)
	const FThalassaEntityHandle Archer = Sim->SpawnUnitFromDef(102, FVector(0.0f, 2000.0f, 0.0f), 3, 0);
	const FThalassaEntityHandle Creep = Sim->SpawnUnitFromDef(104, FVector(0.0f, 2500.0f, 0.0f), 0, 1);
	(void)Sim->DrainSimEvents();
	Sim->CastAbility(Archer, 0, Creep, FVector::ZeroVector);
	TestTrue(TEXT("cast before learning fails with an event"), HasEvent(Sim->DrainSimEvents(), EThalassaSimEventType::AbilityFailed));

	Sim->LearnAbility(Archer, 0);
	TArray<FThalassaSimEvent> Events = Sim->DrainSimEvents();
	TestTrue(TEXT("learned"), HasEvent(Events, EThalassaSimEventType::AbilityLearned));
	TestEqual(TEXT("skill point spent"), Sim->GetPlayerStatus(3).SkillPoints, 0);

	float HealthBefore = 0.0f, MaxHealth = 0.0f;
	bool bFound = false;
	Sim->GetEntityHealth(Creep, HealthBefore, MaxHealth, bFound);
	Sim->CastAbility(Archer, 0, Creep, FVector::ZeroVector);
	Events = Sim->DrainSimEvents();
	TestTrue(TEXT("cast succeeded"), HasEvent(Events, EThalassaSimEventType::AbilityCast));
	float HealthAfter = 0.0f;
	Sim->GetEntityHealth(Creep, HealthAfter, MaxHealth, bFound);
	TestTrue(TEXT("fire bolt damaged the creep"), HealthAfter < HealthBefore);
	const FThalassaEntityInfo ArcherInfo = Sim->GetEntityInfo(Archer);
	TestTrue(TEXT("on cooldown"), ArcherInfo.Abilities.Num() == 4 && ArcherInfo.Abilities[0].CooldownRemainingSeconds > 0.0f);
	TestTrue(TEXT("mana spent"), ArcherInfo.Mana < ArcherInfo.MaxMana);

	// A modifier from the data table: stun stops the creep.
	Sim->ApplyModifier(Creep, 3, FThalassaEntityHandle{});
	Sim->StepTicks(1);
	const FThalassaEntityInfo CreepInfo = Sim->GetEntityInfo(Creep);
	TestTrue(TEXT("stun listed"), CreepInfo.Modifiers.ContainsByPredicate([](const FThalassaModifierInfo& M) { return M.ModifierId == 3; }));
	TestEqual(TEXT("stunned: speed scale 0"), CreepInfo.SpeedScale, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaDeterminismAndReplayTest, "Thalassa.LocalMatch.DeterminismAndReplay", kThalassaTestFlags)
bool FThalassaDeterminismAndReplayTest::RunTest(const FString& Parameters)
{
	// A 3 v 3 hero fight (footman, archer, scout per side) for 15 s, plain and recorded.
	auto RunFight = [](bool bRecord) -> UThalassaWorldSubsystem*
	{
		UThalassaWorldSubsystem* Sim = NewLocalMatch(2024, bRecord);
		const int32 Heroes[] = {101, 102, 103};
		for (int32 I = 0; I < 3; ++I)
		{
			const float X = (static_cast<float>(I) - 1.0f) * 400.0f;
			const FThalassaEntityHandle Mine = Sim->SpawnUnitFromDef(Heroes[I], FVector(X, 0.0f, 0.0f), 1 + 2 * I, 0);
			const FThalassaEntityHandle Theirs = Sim->SpawnUnitFromDef(Heroes[I], FVector(X, 4000.0f, 0.0f), 2 + 2 * I, 1);
			// Attack-moves: after a plain move order a hero does not attack on its own (Dota's auto-attack setting).
			Sim->AttackMoveUnitTo(Mine, FVector(X, 1950.0f, 0.0f), 600.0f);
			Sim->AttackMoveUnitTo(Theirs, FVector(X, 2050.0f, 0.0f), 600.0f);
		}
		Sim->StepTicks(900);
		return Sim;
	};
	UThalassaWorldSubsystem* A = RunFight(false);
	UThalassaWorldSubsystem* B = RunFight(true);
	const std::uint64_t HashA = thalassa::sim::world_checksum(*A->GetPresentedSim());
	const std::uint64_t HashB = thalassa::sim::world_checksum(*B->GetPresentedSim());
	TestEqual(TEXT("plain and recorded match end in the same state"), HashA, HashB);
	int32 Deaths = 0;  // heroes respawn (docs/respawn.md): count the scoreboard's deaths
	for (int32 Player = 1; Player <= 6; ++Player)
	{
		Deaths += A->GetPlayerStatus(Player).Deaths;
	}
	TestTrue(TEXT("the fight happened (someone died)"), Deaths > 0);

	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation") / TEXT("thalassa_fight.thr"));
	TestTrue(TEXT("replay saved"), B->SaveRecordedReplay(Path));

	UThalassaReplaySubsystem* Replay = NewObject<UThalassaReplaySubsystem>(GetTransientPackage());
	TestTrue(TEXT("replay loads"), Replay->LoadAndPlay(Path));
	TestEqual(TEXT("replay length"), Replay->GetTotalTicks(), static_cast<int64>(900));
	// Frames between ticks are drawn part of the way (GetTickAlpha); paused or finished, exactly the tick.
	Replay->Tick(1.0f / 120.0f);
	TestTrue(TEXT("half a tick of real time: alpha 0.5"), FMath::IsNearlyEqual(Replay->GetTickAlpha(), 0.5f, 0.01f));
	Replay->PausePlayback();
	TestEqual(TEXT("paused: alpha 1"), Replay->GetTickAlpha(), 1.0f);
	Replay->ResumePlayback();
	Replay->SeekToTick(900);
	TestEqual(TEXT("finished: alpha 1"), Replay->GetTickAlpha(), 1.0f);
	TestTrue(TEXT("replay reaches the end"), Replay->IsPlaybackFinished());
	TestFalse(TEXT("no desync"), Replay->IsDesynced());
	TestEqual(TEXT("replayed state equals the live one"),
	          thalassa::sim::world_checksum(*Replay->GetPresentedSim()), HashB);
	FPlatformFileManager::Get().GetPlatformFile().DeleteFile(*Path);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaItemsTest, "Thalassa.LocalMatch.Items", kThalassaTestFlags)
bool FThalassaItemsTest::RunTest(const FString& Parameters)
{
	UThalassaWorldSubsystem* Sim = NewLocalMatch(4);
	const TArray<FThalassaItemDefInfo> Items = Sim->GetItemDefs();
	TestTrue(TEXT("the item table reaches Unreal"), Items.Num() >= 2);
	const FThalassaItemDefInfo* Potion = Items.FindByPredicate([](const FThalassaItemDefInfo& I) { return I.Charges > 0; });
	const FThalassaItemDefInfo* Passive = Items.FindByPredicate([](const FThalassaItemDefInfo& I)
	{
		return I.AbilityId == 0 && (I.Shops & 1) != 0 && I.Cost <= 300;
	});
	const FThalassaItemDefInfo* NpcOnly = Items.FindByPredicate([](const FThalassaItemDefInfo& I) { return (I.Shops & 1) == 0; });
	if (!TestNotNull(TEXT("a consumable"), Potion) || !TestNotNull(TEXT("a cheap passive item"), Passive) ||
	    !TestNotNull(TEXT("an NPC shop item"), NpcOnly))
	{
		return false;
	}

	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(101, FVector::ZeroVector, 1, 0);
	(void)Sim->DrainSimEvents();
	Sim->BuyItem(Hero, NpcOnly->ItemId);  // (a base shop item would go to the stash: docs/courier.md)
	TestTrue(TEXT("no NPC shop: refused with an event"), HasEvent(Sim->DrainSimEvents(), EThalassaSimEventType::ItemFailed));

	const FThalassaEntityHandle Shop = Sim->SpawnShop(FVector(200.0f, 0.0f, 0.0f), 3, 700.0f, 0);
	TestTrue(TEXT("shop spawned"), Shop.IsValid());
	TestEqual(TEXT("shop named"), Sim->GetEntityInfo(Shop).Name, FString(TEXT("shop")));
	Sim->BuyItem(Hero, Potion->ItemId);
	Sim->BuyItem(Hero, Passive->ItemId);
	TestTrue(TEXT("bought"), HasEvent(Sim->DrainSimEvents(), EThalassaSimEventType::ItemBought));
	FThalassaPlayerStatus Status = Sim->GetPlayerStatus(1);
	TestEqual(TEXT("nine slots"), Status.Items.Num(), 9);
	TestEqual(TEXT("at a shop"), Status.ShopsInRange, 3);
	if (Status.Items.Num() != 9)
	{
		return false;
	}
	TestEqual(TEXT("potion in slot 0"), Status.Items[0].ItemId, Potion->ItemId);
	TestEqual(TEXT("item name filled"), Status.Items[0].Name, Potion->Name);
	TestTrue(TEXT("potion usable"), Status.Items[0].bUsable);
	TestEqual(TEXT("gold spent"), Status.Gold, 600 - Potion->Cost - Passive->Cost);

	Sim->MoveItem(Hero, 1, 6);
	Sim->MoveItem(Hero, 6, 2);
	Status = Sim->GetPlayerStatus(1);
	TestEqual(TEXT("moved out of the backpack"), Status.Items[2].ItemId, Passive->ItemId);
	TestTrue(TEXT("waits after the backpack"), Status.Items[2].ReadyRemainingSeconds > 0.0f && !Status.Items[2].bActive);

	Sim->UseItem(Hero, 0, FThalassaEntityHandle{}, FVector::ZeroVector);
	TestTrue(TEXT("used"), HasEvent(Sim->DrainSimEvents(), EThalassaSimEventType::ItemUsed));
	Sim->SellItem(Hero, 2);
	TestTrue(TEXT("sold"), HasEvent(Sim->DrainSimEvents(), EThalassaSimEventType::ItemSold));
	Status = Sim->GetPlayerStatus(1);
	TestEqual(TEXT("the last potion is gone"), Status.Items[0].ItemId, 0);
	TestEqual(TEXT("sold within 10 s: full refund"), Status.Gold, 600 - Potion->Cost);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
