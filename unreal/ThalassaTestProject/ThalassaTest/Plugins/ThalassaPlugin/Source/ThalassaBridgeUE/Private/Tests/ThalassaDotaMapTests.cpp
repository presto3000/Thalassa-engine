// Unreal automation tests of the Dota map's runtime (docs/dota_map.md): map content read from level actors and spawned
// into a local match (trees, buildings with tower protection, shops, hero starts, lanes, neutral camps), the map file
// exported for the dedicated server, the tree sync hiding the level instance of a cut tree, aiming at trees, and the
// match result. Run headless:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa.Map; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

#include "Core/ThalassaMapContent.h"
#include "Core/ThalassaMapFile.h"
#include "Core/ThalassaSimQueries.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Presentation/ThalassaTreeSync.h"
#include "ThalassaTestFlags.h"
#include "ThalassaTestWorld.h"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"

namespace ThalassaDotaMapTest
{
	constexpr int32 kTowerTier1 = 120;
	constexpr int32 kTowerTier2 = 121;
	constexpr int32 kAncient = 124;
	constexpr int32 kAssassin = 107;
	constexpr int32 kQuellingBlade = 312;
	constexpr int32 kCampWasps = 401;  // three wasps (docs/neutral_creeps.md)
	const FVector kCampLocation(-1500.0, 1500.0, 0.0);

	// The level of every test: a 60 m floor, a tree actor with three instances (static, like the generated map's), two
	// towers (the tier 2 protected by the tier 1) and an ancient for team 1, a hero start, a base shop and a lane for
	// team 0, a wasp camp.
	struct FMapLevel
	{
		explicit FMapLevel(FThalassaTestWorld& Test)
		{
			(void)Test.SpawnBox(FVector(0.0, 0.0, -50.0), FVector(3000.0, 3000.0, 50.0), TEXT("ThalassaNavBounds"));
			AActor* TreeActor = Test.World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity);
			Trees = NewObject<UInstancedStaticMeshComponent>(TreeActor, TEXT("Trees"));
			Trees->SetMobility(EComponentMobility::Static);
			TreeActor->SetRootComponent(Trees);
			Trees->RegisterComponent();
			for (const FVector& Location : TreeLocations)
			{
				Trees->AddInstance(FTransform(Location), /*bWorldSpace=*/true);
			}
			TreeActor->Tags.Add(TEXT("ThalassaTree"));

			T1 = Marker(Test, EThalassaMapMarkerKind::Unit, FVector(1500.0, 0.0, 0.0), 1, kTowerTier1, TEXT("C_T1"));
			T2 = Marker(Test, EThalassaMapMarkerKind::Unit, FVector(2200.0, 0.0, 0.0), 1, kTowerTier2, TEXT("B_T2"));
			T2->ProtectedBy.Add(T1);
			(void)Marker(Test, EThalassaMapMarkerKind::Unit, FVector(2500.0, 2000.0, 0.0), 1, kAncient, TEXT("A_Ancient"));
			(void)Marker(Test, EThalassaMapMarkerKind::HeroStart, FVector(-2000.0, -2000.0, 0.0), 0, 0, TEXT("D_Start"));
			AThalassaMapMarker* Shop = Marker(Test, EThalassaMapMarkerKind::Shop, FVector(-2000.0, -2000.0, 0.0), 0, 0, TEXT("E_Shop"));
			Shop->ShopKinds = 1;
			Camp = Marker(Test, EThalassaMapMarkerKind::Camp, kCampLocation, 0, 0, TEXT("F_Camp"));
			Camp->CampDefId = kCampWasps;
			AThalassaMapMarker* Rune = Marker(Test, EThalassaMapMarkerKind::RuneSpot, FVector(-1000.0, 1500.0, 0.0), 0, 0, TEXT("G_Rune"));
			Rune->RuneSpotKind = 2;
			Lane = Test.World->SpawnActor<AThalassaLanePath>(AThalassaLanePath::StaticClass(), FTransform(FVector(100.0, 0.0, 0.0)));
			Lane->Team = 0;
			Lane->Lane = TEXT("mid");
			Lane->Points = {FVector(-2000.0, 0.0, 0.0), FVector(2000.0, 0.0, 30.0)};
		}

		static AThalassaMapMarker* Marker(FThalassaTestWorld& Test, EThalassaMapMarkerKind Kind, const FVector& Location,
		                                  int32 Team, int32 UnitDef, const TCHAR* Name)
		{
			FActorSpawnParameters Params;
			Params.Name = Name;
			AThalassaMapMarker* Marker =
				Test.World->SpawnActor<AThalassaMapMarker>(AThalassaMapMarker::StaticClass(), FTransform(Location), Params);
			Marker->Kind = Kind;
			Marker->Team = Team;
			Marker->UnitDefId = UnitDef;
			return Marker;
		}

		const TArray<FVector> TreeLocations = {FVector(-300.0, 500.0, 0.0), FVector(300.0, 500.0, 0.0), FVector(900.0, 500.0, 0.0)};
		UInstancedStaticMeshComponent* Trees = nullptr;
		AThalassaMapMarker* T1 = nullptr;
		AThalassaMapMarker* T2 = nullptr;
		AThalassaMapMarker* Camp = nullptr;
		AThalassaLanePath* Lane = nullptr;
	};

	// A local match on the level's baked nav map with its content spawned.
	UThalassaWorldSubsystem* StartMapMatch(FAutomationTestBase& Test, FThalassaTestWorld& World,
	                                       TMap<const AThalassaMapMarker*, FThalassaEntityHandle>& OutUnits)
	{
		UThalassaWorldSubsystem* Sim = World.World->GetSubsystem<UThalassaWorldSubsystem>();
		if (!Test.TestNotNull(TEXT("world subsystem"), Sim) ||
		    !Test.TestTrue(TEXT("nav map baked"), Sim->BakeNavMapFromLevel(FThalassaNavBakeSettings())))
		{
			return nullptr;
		}
		Sim->StartMatch(3);
		(void)Sim->SpawnMapContent(CollectThalassaMapContent(*World.World), 60.0f, &OutUnits);
		return Sim;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMapContentTest, "Thalassa.Map.ContentFromLevel", kThalassaTestFlags)
bool FThalassaMapContentTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaDotaMapTest;
	FThalassaTestWorld Test(TEXT("ThalassaMapContentTest"));
	const FMapLevel Level(Test);

	const FThalassaMapContent Content = CollectThalassaMapContent(*Test.World);
	TestEqual(TEXT("three trees"), Content.Trees.Num(), 3);
	TestEqual(TEXT("seven markers"), Content.Markers.Num(), 7);
	TestEqual(TEXT("one lane"), Content.Lanes.Num(), 1);
	TestTrue(TEXT("markers sorted by name"), Content.Markers[0]->GetName() == TEXT("A_Ancient") &&
	                                         Content.Markers[2]->GetName() == TEXT("C_T1"));
	TestTrue(TEXT("trees sorted by position, on the ground"), Content.Trees[0].X < Content.Trees[1].X && Content.Trees[2].Z == 0.0);
	bool bFound = false;
	TestEqual(TEXT("hero start of team 0"), Content.GetHeroStart(0, bFound), FVector(-2000.0, -2000.0, 0.0));
	TestTrue(TEXT("found"), bFound);
	(void)Content.GetHeroStart(1, bFound);
	TestFalse(TEXT("team 1 has none"), bFound);
	const AThalassaLanePath* Lane = Content.FindLane(0, TEXT("mid"));
	TestTrue(TEXT("lane points in world space on the ground"),
	         Lane && Lane->GetWorldPoints().Num() == 2 && Lane->GetWorldPoints()[1] == FVector(2100.0, 0.0, 0.0));

	TMap<const AThalassaMapMarker*, FThalassaEntityHandle> Units;
	UThalassaWorldSubsystem* Sim = StartMapMatch(*this, Test, Units);
	if (!Sim)
	{
		return false;
	}
	const thalassa::sim::SimWorld* World = Sim->GetPresentedSim();
	TArray<FThalassaTreeState> Trees;
	ThalassaSimQueries::GetTrees(World, Trees);
	TestEqual(TEXT("three simulation trees, standing"), Trees.Num(), 3);
	TestTrue(TEXT("standing"), Trees.Num() == 3 && Trees[0].bStanding && Trees[2].bStanding);
	TestEqual(TEXT("three units (towers, ancient)"), Units.Num(), 3);
	const auto RunesOnMap = [Sim]
	{
		return Sim->GetAllEntities().FilterByPredicate([Sim](const FThalassaEntityHandle& E) { return Sim->GetEntityInfo(E).bIsRune; }).Num();
	};
	TestEqual(TEXT("no rune before the first tick"), RunesOnMap(), 0);
	Sim->StepTicks(1);
	TestEqual(TEXT("the bounty rune at 0:00"), RunesOnMap(), 1);
	const FThalassaEntityHandle* T1 = Units.Find(Level.T1);
	const FThalassaEntityHandle* T2 = Units.Find(Level.T2);
	if (!TestTrue(TEXT("both towers spawned"), T1 && T2))
	{
		return false;
	}
	TestFalse(TEXT("tier 1 vulnerable"), ThalassaSimQueries::IsInvulnerable(World, *T1));
	TestTrue(TEXT("tier 2 protected by tier 1"), ThalassaSimQueries::IsInvulnerable(World, *T2));
	TestTrue(TEXT("entity info says so"), Sim->GetEntityInfo(*T2).bInvulnerable);
	TestEqual(TEXT("a tower is a building"), Sim->GetEntityInfo(*T1).Kind, EThalassaUnitKind::Building);
	TestFalse(TEXT("trees are not presenter entities"), Sim->GetAllEntities().ContainsByPredicate(
		[&Trees](const FThalassaEntityHandle& E) { return Trees.ContainsByPredicate([&E](const FThalassaTreeState& T) { return T.Entity == E; }); }));
	int32 Winner = 0;
	int32 Loser = 0;
	TestFalse(TEXT("no match result yet"), ThalassaSimQueries::GetMatchResult(World, Winner, Loser));
	return true;
}

// A lane path becomes a simulation lane (Command::AddLanePoint): the simulation sends its first wave on the first tick
// (Dota's 0:00), four creeps of the lane's team that walk its waypoints, and the next one 30 s later.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMapLaneTest, "Thalassa.Map.LaneWaves", kThalassaTestFlags)
bool FThalassaMapLaneTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaDotaMapTest;
	FThalassaTestWorld Test(TEXT("ThalassaMapLaneTest"));
	const FMapLevel Level(Test);
	TMap<const AThalassaMapMarker*, FThalassaEntityHandle> Units;
	UThalassaWorldSubsystem* Sim = StartMapMatch(*this, Test, Units);
	if (!Sim)
	{
		return false;
	}
	int32 Lanes = 0;
	int32 Waves = 0;
	ThalassaSimQueries::GetLaneWaves(Sim->GetPresentedSim(), Lanes, Waves);
	TestEqual(TEXT("the level's lane is a simulation lane"), Lanes, 1);
	TestEqual(TEXT("no wave before the first tick"), Waves, 0);
	const auto CreepsOfTeam0 = [Sim]()
	{
		TArray<FThalassaUnitMarker> Markers;
		ThalassaSimQueries::GetUnitMarkers(Sim->GetPresentedSim(), ThalassaSimQueries::kVisionAll, Markers);
		return Markers.FilterByPredicate([](const FThalassaUnitMarker& M) { return M.Kind == EThalassaUnitKind::LaneCreep && M.Team == 0; }).Num();
	};
	Sim->StepTicks(1);
	ThalassaSimQueries::GetLaneWaves(Sim->GetPresentedSim(), Lanes, Waves);
	TestEqual(TEXT("the first wave at 0:00"), Waves, 1);
	TestEqual(TEXT("three melee creeps and a ranged one"), CreepsOfTeam0(), 4);
	Sim->StepTicks(30 * UThalassaWorldSubsystem::kTicksPerSecond);
	ThalassaSimQueries::GetLaneWaves(Sim->GetPresentedSim(), Lanes, Waves);
	TestEqual(TEXT("the second wave 30 s later"), Waves, 2);
	TestTrue(TEXT("its creeps too"), CreepsOfTeam0() >= 4);  // (the first wave may have died to the tower meanwhile)
	return true;
}

// The level as a library map and a map file (docs/map_file.md): ToThalassaMapDef keeps what every marker means, the
// exported file loads back with the same map and nav hashes, and a server's tick-0 setup from it makes the same match as
// spawning the level's content locally.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMapFileTest, "Thalassa.Map.ExportFile", kThalassaTestFlags)
bool FThalassaMapFileTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaDotaMapTest;
	FThalassaTestWorld Test(TEXT("ThalassaMapFileTest"));
	const FMapLevel Level(Test);
	const FThalassaMapContent Content = CollectThalassaMapContent(*Test.World);
	TArray<const AThalassaMapMarker*> UnitMarkers;
	const thalassa::sim::MapDef Map = ToThalassaMapDef(Content, 60.0f, &UnitMarkers);
	TestEqual(TEXT("three trees of 0.6 m"), static_cast<int32>(Map.trees.size()), 3);
	TestTrue(TEXT("tree radius"), FMath::IsNearlyEqual(Map.tree_radius, 0.6));
	TestEqual(TEXT("three units"), static_cast<int32>(Map.units.size()), 3);
	const int32 T1 = UnitMarkers.IndexOfByKey(Level.T1);
	const int32 T2 = UnitMarkers.IndexOfByKey(Level.T2);
	TestTrue(TEXT("tier 2 protected by tier 1"), T1 != INDEX_NONE && T2 != INDEX_NONE &&
	         Map.units[static_cast<size_t>(T2)].protected_by == std::vector<std::uint32_t>{static_cast<std::uint32_t>(T1)});
	TestEqual(TEXT("a shop"), static_cast<int32>(Map.shops.size()), 1);
	TestTrue(TEXT("a wasp camp of 3 m"), Map.camps.size() == 1 && Map.camps[0].camp_def == static_cast<std::uint32_t>(kCampWasps) && FMath::IsNearlyEqual(Map.camps[0].radius, 3.0));
	TestTrue(TEXT("the lane with both points"), Map.lanes.size() == 1 && Map.lanes[0].points.size() == 2 && Map.lanes[0].wave_def == 501);
	TestTrue(TEXT("a bounty rune spot"), Map.rune_spots.size() == 1 && Map.rune_spots[0].kind == thalassa::sim::kRuneSpotBounty);
	TestTrue(TEXT("team 0's hero start"), thalassa::sim::hero_start(Map, 0) != nullptr);
	std::string Error;
	TestTrue(TEXT("valid for the built-in GameData"), thalassa::sim::validate_map(Map, *thalassa::sim::GameData::builtin(), &Error));

	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Sim))
	{
		return false;
	}
	const FString Path = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"), TEXT("ThalassaMapFileTest.tmap"));
	if (!TestTrue(TEXT("exported"), Sim->ExportMapFile(Path, FThalassaNavBakeSettings(), 60.0f)))
	{
		return false;
	}
	const std::optional<thalassa::sim::MapFile> File = LoadThalassaMapFile(Path);
	(void)IFileManager::Get().Delete(*Path);
	if (!TestTrue(TEXT("the file loads"), File.has_value() && File->nav_map != nullptr))
	{
		return false;
	}
	TestEqual(TEXT("same map hash"), thalassa::sim::map_hash(File->content), thalassa::sim::map_hash(Map));
	const std::shared_ptr<const thalassa::sim::nav::NavMap> Nav = Sim->BakeLevelNavMap(FThalassaNavBakeSettings());
	TestTrue(TEXT("same nav hash as a match on the level bakes"), Nav && Nav->hash() == File->nav_map->hash());

	// Local: the level's content spawned into a match on the level's nav map. Server: the file's setup commands on tick 0.
	Sim->SetNavMap(Nav);
	Sim->StartMatch(3);
	(void)Sim->SpawnMapContent(Content, 60.0f);
	Sim->StepTicks(1);
	thalassa::sim::SimWorld Server(3);
	Server.set_nav_map(File->nav_map);
	Server.tick(thalassa::core::SimTick{0}, thalassa::sim::map_setup_commands(File->content, nullptr, File->nav_map));
	const thalassa::sim::SimWorld* Local = Sim->GetPresentedSim();
	TestTrue(TEXT("the server's match equals the local one"),
	         Local && thalassa::sim::world_checksum(*Local) == thalassa::sim::world_checksum(Server));
	return true;
}

// A camp marker becomes a simulation camp on Dota's schedule: nothing before 1:00, then its creeps around the marker on
// the neutral team; once they have left the area (a pull), the next minute brings a new set.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMapCampTest, "Thalassa.Map.NeutralCamps", kThalassaTestFlags)
bool FThalassaMapCampTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaDotaMapTest;
	FThalassaTestWorld Test(TEXT("ThalassaMapCampTest"));
	const FMapLevel Level(Test);
	TMap<const AThalassaMapMarker*, FThalassaEntityHandle> Units;
	UThalassaWorldSubsystem* Sim = StartMapMatch(*this, Test, Units);
	if (!Sim)
	{
		return false;
	}
	const auto NeutralsAtCamp = [Sim]
	{
		TArray<FThalassaEntityHandle> Found;
		for (const FThalassaEntityHandle& Unit : Sim->GetEntitiesInRadius(kCampLocation, 800.0f))
		{
			if (Sim->IsEntityAlive(Unit) && Sim->GetEntityInfo(Unit).Kind == EThalassaUnitKind::NeutralCreep)
			{
				Found.Add(Unit);
			}
		}
		return Found;
	};
	Sim->StepTicks(60 * 60);  // the first minute
	TestEqual(TEXT("no creeps before 1:00"), NeutralsAtCamp().Num(), 0);
	Sim->StepTicks(1);
	const TArray<FThalassaEntityHandle> Wasps = NeutralsAtCamp();
	TestEqual(TEXT("three wasps at 1:00"), Wasps.Num(), 3);
	for (const FThalassaEntityHandle& Wasp : Wasps)
	{
		int32 Owner = 0;
		int32 Team = 0;
		TestTrue(TEXT("ownership"), ThalassaSimQueries::GetOwnership(Sim->GetPresentedSim(), Wasp, Owner, Team));
		TestEqual(TEXT("on the neutral team"), Team, thalassa::sim::components::kNeutralTeam);
		Sim->MoveUnitTo(Wasp, kCampLocation + FVector(0.0, 1500.0, 0.0), 0.0f);  // walked out of the area (a pull)
	}
	Sim->StepTicks(60 * 60);
	TestEqual(TEXT("a new set at 2:00 in the emptied area"), NeutralsAtCamp().Num(), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaTreeSyncTest, "Thalassa.Map.TreeSyncHidesCutTrees", kThalassaTestFlags)
bool FThalassaTreeSyncTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaDotaMapTest;
	FThalassaTestWorld Test(TEXT("ThalassaTreeSyncTest"));
	const FMapLevel Level(Test);
	TMap<const AThalassaMapMarker*, FThalassaEntityHandle> Units;
	UThalassaWorldSubsystem* Sim = StartMapMatch(*this, Test, Units);
	if (!Sim)
	{
		return false;
	}
	FThalassaTreeSync Sync;
	Sim->StepTicks(1);
	Sync.Update(*Test.World, Sim->GetPresentedSim());
	TestEqual(TEXT("three instances found"), Sync.GetInstanceCount(), 3);
	TestEqual(TEXT("all three matched"), Sync.GetMatchedCount(), 3);
	TestEqual(TEXT("none hidden"), Sync.GetHiddenCount(), 0);

	// Aiming: the cursor 1 m from the middle tree's trunk picks it; 3 m away nothing.
	const thalassa::sim::SimWorld* World = Sim->GetPresentedSim();
	const FThalassaEntityHandle Middle = ThalassaSimQueries::FindStandingTree(World, FVector(300.0, 600.0, 0.0), 150.0f);
	TArray<FThalassaTreeState> Trees;
	ThalassaSimQueries::GetTrees(World, Trees);
	const FThalassaTreeState* MiddleTree = Trees.FindByPredicate([](const FThalassaTreeState& T) { return FMath::IsNearlyEqual(T.Location.X, 300.0, 1.0); });
	TestTrue(TEXT("the tree near the cursor is picked"), MiddleTree && Middle == MiddleTree->Entity);
	TestFalse(TEXT("no tree 3 m away"), ThalassaSimQueries::FindStandingTree(World, FVector(300.0, 900.0, 0.0), 150.0f).IsValid());

	// A hero with a Quelling Blade cuts it.
	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(kAssassin, FVector(300.0, 250.0, 0.0), 1, 0);
	(void)Sim->SpawnShop(FVector(300.0, 250.0, 0.0), 1, 700.0f, 0);
	Sim->BuyItem(Hero, kQuellingBlade);
	Sim->StepTicks(1);
	Sim->UseItem(Hero, 0, Middle, FVector::ZeroVector);
	Sim->StepTicks(2);
	TestFalse(TEXT("the tree is cut in the simulation"), ThalassaSimQueries::FindStandingTree(World, FVector(300.0, 600.0, 0.0), 150.0f).IsValid());
	Sync.Update(*Test.World, Sim->GetPresentedSim());
	TestEqual(TEXT("its instance is hidden"), Sync.GetHiddenCount(), 1);
	int32 Hidden = INDEX_NONE;
	for (int32 I = 0; I < Level.Trees->GetInstanceCount(); ++I)
	{
		FTransform T;
		if (Level.Trees->GetInstanceTransform(I, T, true) && T.GetScale3D().IsNearlyZero())
		{
			Hidden = I;
		}
	}
	FTransform Kept;
	TestTrue(TEXT("the middle instance has zero scale"), Hidden != INDEX_NONE &&
	         Level.Trees->GetInstanceTransform(Hidden, Kept, true) && FMath::IsNearlyEqual(Kept.GetLocation().X, 300.0, 1.0));
	Sync.Reset();
	TestEqual(TEXT("reset shows every instance again"), Sync.GetHiddenCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMatchResultTest, "Thalassa.Map.AncientEndsTheMatch", kThalassaTestFlags)
bool FThalassaMatchResultTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaDotaMapTest;
	FThalassaTestWorld Test(TEXT("ThalassaMatchResultTest"));
	const FMapLevel Level(Test);
	TMap<const AThalassaMapMarker*, FThalassaEntityHandle> Units;
	UThalassaWorldSubsystem* Sim = StartMapMatch(*this, Test, Units);
	if (!Sim)
	{
		return false;
	}
	// Team 0's ancient far away; four level-30 heroes with god mode beat team 1's down.
	const FThalassaEntityHandle Ours = Sim->SpawnUnitFromDef(kAncient, FVector(-2500.0, 2000.0, 0.0), 0, 0);
	TestTrue(TEXT("our ancient"), Ours.IsValid());
	for (int32 I = 0; I < 4; ++I)
	{
		const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(kAssassin, FVector(2100.0 + I * 100.0, 1600.0, 0.0), 1 + I, 0);
		Sim->GrantLevels(Hero, 29);
		Sim->SetCheats(Hero, true, false);
	}
	int32 Winner = -1;
	int32 Loser = -1;
	for (int32 Second = 0; Second < 120 && !ThalassaSimQueries::GetMatchResult(Sim->GetPresentedSim(), Winner, Loser); ++Second)
	{
		Sim->StepTicks(60);
	}
	TestTrue(TEXT("the match is decided"), ThalassaSimQueries::GetMatchResult(Sim->GetPresentedSim(), Winner, Loser));
	TestEqual(TEXT("team 0 wins"), Winner, 0);
	TestEqual(TEXT("team 1 lost"), Loser, 1);
	const TArray<FThalassaSimEvent> Events = Sim->DrainSimEvents();
	TestTrue(TEXT("a MatchEnded event"), Events.ContainsByPredicate([](const FThalassaSimEvent& E) {
		return E.Type == EThalassaSimEventType::MatchEnded && FMath::IsNearlyEqual(E.Value, 0.0f) && FMath::IsNearlyEqual(E.Value2, 1.0f);
	}));
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
