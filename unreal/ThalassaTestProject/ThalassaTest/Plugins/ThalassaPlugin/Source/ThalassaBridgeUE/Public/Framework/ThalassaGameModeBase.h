#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"

#include "Framework/ThalassaScriptedScreenshots.h"

#include "ThalassaGameModeBase.generated.h"

class UThalassaPresenterComponent;

// AThalassaGameModeBase: what every Thalassa game mode shares, so the concrete modes only say WHICH simulation
// runs (local sandbox, network client, replay):
//   - a UThalassaPresenterComponent that draws the active simulation (one actor per entity, events -> actors),
//   - a top-down camera pawn (AThalassaCameraPawn) placed at CameraStartLocation,
//   - the debug HUD (AThalassaDebugHUD: selected unit, player status, event log, help; health bars are world
//     geometry drawn by the presenter),
//   - a player controller with selection (AThalassaPlayerControllerBase; modes that issue orders subclass it).
// Status lines for the HUD come from GetStatusLines (override per mode).
//
// Command line, every mode: -ThalassaAutoQuit=<seconds> logs a summary (LogSummary) after that much play time and
// quits: headless smoke runs with -game -nullrhi. The summary includes frame timings averaged from the
// kPerfWarmupSeconds-th second of play on (whole frame, game thread, render thread, GPU, worst frame): with a window,
// that is a repeatable performance measurement (docs/health_bars.md uses it with the sandbox's Stress scenario).
// -ThalassaScreenshot=<seconds>[,<seconds>...] saves screenshots of the window after that much play time
// (FThalassaScriptedScreenshots): a way to check looks from a scripted windowed run.
UCLASS(Abstract)
class THALASSABRIDGEUE_API AThalassaGameModeBase : public AGameModeBase
{
	GENERATED_BODY()

public:
	AThalassaGameModeBase();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;
	virtual APawn* SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot) override;

	// Where the camera looks at when the level starts (Unreal units).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa")
	FVector CameraStartLocation = FVector(0.0f, 2000.0f, 0.0f);

	UFUNCTION(BlueprintPure, Category = "Thalassa")
	UThalassaPresenterComponent* GetPresenter() const { return Presenter; }

	// One line each for the HUD's status block (mode name, connection, tick, speed ...).
	virtual void GetStatusLines(TArray<FString>& OutLines) const;

	// One-paragraph state of the drawn simulation in the log (tick, entities, actors, checksum).
	virtual void LogSummary() const;

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Thalassa")
	TObjectPtr<UThalassaPresenterComponent> Presenter;

private:
	// Frame timings for the summary, collected after the warm-up (loading, shader compilation, first spawns).
	static constexpr double kPerfWarmupSeconds = 5.0;
	struct FFrameStats
	{
		int64 Frames = 0;
		double FrameMs = 0.0;
		double GameThreadMs = 0.0;
		double RenderThreadMs = 0.0;
		double GpuMs = 0.0;
		double WorstFrameMs = 0.0;
	};
	void RecordFrameStats();

	float AutoQuitSeconds = 0.0f;
	bool bQuitRequested = false;
	FThalassaScriptedScreenshots Screenshots;  // -ThalassaScreenshot
	FFrameStats FrameStats;
};
