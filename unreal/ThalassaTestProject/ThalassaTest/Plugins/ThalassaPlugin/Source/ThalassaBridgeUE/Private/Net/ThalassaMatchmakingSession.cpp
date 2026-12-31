#include "Net/ThalassaMatchmakingSession.h"

#include "Core/ThalassaLog.h"
#include "Net/ThalassaUeUdpTransport.h"
#include "thalassa/net/session_client.hpp"
#include "thalassa/sim/game_data.hpp"

#define LOCTEXT_NAMESPACE "ThalassaMatchmaking"

namespace ThalassaMatchmakingText
{
	FText Refused(std::optional<thalassa::net::RejectReason> Reason)
	{
		using thalassa::net::RejectReason;
		if (Reason == RejectReason::BadVersion)
		{
			return LOCTEXT("BadVersion", "The server runs another version of the game.");
		}
		if (Reason == RejectReason::DataMismatch)
		{
			return LOCTEXT("DataMismatch", "The server has other game data (units, abilities): rebuild one side.");
		}
		if (Reason == RejectReason::NoMatchmaking)
		{
			return LOCTEXT("NoMatchmaking", "This server has no matchmaking.");
		}
		return LOCTEXT("Refused", "The server refused the login.");
	}
}

FThalassaMatchmakingSession::FThalassaMatchmakingSession() = default;

FThalassaMatchmakingSession::~FThalassaMatchmakingSession()
{
	Stop();
}

std::string FThalassaMatchmakingSession::ToProtocolName(const FString& Name)
{
	std::string Out;
	for (int32 I = 0; I < Name.Len(); ++I)
	{
		FString Character = Name.Mid(I, 1);
		if (StringConv::IsHighSurrogate(Name[I]) && I + 1 < Name.Len())
		{
			Character = Name.Mid(I++, 2);  // one character in two UTF-16 units
		}
		if (Character[0] < 0x20 || Character[0] == 0x7F)
		{
			continue;
		}
		const FTCHARToUTF8 Utf8(*Character);
		if (Out.size() + static_cast<std::size_t>(Utf8.Length()) > thalassa::net::kMaxPlayerNameBytes)
		{
			break;
		}
		Out.append(reinterpret_cast<const char*>(Utf8.Get()), static_cast<std::size_t>(Utf8.Length()));
	}
	return Out;
}

bool FThalassaMatchmakingSession::Start(const FString& Host, int32 Port, const FString& PlayerName, double NowSeconds)
{
	Stop();
	Error = FText::GetEmpty();
	auto NewTransport = std::make_unique<FThalassaUeUdpTransport>();
	FString OpenError;
	if (!NewTransport->Open(Host, Port, OpenError))
	{
		Error = FText::FromString(FString::Printf(TEXT("cannot connect to %s:%d: %s"), *Host, Port, *OpenError));
		return false;
	}
	Transport = std::move(NewTransport);
	StartedSeconds = NowSeconds;
	LastTickSeconds = 0.0;
	thalassa::net::SessionConfig Config;
	Config.name = ToProtocolName(PlayerName);
	Config.data_hash = thalassa::sim::GameData::builtin()->hash();  // what the net client plays with
	Session = std::make_unique<thalassa::net::SessionClient>(*Transport, FThalassaUeUdpTransport::kServerPeer, 0.0, Config);
	(void)Session->search();
	UE_LOG(LogThalassa, Log, TEXT("Matchmaking: searching on %s:%d"), *Host, Port);
	return true;
}

void FThalassaMatchmakingSession::Tick(double NowSeconds)
{
	if (!Session)
	{
		return;
	}
	LastTickSeconds = NowSeconds - StartedSeconds;
	Session->update(LastTickSeconds);
	if (Session->state() == thalassa::net::SessionState::Refused)
	{
		Error = ThalassaMatchmakingText::Refused(Session->reject_reason());
	}
	else if (Session->state() == thalassa::net::SessionState::Disconnected)
	{
		Error = LOCTEXT("Lost", "The connection to the server was lost.");
	}
}

void FThalassaMatchmakingSession::Stop()
{
	if (Session)
	{
		Session->disconnect(LastTickSeconds);
	}
	Session.reset();    // the session first,
	Transport.reset();  // then its transport
}

bool FThalassaMatchmakingSession::PickHero(int32 HeroDefId)
{
	return Session && HeroDefId > 0 && Session->pick_hero(static_cast<std::uint32_t>(HeroDefId));
}

bool FThalassaMatchmakingSession::LockHero()
{
	return Session && Session->lock_hero();
}

EThalassaMatchmakingState FThalassaMatchmakingSession::GetState() const
{
	using thalassa::net::SessionState;
	if (!Session)
	{
		return Error.IsEmpty() ? EThalassaMatchmakingState::Off : EThalassaMatchmakingState::Failed;
	}
	switch (Session->state())
	{
	case SessionState::Connecting: return EThalassaMatchmakingState::Connecting;
	case SessionState::Idle: return EThalassaMatchmakingState::Connecting;  // logged in, QueueJoin could not be sent yet
	case SessionState::Searching: return EThalassaMatchmakingState::Searching;
	case SessionState::InLobby: return EThalassaMatchmakingState::Lobby;
	case SessionState::MatchReady: return EThalassaMatchmakingState::MatchReady;
	case SessionState::Refused:
	case SessionState::Disconnected: break;
	}
	return EThalassaMatchmakingState::Failed;
}

int32 FThalassaMatchmakingSession::GetPlayersWaiting() const
{
	return Session && Session->queue() ? static_cast<int32>(Session->queue()->players_waiting) : 0;
}

int32 FThalassaMatchmakingSession::GetPlayersNeeded() const
{
	return Session && Session->queue() ? static_cast<int32>(Session->queue()->players_needed) : 0;
}

bool FThalassaMatchmakingSession::WasRequeued() const
{
	return Session && Session->queue() && Session->queue()->requeued;
}

const thalassa::net::LobbyStateMsg* FThalassaMatchmakingSession::GetLobby() const
{
	const EThalassaMatchmakingState State = GetState();
	return State == EThalassaMatchmakingState::Lobby || State == EThalassaMatchmakingState::MatchReady ? &Session->lobby() : nullptr;
}

float FThalassaMatchmakingSession::GetPickSecondsLeft() const
{
	return Session ? static_cast<float>(Session->pick_seconds_left(LastTickSeconds)) : 0.0f;
}

const thalassa::net::MatchStartMsg* FThalassaMatchmakingSession::GetMatchStart() const
{
	return Session && Session->match_start() ? &*Session->match_start() : nullptr;
}

#undef LOCTEXT_NAMESPACE
