#pragma once

#include "CoreMinimal.h"

#include "ThalassaSandboxGameMode.h"
#include "ThalassaSandboxScenario.h"

#include "ThalassaDotaMapGameMode.generated.h"

struct FThalassaMapContent;

// AThalassaDotaMapGameMode: the sandbox on the Dota 2 style gameplay map /Game/Thalassa/Maps/Lvl_ThalassaDota
// (docs/dota_map.md). The nav map is baked from the level and every scenario starts by spawning the level's map
// content (trees, towers, ancients, shops; Core/ThalassaMapContent.h). Same keys, recording (F5 saves
// Saved/Replays/dotamap.thr), time control and command line as AThalassaSandboxGameMode, but as in a real match you
// command only your own units (bControlAnyUnit off): enemy heroes, lane creeps and neutrals can only be inspected.
UCLASS()
class THALASSASANDBOX_API AThalassaDotaMapGameMode : public AThalassaSandboxGameMode
{
	GENERATED_BODY()

public:
	AThalassaDotaMapGameMode();
};

// The base of the Dota map's scenarios: spawns the level's map content (trees of TreeRadiusCm, buildings, protections,
// shops) at the start of every match, then the scenario's own setup.
UCLASS(Abstract)
class THALASSASANDBOX_API UThalassaDotaMapScenario : public UThalassaSandboxScenario
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Thalassa|Scenario")
	float TreeRadiusCm = 60.0f;

protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
	// After the map content: the scenario's units and orders. HeroStart: the hero starts of teams 0 and 1.
	virtual void SetupMatch(UThalassaWorldSubsystem* Sim, const FThalassaMapContent& Content) {}
};

// A Dota match on the map: your hero (the Assassin, level 6, a Quelling Blade from the fountain shop) at team 0's
// fountain, an enemy Wizard at team 1's, and the level's lanes, whose creep waves (3 melee + 1 ranged per lane and team,
// every 30 s, Dota's timing) the simulation sends along them. Towers shoot, protect each other by tier, and the fall of an
// ancient ends the match (the waves stop; the HUD names the winner).
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_DotaMatch : public UThalassaDotaMapScenario
{
	GENERATED_BODY()

public:
	UThalassaScenario_DotaMatch();

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Thalassa|Scenario")
	int32 HeroLevel = 6;

protected:
	virtual void SetupMatch(UThalassaWorldSubsystem* Sim, const FThalassaMapContent& Content) override;
	virtual FString GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const override;
};

// The map with its buildings and trees and nothing else: build your own test with the spawn keys.
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_DotaEmpty : public UThalassaDotaMapScenario
{
	GENERATED_BODY()

public:
	UThalassaScenario_DotaEmpty();
};
