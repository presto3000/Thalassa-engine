#include "Replay/ThalassaReplayDemoGameMode.h"

#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"

#include "Core/ThalassaConversions.h"
#include "Core/ThalassaLog.h"
#include "Replay/ThalassaReplaySubsystem.h"
#include "thalassa/bridge/bridge.hpp"
#include "thalassa/sim/replay_file.hpp"
#include "thalassa/sim/replay_recording.hpp"

void AThalassaReplayDemoGameMode::BeginPlay()
{
	// ---- 1. Record the whole fight, instantly (offline: the replay subsystem only plays) ----------------------
	thalassa::sim::ReplayRecorder Recorder(static_cast<std::uint64_t>(DemoRngSeed));
	constexpr std::uint32_t kDefs[] = {101, 102, 104, 105};  // footman, archer, melee creep, ranged creep
	const double Spacing = 300.0;   // Unreal units
	const double TeamGap = 4000.0;  // 40 m
	for (int32 I = 0; I < UnitsPerTeam; ++I)
	{
		const double X = static_cast<double>(I) * Spacing;
		const std::uint32_t Def = kDefs[I % 4];
		const bool bMelee = Def == 101 || Def == 104;
		for (int32 Team = 0; Team < 2; ++Team)
		{
			const double Y = Team == 0 ? 0.0 : TeamGap;
			const std::vector<thalassa::core::ecs::Entity> Spawned = Recorder.submit(thalassa::sim::Command::spawn_from_def(
				Def, thalassa::bridge::to_thalassa({X, Y, 0.0}), thalassa::core::PlayerId{static_cast<std::uint32_t>(1 + Team)}, Team));
			if (Spawned.empty())
			{
				continue;
			}
			const double FrontY = Team == 0 ? TeamGap * (bMelee ? 0.49 : 0.40) : TeamGap * (bMelee ? 0.51 : 0.60);
			(void)Recorder.submit(thalassa::bridge::build_move_command(thalassa::bridge::pack_entity(Spawned[0]),
			                                                           {X, FrontY, 0.0}, 600.0));
		}
	}
	for (int32 I = 0; I < RecordedTicks; ++I)
	{
		Recorder.step();
	}

	const FString Path = UThalassaReplaySubsystem::GetDefaultReplayPath(TEXT("demo_fight"));
	FPlatformFileManager::Get().GetPlatformFile().CreateDirectoryTree(*FPaths::GetPath(Path));
	if (thalassa::sim::save_replay_file(ThalassaConvert::ToStdPath(Path), Recorder.finish()))
	{
		ReplayFileOverride = Path;
		UE_LOG(LogThalassa, Log, TEXT("ThalassaReplayDemo: recorded %d ticks to %s"), RecordedTicks, *Path);
	}
	else
	{
		UE_LOG(LogThalassa, Error, TEXT("ThalassaReplayDemo: failed to save replay to %s"), *Path);
	}

	// ---- 2. Play it back from the file -------------------------------------------------------------------------
	Super::BeginPlay();
}
