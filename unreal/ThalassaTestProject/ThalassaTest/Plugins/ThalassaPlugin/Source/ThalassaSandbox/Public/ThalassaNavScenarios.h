#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaEntityHandle.h"
#include "ThalassaSandboxScenario.h"

#include "ThalassaNavScenarios.generated.h"

// Pathfinding scenarios of the nav grid level /Game/Thalassa/Maps/Lvl_ThalassaNavGrid (AThalassaNavGridGameMode).
// They are written for that level's walls, which Scripts/create_thalassa_levels.py builds (NAV_WALLS); keep the two
// in step. Unreal units; units start near Y = 0 and walk towards Y = 4000 (the sandbox arena's two team sides):
//
//   west   X = -3500  Detour       U-shaped cup open towards the start: X -4550..-2450, Y 1200..2500
//   centre X = 0      Choke        wall across Y 1950..2050 from X -1800 to 1800, 300 cm gap at X -150..150
//   east   X = 3500   Unreachable  closed box X 3100..3900, Y 1600..2400 (walls 100 cm thick)
//
// Without a nav map (the plain sandbox, or a failed bake) the same scenarios run, but units walk straight through
// the walls: that is how a missing map shows up.

// Base: every unit gets its own goal; progress = how many stand at their goal.
UCLASS(Abstract)
class THALASSASANDBOX_API UThalassaNavScenario : public UThalassaSandboxScenario
{
	GENERATED_BODY()

public:
	// A unit counts as arrived this close to its goal (Unreal units).
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Thalassa|Scenario")
	float ArrivedRadius = 100.0f;

protected:
	virtual FString GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const override;

	// Spawns a melee creep of the local player at Start and orders it to Goal.
	FThalassaEntityHandle SendUnit(UThalassaWorldSubsystem* Sim, const FVector& Start, const FVector& Goal);
	// Distance of unit Index from its goal; negative if it is gone.
	float DistanceToGoal(const UThalassaWorldSubsystem* Sim, int32 Index) const;

	TArray<FThalassaEntityHandle> Units;
	TArray<FVector> Goals;
};

// Three creeps walk into a U-shaped cup that opens towards them; their routes go around it.
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_NavDetour : public UThalassaNavScenario
{
	GENERATED_BODY()
public:
	UThalassaScenario_NavDetour();
protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
};

// Two groups of six cross a 300 cm gap in opposite directions: crowd separation, jams and stall detection.
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_NavChoke : public UThalassaNavScenario
{
	GENERATED_BODY()
public:
	UThalassaScenario_NavChoke();
protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
};

// One creep is ordered into a closed box (partial route: it stops at the closest reachable point), another to the
// far side of the box (a normal detour).
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_NavUnreachable : public UThalassaNavScenario
{
	GENERATED_BODY()
public:
	UThalassaScenario_NavUnreachable();
protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
	virtual FString GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const override;
};
