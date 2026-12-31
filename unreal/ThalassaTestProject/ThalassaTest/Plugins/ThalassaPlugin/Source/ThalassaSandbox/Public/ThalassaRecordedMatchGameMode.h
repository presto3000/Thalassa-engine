#pragma once

#include "CoreMinimal.h"

#include "ThalassaSandboxGameMode.h"

#include "ThalassaRecordedMatchGameMode.generated.h"

// AThalassaRecordedMatchGameMode: the GAME side of the replay feature as a ready-made mode: the sandbox with only
// the "Team fight" scenario, recording on, and the replay saved to Saved/Replays/demo_fight.thr after 20 s of
// match time (F5 saves earlier). Watch it with AThalassaReplayViewerGameMode.
UCLASS()
class THALASSASANDBOX_API AThalassaRecordedMatchGameMode : public AThalassaSandboxGameMode
{
	GENERATED_BODY()

public:
	AThalassaRecordedMatchGameMode();
};
