#include "ThalassaNavGridGameMode.h"

#include "Engine/World.h"

#include "Core/ThalassaLog.h"
#include "Debug/ThalassaNavDebugSubsystem.h"
#include "ThalassaNavScenarios.h"

AThalassaNavGridGameMode::AThalassaNavGridGameMode()
{
	Scenarios = {
		UThalassaScenario_NavDetour::StaticClass(),
		UThalassaScenario_NavChoke::StaticClass(),
		UThalassaScenario_NavUnreachable::StaticClass(),
		UThalassaScenario_Empty::StaticClass(),
	};
	StartScenarioIndex = 0;
	ReplayName = TEXT("navgrid");
	bBakeNavMapFromLevel = true;
}

void AThalassaNavGridGameMode::BeginPlay()
{
	Super::BeginPlay();
	UThalassaNavDebugSubsystem* NavDebug = GetWorld() ? GetWorld()->GetSubsystem<UThalassaNavDebugSubsystem>() : nullptr;
	if (!bShowNavDebugOnStart || !NavDebug)
	{
		return;
	}
	NavDebug->SetMasterEnabled(true);
	for (const FString& Layer : NavDebugLayersOnStart)
	{
		if (!NavDebug->SetLayerEnabled(Layer, true))
		{
			UE_LOG(LogThalassa, Warning, TEXT("Nav grid level: unknown nav debug layer '%s'"), *Layer);
		}
	}
}
