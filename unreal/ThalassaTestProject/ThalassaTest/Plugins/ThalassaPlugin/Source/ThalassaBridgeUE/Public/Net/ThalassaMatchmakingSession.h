#pragma once

#include <memory>
#include <string>

#include "CoreMinimal.h"

class FThalassaUeUdpTransport;
namespace thalassa::net { class SessionClient; struct LobbyStateMsg; struct MatchStartMsg; }

// Where a search for an online match stands (docs/matchmaking.md).
enum class EThalassaMatchmakingState : uint8
{
	Off,         // not started, or stopped
	Connecting,  // logging in
	Searching,   // in the server's queue
	Lobby,       // picking heroes
	MatchReady,  // the server made the match: join it with the start message's id and seat token
	Failed,      // refused or lost: GetError()
};

// FThalassaMatchmakingSession: thalassa::net::SessionClient over its own socket, from FIND MATCH to the match being made.
// One session is one search: Start logs in and joins the queue, Stop leaves. Polled from its owner's tick (the front-end
// subsystem), no threads. The match itself is UThalassaNetClientSubsystem's, on another socket. Not a UObject.
class THALASSABRIDGEUE_API FThalassaMatchmakingSession
{
public:
	FThalassaMatchmakingSession();
	~FThalassaMatchmakingSession();
	FThalassaMatchmakingSession(const FThalassaMatchmakingSession&) = delete;
	FThalassaMatchmakingSession& operator=(const FThalassaMatchmakingSession&) = delete;

	// False (GetError) if the socket cannot be opened / the host not resolved.
	bool Start(const FString& Host, int32 Port, const FString& PlayerName, double NowSeconds);
	void Tick(double NowSeconds);
	void Stop();  // leaves the queue / lobby politely

	// Lobby only; the server decides, GetLobby shows the result.
	bool PickHero(int32 HeroDefId);
	bool LockHero();

	[[nodiscard]] EThalassaMatchmakingState GetState() const;
	[[nodiscard]] FText GetError() const { return Error; }
	[[nodiscard]] int32 GetPlayersWaiting() const;  // in the queue; 0 until the server said so
	[[nodiscard]] int32 GetPlayersNeeded() const;
	[[nodiscard]] bool WasRequeued() const;  // our lobby broke up, the search goes on
	[[nodiscard]] const thalassa::net::LobbyStateMsg* GetLobby() const;  // Lobby, MatchReady; else null
	[[nodiscard]] float GetPickSecondsLeft() const;
	[[nodiscard]] const thalassa::net::MatchStartMsg* GetMatchStart() const;  // MatchReady; else null

	// The name as the protocol takes it: UTF-8, no control characters, cut to its length limit between characters.
	static std::string ToProtocolName(const FString& Name);

private:
	double StartedSeconds = 0.0;
	double LastTickSeconds = 0.0;  // since Start
	FText Error;
	// Declaration order matters: the session must be destroyed BEFORE its transport.
	std::unique_ptr<FThalassaUeUdpTransport> Transport;
	std::unique_ptr<thalassa::net::SessionClient> Session;
};
