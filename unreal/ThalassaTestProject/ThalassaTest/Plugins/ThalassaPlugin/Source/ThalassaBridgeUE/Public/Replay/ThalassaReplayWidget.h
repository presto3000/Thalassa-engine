#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"

#include "ThalassaReplayWidget.generated.h"

class UButton;
class USlider;
class UTextBlock;
class UThalassaReplaySubsystem;

// UThalassaReplayWidget: all replay-viewer UI LOGIC in C++, no layout. Make a
// Widget Blueprint (UMG) whose parent class is this one, lay it out however
// you like, and name widgets to match the optional slots below — they get
// wired up automatically. Every slot is optional; skip any you don't want.
// Everything is also exposed as BlueprintCallable functions, so you can
// instead drive it from your own buttons' OnClicked events.
//
// Expected widget names (type):
//   PlayPauseButton, RestartButton, StepButton, SeekBackButton,
//   SeekForwardButton                           (UButton)
//   Speed05Button, Speed1Button, Speed2Button, Speed4Button  (UButton)
//   ProgressSlider                              (USlider, 0..1; drag to scrub)
//   TimeText                                    (UTextBlock) "00:12 / 00:30"
//   SpeedText                                   (UTextBlock) "2.0x" / "PAUSED"
//   StatusText                                  (UTextBlock) desync / finished
//
// To restyle by state (e.g. swap the play/pause icon), override the
// BlueprintImplementableEvent OnPlaybackStateChanged in the Blueprint.
//
// Compiles with UE 5.8 but not yet run in play.
UCLASS(Abstract, Blueprintable)
class THALASSABRIDGEUE_API UThalassaReplayWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	// --- Controls (call from Blueprint or let the bound buttons call them) --
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay UI")
	void TogglePlayPause();

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay UI")
	void Restart();

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay UI")
	void StepOneTick();

	// Seek relative to now; negative goes back.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay UI")
	void SeekRelativeSeconds(float DeltaSeconds);

	// 0..1 of the whole replay.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay UI")
	void SeekToProgress(float Progress01);

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay UI")
	void SetSpeed(float Multiplier);

	// Steps through 0.25x, 0.5x, 1x, 2x, 4x, 8x.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay UI")
	void SpeedUp();

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay UI")
	void SlowDown();

	// --- State for your own bindings ---------------------------------------
	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay UI")
	float GetProgress() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay UI")
	float GetCurrentSeconds() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay UI")
	float GetTotalSeconds() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay UI")
	FText GetTimeText() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay UI")
	FText GetSpeedText() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay UI")
	bool IsPaused() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay UI")
	bool IsFinished() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay UI")
	bool IsDesynced() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay UI")
	float GetSpeed() const;

	// Fired when paused/speed/finished changes (not every frame).
	UFUNCTION(BlueprintImplementableEvent, Category = "Thalassa|Replay UI")
	void OnPlaybackStateChanged(bool bPaused, float Speed, bool bFinished);

	// Fired once if the replay hash checkpoints ever mismatch.
	UFUNCTION(BlueprintImplementableEvent, Category = "Thalassa|Replay UI")
	void OnDesyncDetected();

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

	// --- Optional bound widgets (names must match) --------------------------
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional)) TObjectPtr<UButton> PlayPauseButton;
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional)) TObjectPtr<UButton> RestartButton;
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional)) TObjectPtr<UButton> StepButton;
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional)) TObjectPtr<UButton> SeekBackButton;
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional)) TObjectPtr<UButton> SeekForwardButton;
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional)) TObjectPtr<UButton> Speed05Button;
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional)) TObjectPtr<UButton> Speed1Button;
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional)) TObjectPtr<UButton> Speed2Button;
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional)) TObjectPtr<UButton> Speed4Button;
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional)) TObjectPtr<USlider> ProgressSlider;
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional)) TObjectPtr<UTextBlock> TimeText;
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional)) TObjectPtr<UTextBlock> SpeedText;
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional)) TObjectPtr<UTextBlock> StatusText;

	// Seconds jumped by the SeekBack/SeekForward buttons.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Replay UI")
	float SeekStepSeconds = 5.0f;

private:
	UThalassaReplaySubsystem* Replay() const;

	// Button handlers (UFUNCTION required for dynamic delegates).
	UFUNCTION() void HandlePlayPause() { TogglePlayPause(); }
	UFUNCTION() void HandleRestart() { Restart(); }
	UFUNCTION() void HandleStep() { StepOneTick(); }
	UFUNCTION() void HandleSeekBack() { SeekRelativeSeconds(-SeekStepSeconds); }
	UFUNCTION() void HandleSeekForward() { SeekRelativeSeconds(SeekStepSeconds); }
	UFUNCTION() void HandleSpeed05() { SetSpeed(0.5f); }
	UFUNCTION() void HandleSpeed1() { SetSpeed(1.0f); }
	UFUNCTION() void HandleSpeed2() { SetSpeed(2.0f); }
	UFUNCTION() void HandleSpeed4() { SetSpeed(4.0f); }
	UFUNCTION() void HandleSliderChanged(float Value);
	UFUNCTION() void HandleScrubBegin();
	UFUNCTION() void HandleScrubEnd();

	bool bScrubbing = false;
	bool bWasPausedWhenScrubStarted = false;

	// For change-detection of OnPlaybackStateChanged / OnDesyncDetected.
	bool bLastPaused = false;
	bool bLastFinished = false;
	float LastSpeed = -1.0f;
	bool bStateInitialized = false;
	bool bDesyncNotified = false;
};
