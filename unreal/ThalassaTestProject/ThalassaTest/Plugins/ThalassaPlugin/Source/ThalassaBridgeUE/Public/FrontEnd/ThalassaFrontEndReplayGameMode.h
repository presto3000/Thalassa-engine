#pragma once

#include "CoreMinimal.h"

#include "Replay/ThalassaReplayViewerGameMode.h"

#include "ThalassaFrontEndReplayGameMode.generated.h"

// AThalassaFrontEndReplayGameMode: the replay viewer as the start menu opens it (docs/front_end.md): it plays the
// replay picked in the menu's list (UThalassaFrontEndSubsystem::GetPendingReplayPath) on the level the match was
// played on (the front end opens that level with ?game=<this class>), and F10 goes back to the menu. Keys and
// everything else: AThalassaReplayViewerGameMode.
UCLASS()
class THALASSABRIDGEUE_API AThalassaFrontEndReplayGameMode : public AThalassaReplayViewerGameMode
{
	GENERATED_BODY()

public:
	virtual void BeginPlay() override;
	virtual void GetStatusLines(TArray<FString>& OutLines) const override;

	UFUNCTION(BlueprintCallable, Category = "Thalassa Replay Viewer")
	void BackToMenu();

protected:
	virtual FString ResolveReplayPath() const override;
};
