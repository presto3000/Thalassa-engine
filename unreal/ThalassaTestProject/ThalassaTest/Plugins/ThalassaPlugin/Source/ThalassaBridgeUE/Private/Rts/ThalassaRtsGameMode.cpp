#include "Rts/ThalassaRtsGameMode.h"

#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameMapsSettings.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include "Core/ThalassaLog.h"
#include "Core/ThalassaMapContent.h"
#include "Core/ThalassaRtsQueries.h"
#include "Core/ThalassaSimQueries.h"
#include "Debug/ThalassaNavDebugSubsystem.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Presentation/ThalassaCameraPawn.h"
#include "Presentation/ThalassaPresenterComponent.h"
#include "Rts/ThalassaRtsPlayerController.h"

AThalassaRtsGameMode::AThalassaRtsGameMode()
{
	PlayerControllerClass = AThalassaRtsPlayerController::StaticClass();
	Sides = {FThalassaRtsSide{1, 0}, FThalassaRtsSide{2, 1}};
}

UThalassaWorldSubsystem* AThalassaRtsGameMode::GetSim() const
{
	return GetWorld() ? GetWorld()->GetSubsystem<UThalassaWorldSubsystem>() : nullptr;
}

TArray<FThalassaEntityHandle> AThalassaRtsGameMode::StartSides(UThalassaWorldSubsystem& Sim, const TArray<FThalassaRtsSide>& InSides,
                                                               const FThalassaMapContent& Content)
{
	TArray<FThalassaEntityHandle> Bases;
	for (const FThalassaRtsSide& Side : InSides)
	{
		bool bFound = false;
		const FVector Start = Content.GetHeroStart(Side.Team, bFound);
		if (!bFound)
		{
			UE_LOG(LogThalassa, Warning, TEXT("Rts: the level has no start marker for team %d"), Side.Team);
			Bases.Add(FThalassaEntityHandle());
			continue;
		}
		Bases.Add(Sim.SpawnStartingBase(Side.PlayerId, Side.Team, Start));
	}
	return Bases;
}

void AThalassaRtsGameMode::BeginPlay()
{
	Super::BeginPlay();
	UThalassaWorldSubsystem* Sim = GetSim();
	if (!Sim || Sides.IsEmpty())
	{
		UE_LOG(LogThalassa, Error, TEXT("Rts: no UThalassaWorldSubsystem or no sides"));
		return;
	}
	if (UThalassaNavDebugSubsystem* NavDebug = GetWorld()->GetSubsystem<UThalassaNavDebugSubsystem>())
	{
		NavDebug->bHotkeysEnabled = false;  // Ctrl + digits make control groups here
	}
	if (!Sim->BakeNavMapFromLevel(NavBake))
	{
		UE_LOG(LogThalassa, Warning, TEXT("Rts: no nav map baked from the level; units walk straight lines"));
	}
	Presenter->ClearActors();
	Sim->SetRuleSet(EThalassaRuleSet::Rts);
	Sim->StartMatch(Seed);
	const FThalassaMapContent Content = CollectThalassaMapContent(*GetWorld());
	if (Content.IsEmpty())
	{
		UE_LOG(LogThalassa, Warning, TEXT("Rts: the level has no map content (run Scripts/create_thalassa_levels.py)"));
	}
	(void)Sim->SpawnMapContent(Content);
	(void)StartSides(*Sim, Sides, Content);
	Starts.Reset();
	for (const FThalassaRtsSide& Side : Sides)
	{
		bool bFound = false;
		Starts.Add(Content.GetHeroStart(Side.Team, bFound));
	}
	int32 FirstSide = 0;
	FParse::Value(FCommandLine::Get(), TEXT("ThalassaRtsSide="), FirstSide);
	PlaySide(FMath::Clamp(FirstSide, 0, Sides.Num() - 1));
	BindKeys();
	const FThalassaRtsPlayerStatus Status = ThalassaRtsQueries::GetPlayerStatus(Sim->GetPresentedSim(), Sides[PlayedSide].PlayerId);
	UE_LOG(LogThalassa, Log, TEXT("Rts: 1v1 started (seed %lld), %d sides, side %d: %d crystals, supply %d / %d"), Seed, Sides.Num(),
	       PlayedSide, Status.Crystals, Status.SupplyUsed, Status.SupplyCap);
}

void AThalassaRtsGameMode::PlaySide(int32 Index)
{
	UThalassaWorldSubsystem* Sim = GetSim();
	if (!Sim || !Sides.IsValidIndex(Index))
	{
		return;
	}
	PlayedSide = Index;
	Sim->SetLocalPlayer(Sides[Index].PlayerId, Sides[Index].Team);
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (AThalassaRtsPlayerController* Rts = Cast<AThalassaRtsPlayerController>(PC))
	{
		Rts->CancelPlacement();
		Rts->SetSelection({});
	}
	if (AThalassaCameraPawn* Camera = PC ? Cast<AThalassaCameraPawn>(PC->GetPawn()) : nullptr; Camera && Starts.IsValidIndex(Index))
	{
		Camera->FocusOn(Starts[Index], /*bSnap=*/true);
	}
	if (Presenter)
	{
		Presenter->ClearActors();  // relation colors (own / enemy) and the fog follow the new viewer
	}
}

void AThalassaRtsGameMode::BindKeys()
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC)
	{
		return;
	}
	EnableInput(PC);
	if (!InputComponent)
	{
		return;
	}
	InputComponent->BindKey(EKeys::F10, IE_Pressed, this, &AThalassaRtsGameMode::LeaveMatch);
	if (bAllowSideSwitch)
	{
		InputComponent->BindKey(EKeys::F6, IE_Pressed, this, &AThalassaRtsGameMode::SwitchSide);
	}
}

void AThalassaRtsGameMode::LeaveMatch()
{
	const FString Menu = UGameMapsSettings::GetGameDefaultMap();
	UE_LOG(LogThalassa, Log, TEXT("Rts: leaving the match for %s"), *Menu);
	UGameplayStatics::OpenLevel(this, FName(*Menu));
}

void AThalassaRtsGameMode::GetStatusLines(TArray<FString>& OutLines) const
{
	Super::GetStatusLines(OutLines);
	const UThalassaWorldSubsystem* Sim = GetSim();
	if (!Sim || !Sides.IsValidIndex(PlayedSide))
	{
		return;
	}
	OutLines.Add(FString::Printf(TEXT("Rts 1v1: side %d (player %d)%s | F10 leave"), PlayedSide, Sides[PlayedSide].PlayerId,
	                             bAllowSideSwitch ? TEXT(" | F6 switch side") : TEXT("")));
}

void AThalassaRtsGameMode::LogSummary() const
{
	Super::LogSummary();
	const UThalassaWorldSubsystem* Sim = GetSim();
	if (!Sim)
	{
		return;
	}
	for (const FThalassaRtsSide& Side : Sides)
	{
		const FThalassaRtsPlayerStatus Status = ThalassaRtsQueries::GetPlayerStatus(Sim->GetPresentedSim(), Side.PlayerId);
		UE_LOG(LogThalassa, Log, TEXT("Rts summary: player %d team %d: %d crystals (%d gathered), supply %d / %d"), Side.PlayerId,
		       Side.Team, Status.Crystals, Status.GatheredCrystals, Status.SupplyUsed, Status.SupplyCap);
	}
}
