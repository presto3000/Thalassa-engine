#include "FrontEnd/ThalassaNetMatchGameMode.h"

#include "Components/InputComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include "Core/ThalassaLog.h"
#include "Core/ThalassaMapContent.h"
#include "Core/ThalassaSimQueries.h"
#include "FrontEnd/ThalassaFrontEndSubsystem.h"
#include "FrontEnd/ThalassaMatchGameMode.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Net/ThalassaNetClientSubsystem.h"
#include "Presentation/ThalassaCameraPawn.h"
#include "thalassa/sim/sim_world.hpp"

AThalassaNetMatchGameMode::AThalassaNetMatchGameMode() = default;

UThalassaNetClientSubsystem* AThalassaNetMatchGameMode::GetNet() const
{
	return GetWorld() ? GetWorld()->GetSubsystem<UThalassaNetClientSubsystem>() : nullptr;
}

UThalassaFrontEndSubsystem* AThalassaNetMatchGameMode::GetFrontEnd() const
{
	return GetGameInstance() ? GetGameInstance()->GetSubsystem<UThalassaFrontEndSubsystem>() : nullptr;
}

const FThalassaMatchSetup* AThalassaNetMatchGameMode::GetLobby() const
{
	const UThalassaFrontEndSubsystem* FrontEnd = GetFrontEnd();
	const FThalassaMatchSetup* Pending = FrontEnd ? FrontEnd->GetPendingMatch() : nullptr;
	return Pending && Pending->bOnline ? Pending : nullptr;
}

AThalassaNetGameMode::FServerTarget AThalassaNetMatchGameMode::ResolveServer() const
{
	const FThalassaMatchSetup* Lobby = GetLobby();
	if (!Lobby)
	{
		return Super::ResolveServer();
	}
	FServerTarget Target;
	Target.Host = GetFrontEnd()->ServerAddress;
	Target.Port = GetFrontEnd()->ServerPort;
	Target.MatchId = Lobby->MatchId;
	Target.SeatToken = Lobby->SeatToken;
	return Target;
}

void AThalassaNetMatchGameMode::BeginPlay()
{
	FParse::Value(FCommandLine::Get(), TEXT("ThalassaHero="), HeroDefId);
	FParse::Value(FCommandLine::Get(), TEXT("ThalassaLeaveMatchAfter="), LeaveAfterSeconds);
	if (const FThalassaMatchSetup* Lobby = GetLobby())
	{
		const FThalassaLobbyPlayer* Me = Lobby->FindLocalPlayer();
		HeroDefId = Me ? Me->HeroDefId : 0;
		bHeroRequested = true;  // the server put every seat's hero on the map
	}
	Super::BeginPlay();  // connects (PrepareConnection first)
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		EnableInput(PC);
		if (InputComponent)
		{
			InputComponent->BindKey(EKeys::F10, IE_Pressed, this, &AThalassaNetMatchGameMode::LeaveMatch);
		}
	}
}

bool AThalassaNetMatchGameMode::PrepareConnection(UThalassaNetClientSubsystem& Net)
{
	const UThalassaWorldSubsystem* Sim = GetWorld()->GetSubsystem<UThalassaWorldSubsystem>();
	if (!Sim)
	{
		UE_LOG(LogThalassa, Error, TEXT("Net match: no UThalassaWorldSubsystem to bake the level's nav map; not connecting"));
		return false;
	}
	const FThalassaMapContent Content = CollectThalassaMapContent(*GetWorld());
	if (Content.IsEmpty())
	{
		UE_LOG(LogThalassa, Warning, TEXT("Net match: the level has no map content; the server must host an empty map"));
	}
	// The local match's settings: the ones the exported map file was made with.
	const AThalassaMatchGameMode* Local = GetDefault<AThalassaMatchGameMode>();
	Net.SetMap(Sim->BakeLevelNavMap(Local->NavBake), thalassa::sim::map_hash(ToThalassaMapDef(Content, Local->TreeRadiusCm)));
	return true;
}

void AThalassaNetMatchGameMode::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UThalassaNetClientSubsystem* Net = GetNet();
	if (bFinished || !Net)
	{
		return;
	}
	// The server ended the match (an ancient fell and its grace time passed, or everybody left): finish with its verdict.
	int32 ServerWinner = -1;
	bool bAbandoned = false;
	if (Net->GetMatchEnd(ServerWinner, bAbandoned))
	{
		FinishMatch(bAbandoned ? EThalassaMatchOutcome::Abandoned
		                       : (Net->GetLocalTeam() == ServerWinner ? EThalassaMatchOutcome::Victory : EThalassaMatchOutcome::Defeat),
		            ServerWinner);
		return;
	}
	if (!Net->IsJoined())
	{
		if (JoinedAtSeconds >= 0.0)
		{
			UE_LOG(LogThalassa, Warning, TEXT("Net match: the connection to the server was lost (%s)"), *Net->GetStatusText());
			FinishMatch(EThalassaMatchOutcome::Abandoned, -1);
		}
		else if (GetLobby() && Net->GetNetState() != EThalassaNetState::Connecting)
		{
			// Refused (another map ...) or no answer: back to the menu with the reason.
			bFinished = true;
			GetFrontEnd()->ReportMatchFailed(FText::FromString(Net->GetLastConnectError().IsEmpty() ? Net->GetStatusText() : Net->GetLastConnectError()));
		}
		return;
	}
	const thalassa::sim::SimWorld* Confirmed = Net->GetConfirmedSim();
	const int64 Now = Confirmed ? static_cast<int64>(Confirmed->ticks_simulated()) : 0;
	if (JoinedAtSeconds < 0.0)
	{
		JoinedAtSeconds = GetWorld()->GetRealTimeSeconds();
	}
	if (!bHeroRequested || !bCameraPlaced)
	{
		bool bFound = false;
		const FVector Start = CollectThalassaMapContent(*GetWorld()).GetHeroStart(Net->GetLocalTeam(), bFound);
		if (!bHeroRequested)
		{
			// Only the def counts: the server places the hero on the team's start. Asking for it there keeps the hero the
			// prediction shows until the server's answer arrives (about a round trip) in the right place.
			bHeroRequested = Net->RequestSpawn(HeroDefId, Start);
			if (bHeroRequested)
			{
				UE_LOG(LogThalassa, Log, TEXT("Net match: player %d (team %d) asks for hero %d"), Net->GetLocalPlayerId(),
				       Net->GetLocalTeam(), HeroDefId);
			}
		}
		if (!bCameraPlaced)
		{
			bCameraPlaced = true;
			const APlayerController* PC = GetWorld()->GetFirstPlayerController();
			if (AThalassaCameraPawn* Camera = PC ? Cast<AThalassaCameraPawn>(PC->GetPawn()) : nullptr; Camera && bFound)
			{
				Camera->FocusOn(Start, /*bSnap=*/true);
			}
		}
	}

	// The result counts once the server has confirmed it (the predicted world could still change).
	int32 Winner = -1;
	int32 Loser = -1;
	if (DecidedAtTick < 0 && ThalassaSimQueries::GetMatchResult(Confirmed, Winner, Loser))
	{
		DecidedAtTick = Now;
	}
	const float EndScreenSeconds = GetDefault<AThalassaMatchGameMode>()->EndScreenSeconds;
	if (DecidedAtTick >= 0 &&
	    static_cast<double>(Now - DecidedAtTick) >= static_cast<double>(EndScreenSeconds) * UThalassaWorldSubsystem::kTicksPerSecond)
	{
		(void)ThalassaSimQueries::GetMatchResult(Confirmed, Winner, Loser);
		FinishMatch(Net->GetLocalTeam() == Winner ? EThalassaMatchOutcome::Victory : EThalassaMatchOutcome::Defeat, Winner);
	}
	else if (LeaveAfterSeconds > 0.0f && GetWorld()->GetRealTimeSeconds() - JoinedAtSeconds >= static_cast<double>(LeaveAfterSeconds))
	{
		LeaveMatch();
	}
}

void AThalassaNetMatchGameMode::LeaveMatch()
{
	FinishMatch(EThalassaMatchOutcome::Abandoned, -1);
}

void AThalassaNetMatchGameMode::FinishMatch(EThalassaMatchOutcome Outcome, int32 WinnerTeam)
{
	const UThalassaNetClientSubsystem* Net = GetNet();
	if (bFinished || !Net)
	{
		return;
	}
	bFinished = true;
	if (UThalassaFrontEndSubsystem* FrontEnd = GetFrontEnd())
	{
		FThalassaMatchSummary Summary = BuildSummary(*Net, Outcome, WinnerTeam);
		if (const FThalassaMatchSetup* Lobby = GetLobby())
		{
			Summary.Mode = Lobby->Mode;
			for (FThalassaMatchPlayerResult& Row : Summary.Players)
			{
				const int32 PlayerId = Row.PlayerId;
				if (const FThalassaLobbyPlayer* Seat = Lobby->Players.FindByPredicate([PlayerId](const FThalassaLobbyPlayer& P) { return P.PlayerId == PlayerId; }))
				{
					Row.Name = Seat->Name;
				}
			}
		}
		// The client's replay of the confirmed ticks: the server's match, watchable from the menu's replay box.
		FrontEnd->FinishMatch(MoveTemp(Summary), UWorld::RemovePIEPrefix(GetWorld()->GetOutermost()->GetName()),
		                      [Net](const FString& Path) { return Net->SaveReplay(Path); });
	}
}

FThalassaMatchSummary AThalassaNetMatchGameMode::BuildSummary(const UThalassaNetClientSubsystem& Net, EThalassaMatchOutcome Outcome,
                                                             int32 WinnerTeam)
{
	FThalassaMatchSummary Summary;
	Summary.Outcome = Outcome;
	Summary.WinnerTeam = WinnerTeam;
	Summary.LocalTeam = Net.GetLocalTeam();
	Summary.EndedAt = FDateTime::Now();
	const thalassa::sim::SimWorld* Confirmed = Net.GetConfirmedSim();
	if (!Confirmed)
	{
		return Summary;
	}
	Summary.DurationSeconds = static_cast<float>(Confirmed->ticks_simulated()) / static_cast<float>(UThalassaWorldSubsystem::kTicksPerSecond);
	for (const FThalassaPlayerStatus& Status : ThalassaSimQueries::GetScoreboard(Confirmed))
	{
		if (!Status.Hero.IsValid())
		{
			continue;  // a player without a hero (it never asked, or the map's owner of buildings and creeps)
		}
		FThalassaMatchPlayerResult Row = FThalassaMatchPlayerResult::FromStatus(Status);
		Row.Name = FString::Printf(TEXT("Player %d"), Status.PlayerId);
		Row.HeroDefId = ThalassaSimQueries::GetDefId(Confirmed, Status.Hero);
		Row.bLocal = Status.PlayerId == Net.GetLocalPlayerId();
		Summary.Players.Add(Row);
	}
	// Joined without a lobby (FinishMatch knows the lobby's mode): one player is a Solo match, more are a team match.
	Summary.Mode = Summary.Players.Num() > 1 ? EThalassaMatchMode::FiveVsFive : EThalassaMatchMode::Solo;
	return Summary;
}

void AThalassaNetMatchGameMode::GetStatusLines(TArray<FString>& OutLines) const
{
	Super::GetStatusLines(OutLines);
	const UThalassaNetClientSubsystem* Net = GetNet();
	if (!Net || !Net->IsJoined())
	{
		return;
	}
	// Teams come from the lobby's seats, without a lobby from the join order: the first player Radiant (0), the next Dire (1).
	OutLines.Add(FString::Printf(TEXT("you: player %d, team %d (%s)"), Net->GetLocalPlayerId(), Net->GetLocalTeam(),
	                             Net->GetLocalTeam() == 0 ? TEXT("Radiant") : TEXT("Dire")));
	const int64 Desync = Net->GetDesyncTick();
	OutLines.Add(Desync >= 0 ? FString::Printf(TEXT("DESYNC at tick %lld: this client no longer matches the server"), Desync)
	                         : FString::Printf(TEXT("in sync (%lld state hashes checked) | hero %d %s | F10: leave"),
	                                           Net->GetStateHashesChecked(), HeroDefId,
	                                           bHeroRequested ? TEXT("requested") : TEXT("not requested yet")));
}
