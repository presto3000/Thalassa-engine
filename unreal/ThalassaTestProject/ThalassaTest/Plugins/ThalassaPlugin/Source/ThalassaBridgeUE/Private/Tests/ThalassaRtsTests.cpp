// Automation tests of the Rts rule set's Unreal side (docs/rts.md): the rule set of a local match, the Rts queries,
// resource markers in a level, the command card rules and the RTS HUD. The rules themselves are covered by the
// library's tests (tests/thalassa_sim/rts_tests.cpp).

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "Blueprint/UserWidget.h"
#include "UObject/Package.h"

#include "Core/ThalassaMapContent.h"
#include "Core/ThalassaRtsQueries.h"
#include "Core/ThalassaSimQueries.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Rts/ThalassaRtsCommandCard.h"
#include "Rts/ThalassaRtsGameMode.h"
#include "Rts/ThalassaRtsHudWidget.h"
#include "thalassa/sim/game_data.hpp"

namespace ThalassaRtsTest
{
	// The built-in Rts ids (thalassa/sim/game_data.hpp).
	constexpr int32 kWorker = static_cast<int32>(thalassa::sim::kRtsWorker);
	constexpr int32 kTrooper = static_cast<int32>(thalassa::sim::kRtsTrooper);
	constexpr int32 kHeadquarters = static_cast<int32>(thalassa::sim::kRtsHeadquarters);
	constexpr int32 kHabitat = static_cast<int32>(thalassa::sim::kRtsHabitat);
	constexpr int32 kBarracks = static_cast<int32>(thalassa::sim::kRtsBarracks);

	UThalassaWorldSubsystem* NewRtsMatch(int64 Seed)
	{
		UThalassaWorldSubsystem* Sim = NewObject<UThalassaWorldSubsystem>(GetTransientPackage());
		Sim->SetRuleSet(EThalassaRuleSet::Rts);
		Sim->StartMatch(Seed);
		return Sim;
	}

	TArray<FThalassaEntityHandle> UnitsOf(const UThalassaWorldSubsystem& Sim, int32 DefId)
	{
		TArray<FThalassaEntityHandle> Units;
		for (const FThalassaEntityHandle& E : ThalassaSimQueries::GetAllEntities(Sim.GetPresentedSim()))
		{
			if (ThalassaRtsQueries::GetDefId(Sim.GetPresentedSim(), E) == DefId)
			{
				Units.Add(E);
			}
		}
		return Units;
	}

	AThalassaMapMarker* Marker(FThalassaTestWorld& Test, EThalassaMapMarkerKind Kind, const FVector& Location, int32 Team,
	                           const TCHAR* Name)
	{
		FActorSpawnParameters Params;
		Params.Name = Name;
		AThalassaMapMarker* Made = Test.World->SpawnActor<AThalassaMapMarker>(AThalassaMapMarker::StaticClass(), FTransform(Location), Params);
		Made->Kind = Kind;
		Made->Team = Team;
		return Made;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaRtsRuleSetTest, "Thalassa.Rts.RuleSetAndQueries", kThalassaTestFlags)
bool FThalassaRtsRuleSetTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaRtsTest;
	UThalassaWorldSubsystem* Dota = NewObject<UThalassaWorldSubsystem>(GetTransientPackage());
	Dota->StartMatch(1);
	TestEqual(TEXT("a local match plays Dota by default"), Dota->GetRuleSet(), EThalassaRuleSet::Moba);

	UThalassaWorldSubsystem* Sim = NewRtsMatch(2);
	const thalassa::sim::SimWorld* World = Sim->GetPresentedSim();
	TestEqual(TEXT("SetRuleSet(Rts) plays the Rts data"), Sim->GetRuleSet(), EThalassaRuleSet::Rts);
	TestEqual(TEXT("six Rts unit defs"), Sim->GetUnitDefs().Num(), 6);
	const FThalassaRtsDefInfo Worker = ThalassaRtsQueries::GetDefInfo(World, kWorker);
	TestTrue(TEXT("the worker builds three buildings"), Worker.bWorker && Worker.Produces.Num() == 3 && Worker.CostCrystals == 50);
	const FThalassaRtsDefInfo Headquarters = ThalassaRtsQueries::GetDefInfo(World, kHeadquarters);
	TestTrue(TEXT("the headquarters: a 5 x 5 m drop-off"), Headquarters.bBuilding && Headquarters.bDropOff &&
	         Headquarters.FootprintHalfExtent.Equals(FVector2D(250.0, 250.0)));

	// A mineral line of eight crystal fields (a level's resource markers), then the start: a headquarters and twelve
	// workers that go to work.
	TestFalse(TEXT("no player before the start"), ThalassaRtsQueries::GetPlayerStatus(World, 1).bValid);
	FThalassaTestWorld Test(TEXT("ThalassaRtsRuleSetTest"));
	for (int32 Index = 0; Index < 8; ++Index)
	{
		(void)Marker(Test, EThalassaMapMarkerKind::Resource, FVector(-700.0 + 200.0 * Index, -750.0, 0.0), 0,
		             *FString::Printf(TEXT("A_Field%d"), Index));
	}
	(void)Sim->SpawnMapContent(CollectThalassaMapContent(*Test.World));
	const FThalassaEntityHandle Base = Sim->SpawnStartingBase(1, 0, FVector::ZeroVector);
	TestTrue(TEXT("the base's building"), Base.IsValid() && ThalassaRtsQueries::GetDefId(World, Base) == kHeadquarters);
	TestEqual(TEXT("twelve workers"), UnitsOf(*Sim, kWorker).Num(), 12);
	FThalassaRtsPlayerStatus Status = ThalassaRtsQueries::GetPlayerStatus(World, 1);
	TestTrue(TEXT("50 crystals, supply 12 / 15"), Status.bValid && Status.Crystals == 50 && Status.SupplyUsed == 12 &&
	         Status.SupplyCap == 15 && Status.MaxSupply == 200);
	Sim->StepTicks(30 * 60);
	Status = ThalassaRtsQueries::GetPlayerStatus(World, 1);
	TestTrue(TEXT("the workers brought crystals"), Status.Crystals > 50 && Status.GatheredCrystals > 0);

	// Training: queued (paid), in production with progress; a refusal comes back as an event.
	(void)Sim->DrainSimEvents();
	Sim->Train(Base, kWorker);
	Sim->Train(Base, kTrooper);  // the headquarters does not train troopers
	FThalassaProductionStatus Production = ThalassaRtsQueries::GetProductionStatus(World, Base);
	TestTrue(TEXT("one worker queued"), Production.bValid && Production.Queue.Num() == 1 && Production.Queue[0] == kWorker);
	Sim->StepTicks(6 * 60);
	Production = ThalassaRtsQueries::GetProductionStatus(World, Base);
	TestTrue(TEXT("half way"), !Production.bWaitingForSupply && Production.Progress > 0.4f && Production.Progress < 0.6f);
	const TArray<FThalassaSimEvent> Events = Sim->DrainSimEvents();
	TestTrue(TEXT("the refusal is an RtsOrderFailed event (CannotProduce)"), Events.ContainsByPredicate([](const FThalassaSimEvent& E)
	{
		return E.Type == EThalassaSimEventType::RtsOrderFailed &&
		       static_cast<EThalassaRtsResult>(static_cast<int32>(E.Value)) == EThalassaRtsResult::CannotProduce;
	}));

	// Building: the site rules, a worker building, the building under construction, its cancel.
	TestEqual(TEXT("not on the headquarters"), ThalassaRtsQueries::CheckBuildSite(World, kHabitat, FVector(100.0, 100.0, 0.0)),
	          EThalassaRtsResult::Blocked);
	const FVector Site(0.0, 1200.0, 0.0);
	TestEqual(TEXT("south of it, fine"), ThalassaRtsQueries::CheckBuildSite(World, kHabitat, Site), EThalassaRtsResult::Ok);
	const int32 Before = ThalassaRtsQueries::GetPlayerStatus(World, 1).Crystals;
	Sim->Build(UnitsOf(*Sim, kWorker)[0], kHabitat, Site);
	Sim->StepTicks(10 * 60);
	const TArray<FThalassaEntityHandle> Habitats = UnitsOf(*Sim, kHabitat);
	if (TestEqual(TEXT("a habitat stands"), Habitats.Num(), 1))
	{
		const FThalassaProductionStatus Building = ThalassaRtsQueries::GetProductionStatus(World, Habitats[0]);
		TestTrue(TEXT("under construction"), Building.bUnderConstruction && Building.ConstructionProgress > 0.0f &&
		         Building.ConstructionProgress < 1.0f);
		TestTrue(TEXT("the entity info says so too"), ThalassaSimQueries::GetEntityInfo(World, Habitats[0]).bUnderConstruction);
		Sim->CancelProduction(Habitats[0], -1);
		TestEqual(TEXT("cancelled: gone"), UnitsOf(*Sim, kHabitat).Num(), 0);
	}
	TestTrue(TEXT("paid 100, 75 back (plus what the workers brought meanwhile)"),
	         ThalassaRtsQueries::GetPlayerStatus(World, 1).Crystals >= Before - 100 + 75);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaRtsMapContentTest, "Thalassa.Rts.MapContent", kThalassaTestFlags)
bool FThalassaRtsMapContentTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaRtsTest;
	// A level with resource markers and two starts: the map def carries the fields, the game mode starts both sides.
	FThalassaTestWorld Test(TEXT("ThalassaRtsMapContentTest"));
	(void)Marker(Test, EThalassaMapMarkerKind::HeroStart, FVector(-3000.0, 0.0, 0.0), 0, TEXT("A_Start0"));
	(void)Marker(Test, EThalassaMapMarkerKind::HeroStart, FVector(3000.0, 0.0, 0.0), 1, TEXT("B_Start1"));
	AThalassaMapMarker* Field = Marker(Test, EThalassaMapMarkerKind::Resource, FVector(-3800.0, 0.0, 0.0), -1, TEXT("C_Field"));
	Field->ResourceAmount = 900;
	Field->ResourceHalfExtentCm = FVector2D(50.0, 90.0);
	const FThalassaMapContent Content = CollectThalassaMapContent(*Test.World);
	const thalassa::sim::MapDef Map = ToThalassaMapDef(Content, 60.0f);
	if (!TestEqual(TEXT("one resource field"), static_cast<int32>(Map.resources.size()), 1))
	{
		return false;
	}
	TestEqual(TEXT("its amount"), Map.resources[0].amount, 900u);
	TestEqual(TEXT("its footprint (meters)"), Map.resources[0].half_y, 0.9);
	TestEqual(TEXT("two starts"), static_cast<int32>(Map.hero_starts.size()), 2);

	UThalassaWorldSubsystem* Sim = NewRtsMatch(3);
	(void)Sim->SpawnMapContent(Content);
	const TArray<FThalassaEntityHandle> Bases = AThalassaRtsGameMode::StartSides(*Sim, {FThalassaRtsSide{1, 0}, FThalassaRtsSide{2, 1}}, Content);
	TestTrue(TEXT("both sides started"), Bases.Num() == 2 && Bases[0].IsValid() && Bases[1].IsValid());
	TestEqual(TEXT("24 workers"), UnitsOf(*Sim, kWorker).Num(), 24);
	int32 Fields = 0;
	for (const FThalassaEntityHandle& E : ThalassaSimQueries::GetAllEntities(Sim->GetPresentedSim()))
	{
		if (ThalassaRtsQueries::IsResourceField(Sim->GetPresentedSim(), E))
		{
			++Fields;
			TestEqual(TEXT("the field's amount"), ThalassaRtsQueries::GetResourceAmount(Sim->GetPresentedSim(), E), 900);
			TestTrue(TEXT("its info"), ThalassaSimQueries::GetEntityInfo(Sim->GetPresentedSim(), E).bIsResourceField);
		}
	}
	TestEqual(TEXT("one field in the match"), Fields, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaRtsCommandCardTest, "Thalassa.Rts.CommandCard", kThalassaTestFlags)
bool FThalassaRtsCommandCardTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaRtsTest;
	UThalassaWorldSubsystem* Sim = NewRtsMatch(4);
	const thalassa::sim::SimWorld* World = Sim->GetPresentedSim();
	const FThalassaEntityHandle Headquarters = Sim->SpawnUnitFromDef(kHeadquarters, FVector::ZeroVector, 1, 0);
	const FThalassaEntityHandle Near = Sim->SpawnUnitFromDef(kWorker, FVector(400.0, 0.0, 0.0), 1, 0);
	const FThalassaEntityHandle Far = Sim->SpawnUnitFromDef(kWorker, FVector(-400.0, 0.0, 0.0), 1, 0);
	const FThalassaEntityHandle Enemy = Sim->SpawnUnitFromDef(kWorker, FVector(5000.0, 0.0, 0.0), 2, 1);

	TArray<FThalassaRtsCardEntry> Card = ThalassaRtsCommandCard::Make(World, {Headquarters}, 1);
	TestTrue(TEXT("the headquarters trains workers on Q"), Card.Num() == 1 && Card[0].Key == TEXT("Q") &&
	         Card[0].Action == EThalassaRtsCardAction::Train && Card[0].DefId == kWorker && Card[0].bAffordable && Card[0].bEnabled);
	Card = ThalassaRtsCommandCard::Make(World, {Near, Far}, 1);
	TestTrue(TEXT("workers build three buildings on Q W E"), Card.Num() == 3 && Card[2].Key == TEXT("E") &&
	         Card[0].Action == EThalassaRtsCardAction::Build && Card[0].DefId == kHeadquarters);
	TestFalse(TEXT("50 crystals: the barracks is not affordable"), Card[2].bAffordable);
	TestEqual(TEXT("an enemy's unit has no card for you"), ThalassaRtsCommandCard::Make(World, {Enemy}, 1).Num(), 0);
	TestEqual(TEXT("no selection, no card"), ThalassaRtsCommandCard::Make(World, {}, 1).Num(), 0);

	TestEqual(TEXT("the nearest worker builds"),
	          ThalassaRtsCommandCard::PickBuilder(World, {Far, Near, Headquarters}, kHabitat, FVector(900.0, 0.0, 0.0)), Near);
	TestFalse(TEXT("a headquarters builds nothing"),
	          ThalassaRtsCommandCard::PickBuilder(World, {Headquarters}, kHabitat, FVector::ZeroVector).IsValid());

	// Two barracks: the one with the shorter queue trains; an unfinished one shows a disabled card.
	const FThalassaEntityHandle BarracksA = Sim->SpawnUnitFromDef(kBarracks, FVector(0.0, 1500.0, 0.0), 1, 0);
	const FThalassaEntityHandle BarracksB = Sim->SpawnUnitFromDef(kBarracks, FVector(0.0, -1500.0, 0.0), 1, 0);
	Sim->Train(BarracksA, kTrooper);  // 50 crystals: the only one
	TestEqual(TEXT("the shorter queue trains"), ThalassaRtsCommandCard::PickTrainer(World, {BarracksA, BarracksB}, kTrooper), BarracksB);
	TestFalse(TEXT("nobody trains a worker there"), ThalassaRtsCommandCard::PickTrainer(World, {BarracksA}, kWorker).IsValid());

	// The building grid: the outline's corner on whole meters.
	TestTrue(TEXT("a 5 x 5 m building centers on half meters"),
	         ThalassaRtsQueries::SnapBuildSite(FVector(123.0, 456.0, 70.0), FVector2D(250.0, 250.0)).Equals(FVector(150.0, 450.0, 0.0)));
	TestTrue(TEXT("a 2 x 2 m building on meters"),
	         ThalassaRtsQueries::SnapBuildSite(FVector(123.0, 456.0, 0.0), FVector2D(100.0, 100.0)).Equals(FVector(100.0, 500.0, 0.0)));
	TestFalse(TEXT("refusals have a message"), ThalassaRtsQueries::DescribeResult(EThalassaRtsResult::NotEnoughSupply).IsEmpty());
	TestTrue(TEXT("Ok has none"), ThalassaRtsQueries::DescribeResult(EThalassaRtsResult::Ok).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaRtsHudTest, "Thalassa.Rts.Hud", kThalassaTestFlags)
bool FThalassaRtsHudTest::RunTest(const FString& Parameters)
{
	// The C++ class alone builds its tree and shows a view; card clicks come out as OnCardClicked.
	FThalassaTestWorld Test(TEXT("ThalassaRtsHudTest"));
	UThalassaRtsHudWidget* Hud = CreateWidget<UThalassaRtsHudWidget>(Test.World, UThalassaRtsHudWidget::StaticClass());
	if (!TestNotNull(TEXT("native RTS HUD"), Hud))
	{
		return false;
	}
	FThalassaRtsHudView View;
	View.Player.bValid = true;
	View.Player.Crystals = 350;
	View.Player.SupplyUsed = 14;
	View.Player.SupplyCap = 15;
	View.Player.MaxSupply = 200;
	View.SelectionTitle = FText::FromString(TEXT("worker x12"));
	for (int32 Slot = 0; Slot < 3; ++Slot)
	{
		FThalassaRtsCardEntry& Entry = View.Card.AddDefaulted_GetRef();
		Entry.Slot = Slot;
		Entry.Key = ThalassaRtsCommandCard::SlotKey(Slot);
		Entry.Name = TEXT("habitat");
		Entry.CostCrystals = 100;
		Entry.bEnabled = Entry.bAffordable = true;
	}
	Hud->Refresh(View);
	TestTrue(TEXT("resources and supply"), Hud->GetResourcesText().ToString().Contains(TEXT("350")) &&
	         Hud->GetResourcesText().ToString().Contains(TEXT("14 / 15")));
	TestEqual(TEXT("the selection"), Hud->GetSelectionTitle().ToString(), FString(TEXT("worker x12")));
	TestEqual(TEXT("three card buttons"), Hud->GetVisibleCardButtons(), 3);
	TestTrue(TEXT("a button shows key, name and cost"), Hud->GetCardButtonText(1).ToString().Contains(TEXT("[W]")) &&
	         Hud->GetCardButtonText(1).ToString().Contains(TEXT("100")));

	// A click without a listener (the controller binds OnCardClicked) and past the card changes nothing.
	Hud->ClickCardButton(2);
	Hud->ClickCardButton(ThalassaRtsCommandCard::kSlots);
	TestEqual(TEXT("still three buttons"), Hud->GetVisibleCardButtons(), 3);

	Hud->ShowMessage(FText::FromString(TEXT("Not enough crystals.")));
	TestEqual(TEXT("a refusal shows"), Hud->GetMessageText().ToString(), FString(TEXT("Not enough crystals.")));
	View.Card.Reset();
	View.Banner = FText::FromString(TEXT("VICTORY"));
	Hud->Refresh(View);
	TestEqual(TEXT("no card"), Hud->GetVisibleCardButtons(), 0);
	TestEqual(TEXT("the banner"), Hud->GetBannerText().ToString(), FString(TEXT("VICTORY")));
	TestFalse(TEXT("headless: the cursor is over nothing"), Hud->IsCursorOverHud());
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
