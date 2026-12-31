#pragma once

#include <memory>
#include <optional>

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Tickable.h"

#include "Core/ThalassaEntityHandle.h"
#include "Core/ThalassaPlayerStatus.h"
#include "Core/ThalassaSimEvents.h"
#include "Core/ThalassaSimSource.h"
#include "Net/ThalassaUeUdpTransport.h"  // complete type: UHT-generated code instantiates ~unique_ptr<FThalassaUeUdpTransport>
#include "thalassa/net/game_client.hpp"

#include "ThalassaNetClientSubsystem.generated.h"

UENUM(BlueprintType)
enum class EThalassaNetState : uint8
{
	Disconnected,  // not connected (never started, failed, timed out, or left)
	Connecting,    // Hello sent, waiting for the server's Welcome
	Joined,        // playing
	Rejected,      // the server refused us (wrong match id, full, version)
};

// UThalassaNetClientSubsystem: the NETWORKED counterpart of UThalassaWorldSubsystem.
// It does not simulate on its own authority. It joins a Thalassa dedicated server
// (thalassa_headless_server) over UDP and runs thalassa::net::GameClient:
//   - receives the server's authoritative command stream and replays it into a
//     confirmed world (bit-identical to the server's),
//   - predicts ahead with this player's own commands so input feels instant,
//   - corrects itself silently when the server disagrees.
// Everything you DRAW comes from the predicted world; Unreal only renders.
//
//   Connect("127.0.0.1", 27015, MatchId)   // from a game mode's BeginPlay
//   every frame: query transforms / drain events and update actors
//   IssueMoveCommand(...)                  // from player input
//
// Animation events (DrainSimEvents) are produced from the CONFIRMED world, so
// each arrives exactly once, but about one round trip after the predicted view
// shows its cause. That is the right trade for attack/hit/death animations.
//
// Not supported yet: reconnecting mid-match with a snapshot (a late joiner replays the full
// history), message fragmentation, clock re-sync.
//
// Compiles with UE 5.8 but not yet run in play; the
// Thalassa code underneath is covered by tests/thalassa_server/
// game_server_tests.cpp and dedicated_server_tests.cpp.
UCLASS()
class THALASSABRIDGEUE_API UThalassaNetClientSubsystem : public UTickableWorldSubsystem, public IThalassaSimSource
{
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override { return Client != nullptr; }
	virtual void Deinitialize() override;

	// --- IThalassaSimSource (the PREDICTED world; events come from the confirmed one) -------------------------
	virtual const thalassa::sim::SimWorld* GetPresentedSim() const override { return PredictedWorld(); }
	virtual TArray<FThalassaSimEvent> DrainPresentationEvents() override { return DrainSimEvents(); }
	virtual int32 GetSourcePriority() const override { return kSourcePriorityNet; }
	virtual int32 GetViewerPlayerId() const override { return GetLocalPlayerId(); }
	virtual int32 GetViewerTeam() const override { return GetLocalTeam(); }
	virtual float GetTickAlpha() const override;

	// --- Connection --------------------------------------------------------
	// Starts joining `MatchId` on the server at Host:Port. Returns false only if
	// the socket could not be created / the host not resolved (OutError in the
	// log); the actual join result arrives asynchronously (GetNetState()). SeatToken: our seat in a match made by
	// matchmaking (docs/matchmaking.md), 0 otherwise.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool Connect(const FString& Host, int32 Port, int32 MatchId, int64 SeatToken = 0);

	// Optional: the match's navigation map (see ThalassaNavMapFile.h). Call BEFORE Connect; the server
	// rejects the join (NavMismatch) if its map differs. Returns false if the file is unreadable.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool SetNavMapFile(const FString& Path);

	// Optional: the match's map file (Core/ThalassaMapFile.h; what the server was started with, --map). Call BEFORE
	// Connect: sets the nav map from the file and presents its map hash (the server rejects the join with MapMismatch if it
	// hosts another map). Returns false (and changes nothing) if the file is unreadable.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool SetMapFile(const FString& Path);

	// The same from memory: the nav map and the map content hash (sim::map_hash) the client presents, e.g. both made from
	// the open level (AThalassaNetMatchGameMode). Call BEFORE Connect.
	void SetMap(std::shared_ptr<const thalassa::sim::nav::NavMap> InNavMap, std::uint64_t InMapHash);

	// Desync detection (docs/online_match.md): the first tick where the server's state hash differed from this client's
	// confirmed world (-1: none so far), and how many hashes were compared. Logged as an error when it happens.
	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	int64 GetDesyncTick() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	int64 GetStateHashesChecked() const;

	// Why the last Connect failed (empty: it did not fail), e.g. "cannot connect to 172:27015: cannot resolve '172'".
	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	FString GetLastConnectError() const { return LastConnectError; }

	// The world the server has confirmed (every tick final; behind the presented, predicted one by about a round trip):
	// what decides a match's result. Null until joined.
	const thalassa::sim::SimWorld* GetConfirmedSim() const;

	// The server ended the match (MatchEnded; docs/online_match.md): true with the winning team (-1: none) and whether it
	// was abandoned (every player left) rather than decided (an ancient fell).
	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	bool GetMatchEnd(int32& OutWinnerTeam, bool& bOutAbandoned) const;

	// Writes this client's replay of the match so far (GameClient::export_replay: the confirmed ticks). False if not
	// joined or the file cannot be written.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool SaveReplay(const FString& Path) const;

	// Leaves politely (the server also drops silent clients on its own).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	void Disconnect();

	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	EThalassaNetState GetNetState() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	bool IsJoined() const { return GetNetState() == EThalassaNetState::Joined; }

	// Joined, but the match stands still until the other players have loaded.
	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	bool IsWaitingForPlayers() const { return Client && Client->waiting_for_players(); }

	// Valid once joined: the server assigns these from the lobby's seats, or without a lobby in join order (first client
	// is player 1 / team 0, second is player 2 / team 1).
	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	int32 GetLocalPlayerId() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	int32 GetLocalTeam() const;

	// One line for an on-screen debug overlay: state, ids, ping, ticks.
	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	FString GetStatusText() const;

	// Smoothed round-trip time in milliseconds (0 until measured).
	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	float GetPingMs() const;

	// How far the drawn (predicted) world runs ahead of the server-confirmed one.
	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	int32 GetPredictionLeadTicks() const;

	// --- Input -------------------------------------------------------------
	// Orders one of YOUR units to move. Applied to the predicted world right
	// away and sent to the server, which validates it (you can only move units
	// you own). Destination/Speed are in Unreal units. False if not joined, the
	// send window is full, or the entity is not yours.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool IssueMoveCommand(FThalassaEntityHandle Entity, FVector Destination, float Speed);

	// "Attack that unit": Attacker walks (routed around obstacles, re-routed as the target moves)
	// until the target is in its attack range, then fights it. Speed in Unreal units/second. The
	// server only accepts it for units you own. False if not joined / not yours / window full.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool IssueAttackCommand(FThalassaEntityHandle Attacker, FThalassaEntityHandle Target, float Speed);

	// Sends all Units to one point as a group: each gets its own spot in hexagonal rings around
	// Center (SpacingCm apart) instead of everybody aiming at the same spot. Returns how many orders
	// were sent.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	// bAttackMove: attack-move orders (stop to fight the enemies met on the way).
	int32 IssueGroupMoveCommand(const TArray<FThalassaEntityHandle>& Units, FVector Center, float Speed, float SpacingCm = 120.0f,
	                            bool bAttackMove = false);

	// Asks the server to spawn one of ITS unit types at Position (Unreal units). The server
	// (started with --client-spawns, or a GameServer with a ClientSpawnPolicy) decides the
	// stats, owner and team and may refuse: unknown type, outside your team's spawn area,
	// too fast, or over your unit cap. Not predicted: the unit appears when the server's
	// record reaches it (about one round trip). False only if not joined / send window full;
	// a refusal is silent (it shows up as "no new unit").
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool RequestSpawn(int32 UnitType, FVector Position);

	// Asks the server to put one of ITS building types (house, tower ...) down with its center at
	// Position (Unreal units). The server decides footprint, health, attack, owner and team and may
	// refuse: unknown type, outside your build area, too fast, over your building cap, or the placement
	// rules (terrain, other buildings / trees, units standing there). Not predicted: the building
	// appears when the server's record reaches it. The Obstacle `kind` of the new entity is BuildingType.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool RequestBuilding(int32 BuildingType, FVector Position);

	// Casts ability Slot (0..3) of your unit Caster, aimed at Target (a unit; pass an invalid handle for none)
	// and/or at Position (Unreal units, for point spells). Not predicted. The simulation checks mana, cooldown,
	// range, silence and the target's team when the command runs; a refused cast just does nothing (the
	// AbilityFailed event says why).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool CastAbility(FThalassaEntityHandle Caster, int32 Slot, FThalassaEntityHandle Target, FVector Position);

	// Spends one of your hero's skill points on ability Slot (0..3). The simulation decides: needs a skill point,
	// the hero level gate (basics at hero levels 1/3/5/7, ultimates 6/12/18) and a slot below its max level.
	// A refused learn does nothing; the AbilityLearned event confirms a success.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool LearnAbility(FThalassaEntityHandle Hero, int32 Slot);

	// Your spellbook hero's four slots (docs/arcanist_abilities.md; packed: a book index per slot, 4 bits each). The
	// simulation decides (applied in the base or while dead, else queued); a malformed value is not sent.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool SetLoadout(FThalassaEntityHandle Hero, int32 PackedLoadout);

	// Your dead hero pays to come back at once (docs/respawn.md); the simulation checks the cooldown and the gold.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool BuyBack(FThalassaEntityHandle Hero);

	// Items of your hero (thalassa/sim/items.hpp). Not predicted; the simulation checks shops, gold, slots, cooldowns
	// and targets when the command runs, and a refused one does nothing (an ItemFailed event says why).
	// BuyItem: an ItemDef id (at a shop in range, else into the stash). SellItem: slot 0-8 (at a shop) or 9-14 (the
	// stash, anywhere). MoveItem: swaps two slots 0-8.
	// UseItem: inventory slot 0-5, aimed at Target (invalid handle for none) and/or Position.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool BuyItem(FThalassaEntityHandle Hero, int32 ItemId);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool SellItem(FThalassaEntityHandle Hero, int32 Slot);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool MoveItem(FThalassaEntityHandle Hero, int32 FromSlot, int32 ToSlot);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool UseItem(FThalassaEntityHandle Hero, int32 Slot, FThalassaEntityHandle Target, FVector Position);
	// Item orders of your hero (docs/shop.md): drop slot 0-8 at Location, give it to Receiver (your courier / another
	// hero of yours), pick up your item on the ground. The simulation walks the hero there and decides.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool DropItem(FThalassaEntityHandle Hero, int32 Slot, FVector Location);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool GiveItem(FThalassaEntityHandle Hero, int32 Slot, FThalassaEntityHandle Receiver);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool PickUpItem(FThalassaEntityHandle Hero, FThalassaEntityHandle GroundItem);
	// Your courier's order (docs/courier.md); predicted like any order, decided by the simulation.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	bool OrderCourier(FThalassaEntityHandle Courier, EThalassaCourierOrder Order);

	// --- Presentation queries (the predicted world; read-only) -----------
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	TArray<FThalassaEntityHandle> GetAllEntities() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	bool IsEntityAlive(FThalassaEntityHandle Entity) const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	FTransform GetEntityTransform(FThalassaEntityHandle Entity) const;

	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	void GetEntityHealth(FThalassaEntityHandle Entity, float& OutCurrent, float& OutMax, bool& bOutFound) const;

	// bOutFound is false for entities without an owner/team (projectiles).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Net")
	void GetEntityOwnership(FThalassaEntityHandle Entity, int32& OutOwnerPlayer, int32& OutTeam, bool& bOutFound) const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	bool IsOwnedByLocalPlayer(FThalassaEntityHandle Entity) const;

	// The local player's gold in the predicted world (0 before joining or without a hero). For the HUD.
	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	int32 GetLocalGold() const;

	// Everything a HUD needs about the local player (gold, level, XP bar, skill points, health/mana, four ability
	// slots with cooldowns), from the PREDICTED world so the player's own actions show immediately.
	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	FThalassaPlayerStatus GetLocalPlayerStatus() const;

	// The scoreboard: every player with a hero, ordered by player id, from the CONFIRMED world (what the server
	// has finalized). Note: in lockstep every client holds the whole world, so this also exposes enemy gold/XP.
	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	TArray<FThalassaPlayerStatus> GetScoreboard() const;

	// Level and total XP of the local player's hero (0 / 0 before joining or without a hero). For the HUD.
	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	int32 GetLocalHeroLevel() const;
	UFUNCTION(BlueprintPure, Category = "Thalassa|Net")
	int32 GetLocalHeroXp() const;

	// Animation/VFX events since the last call, oldest first (see class comment).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Events")
	TArray<FThalassaSimEvent> DrainSimEvents();

	// An order of the local player for one of its own units (Core/ThalassaOrders.h): predicted at once, validated by the
	// server. False: not joined, no order, not its unit, or the send window is full.
	bool SubmitOrder(const std::optional<thalassa::sim::Command>& Order);

private:
	// Declaration order matters: the client must be destroyed BEFORE its transport.
	std::unique_ptr<FThalassaUeUdpTransport> Transport;
	std::unique_ptr<thalassa::net::GameClient> Client;
	double ConnectedAtSeconds = 0.0;
	std::shared_ptr<const thalassa::sim::nav::NavMap> NavMap;
	std::uint64_t MapHash = 0;  // sim::map_hash of the map file (0: none)
	bool bDesyncLogged = false;
	FString LastConnectError;

	double NowSeconds() const;
	const thalassa::sim::SimWorld* PredictedWorld() const;
	EThalassaNetState LastLoggedState = EThalassaNetState::Disconnected;
};
