#pragma once

#include "CoreMinimal.h"

#include "ThalassaSandboxGameMode.h"

#include "ThalassaNavGridGameMode.generated.h"

// AThalassaNavGridGameMode: the sandbox on the pathfinding level /Game/Thalassa/Maps/Lvl_ThalassaNavGrid. Same keys,
// recording (F5 saves Saved/Replays/navgrid.thr, map included), time control and command line as
// AThalassaSandboxGameMode, but the nav map is baked from the level's walls and the scenarios exercise pathfinding
// (layout: ThalassaNavScenarios.h). The nav debug overlay starts on.
UCLASS()
class THALASSASANDBOX_API AThalassaNavGridGameMode : public AThalassaSandboxGameMode
{
	GENERATED_BODY()

public:
	AThalassaNavGridGameMode();

	virtual void BeginPlay() override;

	// Turn the nav debug overlay (F9) on at the start, with these layers on top of its defaults (paths,
	// destinations, partial). Layer names: docs/pathfinding_debug.md.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Sandbox|Nav")
	bool bShowNavDebugOnStart = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Sandbox|Nav")
	TArray<FString> NavDebugLayersOnStart = {TEXT("grid"), TEXT("panel")};
};
