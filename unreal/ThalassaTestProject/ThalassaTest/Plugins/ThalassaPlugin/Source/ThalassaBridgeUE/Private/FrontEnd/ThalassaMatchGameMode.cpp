#include "FrontEnd/ThalassaMatchGameMode.h"

#include "Components/InputComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

#include "Core/ThalassaLog.h"
#include "Core/ThalassaMapContent.h"
#include "Core/ThalassaSimQueries.h"
#include "Framework/ThalassaLocalPlayerController.h"
#include "FrontEnd/ThalassaFrontEndSubsystem.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Presentation/ThalassaCameraPawn.h"
#include "Presentation/ThalassaPresenterComponent.h"

AThalassaMatchGameMode::AThalassaMatchGameMode()
{
	PlayerControllerClass = AThalassaLocalPlayerController::StaticClass();
}

UThalassaWorldSubsystem* AThalassaMatchGameMode::GetSim() const
{
	return GetWorld() ? GetWorld()->GetSubsystem<UThalassaWorldSubsystem>() : nullptr;
}

void AThalassaMatchGameMode::SpawnHeroes(UThalassaWorldSubsystem& Sim, const FThalassaMatchSetup& InSetup,
                                         const FThalassaMapContent& Content, float SpacingCm)
{
	TMap<int32, int32> SeatsTaken;  // team -> heroes placed so far
	for (const FThalassaLobbyPlayer& Player : InSetup.Players)
	{
		bool bFound = false;
		const FVector Start = Content.GetHeroStart(Player.Team, bFound);
		if (!bFound)
		{
			UE_LOG(LogThalassa, Warning, TEXT("Match: the level has no hero start for team %d"), Player.Team);
		}
		// The first hero on the start, the next ones in a ring around it (five per team in a 5v5).
		int32& Seat = SeatsTaken.FindOrAdd(Player.Team);
		const double Angle = static_cast<double>(Seat) * UE_DOUBLE_TWO_PI / 5.0;
		const FVector Offset = Seat == 0 ? FVector::ZeroVector
		                                 : FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * static_cast<double>(SpacingCm);
		++Seat;
		if (!Sim.SpawnUnitFromDef(Player.HeroDefId, Start + Offset, Player.PlayerId, Player.Team).IsValid())
		{
			UE_LOG(LogThalassa, Error, TEXT("Match: hero %d of player %d could not be spawned"), Player.HeroDefId, Player.PlayerId);
		}
	}
}

void AThalassaMatchGameMode::BeginPlay()
{
	Super::BeginPlay();
	FString ExportPath;
	if (FParse::Value(FCommandLine::Get(), TEXT("ThalassaExportMap="), ExportPath) || FParse::Param(FCommandLine::Get(), TEXT("ThalassaExportMap")))
	{
		(void)ExportMapFile(*GetWorld(), ExportPath);  // before the match spawns anything: the level as authored
	}
	UThalassaWorldSubsystem* Sim = GetSim();
	UThalassaFrontEndSubsystem* FrontEnd = GetGameInstance() ? GetGameInstance()->GetSubsystem<UThalassaFrontEndSubsystem>() : nullptr;
	if (!Sim)
	{
		UE_LOG(LogThalassa, Error, TEXT("Match: no UThalassaWorldSubsystem"));
		return;
	}
	if (const FThalassaMatchSetup* Pending = FrontEnd ? FrontEnd->GetPendingMatch() : nullptr)
	{
		Setup = *Pending;
	}
	else
	{
		UE_LOG(LogThalassa, Warning, TEXT("Match: opened without a lobby; Solo with hero %d"), DefaultHeroDefId);
		Setup = FThalassaMatchSetup();
		FThalassaLobbyPlayer Solo;
		Solo.PlayerId = 1;
		Solo.Name = TEXT("Player");
		Solo.HeroDefId = DefaultHeroDefId;
		Solo.bLocal = true;
		Setup.Players.Add(Solo);
	}
	const FThalassaLobbyPlayer* Me = Setup.FindLocalPlayer();
	if (!Me)
	{
		UE_LOG(LogThalassa, Error, TEXT("Match: the lobby has no local player"));
		return;
	}

	if (!Sim->BakeNavMapFromLevel(NavBake))
	{
		UE_LOG(LogThalassa, Warning, TEXT("Match: no nav map baked from the level; units walk straight lines"));
	}
	Presenter->ClearActors();
	Sim->StartRecordedMatch(Setup.Seed);
	Sim->SetLocalPlayer(Me->PlayerId, Me->Team);
	const FThalassaMapContent Content = CollectThalassaMapContent(*GetWorld());
	if (Content.IsEmpty())
	{
		UE_LOG(LogThalassa, Warning, TEXT("Match: the level has no map content (run Scripts/create_thalassa_dota_map.py)"));
	}
	(void)Sim->SpawnMapContent(Content, TreeRadiusCm);
	SpawnHeroes(*Sim, Setup, Content, HeroSpacingCm);
	SimTickedHandle = Sim->OnSimTicked.AddUObject(this, &AThalassaMatchGameMode::HandleSimTicked);

	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		if (AThalassaCameraPawn* Camera = Cast<AThalassaCameraPawn>(PC->GetPawn()))
		{
			bool bFound = false;
			Camera->FocusOn(Content.GetHeroStart(Me->Team, bFound), /*bSnap=*/true);
		}
	}
	FParse::Value(FCommandLine::Get(), TEXT("ThalassaLeaveMatchAfter="), LeaveAfterSeconds);
	BindKeys();
	int32 Lanes = 0;
	int32 Waves = 0;
	ThalassaSimQueries::GetLaneWaves(Sim->GetPresentedSim(), Lanes, Waves);
	UE_LOG(LogThalassa, Log, TEXT("Match: %s, %d players, seed %lld, %d lanes"), *UEnum::GetValueAsString(Setup.Mode),
	       Setup.Players.Num(), Setup.Seed, Lanes);
}

void AThalassaMatchGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UThalassaWorldSubsystem* Sim = GetSim())
	{
		Sim->OnSimTicked.Remove(SimTickedHandle);
	}
	SimTickedHandle.Reset();
	Super::EndPlay(EndPlayReason);
}

void AThalassaMatchGameMode::BindKeys()
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC)
	{
		return;
	}
	EnableInput(PC);
	if (InputComponent)
	{
		InputComponent->BindKey(EKeys::F10, IE_Pressed, this, &AThalassaMatchGameMode::LeaveMatch);
	}
}

void AThalassaMatchGameMode::HandleSimTicked(int64 Tick)
{
	if (UThalassaWorldSubsystem* Sim = GetSim())
	{
		int32 Winner = -1;
		int32 Loser = -1;
		if (DecidedAtTick < 0 && ThalassaSimQueries::GetMatchResult(Sim->GetPresentedSim(), Winner, Loser))
		{
			DecidedAtTick = Tick;
		}
	}
}

void AThalassaMatchGameMode::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	const UThalassaWorldSubsystem* Sim = GetSim();
	if (bFinished || !Sim || !Sim->IsMatchRunning())
	{
		return;
	}
	const int64 Now = Sim->GetCurrentTick();
	const double MatchSeconds = static_cast<double>(Now) / static_cast<double>(UThalassaWorldSubsystem::kTicksPerSecond);
	if (DecidedAtTick >= 0 &&
	    static_cast<double>(Now - DecidedAtTick) >= static_cast<double>(EndScreenSeconds) * UThalassaWorldSubsystem::kTicksPerSecond)
	{
		int32 Winner = -1;
		int32 Loser = -1;
		(void)ThalassaSimQueries::GetMatchResult(Sim->GetPresentedSim(), Winner, Loser);
		const FThalassaLobbyPlayer* Me = Setup.FindLocalPlayer();
		FinishMatch(Me && Me->Team == Winner ? EThalassaMatchOutcome::Victory : EThalassaMatchOutcome::Defeat, Winner);
	}
	else if (LeaveAfterSeconds > 0.0f && MatchSeconds >= static_cast<double>(LeaveAfterSeconds))
	{
		LeaveMatch();
	}
}

void AThalassaMatchGameMode::LeaveMatch()
{
	FinishMatch(EThalassaMatchOutcome::Abandoned, -1);
}

FThalassaMatchSummary AThalassaMatchGameMode::BuildSummary(EThalassaMatchOutcome Outcome, int32 WinnerTeam) const
{
	FThalassaMatchSummary Summary;
	Summary.Mode = Setup.Mode;
	Summary.Outcome = Outcome;
	Summary.WinnerTeam = WinnerTeam;
	const FThalassaLobbyPlayer* Me = Setup.FindLocalPlayer();
	Summary.LocalTeam = Me ? Me->Team : 0;
	Summary.EndedAt = FDateTime::Now();
	const UThalassaWorldSubsystem* Sim = GetSim();
	if (!Sim)
	{
		return Summary;
	}
	Summary.DurationSeconds = static_cast<float>(Sim->GetCurrentTick()) / static_cast<float>(UThalassaWorldSubsystem::kTicksPerSecond);
	for (const FThalassaLobbyPlayer& Player : Setup.Players)
	{
		const FThalassaPlayerStatus Status = ThalassaSimQueries::GetPlayerStatus(Sim->GetPresentedSim(), Player.PlayerId);
		FThalassaMatchPlayerResult Row = FThalassaMatchPlayerResult::FromStatus(Status);
		Row.PlayerId = Player.PlayerId;
		Row.Team = Player.Team;
		Row.Name = Player.Name;
		Row.HeroDefId = Player.HeroDefId;
		Row.bLocal = Player.bLocal;
		Summary.Players.Add(Row);
	}
	return Summary;
}

void AThalassaMatchGameMode::FinishMatch(EThalassaMatchOutcome Outcome, int32 WinnerTeam)
{
	UThalassaWorldSubsystem* Sim = GetSim();
	if (bFinished || !Sim)
	{
		return;
	}
	bFinished = true;
	UThalassaFrontEndSubsystem* FrontEnd = GetGameInstance() ? GetGameInstance()->GetSubsystem<UThalassaFrontEndSubsystem>() : nullptr;
	if (FrontEnd)
	{
		FrontEnd->FinishMatch(BuildSummary(Outcome, WinnerTeam), UWorld::RemovePIEPrefix(GetWorld()->GetOutermost()->GetName()),
		                      [Sim](const FString& Path) { return Sim->SaveRecordedReplay(Path); });
	}
}

void AThalassaMatchGameMode::GetStatusLines(TArray<FString>& OutLines) const
{
	OutLines.Add(FString::Printf(TEXT("THALASSA MATCH  %s, %d players  (F10 leave)"), *UEnum::GetDisplayValueAsText(Setup.Mode).ToString(),
	                             Setup.Players.Num()));
	const UThalassaWorldSubsystem* Sim = GetSim();
	if (!Sim)
	{
		return;
	}
	int32 Winner = -1;
	int32 Loser = -1;
	if (ThalassaSimQueries::GetMatchResult(Sim->GetPresentedSim(), Winner, Loser))
	{
		const FThalassaLobbyPlayer* Me = Setup.FindLocalPlayer();
		OutLines.Add(FString::Printf(TEXT("%s: team %d destroyed the ancient"), Me && Me->Team == Winner ? TEXT("VICTORY") : TEXT("DEFEAT"),
		                             Winner));
	}
	int32 Lanes = 0;
	int32 Waves = 0;
	ThalassaSimQueries::GetLaneWaves(Sim->GetPresentedSim(), Lanes, Waves);
	OutLines.Add(FString::Printf(TEXT("wave %d  tick %lld"), Waves, Sim->GetCurrentTick()));
}

FString AThalassaMatchGameMode::DefaultMapFilePath(const UWorld& World)
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Thalassa"), TEXT("Maps"),
	                       UWorld::RemovePIEPrefix(World.GetMapName()) + TEXT(".tmap"));
}

bool AThalassaMatchGameMode::ExportMapFile(UWorld& World, const FString& Path)
{
	UThalassaWorldSubsystem* Sim = World.GetSubsystem<UThalassaWorldSubsystem>();
	if (!Sim)
	{
		UE_LOG(LogThalassa, Error, TEXT("Map export: no UThalassaWorldSubsystem"));
		return false;
	}
	const AThalassaMatchGameMode* Running = World.GetAuthGameMode<AThalassaMatchGameMode>();
	const AThalassaMatchGameMode* Settings = Running ? Running : GetDefault<AThalassaMatchGameMode>();
	const FString Target = FPaths::ConvertRelativePathToFull(Path.IsEmpty() ? DefaultMapFilePath(World) : Path);
	return Sim->ExportMapFile(Target, Settings->NavBake, Settings->TreeRadiusCm);
}

namespace
{
	void ThalassaExportMapConsoleCommand(const TArray<FString>& Args, UWorld* World)
	{
		if (!World)
		{
			UE_LOG(LogThalassa, Error, TEXT("thalassa.map.export: no world"));
			return;
		}
		(void)AThalassaMatchGameMode::ExportMapFile(*World, Args.IsEmpty() ? FString() : Args[0]);
	}

	FAutoConsoleCommandWithWorldAndArgs GThalassaExportMapCommand(
		TEXT("thalassa.map.export"),
		TEXT("thalassa.map.export [Path] - writes the open level's map file (content + nav map) for the dedicated server's --map; ")
		TEXT("default Saved/Thalassa/Maps/<level>.tmap"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&ThalassaExportMapConsoleCommand));
}
