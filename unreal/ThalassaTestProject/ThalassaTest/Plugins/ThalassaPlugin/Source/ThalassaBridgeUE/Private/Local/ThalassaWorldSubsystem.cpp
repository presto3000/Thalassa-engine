#include "Local/ThalassaWorldSubsystem.h"

#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"

#include "Core/ThalassaConversions.h"
#include "Core/ThalassaLog.h"
#include "Core/ThalassaMapContent.h"
#include "Core/ThalassaMapFile.h"
#include "Core/ThalassaNavMapFile.h"
#include "Core/ThalassaOrders.h"
#include "Core/ThalassaStats.h"
#include "thalassa/bridge/bridge.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/replay_file.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/rts/rts.hpp"

DECLARE_CYCLE_STAT(TEXT("Simulation tick"), STAT_ThalassaSimTick, STATGROUP_Thalassa);

namespace
{
	constexpr std::uint32_t kReplayCheckpointInterval = 60;  // one state hash per simulated second
	constexpr double kTickSeconds = 1.0 / static_cast<double>(UThalassaWorldSubsystem::kTicksPerSecond);

	thalassa::core::PlayerId ToPlayer(int32 Id)
	{
		return thalassa::core::PlayerId{static_cast<std::uint32_t>(FMath::Max(Id, 0))};
	}
}

// --- Lifecycle ----------------------------------------------------------------------------------------------

bool UThalassaWorldSubsystem::SetNavMapFile(const FString& Path)
{
	SetNavMap(LoadThalassaNavMapFile(Path));
	return HasNavMap();
}

bool UThalassaWorldSubsystem::BakeNavMapFromLevel(const FThalassaNavBakeSettings& Settings)
{
	SetNavMap(BakeLevelNavMap(Settings));
	return HasNavMap();
}

std::shared_ptr<const thalassa::sim::nav::NavMap> UThalassaWorldSubsystem::BakeLevelNavMap(const FThalassaNavBakeSettings& Settings) const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		UE_LOG(LogThalassa, Warning, TEXT("Thalassa nav bake: the subsystem has no world"));
		return nullptr;
	}
	std::vector<double> Radii;
	if (Settings.UnitClassRadiiCm.IsEmpty())
	{
		// Data over code: one size class per unit size the content has (NavMap::create drops duplicates).
		for (const auto& Entry : thalassa::sim::GameData::builtin()->units())
		{
			if (Entry.second.footprint_half_x <= 0.0)  // buildings never walk: no size class of their own
			{
				Radii.push_back(Entry.second.radius);
			}
		}
	}
	else
	{
		for (const float RadiusCm : Settings.UnitClassRadiiCm)
		{
			Radii.push_back(thalassa::bridge::unreal_units_to_meters(static_cast<double>(RadiusCm)));
		}
	}
	const FThalassaNavBakeInput Input = CollectThalassaNavBakeInput(*World, Settings);
	std::shared_ptr<const thalassa::sim::nav::NavMap> Map = BakeThalassaNavMap(Input, Settings.CellSizeCm, std::move(Radii));
	if (Map)
	{
		UE_LOG(LogThalassa, Log, TEXT("Thalassa nav bake: %d x %d cells of %.0f cm, %d blockers, %d size classes, hash %016llx"),
		       Map->base().width(), Map->base().height(), Settings.CellSizeCm, Input.Blockers.Num(),
		       static_cast<int32>(Map->class_count()), static_cast<unsigned long long>(Map->hash()));
	}
	return Map;
}

bool UThalassaWorldSubsystem::ExportMapFile(const FString& Path, const FThalassaNavBakeSettings& NavSettings, float TreeRadiusCm)
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		UE_LOG(LogThalassa, Warning, TEXT("ExportMapFile: the subsystem has no world"));
		return false;
	}
	thalassa::sim::MapFile File{ToThalassaMapDef(CollectThalassaMapContent(*World), TreeRadiusCm), BakeLevelNavMap(NavSettings)};
	const thalassa::sim::SimWorld* Sim = ActiveSim();
	const std::shared_ptr<const thalassa::sim::GameData> Data = Sim ? Sim->game_data() : thalassa::sim::GameData::builtin();
	std::string Error;
	if (!thalassa::sim::validate_map(File.content, *Data, &Error))
	{
		UE_LOG(LogThalassa, Error, TEXT("ExportMapFile: the level's map is not valid: %s"), UTF8_TO_TCHAR(Error.c_str()));
		return false;
	}
	if (!File.nav_map)
	{
		UE_LOG(LogThalassa, Warning, TEXT("ExportMapFile: no nav map baked from the level; the server's units will walk straight lines"));
	}
	if (!SaveThalassaMapFile(Path, File))
	{
		return false;
	}
	const thalassa::sim::MapDef& Map = File.content;
	UE_LOG(LogThalassa, Log, TEXT("Map file %s: %d trees, %d units, %d shops, %d camps, %d lanes, %d hero starts, %d rune spots; map hash %016llx, nav hash %016llx"),
	       *Path, static_cast<int32>(Map.trees.size()), static_cast<int32>(Map.units.size()), static_cast<int32>(Map.shops.size()),
	       static_cast<int32>(Map.camps.size()), static_cast<int32>(Map.lanes.size()), static_cast<int32>(Map.hero_starts.size()),
	       static_cast<int32>(Map.rune_spots.size()), static_cast<unsigned long long>(thalassa::sim::map_hash(Map)),
	       static_cast<unsigned long long>(File.nav_map ? File.nav_map->hash() : 0));
	return true;
}

thalassa::sim::SimWorld* UThalassaWorldSubsystem::ActiveSim()
{
	return Recorder ? &Recorder->sim() : SimWorld.get();
}

const thalassa::sim::SimWorld* UThalassaWorldSubsystem::ActiveSim() const
{
	return Recorder ? &Recorder->sim() : SimWorld.get();
}

void UThalassaWorldSubsystem::ResetMatch(int64 RngSeed, bool bRecord)
{
	const std::uint64_t Seed = static_cast<std::uint64_t>(RngSeed);
	SimWorld.reset();
	Recorder.reset();
	if (bRecord)
	{
		Recorder = std::make_unique<thalassa::sim::ReplayRecorder>(Seed, kTickSeconds, kReplayCheckpointInterval);
		if (PendingGameData)
		{
			Recorder->set_game_data(PendingGameData);  // before the first tick; embedded in the replay
		}
		if (PendingNavMap)
		{
			Recorder->set_nav_map(PendingNavMap);  // before the first tick; embedded in the replay
		}
	}
	else
	{
		SimWorld = std::make_unique<thalassa::sim::SimWorld>(Seed);
		SimWorld->set_tick_duration_seconds(kTickSeconds);
		if (PendingGameData)
		{
			SimWorld->set_game_data(PendingGameData);
		}
		if (PendingNavMap)
		{
			SimWorld->set_nav_map(PendingNavMap);  // before the first tick
		}
	}
	ActiveSim()->set_events_enabled(true);
	AccumulatedSeconds = 0.0;
	TickSecondsTotal = 0.0;
	TickSecondsMax = 0.0;
	TimedTicks = 0;
	bMatchStarted = true;
	UE_LOG(LogThalassa, Log, TEXT("Local match started (seed %lld%s)"), RngSeed, bRecord ? TEXT(", recording") : TEXT(""));
}

void UThalassaWorldSubsystem::SetRuleSet(EThalassaRuleSet RuleSet)
{
	PendingGameData = RuleSet == EThalassaRuleSet::Rts ? thalassa::sim::GameData::builtin_rts() : nullptr;
}

EThalassaRuleSet UThalassaWorldSubsystem::GetRuleSet() const
{
	if (const thalassa::sim::SimWorld* Sim = ActiveSim())
	{
		return ThalassaRtsQueries::GetRuleSet(Sim);
	}
	return PendingGameData && PendingGameData->rule_set() == thalassa::sim::RuleSet::Rts ? EThalassaRuleSet::Rts
	                                                                                     : EThalassaRuleSet::Moba;
}

void UThalassaWorldSubsystem::Harvest(FThalassaEntityHandle Worker, FThalassaEntityHandle Target)
{
	(void)Submit(thalassa::sim::Command::harvest(Worker.ToEntity(), Target.ToEntity()));
}

void UThalassaWorldSubsystem::Train(FThalassaEntityHandle Building, int32 UnitDefId)
{
	if (UnitDefId > 0)
	{
		(void)Submit(thalassa::sim::Command::train(Building.ToEntity(), static_cast<std::uint32_t>(UnitDefId)));
	}
}

void UThalassaWorldSubsystem::Build(FThalassaEntityHandle Worker, int32 BuildingDefId, FVector Location)
{
	if (BuildingDefId > 0)
	{
		(void)Submit(thalassa::sim::Command::build(Worker.ToEntity(), static_cast<std::uint32_t>(BuildingDefId),
		                                           ThalassaConvert::ToSim(FVector(Location.X, Location.Y, 0.0))));
	}
}

void UThalassaWorldSubsystem::CancelProduction(FThalassaEntityHandle Building, int32 Slot)
{
	const std::uint32_t Raw = Slot < 0 ? thalassa::sim::Command::kCancelConstruction : static_cast<std::uint32_t>(Slot);
	(void)Submit(thalassa::sim::Command::cancel_production(Building.ToEntity(), Raw));
}

void UThalassaWorldSubsystem::SetRally(FThalassaEntityHandle Building, FVector Location, FThalassaEntityHandle Field)
{
	(void)Submit(thalassa::sim::Command::set_rally(Building.ToEntity(), ThalassaConvert::ToSim(FVector(Location.X, Location.Y, 0.0)),
	                                               Field.ToEntity()));
}

FThalassaEntityHandle UThalassaWorldSubsystem::SpawnStartingBase(int32 PlayerId, int32 Team, FVector Location)
{
	const thalassa::sim::SimWorld* Sim = ActiveSim();
	if (!Sim || PlayerId < 0)
	{
		return FThalassaEntityHandle();
	}
	const thalassa::sim::rts::StartingBase Base = thalassa::sim::rts::spawn_starting_base(
		Sim->world(), *Sim->game_data(), [this](const thalassa::sim::Command& Command) { return Submit(Command); },
		thalassa::core::PlayerId{static_cast<std::uint32_t>(PlayerId)}, Team, ThalassaConvert::ToSim(FVector(Location.X, Location.Y, 0.0)));
	UE_LOG(LogThalassa, Log, TEXT("Rts: player %d (team %d) starts with %d workers"), PlayerId, Team,
	       static_cast<int32>(Base.workers.size()));
	return FThalassaEntityHandle(Base.building);
}

void UThalassaWorldSubsystem::StartMatch(int64 RngSeed)
{
	ResetMatch(RngSeed, false);
}

void UThalassaWorldSubsystem::StartRecordedMatch(int64 RngSeed)
{
	ResetMatch(RngSeed, true);
}

bool UThalassaWorldSubsystem::SaveRecordedReplay(const FString& Path)
{
	if (!Recorder)
	{
		return false;
	}
	FPlatformFileManager::Get().GetPlatformFile().CreateDirectoryTree(*FPaths::GetPath(Path));
	return thalassa::sim::save_replay_file(ThalassaConvert::ToStdPath(Path), Recorder->finish());
}

int64 UThalassaWorldSubsystem::GetCurrentTick() const
{
	const thalassa::sim::SimWorld* Sim = ActiveSim();
	return Sim ? static_cast<int64>(Sim->ticks_simulated()) : 0;
}

int64 UThalassaWorldSubsystem::GetStateChecksum() const
{
	const thalassa::sim::SimWorld* Sim = ActiveSim();
	return Sim ? static_cast<int64>(thalassa::sim::world_checksum(*Sim)) : 0;
}

void UThalassaWorldSubsystem::SetLocalPlayer(int32 PlayerId, int32 Team)
{
	LocalPlayerId = PlayerId;
	LocalTeam = Team;
	SetVisionTeam(Team);
}

// --- Time ---------------------------------------------------------------------------------------------------

void UThalassaWorldSubsystem::RunOneTick()
{
	{
		SCOPE_CYCLE_COUNTER(STAT_ThalassaSimTick);
		const double Start = FPlatformTime::Seconds();
		if (Recorder)
		{
			Recorder->step();  // commands were already applied and logged by Submit()
		}
		else if (SimWorld)
		{
			SimWorld->tick(static_cast<thalassa::core::SimTick>(SimWorld->ticks_simulated()));
		}
		const double Spent = FPlatformTime::Seconds() - Start;
		TickSecondsTotal += Spent;
		TickSecondsMax = FMath::Max(TickSecondsMax, Spent);
		++TimedTicks;
	}
	OnSimTicked.Broadcast(GetCurrentTick());
}

void UThalassaWorldSubsystem::GetTickCost(float& OutMeanMs, float& OutMaxMs, int64& OutTicks) const
{
	OutTicks = TimedTicks;
	OutMeanMs = TimedTicks > 0 ? static_cast<float>(TickSecondsTotal / static_cast<double>(TimedTicks) * 1000.0) : 0.0f;
	OutMaxMs = static_cast<float>(TickSecondsMax * 1000.0);
}

int32 UThalassaWorldSubsystem::AdvanceTime(float RealSeconds)
{
	if (!ActiveSim() || bPaused)
	{
		return 0;
	}
	AccumulatedSeconds += static_cast<double>(FMath::Max(RealSeconds, 0.0f)) * static_cast<double>(TimeScale);
	bDrivenByRealTime = true;
	int32 Ran = 0;
	while (AccumulatedSeconds >= kTickSeconds && Ran < kMaxTicksPerFrame)
	{
		RunOneTick();
		AccumulatedSeconds -= kTickSeconds;
		++Ran;
	}
	if (Ran == kMaxTicksPerFrame && AccumulatedSeconds >= kTickSeconds)
	{
		AccumulatedSeconds = 0.0;  // fell behind (hitch, breakpoint): drop the debt instead of catching up forever
	}
	return Ran;
}

void UThalassaWorldSubsystem::Tick(float DeltaTime)
{
	(void)AdvanceTime(DeltaTime);
}

float UThalassaWorldSubsystem::GetTickAlpha() const
{
	if (!bDrivenByRealTime || bPaused || !ActiveSim())
	{
		return 1.0f;
	}
	return static_cast<float>(FMath::Clamp(AccumulatedSeconds / kTickSeconds, 0.0, 1.0));
}

TStatId UThalassaWorldSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UThalassaWorldSubsystem, STATGROUP_Tickables);
}

void UThalassaWorldSubsystem::SetPaused(bool bInPaused)
{
	bPaused = bInPaused;
	AccumulatedSeconds = 0.0;
}

void UThalassaWorldSubsystem::StepTicks(int32 Count)
{
	if (!ActiveSim())
	{
		return;
	}
	bDrivenByRealTime = false;
	for (int32 I = 0; I < Count; ++I)
	{
		RunOneTick();
	}
}

void UThalassaWorldSubsystem::SetTimeScale(float Scale)
{
	TimeScale = FMath::Clamp(Scale, 0.05f, 8.0f);
}

// --- Commands -----------------------------------------------------------------------------------------------

std::vector<thalassa::core::ecs::Entity> UThalassaWorldSubsystem::Submit(const thalassa::sim::Command& Command)
{
	if (Recorder)
	{
		return Recorder->submit(Command);  // logs it for the current tick, then SimWorld::submit
	}
	if (SimWorld)
	{
		return SimWorld->submit(Command);
	}
	return {};
}

void UThalassaWorldSubsystem::SubmitOrder(const std::optional<thalassa::sim::Command>& Order)
{
	if (Order)
	{
		(void)Submit(*Order);
	}
}

FThalassaEntityHandle UThalassaWorldSubsystem::SpawnUnitFromDef(int32 UnitDefId, FVector Position, int32 OwnerPlayerId,
                                                                 int32 Team)
{
	// The library treats an unknown unit_type as "explicit stats" (legacy spawns), which would silently create a
	// unit with default numbers: refuse unknown ids here instead.
	const thalassa::sim::SimWorld* Sim = ActiveSim();
	if (!Sim || UnitDefId <= 0 || Sim->game_data()->unit(static_cast<std::uint32_t>(UnitDefId)) == nullptr)
	{
		UE_LOG(LogThalassa, Warning, TEXT("SpawnUnitFromDef: unknown UnitDef %d (or no match running)"), UnitDefId);
		return FThalassaEntityHandle{};
	}
	const std::vector<thalassa::core::ecs::Entity> Spawned = Submit(thalassa::sim::Command::spawn_from_def(
		static_cast<std::uint32_t>(UnitDefId), ThalassaConvert::ToSim(Position), ToPlayer(OwnerPlayerId), Team));
	return Spawned.empty() ? FThalassaEntityHandle{} : FThalassaEntityHandle(Spawned[0]);
}

FThalassaEntityHandle UThalassaWorldSubsystem::SpawnUnit(FVector Position, int32 OwnerPlayerId, int32 Team,
                                                          float MaxHealth, float AttackDamage, float AttackRange,
                                                          float AttackCooldownSeconds)
{
	const thalassa::bridge::UnrealVector UnrealPos{Position.X, Position.Y, Position.Z};
	const std::vector<thalassa::core::ecs::Entity> Spawned = Submit(thalassa::bridge::build_spawn_command(
		UnrealPos, ToPlayer(OwnerPlayerId), Team, MaxHealth, AttackDamage, AttackRange,
		static_cast<thalassa::core::Scalar>(AttackCooldownSeconds)));
	return Spawned.empty() ? FThalassaEntityHandle{} : FThalassaEntityHandle(Spawned[0]);
}

FThalassaEntityHandle UThalassaWorldSubsystem::SpawnHeroUnit(FVector Position, int32 OwnerPlayerId, int32 Team,
                                                              float MaxHealth, float AttackDamage, float AttackRange,
                                                              float AttackCooldownSeconds,
                                                              EThalassaAttackKind AttackKind, float WindupSeconds,
                                                              float ProjectileSpeed)
{
	const thalassa::bridge::UnrealVector UnrealPos{Position.X, Position.Y, Position.Z};
	const std::vector<thalassa::core::ecs::Entity> Spawned = Submit(thalassa::bridge::build_hero_spawn_command(
		UnrealPos, ToPlayer(OwnerPlayerId), Team, MaxHealth, AttackDamage, AttackRange,
		static_cast<thalassa::core::Scalar>(AttackCooldownSeconds), AttackKind == EThalassaAttackKind::Melee,
		static_cast<thalassa::core::Scalar>(WindupSeconds), ProjectileSpeed));
	return Spawned.empty() ? FThalassaEntityHandle{} : FThalassaEntityHandle(Spawned[0]);
}

void UThalassaWorldSubsystem::MoveUnitTo(FThalassaEntityHandle Entity, FVector Destination, float Speed)
{
	SubmitOrder(ThalassaOrders::Move(Entity, Destination, Speed));
}

void UThalassaWorldSubsystem::AttackMoveUnitTo(FThalassaEntityHandle Entity, FVector Destination, float Speed)
{
	SubmitOrder(ThalassaOrders::Move(Entity, Destination, Speed, /*bAttackMove=*/true));
}

int32 UThalassaWorldSubsystem::IssueGroupMove(const TArray<FThalassaEntityHandle>& Units, FVector Center, float Speed,
                                              float SpacingCm, bool bAttackMove)
{
	const thalassa::sim::SimWorld* Sim = ActiveSim();
	if (!Sim)
	{
		return 0;
	}
	const std::vector<thalassa::sim::Command> Orders =
		ThalassaOrders::GroupMove(*Sim, Units, Center, Speed, SpacingCm, bAttackMove);
	for (const thalassa::sim::Command& Order : Orders)
	{
		(void)Submit(Order);
	}
	return static_cast<int32>(Orders.size());
}

void UThalassaWorldSubsystem::IssueAttack(FThalassaEntityHandle Attacker, FThalassaEntityHandle Target, float Speed)
{
	SubmitOrder(ThalassaOrders::Attack(Attacker, Target, Speed));
}

void UThalassaWorldSubsystem::CastAbility(FThalassaEntityHandle Caster, int32 Slot, FThalassaEntityHandle Target,
                                          FVector Position)
{
	SubmitOrder(ThalassaOrders::Cast(Caster, Slot, Target, Position));
}

void UThalassaWorldSubsystem::LearnAbility(FThalassaEntityHandle Hero, int32 Slot)
{
	SubmitOrder(ThalassaOrders::Learn(Hero, Slot));
}

void UThalassaWorldSubsystem::SetLoadout(FThalassaEntityHandle Hero, int32 PackedLoadout)
{
	SubmitOrder(ThalassaOrders::SetLoadout(Hero, PackedLoadout));
}

void UThalassaWorldSubsystem::BuyBack(FThalassaEntityHandle Hero)
{
	SubmitOrder(ThalassaOrders::BuyBack(Hero));
}

void UThalassaWorldSubsystem::GrantLevels(FThalassaEntityHandle Hero, int32 Levels)
{
	const thalassa::sim::SimWorld* Sim = ActiveSim();
	const thalassa::core::ecs::Entity Unit = Hero.ToEntity();
	if (!Sim || Levels <= 0 || !Sim->world().is_alive(Unit) ||
	    !Sim->world().has<thalassa::sim::components::Experience>(Unit))
	{
		return;
	}
	const thalassa::sim::components::Experience& Xp = Sim->world().get<thalassa::sim::components::Experience>(Unit);
	const std::vector<std::int32_t>& Table = Sim->game_data()->economy().level_xp;  // total XP to reach level 2, 3 ...
	const int32 MaxLevel = static_cast<int32>(Table.size()) + 1;
	const int32 Target = Levels >= MaxLevel - Xp.level ? MaxLevel : Xp.level + Levels;  // no overflow for "all levels"
	if (Target > Xp.level)
	{
		GrantExperience(Hero, Table[static_cast<std::size_t>(Target - 2)] - Xp.xp);
	}
}

void UThalassaWorldSubsystem::SetCheats(FThalassaEntityHandle Unit, bool bGodMode, bool bFreeSpells)
{
	namespace comp = thalassa::sim::components;
	const std::uint32_t Flags = (bGodMode ? comp::kCheatGodMode : 0u) | (bFreeSpells ? comp::kCheatFreeSpells : 0u);
	(void)Submit(thalassa::sim::Command::set_cheats(Unit.ToEntity(), Flags));
}

void UThalassaWorldSubsystem::GrantExperience(FThalassaEntityHandle Hero, int32 Amount)
{
	if (Amount > 0)
	{
		(void)Submit(thalassa::sim::Command::grant_experience(Hero.ToEntity(), static_cast<std::uint32_t>(Amount)));
	}
}

FThalassaEntityHandle UThalassaWorldSubsystem::SpawnTree(FVector Location, float RadiusCm)
{
	if (!(RadiusCm > 0.0f && RadiusCm <= 1000.0f))
	{
		return FThalassaEntityHandle();
	}
	const std::vector<thalassa::core::ecs::Entity> Made = Submit(thalassa::sim::Command::spawn_tree(
		ThalassaConvert::ToSim(FVector(Location.X, Location.Y, 0.0)),
		thalassa::bridge::unreal_units_to_meters(static_cast<double>(RadiusCm))));
	return Made.empty() ? FThalassaEntityHandle() : FThalassaEntityHandle(Made[0]);
}

FThalassaEntityHandle UThalassaWorldSubsystem::SpawnCamp(int32 CampDefId, FVector Location, float RadiusCm,
                                                          float FirstSpawnSeconds)
{
	if (CampDefId <= 0 || !(RadiusCm > 0.0f && RadiusCm <= 5000.0f))
	{
		return FThalassaEntityHandle();
	}
	const std::vector<thalassa::core::ecs::Entity> Made = Submit(thalassa::sim::Command::spawn_camp(
		static_cast<std::uint32_t>(CampDefId), ThalassaConvert::ToSim(FVector(Location.X, Location.Y, 0.0)),
		thalassa::bridge::unreal_units_to_meters(static_cast<double>(RadiusCm)),
		FirstSpawnSeconds < 0.0f ? -1.0 : static_cast<double>(FirstSpawnSeconds)));
	return Made.empty() ? FThalassaEntityHandle() : FThalassaEntityHandle(Made[0]);
}

FThalassaEntityHandle UThalassaWorldSubsystem::SpawnRuneSpot(int32 Kind, FVector Location)
{
	const std::vector<thalassa::core::ecs::Entity> Made = Submit(thalassa::sim::Command::spawn_rune_spot(
		static_cast<std::uint32_t>(FMath::Max(Kind, 0)), ThalassaConvert::ToSim(FVector(Location.X, Location.Y, 0.0))));
	return Made.empty() ? FThalassaEntityHandle() : FThalassaEntityHandle(Made[0]);
}

FThalassaEntityHandle UThalassaWorldSubsystem::SpawnRune(int32 RuneId, FVector Location)
{
	const std::vector<thalassa::core::ecs::Entity> Made = Submit(thalassa::sim::Command::spawn_rune(
		static_cast<std::uint32_t>(FMath::Max(RuneId, 0)), ThalassaConvert::ToSim(FVector(Location.X, Location.Y, 0.0))));
	return Made.empty() ? FThalassaEntityHandle() : FThalassaEntityHandle(Made[0]);
}

void UThalassaWorldSubsystem::ProtectBuilding(FThalassaEntityHandle Building, FThalassaEntityHandle Protector,
                                              bool bWhileAllStand)
{
	(void)Submit(thalassa::sim::Command::protect_building(
		Building.ToEntity(), Protector.ToEntity(),
		bWhileAllStand ? thalassa::sim::components::Building::kWhileAllAlive : thalassa::sim::components::Building::kWhileAnyAlive));
}

int32 UThalassaWorldSubsystem::SpawnMapContent(const FThalassaMapContent& Content, float TreeRadiusCm,
                                               TMap<const AThalassaMapMarker*, FThalassaEntityHandle>* OutUnits)
{
	const thalassa::sim::SimWorld* Sim = ActiveSim();
	if (!Sim)
	{
		UE_LOG(LogThalassa, Warning, TEXT("SpawnMapContent: no match running"));
		return 0;
	}
	// The same map a server loads from the exported file (ToThalassaMapDef), spawned by the same library code.
	TArray<const AThalassaMapMarker*> UnitMarkers;
	const thalassa::sim::MapDef Map = ToThalassaMapDef(Content, TreeRadiusCm, &UnitMarkers);
	const thalassa::sim::MapSpawnResult Made =
		thalassa::sim::spawn_map(Map, *Sim, [this](const thalassa::sim::Command& Command) { return Submit(Command); });

	TMap<const AThalassaMapMarker*, FThalassaEntityHandle> Units;
	for (int32 Index = 0; Index < UnitMarkers.Num(); ++Index)
	{
		const thalassa::core::ecs::Entity Unit = Made.units[static_cast<size_t>(Index)];
		if (Unit.is_valid())
		{
			Units.Add(UnitMarkers[Index], FThalassaEntityHandle(Unit));
		}
		else
		{
			UE_LOG(LogThalassa, Warning, TEXT("SpawnMapContent: unit marker %s (UnitDef %d) spawned nothing"),
			       *UnitMarkers[Index]->GetName(), UnitMarkers[Index]->UnitDefId);
		}
	}
	for (size_t Index = 0; Index < Made.camps.size(); ++Index)
	{
		if (!Made.camps[Index].is_valid())
		{
			UE_LOG(LogThalassa, Warning, TEXT("SpawnMapContent: camp %d (CampDef %u, %.1f m) spawned nothing"),
			       static_cast<int32>(Index), Map.camps[Index].camp_def, Map.camps[Index].radius);
		}
	}
	for (size_t Index = 0; Index < Made.rune_spots.size(); ++Index)
	{
		const thalassa::sim::MapRuneSpot& Spot = Map.rune_spots[Index];
		bool bReachable = true;
		if (Sim->nav_map())
		{
			const auto Cell = Sim->nav_map()->base().to_cell(Spot.position);
			bReachable = Cell.has_value() && Sim->nav_map()->base().free(*Cell);
		}
		if (!Made.rune_spots[Index].is_valid() || !bReachable)
		{
			UE_LOG(LogThalassa, Warning, TEXT("SpawnMapContent: rune spot %d (kind %u, %.1f / %.1f m) %s"), static_cast<int32>(Index),
			       Spot.kind, Spot.position.x, Spot.position.y, bReachable ? TEXT("spawned nothing") : TEXT("is on blocked ground"));
		}
	}
	for (int32 Index = 0; Index < Content.Lanes.Num(); ++Index)
	{
		if (!Made.lanes[static_cast<size_t>(Index)].is_valid())
		{
			UE_LOG(LogThalassa, Warning, TEXT("SpawnMapContent: lane %s (WaveDef %d) made no lane"),
			       *Content.Lanes[Index]->GetName(), Content.Lanes[Index]->WaveDefId);
		}
	}
	if (OutUnits)
	{
		*OutUnits = MoveTemp(Units);
	}
	const int32 Created = static_cast<int32>(Made.created());
	UE_LOG(LogThalassa, Log, TEXT("Map content: %d trees, %d markers, %d lanes -> %d entities (map hash %016llx)"),
	       Content.Trees.Num(), Content.Markers.Num(), Content.Lanes.Num(), Created,
	       static_cast<unsigned long long>(thalassa::sim::map_hash(Map)));
	return Created;
}

int32 UThalassaWorldSubsystem::SpawnMapFromLevel(float TreeRadiusCm)
{
	const UWorld* World = GetWorld();
	return World ? SpawnMapContent(CollectThalassaMapContent(*World), TreeRadiusCm) : 0;
}

FThalassaEntityHandle UThalassaWorldSubsystem::SpawnShop(FVector Location, int32 Kinds, float RadiusCm, int32 Team)
{
	if (Kinds <= 0 || Team < -1)
	{
		return FThalassaEntityHandle();
	}
	const std::vector<thalassa::core::ecs::Entity> Made = Submit(thalassa::sim::Command::spawn_shop(
		ThalassaConvert::ToSim(Location), static_cast<std::uint32_t>(Kinds),
		thalassa::bridge::unreal_units_to_meters(static_cast<double>(RadiusCm)), Team));
	return Made.empty() ? FThalassaEntityHandle() : FThalassaEntityHandle(Made[0]);
}

void UThalassaWorldSubsystem::BuyItem(FThalassaEntityHandle Hero, int32 ItemId)
{
	SubmitOrder(ThalassaOrders::BuyItem(Hero, ItemId));
}

void UThalassaWorldSubsystem::SellItem(FThalassaEntityHandle Hero, int32 Slot)
{
	SubmitOrder(ThalassaOrders::SellItem(Hero, Slot));
}

void UThalassaWorldSubsystem::MoveItem(FThalassaEntityHandle Hero, int32 FromSlot, int32 ToSlot)
{
	SubmitOrder(ThalassaOrders::MoveItem(Hero, FromSlot, ToSlot));
}

void UThalassaWorldSubsystem::DropItem(FThalassaEntityHandle Hero, int32 Slot, FVector Location)
{
	SubmitOrder(ThalassaOrders::DropItem(Hero, Slot, Location));
}

void UThalassaWorldSubsystem::GiveItem(FThalassaEntityHandle Hero, int32 Slot, FThalassaEntityHandle Receiver)
{
	SubmitOrder(ThalassaOrders::GiveItem(Hero, Slot, Receiver));
}

void UThalassaWorldSubsystem::PickUpItem(FThalassaEntityHandle Hero, FThalassaEntityHandle GroundItem)
{
	SubmitOrder(ThalassaOrders::PickUpItem(Hero, GroundItem));
}

void UThalassaWorldSubsystem::OrderCourier(FThalassaEntityHandle Courier, EThalassaCourierOrder Order)
{
	SubmitOrder(ThalassaOrders::Courier(Courier, Order));
}

void UThalassaWorldSubsystem::UseItem(FThalassaEntityHandle Hero, int32 Slot, FThalassaEntityHandle Target, FVector Position)
{
	SubmitOrder(ThalassaOrders::UseItem(Hero, Slot, Target, Position));
}

void UThalassaWorldSubsystem::ApplyModifier(FThalassaEntityHandle Target, int32 ModifierId, FThalassaEntityHandle Source,
                                            float Seconds)
{
	if (ModifierId <= 0)
	{
		return;
	}
	(void)Submit(thalassa::sim::Command::apply_modifier(Target.ToEntity(), static_cast<std::uint32_t>(ModifierId),
	                                                    Source.ToEntity(), static_cast<thalassa::core::Scalar>(FMath::Max(Seconds, 0.0f))));
}

TArray<FThalassaSimEvent> UThalassaWorldSubsystem::DrainSimEvents()
{
	thalassa::sim::SimWorld* Sim = ActiveSim();
	return Sim ? ThalassaSimEvents::Convert(Sim->drain_events()) : TArray<FThalassaSimEvent>();
}

// --- Queries ------------------------------------------------------------------------------------------------

bool UThalassaWorldSubsystem::IsEntityAlive(FThalassaEntityHandle Entity) const
{
	return ThalassaSimQueries::IsAlive(ActiveSim(), Entity);
}

FTransform UThalassaWorldSubsystem::GetEntityTransform(FThalassaEntityHandle Entity) const
{
	return ThalassaSimQueries::GetTransform(ActiveSim(), Entity);
}

void UThalassaWorldSubsystem::GetEntityHealth(FThalassaEntityHandle Entity, float& OutCurrent, float& OutMax,
                                               bool& bOutFound) const
{
	bOutFound = ThalassaSimQueries::GetHealth(ActiveSim(), Entity, OutCurrent, OutMax);
}

void UThalassaWorldSubsystem::GetEntityOwnership(FThalassaEntityHandle Entity, int32& OutOwnerPlayer, int32& OutTeam,
                                                  bool& bOutFound) const
{
	bOutFound = ThalassaSimQueries::GetOwnership(ActiveSim(), Entity, OutOwnerPlayer, OutTeam);
}

FThalassaEntityInfo UThalassaWorldSubsystem::GetEntityInfo(FThalassaEntityHandle Entity) const
{
	return ThalassaSimQueries::GetEntityInfo(ActiveSim(), Entity);
}

TArray<FThalassaEntityHandle> UThalassaWorldSubsystem::GetAllEntities() const
{
	return ThalassaSimQueries::GetAllEntities(ActiveSim());
}

TArray<FThalassaEntityHandle> UThalassaWorldSubsystem::GetEntitiesInRadius(FVector Center, float Radius) const
{
	return ThalassaSimQueries::GetEntitiesInRadius(ActiveSim(), Center, Radius);
}

FThalassaPlayerStatus UThalassaWorldSubsystem::GetPlayerStatus(int32 PlayerId) const
{
	return ThalassaSimQueries::GetPlayerStatus(ActiveSim(), PlayerId);
}

TArray<FThalassaPlayerStatus> UThalassaWorldSubsystem::GetScoreboard() const
{
	return ThalassaSimQueries::GetScoreboard(ActiveSim());
}

TArray<FThalassaUnitDefInfo> UThalassaWorldSubsystem::GetUnitDefs() const
{
	return ThalassaSimQueries::GetUnitDefs(ActiveSim());
}

TArray<FThalassaItemDefInfo> UThalassaWorldSubsystem::GetItemDefs() const
{
	return ThalassaSimQueries::GetItemDefs(ActiveSim());
}

TArray<FThalassaModifierInfo> UThalassaWorldSubsystem::GetModifierDefs() const
{
	return ThalassaSimQueries::GetModifierDefs(ActiveSim());
}
