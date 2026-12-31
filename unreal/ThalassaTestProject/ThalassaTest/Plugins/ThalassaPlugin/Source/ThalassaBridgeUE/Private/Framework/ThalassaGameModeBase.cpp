#include "Framework/ThalassaGameModeBase.h"

#include "DynamicRHI.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RenderTimer.h"

#include "Presentation/ThalassaCameraPawn.h"
#include "Framework/ThalassaDebugHUD.h"
#include "Framework/ThalassaPlayerControllerBase.h"
#include "Core/ThalassaLog.h"
#include "Presentation/ThalassaPresenterComponent.h"
#include "Core/ThalassaSimQueries.h"
#include "Core/ThalassaSimSource.h"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"

AThalassaGameModeBase::AThalassaGameModeBase()
{
	PrimaryActorTick.bCanEverTick = true;
	DefaultPawnClass = AThalassaCameraPawn::StaticClass();
	PlayerControllerClass = AThalassaPlayerControllerBase::StaticClass();
	HUDClass = AThalassaDebugHUD::StaticClass();
	Presenter = CreateDefaultSubobject<UThalassaPresenterComponent>(TEXT("Presenter"));
}

APawn* AThalassaGameModeBase::SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot)
{
	// The camera starts above the arena, wherever (or whether) the level has a PlayerStart.
	(void)StartSpot;
	return SpawnDefaultPawnAtTransform(NewPlayer, FTransform(FRotator::ZeroRotator, CameraStartLocation));
}

void AThalassaGameModeBase::GetStatusLines(TArray<FString>& OutLines) const
{
	OutLines.Add(GetClass()->GetName());
}

void AThalassaGameModeBase::BeginPlay()
{
	Super::BeginPlay();
	FParse::Value(FCommandLine::Get(), TEXT("ThalassaAutoQuit="), AutoQuitSeconds);
	Screenshots.Parse();
}

void AThalassaGameModeBase::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	RecordFrameStats();
	Screenshots.Tick(*GetWorld());
	if (!bQuitRequested && AutoQuitSeconds > 0.0f && GetWorld()->GetTimeSeconds() >= static_cast<double>(AutoQuitSeconds))
	{
		bQuitRequested = true;
		LogSummary();
		if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
		{
			PC->ConsoleCommand(TEXT("quit"));
		}
	}
}

void AThalassaGameModeBase::RecordFrameStats()
{
	if (AutoQuitSeconds <= 0.0f || GetWorld()->GetRealTimeSeconds() < kPerfWarmupSeconds)
	{
		return;
	}
	// The same sources as `stat unit`: the previous frame's thread times and GPU time.
	const double FrameMs = FApp::GetDeltaTime() * 1000.0;
	++FrameStats.Frames;
	FrameStats.FrameMs += FrameMs;
	FrameStats.GameThreadMs += FPlatformTime::ToMilliseconds(GGameThreadTime);
	FrameStats.RenderThreadMs += FPlatformTime::ToMilliseconds(GRenderThreadTime);
	FrameStats.GpuMs += FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles());
	FrameStats.WorstFrameMs = FMath::Max(FrameStats.WorstFrameMs, FrameMs);
}

void AThalassaGameModeBase::LogSummary() const
{
	TArray<FString> Lines;
	GetStatusLines(Lines);
	for (const FString& Line : Lines)
	{
		UE_LOG(LogThalassa, Display, TEXT("Summary | %s"), *Line);
	}
	const thalassa::sim::SimWorld* Sim = ThalassaSimSource::FindActiveSim(GetWorld());
	UE_LOG(LogThalassa, Display, TEXT("Summary | tick %lld, %d entities, %d actors drawn, checksum %016llx"),
	       Sim ? static_cast<long long>(Sim->ticks_simulated()) : -1ll, ThalassaSimQueries::GetAllEntities(Sim).Num(),
	       Presenter->GetVisibleActors().Num(),
	       Sim ? static_cast<unsigned long long>(thalassa::sim::world_checksum(*Sim)) : 0ull);
	for (const FThalassaPlayerStatus& P : ThalassaSimQueries::GetScoreboard(Sim))
	{
		UE_LOG(LogThalassa, Display, TEXT("Summary |   player %d team %d: gold %d (earned %d) level %d xp %d LH %d DN %d K %d D %d"),
		       P.PlayerId, P.Team, P.Gold, P.GoldEarned, P.Level, P.Xp, P.LastHits, P.Denies, P.HeroKills, P.Deaths);
	}
	if (FrameStats.Frames > 0)
	{
		const double N = static_cast<double>(FrameStats.Frames);
		UE_LOG(LogThalassa, Display, TEXT("Summary | perf over %lld frames after %.0f s: frame %.2f ms (%.0f FPS), game thread "
		                                  "%.2f ms, render thread %.2f ms, GPU %.2f ms, worst frame %.2f ms"),
		       static_cast<long long>(FrameStats.Frames), kPerfWarmupSeconds, FrameStats.FrameMs / N,
		       1000.0 * N / FrameStats.FrameMs, FrameStats.GameThreadMs / N, FrameStats.RenderThreadMs / N, FrameStats.GpuMs / N,
		       FrameStats.WorstFrameMs);
	}
}
