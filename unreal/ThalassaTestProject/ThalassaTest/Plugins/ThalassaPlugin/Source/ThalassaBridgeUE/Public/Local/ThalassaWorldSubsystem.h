#pragma once

#include <memory>
#include <optional>

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Tickable.h"

#include "Core/ThalassaEntityHandle.h"
#include "Core/ThalassaNavMapBake.h"
#include "Core/ThalassaPlayerStatus.h"
#include "Core/ThalassaSimEvents.h"
#include "Core/ThalassaSimQueries.h"
#include "Core/ThalassaRtsQueries.h"
#include "Core/ThalassaSimSource.h"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"

#include "ThalassaWorldSubsystem.generated.h"

class AThalassaMapMarker;
struct FThalassaMapContent;

// UThalassaWorldSubsystem: a LOCAL match (single player, sandbox, tests). One per UWorld; owns a
// thalassa::sim::SimWorld (or a ReplayRecorder that owns one when recording) and ticks it at a fixed 60 Hz.
//
// Time: Unreal's DeltaTime (times GetTimeScale()) feeds an accumulator; every full 1/60 s runs exactly one
// simulation tick (at most kMaxTicksPerFrame per frame). Pausing, single-stepping and the time scale only decide
// WHEN ticks run, never what a tick does, so the match stays deterministic and its replay identical.
//
// Commands are applied immediately (between ticks) with SimWorld::submit, exactly like ReplayRecorder::submit: same
// result as passing them to the next tick (spawning from a UnitDef, casting, learning, modifiers; with a nav map, move
// orders are routed by that tick), so a local match equals its replay. The simulation decides legality (mana,
// cooldowns, ranges ...); a refused command changes nothing.
//
// Networked play goes through UThalassaNetClientSubsystem instead; replays through UThalassaReplaySubsystem.
// All three implement IThalassaSimSource, which is what presentation code uses.
UCLASS()
class THALASSABRIDGEUE_API UThalassaWorldSubsystem : public UTickableWorldSubsystem, public IThalassaSimSource
{
	GENERATED_BODY()

public:
	static constexpr int32 kTicksPerSecond = 60;
	static constexpr int32 kMaxTicksPerFrame = 8;  // a long hitch drops time instead of spiralling

	// --- UTickableWorldSubsystem -----------------------------------------------------------------------------
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override { return bMatchStarted; }

	// --- IThalassaSimSource ----------------------------------------------------------------------------------
	virtual const thalassa::sim::SimWorld* GetPresentedSim() const override { return ActiveSim(); }
	virtual TArray<FThalassaSimEvent> DrainPresentationEvents() override { return DrainSimEvents(); }
	virtual int32 GetSourcePriority() const override { return kSourcePriorityLocal; }
	virtual int32 GetViewerPlayerId() const override { return LocalPlayerId; }
	virtual int32 GetViewerTeam() const override { return LocalTeam; }
	virtual int32 GetVisionTeam() const override { return VisionTeam; }
	// The accumulator's share of a tick while real time drives the match (AdvanceTime); 1 when paused or stepped
	// by hand (StepTicks), so a frame step shows exactly the tick it ran.
	virtual float GetTickAlpha() const override;

	// Broadcast after every simulation tick (Tick = ticks simulated so far), whether real time, StepTicks or a frame
	// that runs several ticks drove it. A listener's commands go into the match right there (SimWorld::submit), so
	// scripted orders keyed to ticks (a sandbox scenario's wave at tick 600) happen at the same tick whatever the
	// frame rate. Native only; listeners must not start a new match from it.
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnSimTicked, int64 /*Tick*/);
	FOnSimTicked OnSimTicked;

	// --- Match lifecycle -------------------------------------------------------------------------------------
	// Which game the next match plays (docs/rule_sets.md): Moba (default) = the built-in Dota data, Rts = the built-in
	// Rts data (docs/rts.md). Match setup like the nav map: set it before StartMatch / StartRecordedMatch.
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	void SetRuleSet(EThalassaRuleSet RuleSet);

	// The rule set of the running match (else of the next one).
	UFUNCTION(BlueprintPure, Category = "Thalassa")
	EThalassaRuleSet GetRuleSet() const;

	// (Re)creates the simulation from scratch with the given seed.
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	void StartMatch(int64 RngSeed);

	// Same, but every command and tick goes through a ReplayRecorder so the match can be saved as a .thr replay.
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	void StartRecordedMatch(int64 RngSeed);

	// Writes the recording so far (directories are created). The match keeps running. False if not recording.
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	bool SaveRecordedReplay(const FString& Path);

	UFUNCTION(BlueprintPure, Category = "Thalassa")
	bool IsRecording() const { return Recorder != nullptr; }

	UFUNCTION(BlueprintPure, Category = "Thalassa")
	bool IsMatchRunning() const { return bMatchStarted; }

	// Ticks simulated since the match started (0 before).
	UFUNCTION(BlueprintPure, Category = "Thalassa")
	int64 GetCurrentTick() const;

	// Hash of the whole match state (the checksum replays and desync checks use): equal values mean bit-identical
	// worlds. 0 before a match starts.
	UFUNCTION(BlueprintPure, Category = "Thalassa")
	int64 GetStateChecksum() const;

	// What the simulation costs on this machine since the match started: the mean and the longest tick (real seconds
	// of the game thread, recording included; `stat Thalassa` shows it live as "Simulation tick").
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	void GetTickCost(float& OutMeanMs, float& OutMaxMs, int64& OutTicks) const;

	// --- Navigation map: configuration of the NEXT StartMatch, kept for later matches until changed -------------
	// Without one, units walk straight lines and nothing blocks them.

	// From a file (see ThalassaNavMapFile.h). False (and no map) if unreadable.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Nav")
	bool SetNavMapFile(const FString& Path);

	// Baked from this subsystem's world: tagged floor = extent, tagged walls = blocked cells (ThalassaNavMapBake.h).
	// Empty Settings.UnitClassRadiiCm = every distinct UnitDef radius of the GameData. False (and no map) if the level
	// has no bounds actor or the grid would be too large.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Nav")
	bool BakeNavMapFromLevel(const FThalassaNavBakeSettings& Settings);

	// The nav map BakeNavMapFromLevel would set, without setting it (null: see there).
	std::shared_ptr<const thalassa::sim::nav::NavMap> BakeLevelNavMap(const FThalassaNavBakeSettings& Settings) const;

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Nav")
	void ClearNavMap() { PendingNavMap.reset(); }

	UFUNCTION(BlueprintPure, Category = "Thalassa|Nav")
	bool HasNavMap() const { return PendingNavMap != nullptr; }

	void SetNavMap(std::shared_ptr<const thalassa::sim::nav::NavMap> Map) { PendingNavMap = std::move(Map); }

	// Which player the local view belongs to (HUD, colors). Does not change the simulation. Also resets the fog view
	// to that team (SetVisionTeam).
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	void SetLocalPlayer(int32 PlayerId, int32 Team);

	// Whose fog of war the view draws (IThalassaSimSource::GetVisionTeam): a team id, or -1 for everything (sandbox /
	// debugging). Presentation only; the local team's by default.
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	void SetVisionTeam(int32 Team) { VisionTeam = Team < 0 ? ThalassaSimQueries::kVisionAll : Team; }

	UFUNCTION(BlueprintPure, Category = "Thalassa")
	int32 GetLocalPlayerId() const { return LocalPlayerId; }

	UFUNCTION(BlueprintPure, Category = "Thalassa")
	int32 GetLocalTeam() const { return LocalTeam; }

	// --- Time control (sandbox / debugging; deterministic, see the class comment) ----------------------------
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Time")
	void SetPaused(bool bInPaused);

	UFUNCTION(BlueprintPure, Category = "Thalassa|Time")
	bool IsPaused() const { return bPaused; }

	// Runs Count ticks now (works while paused: frame stepping).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Time")
	void StepTicks(int32 Count = 1);

	// 1 = real time; clamped to [0.05, 8].
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Time")
	void SetTimeScale(float Scale);

	UFUNCTION(BlueprintPure, Category = "Thalassa|Time")
	float GetTimeScale() const { return TimeScale; }

	// Feeds RealSeconds (times the time scale) into the accumulator and runs the ticks that are due; returns how
	// many ran. Tick() calls this with Unreal's DeltaTime; tests call it directly.
	int32 AdvanceTime(float RealSeconds);

	// --- Commands ---------------------------------------------------------------------------------------------
	// A unit from the match's GameData (stats, abilities, bounty ... all come from the UnitDef). Heroes also get a
	// wallet for their player. Invalid handle if the def id is unknown or no match runs.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	FThalassaEntityHandle SpawnUnitFromDef(int32 UnitDefId, FVector Position, int32 OwnerPlayerId, int32 Team);

	// Legacy: a unit with explicit stats (no UnitDef). Kept for quick demos and tests; prefer SpawnUnitFromDef.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	FThalassaEntityHandle SpawnUnit(FVector Position, int32 OwnerPlayerId, int32 Team, float MaxHealth,
	                                 float AttackDamage, float AttackRange, float AttackCooldownSeconds);

	// Legacy: SpawnUnit plus a windup/release attack profile. ProjectileSpeed in Unreal units/s (Ranged only).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	FThalassaEntityHandle SpawnHeroUnit(FVector Position, int32 OwnerPlayerId, int32 Team, float MaxHealth,
	                                    float AttackDamage, float AttackRange, float AttackCooldownSeconds,
	                                    EThalassaAttackKind AttackKind, float WindupSeconds, float ProjectileSpeed);

	// A move order (Dota's right-click on the ground): walks past enemies, attacks nothing until it arrives.
	// Speed in Unreal units/s; units created from a UnitDef use the def's move speed instead.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	void MoveUnitTo(FThalassaEntityHandle Entity, FVector Destination, float Speed);

	// An attack-move (Dota's A + click): walks there, stops to fight the enemies that come within its acquisition
	// range, then walks on (lane creeps, scripted fights, the attack-move key).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	void AttackMoveUnitTo(FThalassaEntityHandle Entity, FVector Destination, float Speed);

	// Every unit gets its own spot in rings around Center (SpacingCm apart); bAttackMove: attack-move orders. Returns
	// the number of orders.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	int32 IssueGroupMove(const TArray<FThalassaEntityHandle>& Units, FVector Center, float Speed, float SpacingCm = 120.0f,
	                     bool bAttackMove = false);

	// Attacker pursues Target until it is in attack range, then fights it.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	void IssueAttack(FThalassaEntityHandle Attacker, FThalassaEntityHandle Target, float Speed);

	// Casts ability Slot (0..3) aimed at Target (invalid handle for none) and/or Position. A refused cast does
	// nothing; an AbilityFailed event says why.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	void CastAbility(FThalassaEntityHandle Caster, int32 Slot, FThalassaEntityHandle Target, FVector Position);

	// Spends one skill point of Hero on Slot (hero level gates apply).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	void LearnAbility(FThalassaEntityHandle Hero, int32 Slot);

	// A spellbook hero's four slots (docs/arcanist_abilities.md): PackedLoadout = per slot a book index, 4 bits each
	// (ThalassaSpellbook::LoadoutWithSpellInSlot builds one). Applied at once in the base or while dead, else queued for
	// the base; a refused loadout changes nothing (LoadoutFailed).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	void SetLoadout(FThalassaEntityHandle Hero, int32 PackedLoadout);

	// A dead hero pays to come back at once (docs/respawn.md); refused alive, on cooldown or without the gold (BuybackFailed).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	void BuyBack(FThalassaEntityHandle Hero);

	// Gives Hero Amount XP (levels and skill points follow): for scenarios and tests (a server-issued command; the net
	// client cannot send it).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	void GrantExperience(FThalassaEntityHandle Hero, int32 Amount);

	// Levels Hero up by Levels (at most to the XP table's last level, Dota's 30) with exactly the XP those levels need.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	void GrantLevels(FThalassaEntityHandle Hero, int32 Levels);

	// Cheats on Unit (docs/cheats.md), replacing its previous ones: god mode (takes no damage), free spells (abilities
	// and item actives cost no mana and start no cooldown). A server-issued command like GrantExperience: local
	// matches (sandbox, tests) only; the net client cannot send it.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	void SetCheats(FThalassaEntityHandle Unit, bool bGodMode, bool bFreeSpells);

	// --- Items (thalassa/sim/items.hpp; refused commands change nothing, an ItemFailed event says why) ---------
	// A shop at Location (map setup): Kinds bits 1 = base shop of Team, 2 = NPC shopkeeper (Team -1 = every team);
	// heroes within RadiusCm trade there. Returns the shop entity (invalid if the arguments are bad).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Items")
	FThalassaEntityHandle SpawnShop(FVector Location, int32 Kinds, float RadiusCm = 700.0f, int32 Team = -1);

	// Hero buys ItemId (an ItemDef id): at a shop in range into its slots (inventory, then backpack), else (also away
	// from a shop, or dead) what the base shop sells into the stash.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Items")
	void BuyItem(FThalassaEntityHandle Hero, int32 ItemId);

	// Hero sells the item in Slot: 0-5 inventory, 6-8 backpack (at a shop in range), 9-14 its stash (anywhere).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Items")
	void SellItem(FThalassaEntityHandle Hero, int32 Slot);

	// Swaps two of Hero's item slots (0-8); an item leaving the backpack works after a short wait.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Items")
	void MoveItem(FThalassaEntityHandle Hero, int32 FromSlot, int32 ToSlot);

	// Uses the active item in inventory Slot (0-5), aimed at Target (invalid handle for none) and/or Position.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Items")
	void UseItem(FThalassaEntityHandle Hero, int32 Slot, FThalassaEntityHandle Target, FVector Position);

	// Item orders (docs/shop.md): Hero walks within reach, then drops the item of Slot (0-8) at Location, gives it to
	// Receiver (its courier / another hero of the same player), or picks up the item on the ground GroundItem. Refused:
	// an ItemFailed event says why.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Items")
	void DropItem(FThalassaEntityHandle Hero, int32 Slot, FVector Location);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Items")
	void GiveItem(FThalassaEntityHandle Hero, int32 Slot, FThalassaEntityHandle Receiver);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Items")
	void PickUpItem(FThalassaEntityHandle Hero, FThalassaEntityHandle GroundItem);

	// A courier order (docs/courier.md): Deliver (stash -> the hero -> home) or Return (home). Refused (nothing to
	// deliver, no hero, a dead courier): a CourierFailed event says why.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Items")
	void OrderCourier(FThalassaEntityHandle Courier, EThalassaCourierOrder Order);

	// --- Map content (docs/dota_map.md; map setup, server-issued commands) ---------------------------------------
	// A tree at Location (blocks paths, has no health; cut by Quelling Blade and tree-clearing spells). Invalid handle
	// if RadiusCm is not in (0, 1000] or no match runs.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Map")
	FThalassaEntityHandle SpawnTree(FVector Location, float RadiusCm = 60.0f);

	// Building is invulnerable while Protector stands (Dota's tower tiers). bWhileAllStand applies to all of
	// Building's protectors: invulnerable while ALL of them stand instead of while ANY does.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Map")
	void ProtectBuilding(FThalassaEntityHandle Building, FThalassaEntityHandle Protector, bool bWhileAllStand = false);

	// A neutral camp at Location (docs/neutral_creeps.md): CampDefId's creeps (a GameData CampDef) spawn there while
	// no unit stands within RadiusCm, first after FirstSpawnSeconds (negative: on the GameData schedule, Dota's 1:00 of
	// match time; 0: at once), then every neutral_respawn_seconds. Invalid handle for an unknown camp, a radius outside
	// (0, 5000] or no match running.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Map")
	FThalassaEntityHandle SpawnCamp(int32 CampDefId, FVector Location, float RadiusCm = 300.0f, float FirstSpawnSeconds = -1.0f);

	// Runes (docs/runes.md). A spot of Kind (1 river, 2 bounty) where the GameData schedule puts runes, and one rune
	// (RuneDef id) right now. Invalid handle for an unknown kind / rune or no match running.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Map")
	FThalassaEntityHandle SpawnRuneSpot(int32 Kind, FVector Location);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Map")
	FThalassaEntityHandle SpawnRune(int32 RuneId, FVector Location);

	// Spawns a level's map content (Core/ThalassaMapContent.h) into the match: ToThalassaMapDef + sim::spawn_map, the
	// code a dedicated server uses for a map file, in this order: trees, unit markers, their protections, shops, camps (on
	// the schedule), lanes (Command::AddLanePoint, numbered per team in the content's order: the simulation sends their
	// waves on the GameData schedule). Hero starts are for the game mode / scenario. OutUnits (optional) receives each
	// unit marker's entity. Returns the number of entities created.
	int32 SpawnMapContent(const FThalassaMapContent& Content, float TreeRadiusCm = 60.0f,
	                      TMap<const AThalassaMapMarker*, FThalassaEntityHandle>* OutUnits = nullptr);

	// CollectThalassaMapContent(this world) + SpawnMapContent.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Map")
	int32 SpawnMapFromLevel(float TreeRadiusCm = 60.0f);

	// Writes this world's map as a map file (Core/ThalassaMapFile.h, docs/map_file.md) for the dedicated server's --map:
	// its content (ToThalassaMapDef with TreeRadiusCm) and its nav map baked with NavSettings. Pass the settings a match on
	// this level uses (AThalassaMatchGameMode::NavBake / TreeRadiusCm; the console command thalassa.map.export does), so the
	// file holds the map its players draw. False (logged) if the content does not pass sim::validate_map against the
	// match's GameData (the built-in one without a match) or the file cannot be written.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Map")
	bool ExportMapFile(const FString& Path, const FThalassaNavBakeSettings& NavSettings, float TreeRadiusCm = 60.0f);

	// --- The Rts rule set (docs/rts.md; the simulation decides, a refusal emits RtsOrderFailed) ----------------
	// Worker gathers from the resource field Target (or delivers its load to the drop-off Target).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Rts")
	void Harvest(FThalassaEntityHandle Worker, FThalassaEntityHandle Target);

	// Building queues UnitDefId (paid now).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Rts")
	void Train(FThalassaEntityHandle Building, int32 UnitDefId);

	// Worker walks to Location and builds BuildingDefId there (paid when it starts).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Rts")
	void Build(FThalassaEntityHandle Worker, int32 BuildingDefId, FVector Location);

	// Cancels Building's queue slot (refunded); Slot -1: the building itself while it is under construction.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Rts")
	void CancelProduction(FThalassaEntityHandle Building, int32 Slot);

	// Building's new units walk to Location, or harvest Field when it is a resource field.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Rts")
	void SetRally(FThalassaEntityHandle Building, FVector Location, FThalassaEntityHandle Field);

	// A player's start (StarCraft 2; thalassa::sim::rts::spawn_starting_base): the rules' start building at Location
	// and its workers, sent to the nearest resource fields. Returns the building (invalid: no match / no start rules).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Rts")
	FThalassaEntityHandle SpawnStartingBase(int32 PlayerId, int32 Team, FVector Location);

	// Puts a status effect (a ModifierDef id: poison, slow, stun ...) on Target. Seconds 0 = the def's default.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Commands")
	void ApplyModifier(FThalassaEntityHandle Target, int32 ModifierId, FThalassaEntityHandle Source, float Seconds = 0.0f);

	// Simulation events since the last call, oldest first (see IThalassaSimSource: one consumer only).
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	TArray<FThalassaSimEvent> DrainSimEvents();

	// --- Presentation queries (read-only; see ThalassaSimQueries) ---------------------------------------------
	UFUNCTION(BlueprintPure, Category = "Thalassa|Queries")
	bool IsEntityAlive(FThalassaEntityHandle Entity) const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Queries")
	FTransform GetEntityTransform(FThalassaEntityHandle Entity) const;

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Queries")
	void GetEntityHealth(FThalassaEntityHandle Entity, float& OutCurrent, float& OutMax, bool& bOutFound) const;

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Queries")
	void GetEntityOwnership(FThalassaEntityHandle Entity, int32& OutOwnerPlayer, int32& OutTeam, bool& bOutFound) const;

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Queries")
	FThalassaEntityInfo GetEntityInfo(FThalassaEntityHandle Entity) const;

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Queries")
	TArray<FThalassaEntityHandle> GetAllEntities() const;

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Queries")
	TArray<FThalassaEntityHandle> GetEntitiesInRadius(FVector Center, float Radius) const;

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Queries")
	FThalassaPlayerStatus GetPlayerStatus(int32 PlayerId) const;

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Queries")
	TArray<FThalassaPlayerStatus> GetScoreboard() const;

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Queries")
	TArray<FThalassaUnitDefInfo> GetUnitDefs() const;

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Queries")
	TArray<FThalassaModifierInfo> GetModifierDefs() const;

	// The match's item table (what shops sell), ordered by id.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Queries")
	TArray<FThalassaItemDefInfo> GetItemDefs() const;

	// An order of a player (Core/ThalassaOrders.h); the simulation decides whether it is legal. Nothing = no order.
	void SubmitOrder(const std::optional<thalassa::sim::Command>& Order);

private:
	// The world being simulated: the recorder's when recording, else SimWorld. Null before a match starts.
	thalassa::sim::SimWorld* ActiveSim();
	const thalassa::sim::SimWorld* ActiveSim() const;
	// Applies a command now with SimWorld::submit (as if passed to the next tick; logs it when recording).
	std::vector<thalassa::core::ecs::Entity> Submit(const thalassa::sim::Command& Command);
	void ResetMatch(int64 RngSeed, bool bRecord);
	void RunOneTick();

	std::shared_ptr<const thalassa::sim::nav::NavMap> PendingNavMap;
	std::shared_ptr<const thalassa::sim::GameData> PendingGameData;  // SetRuleSet; null: the built-in (Moba) data
	std::unique_ptr<thalassa::sim::SimWorld> SimWorld;          // plain match
	std::unique_ptr<thalassa::sim::ReplayRecorder> Recorder;    // recorded match (owns its own SimWorld)
	bool bMatchStarted = false;
	bool bPaused = false;
	float TimeScale = 1.0f;
	double AccumulatedSeconds = 0.0;
	bool bDrivenByRealTime = false;  // the last ticks came from AdvanceTime, not StepTicks (see GetTickAlpha)
	double TickSecondsTotal = 0.0;   // GetTickCost
	double TickSecondsMax = 0.0;
	int64 TimedTicks = 0;
	int32 LocalPlayerId = 1;
	int32 LocalTeam = 0;
	int32 VisionTeam = 0;  // follows LocalTeam unless SetVisionTeam chose another view
};
