#include "Replay/ThalassaReplayWidget.h"

#include "Components/Button.h"
#include "Components/Slider.h"
#include "Components/TextBlock.h"

#include "Replay/ThalassaReplaySubsystem.h"

namespace
{
	const float GSpeedSteps[] = {0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f};

	FText FormatClock(float Seconds)
	{
		const int32 Total = FMath::Max(0, FMath::FloorToInt(Seconds));
		return FText::FromString(FString::Printf(TEXT("%02d:%02d"), Total / 60, Total % 60));
	}
}

UThalassaReplaySubsystem* UThalassaReplayWidget::Replay() const
{
	const UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UThalassaReplaySubsystem>() : nullptr;
}

void UThalassaReplayWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();

	if (PlayPauseButton) { PlayPauseButton->OnClicked.AddDynamic(this, &UThalassaReplayWidget::HandlePlayPause); }
	if (RestartButton) { RestartButton->OnClicked.AddDynamic(this, &UThalassaReplayWidget::HandleRestart); }
	if (StepButton) { StepButton->OnClicked.AddDynamic(this, &UThalassaReplayWidget::HandleStep); }
	if (SeekBackButton) { SeekBackButton->OnClicked.AddDynamic(this, &UThalassaReplayWidget::HandleSeekBack); }
	if (SeekForwardButton) { SeekForwardButton->OnClicked.AddDynamic(this, &UThalassaReplayWidget::HandleSeekForward); }
	if (Speed05Button) { Speed05Button->OnClicked.AddDynamic(this, &UThalassaReplayWidget::HandleSpeed05); }
	if (Speed1Button) { Speed1Button->OnClicked.AddDynamic(this, &UThalassaReplayWidget::HandleSpeed1); }
	if (Speed2Button) { Speed2Button->OnClicked.AddDynamic(this, &UThalassaReplayWidget::HandleSpeed2); }
	if (Speed4Button) { Speed4Button->OnClicked.AddDynamic(this, &UThalassaReplayWidget::HandleSpeed4); }

	if (ProgressSlider)
	{
		ProgressSlider->SetMinValue(0.0f);
		ProgressSlider->SetMaxValue(1.0f);
		ProgressSlider->OnValueChanged.AddDynamic(this, &UThalassaReplayWidget::HandleSliderChanged);
		ProgressSlider->OnMouseCaptureBegin.AddDynamic(this, &UThalassaReplayWidget::HandleScrubBegin);
		ProgressSlider->OnMouseCaptureEnd.AddDynamic(this, &UThalassaReplayWidget::HandleScrubEnd);
	}
}

void UThalassaReplayWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);

	const UThalassaReplaySubsystem* R = Replay();
	if (!R)
	{
		return;
	}

	// Keep the slider following playback, except while the user drags it.
	if (ProgressSlider && !bScrubbing)
	{
		ProgressSlider->SetValue(GetProgress());
	}
	if (TimeText) { TimeText->SetText(GetTimeText()); }
	if (SpeedText) { SpeedText->SetText(GetSpeedText()); }

	if (StatusText)
	{
		if (R->IsDesynced()) { StatusText->SetText(FText::FromString(TEXT("DESYNC: replay differs from recording"))); }
		else if (R->IsPlaybackFinished()) { StatusText->SetText(FText::FromString(TEXT("Finished"))); }
		else { StatusText->SetText(FText::GetEmpty()); }
	}

	// Edge-triggered events for Blueprint styling.
	const bool bPaused = R->IsPlaybackPaused();
	const bool bFinished = R->IsPlaybackFinished();
	const float Speed = R->GetPlaybackSpeed();
	if (!bStateInitialized || bPaused != bLastPaused || bFinished != bLastFinished || Speed != LastSpeed)
	{
		bStateInitialized = true;
		bLastPaused = bPaused;
		bLastFinished = bFinished;
		LastSpeed = Speed;
		OnPlaybackStateChanged(bPaused, Speed, bFinished);
	}
	if (R->IsDesynced() && !bDesyncNotified)
	{
		bDesyncNotified = true;
		OnDesyncDetected();
	}
}

// --- Controls ---------------------------------------------------------------

void UThalassaReplayWidget::TogglePlayPause()
{
	UThalassaReplaySubsystem* R = Replay();
	if (!R) { return; }
	if (R->IsPlaybackFinished())
	{
		// Play from the end = watch again.
		R->RestartPlayback();
		R->ResumePlayback();
		return;
	}
	R->TogglePause();
}

void UThalassaReplayWidget::Restart()
{
	if (UThalassaReplaySubsystem* R = Replay()) { R->RestartPlayback(); }
}

void UThalassaReplayWidget::StepOneTick()
{
	if (UThalassaReplaySubsystem* R = Replay())
	{
		R->PausePlayback();  // stepping implies paused
		R->StepOneTick();
	}
}

void UThalassaReplayWidget::SeekRelativeSeconds(float DeltaSeconds)
{
	if (UThalassaReplaySubsystem* R = Replay())
	{
		const int64 DeltaTicks = static_cast<int64>(DeltaSeconds * R->GetTicksPerSecond());
		R->SeekToTick(FMath::Clamp<int64>(R->GetCurrentTick() + DeltaTicks, 0, R->GetTotalTicks()));
	}
}

void UThalassaReplayWidget::SeekToProgress(float Progress01)
{
	if (UThalassaReplaySubsystem* R = Replay())
	{
		const double P = FMath::Clamp(static_cast<double>(Progress01), 0.0, 1.0);
		R->SeekToTick(static_cast<int64>(P * static_cast<double>(R->GetTotalTicks())));
	}
}

void UThalassaReplayWidget::SetSpeed(float Multiplier)
{
	if (UThalassaReplaySubsystem* R = Replay())
	{
		R->SetPlaybackSpeed(Multiplier);
		R->ResumePlayback();  // picking a speed means "play at this speed"
	}
}

void UThalassaReplayWidget::SpeedUp()
{
	const float Current = GetSpeed();
	for (const float Step : GSpeedSteps)
	{
		if (Step > Current + KINDA_SMALL_NUMBER) { SetSpeed(Step); return; }
	}
}

void UThalassaReplayWidget::SlowDown()
{
	const float Current = GetSpeed();
	for (int32 i = UE_ARRAY_COUNT(GSpeedSteps) - 1; i >= 0; --i)
	{
		if (GSpeedSteps[i] < Current - KINDA_SMALL_NUMBER) { SetSpeed(GSpeedSteps[i]); return; }
	}
}

// --- Slider scrubbing --------------------------------------------------------

void UThalassaReplayWidget::HandleScrubBegin()
{
	bScrubbing = true;
	if (const UThalassaReplaySubsystem* R = Replay())
	{
		bWasPausedWhenScrubStarted = R->IsPlaybackPaused();
	}
	if (UThalassaReplaySubsystem* R = Replay()) { R->PausePlayback(); }  // don't fight playback while dragging
}

void UThalassaReplayWidget::HandleSliderChanged(float Value)
{
	if (bScrubbing) { SeekToProgress(Value); }
}

void UThalassaReplayWidget::HandleScrubEnd()
{
	bScrubbing = false;
	if (!bWasPausedWhenScrubStarted)
	{
		if (UThalassaReplaySubsystem* R = Replay()) { R->ResumePlayback(); }
	}
}

// --- State ---------------------------------------------------------------------

float UThalassaReplayWidget::GetProgress() const
{
	const UThalassaReplaySubsystem* R = Replay();
	if (!R || R->GetTotalTicks() <= 0) { return 0.0f; }
	return static_cast<float>(static_cast<double>(R->GetCurrentTick()) / static_cast<double>(R->GetTotalTicks()));
}

float UThalassaReplayWidget::GetCurrentSeconds() const
{
	const UThalassaReplaySubsystem* R = Replay();
	return R ? static_cast<float>(R->GetCurrentTick()) / R->GetTicksPerSecond() : 0.0f;
}

float UThalassaReplayWidget::GetTotalSeconds() const
{
	const UThalassaReplaySubsystem* R = Replay();
	return R ? static_cast<float>(R->GetTotalTicks()) / R->GetTicksPerSecond() : 0.0f;
}

FText UThalassaReplayWidget::GetTimeText() const
{
	return FText::FromString(FString::Printf(TEXT("%s / %s"), *FormatClock(GetCurrentSeconds()).ToString(),
	                                         *FormatClock(GetTotalSeconds()).ToString()));
}

FText UThalassaReplayWidget::GetSpeedText() const
{
	if (IsPaused()) { return FText::FromString(TEXT("PAUSED")); }
	return FText::FromString(FString::Printf(TEXT("%.2gx"), GetSpeed()));
}

bool UThalassaReplayWidget::IsPaused() const { const UThalassaReplaySubsystem* R = Replay(); return R && R->IsPlaybackPaused(); }
bool UThalassaReplayWidget::IsFinished() const { const UThalassaReplaySubsystem* R = Replay(); return R && R->IsPlaybackFinished(); }
bool UThalassaReplayWidget::IsDesynced() const { const UThalassaReplaySubsystem* R = Replay(); return R && R->IsDesynced(); }
float UThalassaReplayWidget::GetSpeed() const { const UThalassaReplaySubsystem* R = Replay(); return R ? R->GetPlaybackSpeed() : 0.0f; }
