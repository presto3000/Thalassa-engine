#include "Replay/ThalassaReplayViewerGameMode.h"

#include "Blueprint/UserWidget.h"
#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include "Core/ThalassaLog.h"
#include "Core/ThalassaSimQueries.h"
#include "Replay/ThalassaReplaySubsystem.h"
#include "Replay/ThalassaReplayWidget.h"

AThalassaReplayViewerGameMode::AThalassaReplayViewerGameMode()
{
}

UThalassaReplaySubsystem* AThalassaReplayViewerGameMode::GetReplay() const
{
	return GetWorld() ? GetWorld()->GetSubsystem<UThalassaReplaySubsystem>() : nullptr;
}

FString AThalassaReplayViewerGameMode::ResolveReplayPath() const
{
	FString FromCommandLine;
	if (FParse::Value(FCommandLine::Get(), TEXT("ThalassaReplay="), FromCommandLine) && !FromCommandLine.IsEmpty())
	{
		return FromCommandLine;
	}
	return ReplayFileOverride.IsEmpty() ? UThalassaReplaySubsystem::GetDefaultReplayPath(ReplayName) : ReplayFileOverride;
}

void AThalassaReplayViewerGameMode::BeginPlay()
{
	Super::BeginPlay();

	UThalassaReplaySubsystem* Replay = GetReplay();
	if (!Replay)
	{
		UE_LOG(LogThalassa, Error, TEXT("ThalassaReplayViewer: no UThalassaReplaySubsystem on this UWorld."));
		return;
	}

	LoadedPath = ResolveReplayPath();
	bLoaded = Replay->LoadAndPlay(LoadedPath);
	if (!bLoaded)
	{
		UE_LOG(LogThalassa, Error, TEXT("ThalassaReplayViewer: could not load '%s'. Record one in the sandbox (F5) first."),
		       *LoadedPath);
		return;
	}
	UE_LOG(LogThalassa, Log, TEXT("ThalassaReplayViewer: loaded %s (%lld ticks)"), *LoadedPath, Replay->GetTotalTicks());
	BindKeys();

	if (HUDWidgetClass)
	{
		if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
		{
			HUDWidget = CreateWidget<UThalassaReplayWidget>(PC, HUDWidgetClass);
			if (HUDWidget)
			{
				HUDWidget->AddToViewport();
			}
		}
	}
}

void AThalassaReplayViewerGameMode::BindKeys()
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC)
	{
		return;
	}
	EnableInput(PC);
	if (!InputComponent)
	{
		return;
	}
	auto Bind = [this](const FKey& Key, TFunction<void(UThalassaReplaySubsystem&)> Action)
	{
		FInputKeyBinding Binding(FInputChord(Key), IE_Pressed);
		Binding.KeyDelegate.GetDelegateForManualSet().BindLambda([this, Action]()
		{
			if (UThalassaReplaySubsystem* R = GetReplay())
			{
				Action(*R);
			}
		});
		InputComponent->KeyBindings.Add(MoveTemp(Binding));
	};
	Bind(EKeys::SpaceBar, [](UThalassaReplaySubsystem& R) { R.TogglePause(); });
	Bind(EKeys::BackSpace, [](UThalassaReplaySubsystem& R) { R.RestartPlayback(); });
	Bind(EKeys::Period, [](UThalassaReplaySubsystem& R) { R.StepOneTick(); });
	Bind(EKeys::LeftBracket, [](UThalassaReplaySubsystem& R) { R.SeekToTick(R.GetCurrentTick() - 300); });  // 5 s at 60 Hz
	Bind(EKeys::RightBracket, [](UThalassaReplaySubsystem& R) { R.SeekToTick(R.GetCurrentTick() + 300); });
	Bind(EKeys::One, [](UThalassaReplaySubsystem& R) { R.SetPlaybackSpeed(0.5f); });
	Bind(EKeys::Two, [](UThalassaReplaySubsystem& R) { R.SetPlaybackSpeed(1.0f); });
	Bind(EKeys::Three, [](UThalassaReplaySubsystem& R) { R.SetPlaybackSpeed(2.0f); });
	Bind(EKeys::Four, [](UThalassaReplaySubsystem& R) { R.SetPlaybackSpeed(4.0f); });
	Bind(EKeys::V, [](UThalassaReplaySubsystem& R)
	{
		R.SetVisionTeam(ThalassaSimQueries::GetNextVisionTeam(R.GetPresentedSim(), R.GetVisionTeam()));
	});
	Bind(EKeys::F1, [](UThalassaReplaySubsystem& R)
	{
		UE_LOG(LogThalassa, Log, TEXT("Replay: tick %lld/%lld speed %.2fx paused=%d finished=%d desynced=%d"),
		       R.GetCurrentTick(), R.GetTotalTicks(), R.GetPlaybackSpeed(), R.IsPlaybackPaused() ? 1 : 0,
		       R.IsPlaybackFinished() ? 1 : 0, R.IsDesynced() ? 1 : 0);
	});
}

void AThalassaReplayViewerGameMode::GetStatusLines(TArray<FString>& OutLines) const
{
	OutLines.Add(TEXT("THALASSA REPLAY VIEWER"));
	const UThalassaReplaySubsystem* R = GetReplay();
	if (!bLoaded || !R)
	{
		OutLines.Add(FString::Printf(TEXT("no replay loaded (%s)"), *LoadedPath));
		return;
	}
	OutLines.Add(FString::Printf(TEXT("tick %lld / %lld  speed x%.2f%s%s%s"), R->GetCurrentTick(), R->GetTotalTicks(),
	                             R->GetPlaybackSpeed(), R->IsPlaybackPaused() ? TEXT("  PAUSED") : TEXT(""),
	                             R->IsPlaybackFinished() ? TEXT("  FINISHED") : TEXT(""),
	                             R->IsDesynced() ? TEXT("  DESYNC!") : TEXT("")));
	OutLines.Add(ThalassaSimQueries::DescribeVisionView(R->GetPresentedSim(), R->GetVisionTeam()));
	OutLines.Add(TEXT("Space pause | Backspace restart | . step | [ ] seek 5 s | 1-4 speed | V fog view | F1 log status"));
}
