#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"

#include "Core/ThalassaSimQueries.h"
#include "FrontEnd/ThalassaFrontEndTypes.h"
#include "Net/ThalassaMatchmakingSession.h"
#include "Net/ThalassaServerStatusProbe.h"

#include "ThalassaFrontEndSubsystem.generated.h"

class AGameModeBase;
class UWorld;

// UThalassaFrontEndSubsystem: the game's flow outside a match, kept for the whole session (a game instance subsystem
// survives level changes; docs/front_end.md):
//
//   Menu --StartSearch--> Searching --(found)--> Lobby --PickHero, StartMatch--> InMatch (MatchMap)
//     ^                                                                              |
//     +------------- ReturnToMenu <---- PostMatch (MenuMap) <---- ReportMatchEnded --+
//   Menu --WatchReplay--> WatchingReplay (the replay's map) --ExitReplay--> Menu
//
// Solo is found at once and plays LOCALLY: the lobby has only you, the match is a local simulation on the match map
// (AThalassaMatchGameMode) with no opponents but the map's creeps and towers. 5v5 is the server's (docs/matchmaking.md):
// StartSearch logs in and joins its queue (FThalassaMatchmakingSession), the lobby mirrors the server's, StartMatch locks
// the pick, and once the server has made the match the match map opens with OnlineMatchGameMode, which joins it.
// It also watches the server (FThalassaServerStatusProbe: online / incompatible / offline, ping, players) and lists
// the player's replays (ThalassaReplayIndex). The widgets (UThalassaFrontEndWidget) only read it and call it.
//
// Where it sends the player is configuration ([/Script/ThalassaBridgeUE.ThalassaFrontEndSubsystem] in
// DefaultGame.ini): MenuMap, MatchMap, the game modes put on them by URL option (?game=), the server address.
//
// Command line, for scripted (headless) runs of the whole loop:
//   -ThalassaAutoMatch=<UnitDefId>   in the menu: search Solo, pick that hero, start; on the post-match screen: log the
//                                    statistics and quit (the match ends by itself or by -ThalassaLeaveMatchAfter)
//   -ThalassaAutoOnline              with -ThalassaAutoMatch: search 5v5 on the server instead of Solo
//   -ThalassaServer=host:port        the server to watch and search on (overrides the config)
//   -ThalassaName=<name>             PlayerName (two clients on one machine)
UCLASS(Config = Game)
class THALASSABRIDGEUE_API UThalassaFrontEndSubsystem : public UGameInstanceSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	// --- Configuration (DefaultGame.ini) ---------------------------------------------------------------------------
	// The start menu's level (its game mode: AThalassaFrontEndGameMode).
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|FrontEnd")
	TSoftObjectPtr<UWorld> MenuMap;
	// The level a match is played on, opened with MatchGameMode.
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|FrontEnd")
	TSoftObjectPtr<UWorld> MatchMap;
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|FrontEnd")
	TSoftClassPtr<AGameModeBase> MatchGameMode;
	// The same level for a match the server made.
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|FrontEnd")
	TSoftClassPtr<AGameModeBase> OnlineMatchGameMode;
	// Replays play on the level they were recorded on, with ReplayGameMode; a replay without a known level (sandbox
	// recordings) on ReplayFallbackMap.
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|FrontEnd")
	TSoftClassPtr<AGameModeBase> ReplayGameMode;
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|FrontEnd")
	TSoftObjectPtr<UWorld> ReplayFallbackMap;
	// The Thalassa server the menu watches and searches 5v5 matches on.
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|FrontEnd")
	FString ServerAddress = TEXT("127.0.0.1");
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|FrontEnd")
	int32 ServerPort = 27015;
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|FrontEnd")
	float ServerCheckIntervalSeconds = 5.0f;
	// How long the Solo search shows before the match is "found" (it is found at once; 0 = no searching screen).
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|FrontEnd")
	float SoloSearchSeconds = 0.75f;
	// How many replays the menu lists (newest first).
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|FrontEnd")
	int32 MaxListedReplays = 20;
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|FrontEnd")
	FString PlayerName = TEXT("Player");

	// --- UGameInstanceSubsystem / FTickableGameObject ----------------------------------------------------------------
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override { return bInitialized; }
	virtual ETickableTickType GetTickableTickType() const override { return ETickableTickType::Conditional; }
	virtual bool IsTickableWhenPaused() const override { return true; }

	// --- State -----------------------------------------------------------------------------------------------------
	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	EThalassaFrontEndState GetState() const { return State; }
	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	EThalassaMatchMode GetMode() const { return Mode; }
	// The last refused action's reason, for the menu ("5v5 needs ..."); cleared by the next successful one.
	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	FText GetMessage() const { return Message; }
	// Seconds since the search started (Searching).
	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	float GetSearchSeconds() const { return SearchSeconds; }
	// Players in the server's queue and how many a match needs (an online search; 0 until the server said so).
	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	int32 GetPlayersWaiting() const { return Session.GetPlayersWaiting(); }
	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	int32 GetPlayersNeeded() const { return Session.GetPlayersNeeded(); }
	// Seconds left to pick (an online lobby; 0 otherwise). Then the server picks for whoever has no hero.
	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	float GetPickSecondsLeft() const { return Session.GetPickSecondsLeft(); }

	// The menu's level started (AThalassaFrontEndGameMode::BeginPlay): back from a match or replay, or the game start.
	void OnMenuShown();

	// --- Menu --------------------------------------------------------------------------------------------------------
	UFUNCTION(BlueprintCallable, Category = "Thalassa|FrontEnd")
	void SetMode(EThalassaMatchMode NewMode);
	// Looks for a match of the current mode (Menu only). False (and a message) if the mode cannot be searched now.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|FrontEnd")
	bool StartSearch();
	UFUNCTION(BlueprintCallable, Category = "Thalassa|FrontEnd")
	void CancelSearch();

	// --- Lobby -------------------------------------------------------------------------------------------------------
	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	const FThalassaMatchSetup& GetLobby() const { return Lobby; }
	// The heroes that can be picked (GameData's hero pool).
	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	const TArray<FThalassaUnitDefInfo>& GetHeroPool() const { return HeroPool; }
	// Picks HeroDefId for the local player: Lobby only, a hero of the pool nobody else picked (Dota's All Pick). Online it
	// asks the server: true means asked, the lobby shows the answer.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|FrontEnd")
	bool PickHero(int32 HeroDefId);
	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	bool CanStartMatch() const;
	// Solo: opens the match map once the hero is picked. Online: locks the pick (the match starts when everybody has, or
	// the time is up). False if not ready.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|FrontEnd")
	bool StartMatch();
	UFUNCTION(BlueprintCallable, Category = "Thalassa|FrontEnd")
	void LeaveLobby();

	// --- Match (the match game mode) ---------------------------------------------------------------------------------
	// The match to play (InMatch), null otherwise.
	const FThalassaMatchSetup* GetPendingMatch() const { return State == EThalassaFrontEndState::InMatch ? &Lobby : nullptr; }
	// The online match could not be joined: back to the menu with the reason.
	void ReportMatchFailed(const FText& Reason);
	// The match ended (or was left): shows the statistics in the menu level.
	void ReportMatchEnded(const FThalassaMatchSummary& Summary);

	// The end of a match, local or online (AThalassaMatchGameMode, AThalassaNetMatchGameMode): SaveReplay writes the
	// match's replay at the path it is given (Saved/Replays/match_<time>.thr; false: none), the summary goes next to it
	// (ThalassaReplayIndex: the replay box lists it) and ReportMatchEnded shows the statistics.
	void FinishMatch(FThalassaMatchSummary Summary, const FString& MapPackage, TFunctionRef<bool(const FString& Path)> SaveReplay);

	// --- Post match --------------------------------------------------------------------------------------------------
	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	const FThalassaMatchSummary& GetLastSummary() const { return LastSummary; }
	UFUNCTION(BlueprintCallable, Category = "Thalassa|FrontEnd")
	void ReturnToMenu();

	// --- Replays -----------------------------------------------------------------------------------------------------
	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	const TArray<FThalassaReplayEntry>& GetReplays() const { return Replays; }
	UFUNCTION(BlueprintCallable, Category = "Thalassa|FrontEnd")
	void RefreshReplays();
	// Plays the listed replay Name on its level. False if it is not listed.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|FrontEnd")
	bool WatchReplay(const FString& Name);
	// The replay to play (WatchingReplay), empty otherwise.
	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	FString GetPendingReplayPath() const { return State == EThalassaFrontEndState::WatchingReplay ? PendingReplayPath : FString(); }
	UFUNCTION(BlueprintCallable, Category = "Thalassa|FrontEnd")
	void ExitReplay();

	// --- Server ------------------------------------------------------------------------------------------------------
	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	const FThalassaServerStatus& GetServerStatus() const { return ServerProbe.GetStatus(); }
	UFUNCTION(BlueprintCallable, Category = "Thalassa|FrontEnd")
	void CheckServerNow() { ServerProbe.CheckNow(); }

	// Turns the server's lobby into the front end's (seats, names, picks; the local player's seat). Public for tests.
	static void MirrorLobby(const thalassa::net::LobbyStateMsg& From, FThalassaMatchSetup& To);

	// Scripted runs (-ThalassaAutoMatch): the hero to pick, 0 = off.
	[[nodiscard]] int32 GetAutoMatchHero() const { return AutoMatchHero; }

private:
	void SetState(EThalassaFrontEndState NewState);
	void EnterLobby();
	bool OpenMap(const TSoftObjectPtr<UWorld>& Map, const TSoftClassPtr<AGameModeBase>& GameMode);
	void TickOnlineSearch();
	void TickAutoMatch(float DeltaTime);
	void QuitScriptedRun();
	void LogSummary(const FThalassaMatchSummary& Summary) const;

	EThalassaFrontEndState State = EThalassaFrontEndState::Menu;
	EThalassaMatchMode Mode = EThalassaMatchMode::Solo;
	FText Message;
	float SearchSeconds = 0.0f;
	FThalassaMatchSetup Lobby;
	TArray<FThalassaUnitDefInfo> HeroPool;
	FThalassaMatchSummary LastSummary;
	TArray<FThalassaReplayEntry> Replays;
	FString PendingReplayPath;
	FThalassaServerStatusProbe ServerProbe;
	FThalassaMatchmakingSession Session;  // an online search, from FIND MATCH until the match is made
	bool bInitialized = false;
	bool bMenuShown = false;  // the menu level is up (OnMenuShown) and no other level is being opened
	int32 AutoMatchHero = 0;
	bool bAutoOnline = false;
	bool bAutoPicked = false;  // asked for the hero in this lobby
	float AutoPostMatchSeconds = 0.0f;
	bool bAutoQuitRequested = false;
};
