#pragma once

#include <memory>

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Tickable.h"

#include "Core/ThalassaEntityHandle.h"
#include "Core/ThalassaSimEvents.h"
#include "Core/ThalassaSimQueries.h"
#include "Core/ThalassaSimSource.h"
#include "thalassa/sim/replay_recording.hpp"

#include "ThalassaReplaySubsystem.generated.h"

UENUM(BlueprintType)
enum class EThalassaReplayMode : uint8
{
	Idle,
	Playing,
};

// UThalassaReplaySubsystem: the REPLAY side — playback only. Loads a .thr
// file and plays it through Thalassa's ReplayPlayer (speed, pause, seek...).
// It accepts no gameplay commands, by design.
//
// The GAME side (playing a match and recording it) is
// UThalassaWorldSubsystem::StartRecordedMatch / SaveRecordedReplay; the two
// only share the .thr file format. Typical flow: play a game in a mode that
// records, save the file, later open it in the replay viewer game mode.
//
// Compiles with UE 5.8 but not yet run in play;
// the Thalassa code it calls is covered by tests/thalassa_sim/
// replay_recording_tests.cpp.
UCLASS()
class THALASSABRIDGEUE_API UThalassaReplaySubsystem : public UTickableWorldSubsystem, public IThalassaSimSource
{
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override { return Mode != EThalassaReplayMode::Idle; }

	// --- IThalassaSimSource (a neutral observer: no viewer player) ---------------------------------------------
	virtual const thalassa::sim::SimWorld* GetPresentedSim() const override { return ActiveSim(); }
	virtual TArray<FThalassaSimEvent> DrainPresentationEvents() override { return DrainSimEvents(); }
	virtual int32 GetSourcePriority() const override { return kSourcePriorityReplay; }
	virtual int32 GetVisionTeam() const override { return VisionTeam; }
	// The player's share of the next tick while it plays; 1 when paused, stopped (speed 0) or at the end, so a frame
	// step shows exactly the tick it ran.
	virtual float GetTickAlpha() const override;

	// Whose fog of war the replay shows: a team id, or -1 for everything (the default). Presentation only: the replay
	// plays the same either way.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay")
	void SetVisionTeam(int32 Team) { VisionTeam = Team < 0 ? ThalassaSimQueries::kVisionAll : Team; }

	// <Project>/Saved/Replays/<Name>.thr — the folder the recording game mode
	// saves to and the viewer game mode reads from by default.
	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay")
	static FString GetDefaultReplayPath(const FString& Name);

	// --- Playback ----------------------------------------------------------
	// Loads a .thr file and starts playing it from tick 0. False if the file
	// is missing or is not a valid Thalassa replay.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay")
	bool LoadAndPlay(const FString& FilePath);

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay")
	void SetPlaybackSpeed(float Multiplier);

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay")
	float GetPlaybackSpeed() const;

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay")
	void PausePlayback();

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay")
	void ResumePlayback();

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay")
	void TogglePause();

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay")
	void RestartPlayback();

	// Frame-step while paused.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay")
	void StepOneTick();

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay")
	void SeekToTick(int64 Tick);

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay")
	int64 GetCurrentTick() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay")
	int64 GetTotalTicks() const;

	// Simulation ticks per second of the loaded replay (60 by default).
	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay")
	float GetTicksPerSecond() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay")
	bool IsPlaybackFinished() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay")
	bool IsPlaybackPaused() const;

	// True if a checkpoint hash ever differed from the recording (the replay
	// is being played on a build/platform that simulates differently).
	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay")
	bool IsDesynced() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay")
	EThalassaReplayMode GetMode() const { return Mode; }

	// Simulation events produced by the ticks played since the last call, in
	// order — the same stream the live game produced (replays regenerate it
	// exactly). Seeking/restarting discards pending events.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay")
	TArray<FThalassaSimEvent> DrainSimEvents();

	// --- Presentation queries (valid while recording or playing) ----------
	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay")
	bool IsEntityAlive(FThalassaEntityHandle Entity) const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Replay")
	FTransform GetEntityTransform(FThalassaEntityHandle Entity) const;

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay")
	void GetEntityHealth(FThalassaEntityHandle Entity, float& OutCurrent, float& OutMax, bool& bOutFound) const;

	// Every living entity with a Position (units and projectiles), e.g. to
	// spawn actors for a replay you just loaded.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Replay")
	TArray<FThalassaEntityHandle> GetAllEntities() const;

private:
	const thalassa::sim::SimWorld* ActiveSim() const;

	EThalassaReplayMode Mode = EThalassaReplayMode::Idle;
	int32 VisionTeam = ThalassaSimQueries::kVisionAll;

	// The Player references *Recording, so Recording must outlive it.
	std::unique_ptr<thalassa::sim::ReplayRecording> Recording;
	std::unique_ptr<thalassa::sim::ReplayPlayer> Player;
};
