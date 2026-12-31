#include "FrontEnd/ThalassaFrontEndSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"

#include "Core/ThalassaLog.h"
#include "FrontEnd/ThalassaReplayIndex.h"
#include "thalassa/net/session_protocol.hpp"

#define LOCTEXT_NAMESPACE "ThalassaFrontEnd"

void UThalassaFrontEndSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	HeroPool = ThalassaSimQueries::GetHeroPool();
	FString Server;
	if (FParse::Value(FCommandLine::Get(), TEXT("ThalassaServer="), Server))
	{
		FString Host;
		FString PortText;
		if (Server.Split(TEXT(":"), &Host, &PortText))
		{
			ServerAddress = Host;
			ServerPort = FCString::Atoi(*PortText);
		}
		else
		{
			ServerAddress = Server;
		}
	}
	ServerProbe.Configure(ServerAddress, ServerPort, ServerCheckIntervalSeconds);
	FParse::Value(FCommandLine::Get(), TEXT("ThalassaName="), PlayerName);
	FParse::Value(FCommandLine::Get(), TEXT("ThalassaAutoMatch="), AutoMatchHero);
	bAutoOnline = FParse::Param(FCommandLine::Get(), TEXT("ThalassaAutoOnline"));
	RefreshReplays();
	bInitialized = true;
}

void UThalassaFrontEndSubsystem::Deinitialize()
{
	bInitialized = false;
	Session.Stop();
	Super::Deinitialize();
}

TStatId UThalassaFrontEndSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UThalassaFrontEndSubsystem, STATGROUP_Tickables);
}

void UThalassaFrontEndSubsystem::Tick(float DeltaTime)
{
	// The server is watched only while the menu level is up (no sockets, no lookups in a match, a replay or a level
	// opened directly, e.g. the sandbox).
	if (bMenuShown)
	{
		ServerProbe.Tick(FPlatformTime::Seconds());
	}
	if (State == EThalassaFrontEndState::Searching)
	{
		SearchSeconds += DeltaTime;
		if (Mode == EThalassaMatchMode::Solo && SearchSeconds >= SoloSearchSeconds)
		{
			EnterLobby();  // Solo: nobody to wait for
		}
	}
	TickOnlineSearch();
	TickAutoMatch(DeltaTime);
}

void UThalassaFrontEndSubsystem::TickOnlineSearch()
{
	if (Session.GetState() == EThalassaMatchmakingState::Off)
	{
		return;
	}
	Session.Tick(FPlatformTime::Seconds());
	switch (Session.GetState())
	{
	case EThalassaMatchmakingState::Searching:
		if (State == EThalassaFrontEndState::Lobby && Session.WasRequeued())
		{
			Message = LOCTEXT("Requeued", "A player left the lobby: searching again, first in the queue.");
			SearchSeconds = 0.0f;
			SetState(EThalassaFrontEndState::Searching);
		}
		break;
	case EThalassaMatchmakingState::Lobby:
		if (State == EThalassaFrontEndState::Searching)
		{
			Lobby = FThalassaMatchSetup();
			Message = FText::GetEmpty();
			bAutoPicked = false;
			SetState(EThalassaFrontEndState::Lobby);
		}
		Lobby.Mode = Mode;
		MirrorLobby(*Session.GetLobby(), Lobby);
		break;
	case EThalassaMatchmakingState::MatchReady:
		Lobby.Mode = Mode;
		MirrorLobby(*Session.GetLobby(), Lobby);  // the final picks
		Lobby.MatchId = static_cast<int32>(Session.GetMatchStart()->match_id);
		Lobby.SeatToken = static_cast<int64>(Session.GetMatchStart()->seat_token);
		Session.Stop();
		SetState(EThalassaFrontEndState::InMatch);
		if (!OpenMap(MatchMap, OnlineMatchGameMode))
		{
			Message = LOCTEXT("NoOnlineMatchMap", "The match map is not configured (MatchMap in DefaultGame.ini).");
			SetState(EThalassaFrontEndState::Menu);
		}
		break;
	case EThalassaMatchmakingState::Failed:
		Message = Session.GetError();
		UE_LOG(LogThalassa, Warning, TEXT("FrontEnd: the search ended: %s"), *Message.ToString());
		Session.Stop();
		SetState(EThalassaFrontEndState::Menu);
		break;
	default:
		break;
	}
}

void UThalassaFrontEndSubsystem::MirrorLobby(const thalassa::net::LobbyStateMsg& From, FThalassaMatchSetup& To)
{
	To.bOnline = true;
	To.bUniqueHeroes = From.unique_heroes;
	To.Players.SetNum(static_cast<int32>(From.seats.size()));
	for (int32 I = 0; I < To.Players.Num(); ++I)
	{
		const thalassa::net::LobbySeatInfo& Seat = From.seats[static_cast<std::size_t>(I)];
		FThalassaLobbyPlayer& Player = To.Players[I];
		Player.PlayerId = static_cast<int32>(Seat.player_id);
		Player.Team = Seat.team;
		Player.Name = UTF8_TO_TCHAR(Seat.name.c_str());
		Player.HeroDefId = static_cast<int32>(Seat.hero_def);
		Player.bLocked = Seat.locked;
		Player.bLocal = I == static_cast<int32>(From.your_seat);
	}
}

void UThalassaFrontEndSubsystem::SetState(EThalassaFrontEndState NewState)
{
	if (State != NewState)
	{
		UE_LOG(LogThalassa, Log, TEXT("FrontEnd: %s -> %s"), *UEnum::GetValueAsString(State), *UEnum::GetValueAsString(NewState));
		State = NewState;
	}
}

void UThalassaFrontEndSubsystem::OnMenuShown()
{
	bMenuShown = true;
	// Back from a match the statistics stay (PostMatch); anything else lands in the menu.
	if (State != EThalassaFrontEndState::PostMatch)
	{
		SetState(EThalassaFrontEndState::Menu);
	}
	RefreshReplays();
	ServerProbe.CheckNow();
}

void UThalassaFrontEndSubsystem::SetMode(EThalassaMatchMode NewMode)
{
	if (State == EThalassaFrontEndState::Menu)
	{
		Mode = NewMode;
		Message = FText::GetEmpty();
	}
}

bool UThalassaFrontEndSubsystem::StartSearch()
{
	if (State != EThalassaFrontEndState::Menu)
	{
		return false;
	}
	if (Mode == EThalassaMatchMode::FiveVsFive)
	{
		if (!GetServerStatus().IsOnline())
		{
			Message = LOCTEXT("NoServer", "5v5 needs the Thalassa server, and it does not answer. Play Solo for now.");
			return false;
		}
		if (GetServerStatus().TeamSize == 0)
		{
			Message = LOCTEXT("NoMatchmaking", "This server has no matchmaking (thalassa_headless_server --matchmaking).");
			return false;
		}
		if (!Session.Start(ServerAddress, ServerPort, PlayerName, FPlatformTime::Seconds()))
		{
			Message = Session.GetError();
			return false;
		}
		Message = FText::GetEmpty();
		SearchSeconds = 0.0f;
		SetState(EThalassaFrontEndState::Searching);
		return true;
	}
	Message = FText::GetEmpty();
	SearchSeconds = 0.0f;
	SetState(EThalassaFrontEndState::Searching);
	if (SoloSearchSeconds <= 0.0f)
	{
		EnterLobby();
	}
	return true;
}

void UThalassaFrontEndSubsystem::CancelSearch()
{
	if (State == EThalassaFrontEndState::Searching)
	{
		Session.Stop();
		Message = FText::GetEmpty();
		SetState(EThalassaFrontEndState::Menu);
	}
}

void UThalassaFrontEndSubsystem::EnterLobby()
{
	Lobby = FThalassaMatchSetup();
	Lobby.Mode = Mode;
	// The match's random seed: any value works (the simulation is deterministic from it; the replay records it).
	Lobby.Seed = static_cast<int64>(FDateTime::UtcNow().GetTicks() & 0x7FFFFFFF) | 1;
	FThalassaLobbyPlayer Me;
	Me.PlayerId = 1;  // the local match's viewer (AThalassaMatchGameMode); online the server's lobby assigns ids
	Me.Team = 0;
	Me.Name = PlayerName;
	Me.bLocal = true;
	Lobby.Players.Add(Me);
	SetState(EThalassaFrontEndState::Lobby);
}

bool UThalassaFrontEndSubsystem::PickHero(int32 HeroDefId)
{
	FThalassaLobbyPlayer* Me = Lobby.FindLocalPlayer();
	if (State != EThalassaFrontEndState::Lobby || !Me ||
	    !HeroPool.ContainsByPredicate([HeroDefId](const FThalassaUnitDefInfo& Hero) { return Hero.DefId == HeroDefId; }))
	{
		return false;
	}
	if (Me->bLocked)
	{
		return false;
	}
	const bool bTaken = Lobby.bUniqueHeroes && Lobby.Players.ContainsByPredicate([HeroDefId](const FThalassaLobbyPlayer& P)
	{
		return !P.bLocal && P.HeroDefId == HeroDefId;
	});
	if (bTaken)
	{
		return false;
	}
	if (Lobby.bOnline)
	{
		return Session.PickHero(HeroDefId);  // the server's answer shows in the lobby
	}
	Me->HeroDefId = HeroDefId;
	return true;
}

bool UThalassaFrontEndSubsystem::CanStartMatch() const
{
	if (State != EThalassaFrontEndState::Lobby)
	{
		return false;
	}
	const FThalassaLobbyPlayer* Me = Lobby.FindLocalPlayer();
	return Lobby.bOnline ? Me && Me->HeroDefId != 0 && !Me->bLocked : Lobby.AllPicked();
}

bool UThalassaFrontEndSubsystem::StartMatch()
{
	if (!CanStartMatch())
	{
		return false;
	}
	if (Lobby.bOnline)
	{
		return Session.LockHero();
	}
	SetState(EThalassaFrontEndState::InMatch);
	if (!OpenMap(MatchMap, MatchGameMode))
	{
		Message = LOCTEXT("NoMatchMap", "The match map is not configured (MatchMap in DefaultGame.ini).");
		SetState(EThalassaFrontEndState::Lobby);
		return false;
	}
	return true;
}

void UThalassaFrontEndSubsystem::LeaveLobby()
{
	if (State == EThalassaFrontEndState::Lobby)
	{
		Session.Stop();
		SetState(EThalassaFrontEndState::Menu);
	}
}

void UThalassaFrontEndSubsystem::ReportMatchFailed(const FText& Reason)
{
	UE_LOG(LogThalassa, Warning, TEXT("FrontEnd: the match could not be joined: %s"), *Reason.ToString());
	Message = FText::Format(LOCTEXT("MatchFailed", "The match could not be joined: {0}"), Reason);
	SetState(EThalassaFrontEndState::Menu);
	(void)OpenMap(MenuMap, TSoftClassPtr<AGameModeBase>());
	if (AutoMatchHero != 0)
	{
		UE_LOG(LogThalassa, Error, TEXT("FrontEnd: scripted loop failed, quitting"));
		QuitScriptedRun();
	}
}

void UThalassaFrontEndSubsystem::ReportMatchEnded(const FThalassaMatchSummary& Summary)
{
	LastSummary = Summary;
	LogSummary(Summary);
	SetState(EThalassaFrontEndState::PostMatch);
	AutoPostMatchSeconds = 0.0f;
	if (!OpenMap(MenuMap, TSoftClassPtr<AGameModeBase>()))
	{
		UE_LOG(LogThalassa, Error, TEXT("FrontEnd: MenuMap is not configured; the statistics cannot be shown"));
	}
}

void UThalassaFrontEndSubsystem::FinishMatch(FThalassaMatchSummary Summary, const FString& MapPackage,
                                             TFunctionRef<bool(const FString& Path)> SaveReplay)
{
	const FString Name = ThalassaReplayIndex::MakeMatchReplayName(Summary.EndedAt);
	const FString Path = ThalassaReplayIndex::GetDefaultFolder() / (Name + TEXT(".thr"));
	if (SaveReplay(Path))
	{
		Summary.ReplayName = Name;
		if (!ThalassaReplayIndex::WriteSidecar(Path, MapPackage, Summary))
		{
			UE_LOG(LogThalassa, Warning, TEXT("Match: the replay's summary could not be written next to %s"), *Path);
		}
	}
	else
	{
		UE_LOG(LogThalassa, Warning, TEXT("Match: the replay could not be saved to %s"), *Path);
	}
	ReportMatchEnded(Summary);
}

void UThalassaFrontEndSubsystem::ReturnToMenu()
{
	if (State == EThalassaFrontEndState::PostMatch)
	{
		SetState(EThalassaFrontEndState::Menu);
		RefreshReplays();  // the match's replay is new
	}
}

void UThalassaFrontEndSubsystem::RefreshReplays()
{
	Replays = ThalassaReplayIndex::List(ThalassaReplayIndex::GetDefaultFolder(), MaxListedReplays);
}

bool UThalassaFrontEndSubsystem::WatchReplay(const FString& Name)
{
	const FThalassaReplayEntry* Entry = Replays.FindByPredicate([&Name](const FThalassaReplayEntry& E) { return E.Name == Name; });
	if (State != EThalassaFrontEndState::Menu || !Entry)
	{
		return false;
	}
	PendingReplayPath = Entry->Path;
	SetState(EThalassaFrontEndState::WatchingReplay);
	const TSoftObjectPtr<UWorld> Map = Entry->MapPackage.IsEmpty()
		? ReplayFallbackMap
		: TSoftObjectPtr<UWorld>(FSoftObjectPath(Entry->MapPackage + TEXT(".") + FPackageName::GetShortName(Entry->MapPackage)));
	if (!OpenMap(Map, ReplayGameMode))
	{
		Message = LOCTEXT("NoReplayMap", "The replay's map cannot be opened.");
		SetState(EThalassaFrontEndState::Menu);
		return false;
	}
	return true;
}

void UThalassaFrontEndSubsystem::ExitReplay()
{
	if (State == EThalassaFrontEndState::WatchingReplay)
	{
		SetState(EThalassaFrontEndState::Menu);
		(void)OpenMap(MenuMap, TSoftClassPtr<AGameModeBase>());
	}
}

bool UThalassaFrontEndSubsystem::OpenMap(const TSoftObjectPtr<UWorld>& Map, const TSoftClassPtr<AGameModeBase>& GameMode)
{
	UGameInstance* GameInstance = GetGameInstance();
	UWorld* World = GameInstance ? GameInstance->GetWorld() : nullptr;
	if (!World || Map.IsNull())
	{
		return false;
	}
	// ?game= overrides the level's own game mode (World Settings): the Dota map is the sandbox's in the editor and a
	// lobby match or a replay when opened from here.
	const FString Options = GameMode.IsNull() ? FString() : FString::Printf(TEXT("game=%s"), *GameMode.ToSoftObjectPath().ToString());
	bMenuShown = false;  // until the menu level is back (OnMenuShown)
	UE_LOG(LogThalassa, Log, TEXT("FrontEnd: opening %s %s"), *Map.ToSoftObjectPath().GetLongPackageName(), *Options);
	UGameplayStatics::OpenLevelBySoftObjectPtr(World, Map, /*bAbsolute=*/true, Options);
	return true;
}

void UThalassaFrontEndSubsystem::TickAutoMatch(float DeltaTime)
{
	if (AutoMatchHero == 0 || bAutoQuitRequested)
	{
		return;
	}
	switch (State)
	{
	case EThalassaFrontEndState::Menu:
		// Only once the menu level is up (its game mode calls OnMenuShown): the first Menu tick may be the engine's
		// startup before any level.
		if (bMenuShown && (!bAutoOnline || GetServerStatus().IsOnline()))
		{
			SetMode(bAutoOnline ? EThalassaMatchMode::FiveVsFive : EThalassaMatchMode::Solo);
			if (!StartSearch())
			{
				UE_LOG(LogThalassa, Error, TEXT("FrontEnd: scripted search refused: %s"), *Message.ToString());
				QuitScriptedRun();
			}
		}
		break;
	case EThalassaFrontEndState::Lobby:
		if (Lobby.bOnline)
		{
			// Ask once, lock when the server has confirmed. Refused (taken): the server picks when the time is up.
			if (!bAutoPicked)
			{
				bAutoPicked = PickHero(AutoMatchHero);
			}
			else if (CanStartMatch())
			{
				(void)StartMatch();
			}
		}
		else if (!PickHero(AutoMatchHero) || !StartMatch())
		{
			UE_LOG(LogThalassa, Error, TEXT("FrontEnd: -ThalassaAutoMatch=%d cannot be picked / started"), AutoMatchHero);
			AutoMatchHero = 0;
		}
		break;
	case EThalassaFrontEndState::PostMatch:
		AutoPostMatchSeconds += DeltaTime;
		if (AutoPostMatchSeconds >= 2.0f)  // the statistics screen has been up for a moment
		{
			UE_LOG(LogThalassa, Display, TEXT("FrontEnd: scripted loop done (menu -> lobby -> match -> statistics), quitting"));
			QuitScriptedRun();
		}
		break;
	default:
		break;
	}
}

void UThalassaFrontEndSubsystem::QuitScriptedRun()
{
	bAutoQuitRequested = true;
	if (APlayerController* PC = GetGameInstance()->GetFirstLocalPlayerController())
	{
		PC->ConsoleCommand(TEXT("quit"));
	}
}

void UThalassaFrontEndSubsystem::LogSummary(const FThalassaMatchSummary& Summary) const
{
	UE_LOG(LogThalassa, Display, TEXT("FrontEnd: match ended: %s, winner team %d, %.0f s, replay '%s'"),
	       *UEnum::GetValueAsString(Summary.Outcome), Summary.WinnerTeam, Summary.DurationSeconds, *Summary.ReplayName);
	for (const FThalassaMatchPlayerResult& P : Summary.Players)
	{
		UE_LOG(LogThalassa, Display, TEXT("FrontEnd:   player %d team %d hero %d level %d K %d D %d LH %d DN %d gold %d"),
		       P.PlayerId, P.Team, P.HeroDefId, P.Level, P.Kills, P.Deaths, P.LastHits, P.Denies, P.GoldEarned);
	}
}

#undef LOCTEXT_NAMESPACE
