#include "ThalassaNavScenarios.h"

#include "Local/ThalassaWorldSubsystem.h"
#include "ThalassaSandboxIds.h"

// --- base ---------------------------------------------------------------------------------------------------

FThalassaEntityHandle UThalassaNavScenario::SendUnit(UThalassaWorldSubsystem* Sim, const FVector& Start, const FVector& Goal)
{
	const FThalassaEntityHandle Unit =
		Sim->SpawnUnitFromDef(ThalassaSandboxIds::kMeleeCreep, Start, ThalassaSandboxIds::kPlayer, 0);
	Sim->MoveUnitTo(Unit, Goal, ThalassaSandboxIds::kSpeed);
	Units.Add(Unit);
	Goals.Add(Goal);
	return Unit;
}

float UThalassaNavScenario::DistanceToGoal(const UThalassaWorldSubsystem* Sim, int32 Index) const
{
	if (!Units.IsValidIndex(Index) || !Sim->IsEntityAlive(Units[Index]))
	{
		return -1.0f;
	}
	const FVector Position = Sim->GetEntityTransform(Units[Index]).GetLocation();
	return static_cast<float>(FVector::Dist2D(Position, Goals[Index]));
}

FString UThalassaNavScenario::GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const
{
	int32 Arrived = 0;
	for (int32 I = 0; I < Units.Num(); ++I)
	{
		const float Distance = DistanceToGoal(Sim, I);
		Arrived += Distance >= 0.0f && Distance <= ArrivedRadius ? 1 : 0;
	}
	return FString::Printf(TEXT("at the goal: %d/%d"), Arrived, Units.Num());
}

// --- Detour -------------------------------------------------------------------------------------------------

UThalassaScenario_NavDetour::UThalassaScenario_NavDetour()
{
	DisplayName = TEXT("Detour");
	Description = TEXT("3 creeps walk at a U-shaped cup open towards them: their routes go around it (F9: paths)");
	Seed = 31;
	CameraFocus = FVector(-3500.0f, 2000.0f, 0.0f);
}

void UThalassaScenario_NavDetour::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	for (int32 I = -1; I <= 1; ++I)
	{
		const float X = -3500.0f + static_cast<float>(I) * 200.0f;
		(void)SendUnit(Sim, FVector(X, 0.0f, 0.0f), FVector(X, 4000.0f, 0.0f));
	}
}

// --- Choke --------------------------------------------------------------------------------------------------

UThalassaScenario_NavChoke::UThalassaScenario_NavChoke()
{
	DisplayName = TEXT("Choke");
	Description = TEXT("6 creeps each way through a 3 m gap: separation, jams, stalled orders (F9: radii, stalled)");
	Seed = 32;
	CameraFocus = FVector(0.0f, 2000.0f, 0.0f);
}

void UThalassaScenario_NavChoke::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	for (int32 I = 0; I < 6; ++I)
	{
		const float X = -500.0f + static_cast<float>(I) * 200.0f;
		(void)SendUnit(Sim, FVector(X, 0.0f, 0.0f), FVector(X, 4000.0f, 0.0f));
		(void)SendUnit(Sim, FVector(X, 4000.0f, 0.0f), FVector(X, 0.0f, 0.0f));
	}
}

// --- Unreachable --------------------------------------------------------------------------------------------

UThalassaScenario_NavUnreachable::UThalassaScenario_NavUnreachable()
{
	DisplayName = TEXT("Unreachable");
	Description = TEXT("creep 1 is sent into a closed box (partial route, red marker), creep 2 behind it (F9: partial)");
	Seed = 33;
	CameraFocus = FVector(3500.0f, 2000.0f, 0.0f);
}

void UThalassaScenario_NavUnreachable::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	(void)SendUnit(Sim, FVector(3400.0f, 0.0f, 0.0f), FVector(3500.0f, 2000.0f, 0.0f));  // inside the box
	(void)SendUnit(Sim, FVector(3600.0f, 0.0f, 0.0f), FVector(3500.0f, 3000.0f, 0.0f));  // behind it
}

FString UThalassaScenario_NavUnreachable::GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const
{
	return FString::Printf(TEXT("%s | walled-in creep %.0f cm from its goal"),
	                       *Super::GetProgress_Implementation(Sim), DistanceToGoal(Sim, 0));
}
