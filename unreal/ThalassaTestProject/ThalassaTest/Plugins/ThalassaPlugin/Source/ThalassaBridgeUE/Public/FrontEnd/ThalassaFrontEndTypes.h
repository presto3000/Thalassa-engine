#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaPlayerStatus.h"

#include "ThalassaFrontEndTypes.generated.h"

// The data of the front end's flow (docs/front_end.md): start menu -> searching -> lobby (hero pick) -> match ->
// post-match statistics -> start menu, plus the replays the player can watch. Presentation and flow only: the
// simulation never sees these types; a match is made of ordinary commands from FThalassaMatchSetup.

UENUM(BlueprintType)
enum class EThalassaMatchMode : uint8
{
	Solo,        // you alone against the map (lane creeps, towers); runs locally, no server needed
	FiveVsFive,  // two teams found by the server's matchmaking (docs/matchmaking.md)
};

UENUM(BlueprintType)
enum class EThalassaFrontEndState : uint8
{
	Menu,            // the start menu
	Searching,       // looking for a match of the chosen mode
	Lobby,           // match found: everybody picks a hero
	InMatch,         // the match map is (being) played
	PostMatch,       // the statistics of the match that just ended
	WatchingReplay,  // a replay from the menu's list is playing
};

UENUM(BlueprintType)
enum class EThalassaMatchOutcome : uint8
{
	Victory,    // the local player's team destroyed the enemy ancient
	Defeat,     // the local player's ancient fell
	Abandoned,  // left before the end
};

// One seat of a lobby: who plays which hero on which team.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaLobbyPlayer
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 PlayerId = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 Team = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FString Name;
	// The picked hero (a GameData UnitDef of the hero pool); 0 = not picked yet.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 HeroDefId = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") bool bLocal = false;
	// Done picking (online lobbies).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") bool bLocked = false;
};

// Everything a match is started from: the lobby once every hero is picked. The match game mode turns it into spawn
// commands (heroes at their team's start) on the match map. Online (bOnline) it mirrors the server's lobby, and the server
// has made the match: MatchId and SeatToken join it.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaMatchSetup
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") EThalassaMatchMode Mode = EThalassaMatchMode::Solo;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int64 Seed = 1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") TArray<FThalassaLobbyPlayer> Players;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") bool bOnline = false;
	// Each hero once per match. Online the server says so (not when the pool is smaller than the lobby).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") bool bUniqueHeroes = true;
	// Online, once the match is made. The token is a secret: it is this player's seat.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|FrontEnd") int32 MatchId = 0;
	int64 SeatToken = 0;

	[[nodiscard]] const FThalassaLobbyPlayer* FindLocalPlayer() const { return Players.FindByPredicate([](const FThalassaLobbyPlayer& P) { return P.bLocal; }); }
	[[nodiscard]] FThalassaLobbyPlayer* FindLocalPlayer() { return Players.FindByPredicate([](const FThalassaLobbyPlayer& P) { return P.bLocal; }); }
	[[nodiscard]] bool AllPicked() const { return !Players.IsEmpty() && !Players.ContainsByPredicate([](const FThalassaLobbyPlayer& P) { return P.HeroDefId == 0; }); }
};

// One row of the post-match statistics (Dota's scoreboard).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaMatchPlayerResult
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 PlayerId = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 Team = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FString Name;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 HeroDefId = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 Level = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 Kills = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 Deaths = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 LastHits = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 Denies = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 GoldEarned = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 Gold = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") bool bLocal = false;

	// The player's id, team and numbers; the name, hero and bLocal are the caller's.
	[[nodiscard]] static FThalassaMatchPlayerResult FromStatus(const FThalassaPlayerStatus& Status)
	{
		FThalassaMatchPlayerResult Row;
		Row.PlayerId = Status.PlayerId;
		Row.Team = Status.Team;
		Row.Level = Status.Level;
		Row.Kills = Status.HeroKills;
		Row.Deaths = Status.Deaths;
		Row.LastHits = Status.LastHits;
		Row.Denies = Status.Denies;
		Row.GoldEarned = Status.GoldEarned;
		Row.Gold = Status.Gold;
		return Row;
	}
};

// How a match ended, for the post-match screen and the replay list (saved next to the replay, ThalassaReplayIndex.h).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaMatchSummary
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") EThalassaMatchMode Mode = EThalassaMatchMode::Solo;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") EThalassaMatchOutcome Outcome = EThalassaMatchOutcome::Abandoned;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 WinnerTeam = -1;  // -1: undecided
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") int32 LocalTeam = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") float DurationSeconds = 0.0f;  // match time
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FDateTime EndedAt;  // local time
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") TArray<FThalassaMatchPlayerResult> Players;
	// The replay of the match (a name under Saved/Replays, no extension); empty if it could not be saved.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FString ReplayName;
};

// One replay the player can watch: a .thr file under Saved/Replays, with the match's summary when the front end
// recorded it (sandbox recordings, F5, have none).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaReplayEntry
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|FrontEnd") FString Name;  // file name without extension
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|FrontEnd") FString Path;  // absolute .thr path
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|FrontEnd") FDateTime Modified;  // local time
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|FrontEnd") int64 SizeBytes = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|FrontEnd") bool bHasSummary = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|FrontEnd") FThalassaMatchSummary Summary;
	// The level the match was played on (a long package name, e.g. /Game/Thalassa/Maps/Lvl_ThalassaDota); empty: unknown.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|FrontEnd") FString MapPackage;
};

// The file saved next to a front-end replay (<name>.json beside <name>.thr).
USTRUCT()
struct THALASSABRIDGEUE_API FThalassaReplaySidecar
{
	GENERATED_BODY()

	static constexpr int32 kVersion = 1;

	UPROPERTY() int32 Version = kVersion;
	UPROPERTY() FString MapPackage;
	UPROPERTY() FThalassaMatchSummary Summary;
};
