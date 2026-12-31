#include "Net/ThalassaNetClientSubsystem.h"
#include "Core/ThalassaMapFile.h"
#include "Core/ThalassaNavMapFile.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include "Core/ThalassaConversions.h"
#include "Core/ThalassaLog.h"
#include "Core/ThalassaOrders.h"
#include "Core/ThalassaSimQueries.h"
#include "Net/ThalassaUeUdpTransport.h"
#include "thalassa/bridge/bridge.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/replay_file.hpp"

namespace
{
	using thalassa::net::ClientState;
}

double UThalassaNetClientSubsystem::NowSeconds() const
{
	return FPlatformTime::Seconds() - ConnectedAtSeconds;
}

const thalassa::sim::SimWorld* UThalassaNetClientSubsystem::PredictedWorld() const
{
	return (Client && Client->joined()) ? &Client->predicted_world() : nullptr;
}

bool UThalassaNetClientSubsystem::SetNavMapFile(const FString& Path)
{
	NavMap = LoadThalassaNavMapFile(Path);
	return NavMap != nullptr;
}

bool UThalassaNetClientSubsystem::SetMapFile(const FString& Path)
{
	std::optional<thalassa::sim::MapFile> File = LoadThalassaMapFile(Path);
	if (!File)
	{
		return false;
	}
	SetMap(std::move(File->nav_map), thalassa::sim::map_hash(File->content));
	UE_LOG(LogThalassa, Log, TEXT("ThalassaNet: map file %s"), *Path);
	return true;
}

void UThalassaNetClientSubsystem::SetMap(std::shared_ptr<const thalassa::sim::nav::NavMap> InNavMap, std::uint64_t InMapHash)
{
	NavMap = std::move(InNavMap);
	MapHash = InMapHash;
	UE_LOG(LogThalassa, Log, TEXT("ThalassaNet: presenting map hash %016llx, nav hash %016llx"), static_cast<unsigned long long>(MapHash),
	       static_cast<unsigned long long>(NavMap ? NavMap->hash() : 0));
}

int64 UThalassaNetClientSubsystem::GetDesyncTick() const
{
	const std::optional<std::uint64_t> Tick = Client ? Client->desync_tick() : std::nullopt;
	return Tick ? static_cast<int64>(*Tick) : -1;
}

int64 UThalassaNetClientSubsystem::GetStateHashesChecked() const
{
	return Client ? static_cast<int64>(Client->state_hashes_checked()) : 0;
}

const thalassa::sim::SimWorld* UThalassaNetClientSubsystem::GetConfirmedSim() const
{
	return (Client && Client->has_match_state()) ? &Client->confirmed_world() : nullptr;  // also after the link was lost
}

bool UThalassaNetClientSubsystem::GetMatchEnd(int32& OutWinnerTeam, bool& bOutAbandoned) const
{
	const std::optional<thalassa::net::MatchEndedMsg> End = Client ? Client->match_end() : std::nullopt;
	OutWinnerTeam = End ? End->winner_team : -1;
	bOutAbandoned = End && End->reason == thalassa::net::MatchEndReason::Abandoned;
	return End.has_value();
}

bool UThalassaNetClientSubsystem::SaveReplay(const FString& Path) const
{
	if (!Client || !Client->has_match_state())  // joined once (the replay is what it confirmed, also after a lost link)
	{
		return false;
	}
	(void)IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), /*Tree=*/true);
	return thalassa::sim::save_replay_file(ThalassaConvert::ToStdPath(Path), Client->export_replay());
}

bool UThalassaNetClientSubsystem::Connect(const FString& Host, int32 Port, int32 MatchId, int64 SeatToken)
{
	Disconnect();
	bDesyncLogged = false;
	LastConnectError.Reset();

	auto NewTransport = std::make_unique<FThalassaUeUdpTransport>();
	FString Error;
	if (!NewTransport->Open(Host, Port, Error))
	{
		UE_LOG(LogThalassa, Error, TEXT("ThalassaNet: cannot connect to %s:%d: %s"), *Host, Port, *Error);
		LastConnectError = FString::Printf(TEXT("cannot connect to %s:%d: %s"), *Host, Port, *Error);
		return false;
	}

	// Optional: -ThalassaSimLoss=0.2 drops 20% of datagrams in both directions (testing).
	float SimLoss = 0.0f;
	if (FParse::Value(FCommandLine::Get(), TEXT("ThalassaSimLoss="), SimLoss) && SimLoss > 0.0f)
	{
		NewTransport->SetSimulatedLoss(SimLoss);
		UE_LOG(LogThalassa, Warning, TEXT("ThalassaNet: simulating %.0f%% packet loss"), SimLoss * 100.0f);
	}

	Transport = std::move(NewTransport);
	ConnectedAtSeconds = FPlatformTime::Seconds();
	thalassa::net::ClientConfig Config;
	Config.nav_map = NavMap;
	Config.map_hash = MapHash;
	Config.seat_token = static_cast<std::uint64_t>(SeatToken);
	Client = std::make_unique<thalassa::net::GameClient>(*Transport, FThalassaUeUdpTransport::kServerPeer,
	                                                     static_cast<std::uint32_t>(MatchId), 0.0, Config);
	Client->set_events_enabled(true);
	UE_LOG(LogThalassa, Log, TEXT("ThalassaNet: joining match %d on %s:%d"), MatchId, *Host, Port);
	return true;
}

void UThalassaNetClientSubsystem::Disconnect()
{
	if (Client && Client->has_match_state())
	{
		UE_LOG(LogThalassa, Log, TEXT("ThalassaNet: leaving at confirmed tick %llu; %lld state hashes checked, desync %s"),
		       static_cast<unsigned long long>(thalassa::core::to_u64(Client->confirmed_tick())), GetStateHashesChecked(),
		       GetDesyncTick() < 0 ? TEXT("none") : *FString::Printf(TEXT("at tick %lld"), GetDesyncTick()));
	}
	if (Client)
	{
		Client->disconnect(NowSeconds());
	}
	Client.reset();     // client first,
	Transport.reset();  // then its transport
}

void UThalassaNetClientSubsystem::Deinitialize()
{
	Disconnect();
	Super::Deinitialize();
}

void UThalassaNetClientSubsystem::Tick(float DeltaTime)
{
	if (!Client)
	{
		return;
	}
	Client->update(NowSeconds());
	if (!bDesyncLogged && GetDesyncTick() >= 0)
	{
		bDesyncLogged = true;
		UE_LOG(LogThalassa, Error, TEXT("ThalassaNet: DESYNC: this client's world differs from the server's at tick %lld (docs/online_match.md)"),
		       GetDesyncTick());
	}

	const EThalassaNetState State = GetNetState();
	if (State != LastLoggedState)
	{
		LastLoggedState = State;
		UE_LOG(LogThalassa, Log, TEXT("ThalassaNet: %s"), *GetStatusText());
	}
}

float UThalassaNetClientSubsystem::GetTickAlpha() const
{
	return IsJoined() ? static_cast<float>(Client->tick_fraction()) : 1.0f;  // the prediction clock's position
}

TStatId UThalassaNetClientSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UThalassaNetClientSubsystem, STATGROUP_Tickables);
}

EThalassaNetState UThalassaNetClientSubsystem::GetNetState() const
{
	if (!Client)
	{
		return EThalassaNetState::Disconnected;
	}
	switch (Client->state())
	{
		case ClientState::Connecting: return EThalassaNetState::Connecting;
		case ClientState::Joined: return EThalassaNetState::Joined;
		case ClientState::Rejected: return EThalassaNetState::Rejected;
		case ClientState::Disconnected: return EThalassaNetState::Disconnected;
	}
	return EThalassaNetState::Disconnected;
}

int32 UThalassaNetClientSubsystem::GetLocalPlayerId() const
{
	return IsJoined() ? static_cast<int32>(Client->player_id().value()) : -1;
}

int32 UThalassaNetClientSubsystem::GetLocalTeam() const
{
	return IsJoined() ? static_cast<int32>(Client->team()) : -1;
}

float UThalassaNetClientSubsystem::GetPingMs() const
{
	return Client ? static_cast<float>(Client->smoothed_rtt_seconds() * 1000.0) : 0.0f;
}

int32 UThalassaNetClientSubsystem::GetPredictionLeadTicks() const
{
	if (!IsJoined())
	{
		return 0;
	}
	return static_cast<int32>(thalassa::core::to_u64(Client->predicted_tick())) -
	       static_cast<int32>(thalassa::core::to_u64(Client->confirmed_tick()));
}

FString UThalassaNetClientSubsystem::GetStatusText() const
{
	switch (GetNetState())
	{
		case EThalassaNetState::Disconnected: return TEXT("Thalassa: disconnected");
		case EThalassaNetState::Connecting: return TEXT("Thalassa: connecting...");
		case EThalassaNetState::Rejected:
		{
			const auto Reason = Client->reject_reason();
			const TCHAR* Why = TEXT("unknown reason");
			if (Reason.has_value())
			{
				switch (*Reason)
				{
					case thalassa::net::RejectReason::BadVersion: Why = TEXT("protocol version mismatch"); break;
					case thalassa::net::RejectReason::UnknownMatch: Why = TEXT("no such match id"); break;
					case thalassa::net::RejectReason::ServerFull: Why = TEXT("server full"); break;
					case thalassa::net::RejectReason::NavMismatch: Why = TEXT("navigation map mismatch"); break;
					case thalassa::net::RejectReason::DataMismatch: Why = TEXT("game data mismatch"); break;
					case thalassa::net::RejectReason::MapMismatch: Why = TEXT("map mismatch"); break;
					case thalassa::net::RejectReason::NoMatchmaking: Why = TEXT("no matchmaking"); break;
					case thalassa::net::RejectReason::BadSeat: Why = TEXT("not a player of this match"); break;
				}
			}
			return FString::Printf(TEXT("Thalassa: rejected (%s)"), Why);
		}
		case EThalassaNetState::Joined:
			if (IsWaitingForPlayers())
			{
				return TEXT("Thalassa: waiting for the other players to load...");
			}
			return FString::Printf(TEXT("Thalassa: player %d team %d | ping %.0f ms | tick %lld (+%d predicted)"),
			                       GetLocalPlayerId(), GetLocalTeam(), GetPingMs(),
			                       static_cast<long long>(thalassa::core::to_u64(Client->confirmed_tick())),
			                       GetPredictionLeadTicks());
	}
	return FString();
}

bool UThalassaNetClientSubsystem::SubmitOrder(const std::optional<thalassa::sim::Command>& Order)
{
	return IsJoined() && Order && IsOwnedByLocalPlayer(FThalassaEntityHandle(Order->entity)) &&
	       Client->issue_command(*Order).has_value();
}

bool UThalassaNetClientSubsystem::IssueMoveCommand(FThalassaEntityHandle Entity, FVector Destination, float Speed)
{
	return SubmitOrder(ThalassaOrders::Move(Entity, Destination, Speed));
}

bool UThalassaNetClientSubsystem::IssueAttackCommand(FThalassaEntityHandle Attacker, FThalassaEntityHandle Target, float Speed)
{
	return SubmitOrder(ThalassaOrders::Attack(Attacker, Target, Speed));
}

int32 UThalassaNetClientSubsystem::IssueGroupMoveCommand(const TArray<FThalassaEntityHandle>& Units, FVector Center, float Speed,
                                                         float SpacingCm, bool bAttackMove)
{
	const thalassa::sim::SimWorld* World = PredictedWorld();
	if (!IsJoined() || !World)
	{
		return 0;
	}
	const TArray<FThalassaEntityHandle> Mine =
		Units.FilterByPredicate([this](const FThalassaEntityHandle& Unit) { return IsOwnedByLocalPlayer(Unit); });
	int32 Sent = 0;
	for (const thalassa::sim::Command& Order : ThalassaOrders::GroupMove(*World, Mine, Center, Speed, SpacingCm, bAttackMove))
	{
		Sent += SubmitOrder(Order) ? 1 : 0;
	}
	return Sent;
}

bool UThalassaNetClientSubsystem::RequestSpawn(int32 UnitType, FVector Position)
{
	if (!IsJoined() || UnitType <= 0)
	{
		return false;
	}
	const thalassa::sim::Command Command = thalassa::sim::Command::request_spawn(
		static_cast<std::uint32_t>(UnitType),
		ThalassaConvert::ToSim(Position));
	return Client->issue_command(Command).has_value();
}

bool UThalassaNetClientSubsystem::RequestBuilding(int32 BuildingType, FVector Position)
{
	if (!IsJoined() || BuildingType <= 0)
	{
		return false;
	}
	const thalassa::sim::Command Command = thalassa::sim::Command::request_building(
		static_cast<std::uint32_t>(BuildingType),
		ThalassaConvert::ToSim(Position));
	return Client->issue_command(Command).has_value();
}

bool UThalassaNetClientSubsystem::LearnAbility(FThalassaEntityHandle Hero, int32 Slot)
{
	return SubmitOrder(ThalassaOrders::Learn(Hero, Slot));
}

bool UThalassaNetClientSubsystem::SetLoadout(FThalassaEntityHandle Hero, int32 PackedLoadout)
{
	return SubmitOrder(ThalassaOrders::SetLoadout(Hero, PackedLoadout));
}

bool UThalassaNetClientSubsystem::BuyBack(FThalassaEntityHandle Hero)
{
	return SubmitOrder(ThalassaOrders::BuyBack(Hero));
}

FThalassaPlayerStatus UThalassaNetClientSubsystem::GetLocalPlayerStatus() const
{
	if (!IsJoined())
	{
		return FThalassaPlayerStatus();
	}
	// Same view as Client->local_status() (the predicted world), plus ability names.
	return ThalassaSimQueries::GetPlayerStatus(PredictedWorld(), GetLocalPlayerId());
}

TArray<FThalassaPlayerStatus> UThalassaNetClientSubsystem::GetScoreboard() const
{
	// The CONFIRMED world (what the server finalized), like Client->scoreboard().
	return IsJoined() ? ThalassaSimQueries::GetScoreboard(&Client->confirmed_world()) : TArray<FThalassaPlayerStatus>();
}
int32 UThalassaNetClientSubsystem::GetLocalGold() const
{
	return GetLocalPlayerStatus().Gold;
}

int32 UThalassaNetClientSubsystem::GetLocalHeroLevel() const
{
	return GetLocalPlayerStatus().Level;
}

int32 UThalassaNetClientSubsystem::GetLocalHeroXp() const
{
	return GetLocalPlayerStatus().Xp;
}

bool UThalassaNetClientSubsystem::CastAbility(FThalassaEntityHandle Caster, int32 Slot, FThalassaEntityHandle Target,
                                              FVector Position)
{
	return SubmitOrder(ThalassaOrders::Cast(Caster, Slot, Target, Position));
}

bool UThalassaNetClientSubsystem::BuyItem(FThalassaEntityHandle Hero, int32 ItemId)
{
	return SubmitOrder(ThalassaOrders::BuyItem(Hero, ItemId));
}

bool UThalassaNetClientSubsystem::SellItem(FThalassaEntityHandle Hero, int32 Slot)
{
	return SubmitOrder(ThalassaOrders::SellItem(Hero, Slot));
}

bool UThalassaNetClientSubsystem::MoveItem(FThalassaEntityHandle Hero, int32 FromSlot, int32 ToSlot)
{
	return SubmitOrder(ThalassaOrders::MoveItem(Hero, FromSlot, ToSlot));
}

bool UThalassaNetClientSubsystem::DropItem(FThalassaEntityHandle Hero, int32 Slot, FVector Location)
{
	return SubmitOrder(ThalassaOrders::DropItem(Hero, Slot, Location));
}

bool UThalassaNetClientSubsystem::GiveItem(FThalassaEntityHandle Hero, int32 Slot, FThalassaEntityHandle Receiver)
{
	return SubmitOrder(ThalassaOrders::GiveItem(Hero, Slot, Receiver));
}

bool UThalassaNetClientSubsystem::PickUpItem(FThalassaEntityHandle Hero, FThalassaEntityHandle GroundItem)
{
	return SubmitOrder(ThalassaOrders::PickUpItem(Hero, GroundItem));
}

bool UThalassaNetClientSubsystem::OrderCourier(FThalassaEntityHandle Courier, EThalassaCourierOrder Order)
{
	return SubmitOrder(ThalassaOrders::Courier(Courier, Order));
}

bool UThalassaNetClientSubsystem::UseItem(FThalassaEntityHandle Hero, int32 Slot, FThalassaEntityHandle Target, FVector Position)
{
	return SubmitOrder(ThalassaOrders::UseItem(Hero, Slot, Target, Position));
}

TArray<FThalassaEntityHandle> UThalassaNetClientSubsystem::GetAllEntities() const
{
	return ThalassaSimQueries::GetAllEntities(PredictedWorld());
}

bool UThalassaNetClientSubsystem::IsEntityAlive(FThalassaEntityHandle Entity) const
{
	return ThalassaSimQueries::IsAlive(PredictedWorld(), Entity);
}

FTransform UThalassaNetClientSubsystem::GetEntityTransform(FThalassaEntityHandle Entity) const
{
	return ThalassaSimQueries::GetTransform(PredictedWorld(), Entity);
}

void UThalassaNetClientSubsystem::GetEntityHealth(FThalassaEntityHandle Entity, float& OutCurrent, float& OutMax,
                                                  bool& bOutFound) const
{
	bOutFound = ThalassaSimQueries::GetHealth(PredictedWorld(), Entity, OutCurrent, OutMax);
}

void UThalassaNetClientSubsystem::GetEntityOwnership(FThalassaEntityHandle Entity, int32& OutOwnerPlayer,
                                                     int32& OutTeam, bool& bOutFound) const
{
	bOutFound = ThalassaSimQueries::GetOwnership(PredictedWorld(), Entity, OutOwnerPlayer, OutTeam);
}

bool UThalassaNetClientSubsystem::IsOwnedByLocalPlayer(FThalassaEntityHandle Entity) const
{
	int32 Owner = -1, Team = -1;
	bool bFound = false;
	GetEntityOwnership(Entity, Owner, Team, bFound);
	return bFound && IsJoined() && Owner == GetLocalPlayerId();
}

TArray<FThalassaSimEvent> UThalassaNetClientSubsystem::DrainSimEvents()
{
	return Client ? ThalassaSimEvents::Convert(Client->drain_events()) : TArray<FThalassaSimEvent>();
}
