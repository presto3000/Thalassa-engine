#pragma once

#include "CoreMinimal.h"

#include "Replay/ThalassaReplayViewerGameMode.h"

#include "ThalassaReplayDemoGameMode.generated.h"

// AThalassaReplayDemoGameMode: the replay system end to end without playing first.
//   1. BeginPlay records a whole fight instantly with a thalassa::sim::ReplayRecorder (offline, nothing drawn)
//      and saves it to Saved/Replays/demo_fight.thr;
//   2. then plays that FILE back exactly like AThalassaReplayViewerGameMode (same keys).
UCLASS()
class THALASSABRIDGEUE_API AThalassaReplayDemoGameMode : public AThalassaReplayViewerGameMode
{
	GENERATED_BODY()

public:
	virtual void BeginPlay() override;

	UPROPERTY(EditAnywhere, Category = "Thalassa Replay Demo")
	int64 DemoRngSeed = 2024;

	UPROPERTY(EditAnywhere, Category = "Thalassa Replay Demo")
	int32 UnitsPerTeam = 6;

	// Length of the recorded fight, in simulation ticks (60 per second).
	UPROPERTY(EditAnywhere, Category = "Thalassa Replay Demo")
	int32 RecordedTicks = 1800;
};
