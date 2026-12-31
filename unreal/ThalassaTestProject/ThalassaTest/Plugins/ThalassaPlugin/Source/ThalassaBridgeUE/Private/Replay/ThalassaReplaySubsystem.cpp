#include "Replay/ThalassaReplaySubsystem.h"

#include "Misc/Paths.h"
#include "HAL/PlatformFileManager.h"

#include "Core/ThalassaConversions.h"
#include "Core/ThalassaSimQueries.h"
#include "thalassa/sim/replay_file.hpp"

const thalassa::sim::SimWorld* UThalassaReplaySubsystem::ActiveSim() const
{
	if (Mode == EThalassaReplayMode::Playing && Player)
	{
		return &Player->sim();
	}
	return nullptr;
}

TStatId UThalassaReplaySubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UThalassaReplaySubsystem, STATGROUP_Tickables);
}

void UThalassaReplaySubsystem::Tick(float DeltaTime)
{
	// Speed/pause live inside ReplayPlayer; we only hand it real time.
	if (Mode == EThalassaReplayMode::Playing && Player)
	{
		Player->advance(static_cast<double>(DeltaTime));
	}
}

float UThalassaReplaySubsystem::GetTickAlpha() const
{
	if (!ActiveSim() || Player->paused() || Player->finished() || !(Player->speed() > 0.0))
	{
		return 1.0f;
	}
	return static_cast<float>(FMath::Clamp(Player->tick_fraction(), 0.0, 1.0));
}

FString UThalassaReplaySubsystem::GetDefaultReplayPath(const FString& Name)
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Replays") / (Name + TEXT(".thr")));
}

// --- Playback -------------------------------------------------------------

bool UThalassaReplaySubsystem::LoadAndPlay(const FString& FilePath)
{
	auto Loaded = std::make_unique<thalassa::sim::ReplayRecording>();
	if (!thalassa::sim::load_replay_file(ThalassaConvert::ToStdPath(FilePath), *Loaded))
	{
		return false;
	}

	Player.reset();  // must go before the recording it references
	Recording = std::move(Loaded);
	Player = std::make_unique<thalassa::sim::ReplayPlayer>(*Recording);
	Mode = EThalassaReplayMode::Playing;
	return true;
}

void UThalassaReplaySubsystem::SetPlaybackSpeed(float Multiplier)
{
	if (Player) { Player->set_speed(static_cast<double>(Multiplier)); }
}

float UThalassaReplaySubsystem::GetPlaybackSpeed() const
{
	return Player ? static_cast<float>(Player->speed()) : 0.0f;
}

void UThalassaReplaySubsystem::PausePlayback() { if (Player) { Player->pause(); } }
void UThalassaReplaySubsystem::ResumePlayback() { if (Player) { Player->resume(); } }

void UThalassaReplaySubsystem::TogglePause()
{
	if (!Player) { return; }
	if (Player->paused()) { Player->resume(); } else { Player->pause(); }
}

void UThalassaReplaySubsystem::RestartPlayback() { if (Player) { Player->restart(); } }
void UThalassaReplaySubsystem::StepOneTick() { if (Player) { (void)Player->step_tick(); } }

void UThalassaReplaySubsystem::SeekToTick(int64 Tick)
{
	if (Player) { Player->seek(static_cast<std::uint64_t>(FMath::Max<int64>(Tick, 0))); }
}

int64 UThalassaReplaySubsystem::GetCurrentTick() const
{
	if (Player) { return static_cast<int64>(Player->current_tick()); }
	return 0;
}

int64 UThalassaReplaySubsystem::GetTotalTicks() const { return Player ? static_cast<int64>(Player->total_ticks()) : 0; }
float UThalassaReplaySubsystem::GetTicksPerSecond() const
{
	return (Recording && Recording->tick_duration_seconds > 0.0)
		? static_cast<float>(1.0 / Recording->tick_duration_seconds)
		: 60.0f;
}

bool UThalassaReplaySubsystem::IsPlaybackFinished() const { return Player && Player->finished(); }
bool UThalassaReplaySubsystem::IsPlaybackPaused() const { return Player && Player->paused(); }
bool UThalassaReplaySubsystem::IsDesynced() const { return Player && Player->desynced(); }

// --- Presentation queries -------------------------------------------------

TArray<FThalassaSimEvent> UThalassaReplaySubsystem::DrainSimEvents()
{
	return Player ? ThalassaSimEvents::Convert(Player->drain_events()) : TArray<FThalassaSimEvent>();
}

bool UThalassaReplaySubsystem::IsEntityAlive(FThalassaEntityHandle Entity) const
{
	return ThalassaSimQueries::IsAlive(ActiveSim(), Entity);
}

FTransform UThalassaReplaySubsystem::GetEntityTransform(FThalassaEntityHandle Entity) const
{
	return ThalassaSimQueries::GetTransform(ActiveSim(), Entity);
}

void UThalassaReplaySubsystem::GetEntityHealth(FThalassaEntityHandle Entity, float& OutCurrent, float& OutMax,
                                                bool& bOutFound) const
{
	bOutFound = ThalassaSimQueries::GetHealth(ActiveSim(), Entity, OutCurrent, OutMax);
}

TArray<FThalassaEntityHandle> UThalassaReplaySubsystem::GetAllEntities() const
{
	return ThalassaSimQueries::GetAllEntities(ActiveSim());
}
