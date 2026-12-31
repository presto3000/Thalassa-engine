#pragma once

#include "CoreMinimal.h"

#include "Framework/ThalassaGameModeBase.h"

#include "ThalassaReplayViewerGameMode.generated.h"

class UThalassaReplayWidget;

// AThalassaReplayViewerGameMode: plays back a .thr file via UThalassaReplaySubsystem. It cannot issue commands and
// never records; the presenter, camera and debug HUD come from AThalassaGameModeBase (click units to inspect them).
// Create files with the sandbox (F5) or AThalassaRecordedMatchGameMode, or take one from the dedicated server.
//
// Keys (bound at runtime, no input config needed):
//   Space = pause/resume    1/2/3/4 = 0.5x / 1x / 2x / 4x
//   Backspace = restart     Period = step one tick
//   [ / ] = seek -/+ 5 s    F1 = print status to the log
UCLASS()
class THALASSABRIDGEUE_API AThalassaReplayViewerGameMode : public AThalassaGameModeBase
{
	GENERATED_BODY()

public:
	AThalassaReplayViewerGameMode();

	virtual void BeginPlay() override;
	virtual void GetStatusLines(TArray<FString>& OutLines) const override;

	// File name (without extension) under Saved/Replays. Ignored if ReplayFileOverride is set.
	UPROPERTY(EditAnywhere, Category = "Thalassa Replay Viewer")
	FString ReplayName = TEXT("demo_fight");

	// Absolute path to any .thr file (also -ThalassaReplay=<path> on the command line).
	UPROPERTY(EditAnywhere, Category = "Thalassa Replay Viewer")
	FString ReplayFileOverride;

	// Your UMG Widget Blueprint (parent class: UThalassaReplayWidget). If set, it is added to the viewport.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa Replay Viewer")
	TSubclassOf<UThalassaReplayWidget> HUDWidgetClass;

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa Replay Viewer")
	TObjectPtr<UThalassaReplayWidget> HUDWidget;

protected:
	// The file to play: -ThalassaReplay=, else ReplayFileOverride, else Saved/Replays/<ReplayName>.thr.
	virtual FString ResolveReplayPath() const;
	bool bLoaded = false;
	FString LoadedPath;

private:
	void BindKeys();
	class UThalassaReplaySubsystem* GetReplay() const;
};
