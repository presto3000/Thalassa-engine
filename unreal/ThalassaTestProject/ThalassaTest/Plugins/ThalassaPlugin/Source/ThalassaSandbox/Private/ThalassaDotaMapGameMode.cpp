#include "ThalassaDotaMapGameMode.h"

#include "Engine/World.h"

#include "Core/ThalassaLog.h"
#include "Core/ThalassaMapContent.h"
#include "Core/ThalassaSimQueries.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "ThalassaSandboxIds.h"

using namespace ThalassaSandboxIds;

AThalassaDotaMapGameMode::AThalassaDotaMapGameMode()
{
	Scenarios = {
		UThalassaScenario_DotaMatch::StaticClass(),
		UThalassaScenario_DotaEmpty::StaticClass(),
	};
	StartScenarioIndex = 0;
	ReplayName = TEXT("dotamap");
	bBakeNavMapFromLevel = true;
	bControlAnyUnit = false;  // a real match: your own units only, enemies and neutrals are inspected
}

void UThalassaDotaMapScenario::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	const UWorld* World = Sim ? Sim->GetWorld() : nullptr;
	if (!World)
	{
		return;
	}
	const FThalassaMapContent Content = CollectThalassaMapContent(*World);
	if (Content.IsEmpty())
	{
		UE_LOG(LogThalassa, Warning, TEXT("Dota map: the level has no map content (run Scripts/create_thalassa_dota_map.py)"));
	}
	(void)Sim->SpawnMapContent(Content, TreeRadiusCm);
	bool bFound = false;
	CameraFocus = Content.GetHeroStart(0, bFound);
	SetupMatch(Sim, Content);
}

UThalassaScenario_DotaEmpty::UThalassaScenario_DotaEmpty()
{
	DisplayName = TEXT("Dota map (empty)");
	Description = TEXT("the map's trees and buildings only: spawn units with the number keys");
	Seed = 7;
}

UThalassaScenario_DotaMatch::UThalassaScenario_DotaMatch()
{
	DisplayName = TEXT("Dota match");
	Description = TEXT("your Assassin vs creep waves on three lanes: push the towers tier by tier, destroy the ancient");
	Seed = 2026;
}

void UThalassaScenario_DotaMatch::SetupMatch(UThalassaWorldSubsystem* Sim, const FThalassaMapContent& Content)
{
	bool bFound = false;
	const FVector Mine = Content.GetHeroStart(0, bFound);
	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(kAssassin, Mine, kPlayer, 0);
	Sim->GrantLevels(Hero, FMath::Max(HeroLevel - 1, 0));
	Sim->BuyItem(Hero, kQuellingBlade);  // at the fountain's shop, from the starting gold
	const FVector Theirs = Content.GetHeroStart(1, bFound);
	(void)Sim->SpawnUnitFromDef(kWizard, Theirs, kEnemy, 1);
	int32 Lanes = 0;
	int32 Waves = 0;
	ThalassaSimQueries::GetLaneWaves(Sim->GetPresentedSim(), Lanes, Waves);
	UE_LOG(LogThalassa, Log, TEXT("Dota match: %d lanes, hero at (%.0f, %.0f)"), Lanes, Mine.X, Mine.Y);
}

FString UThalassaScenario_DotaMatch::GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const
{
	const thalassa::sim::SimWorld* World = Sim ? Sim->GetPresentedSim() : nullptr;
	int32 Lanes = 0;
	int32 Waves = 0;
	ThalassaSimQueries::GetLaneWaves(World, Lanes, Waves);
	TArray<FThalassaUnitMarker> Units;
	ThalassaSimQueries::GetUnitMarkers(World, ThalassaSimQueries::kVisionAll, Units);
	int32 Buildings[2] = {0, 0};
	int32 Creeps0 = 0;
	int32 Creeps1 = 0;
	for (const FThalassaUnitMarker& Unit : Units)
	{
		if (Unit.Team < 0 || Unit.Team > 1)
		{
			continue;
		}
		if (Unit.Kind == EThalassaUnitKind::Building)
		{
			++Buildings[Unit.Team];
		}
		else if (Unit.Kind == EThalassaUnitKind::LaneCreep)
		{
			++(Unit.Team == 0 ? Creeps0 : Creeps1);
		}
	}
	int32 Winner = -1;
	int32 Loser = -1;
	const FString Result = ThalassaSimQueries::GetMatchResult(World, Winner, Loser)
		? FString::Printf(TEXT("  MATCH OVER: team %d wins"), Winner)
		: FString();
	return FString::Printf(TEXT("wave %d  buildings %d / %d  creeps %d / %d%s"), Waves, Buildings[0], Buildings[1], Creeps0,
	                       Creeps1, *Result);
}
