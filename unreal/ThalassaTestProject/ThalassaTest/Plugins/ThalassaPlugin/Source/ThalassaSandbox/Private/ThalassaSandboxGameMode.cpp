#include "ThalassaSandboxGameMode.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include "Presentation/ThalassaCameraPawn.h"
#include "Presentation/ThalassaHudWidget.h"
#include "Presentation/ThalassaHudSlotWidget.h"
#include "Presentation/ThalassaShopWidget.h"
#include "Core/ThalassaLog.h"
#include "Core/ThalassaSimQueries.h"
#include "Presentation/ThalassaPresenterComponent.h"
#include "Replay/ThalassaReplaySubsystem.h"
#include "ThalassaSandboxPlayerController.h"
#include "ThalassaSandboxScenario.h"
#include "Local/ThalassaWorldSubsystem.h"

AThalassaSandboxGameMode::AThalassaSandboxGameMode()
{
	PlayerControllerClass = AThalassaSandboxPlayerController::StaticClass();
	Scenarios = {
		UThalassaScenario_Empty::StaticClass(),
		UThalassaScenario_AbilityLab::StaticClass(),
		UThalassaScenario_Lane::StaticClass(),
		UThalassaScenario_TeamFight::StaticClass(),
		UThalassaScenario_Stress::StaticClass(),
		UThalassaScenario_Beast::StaticClass(),
		UThalassaScenario_Wizard::StaticClass(),
		UThalassaScenario_Assassin::StaticClass(),
		UThalassaScenario_NeutralCamps::StaticClass(),
		UThalassaScenario_KillStreak::StaticClass(),
		UThalassaScenario_Courier::StaticClass(),
		UThalassaScenario_Shop::StaticClass(),
		UThalassaScenario_Runes::StaticClass(),
		UThalassaScenario_Fountain::StaticClass(),
	};
}

UThalassaWorldSubsystem* AThalassaSandboxGameMode::GetSim() const
{
	return GetWorld() ? GetWorld()->GetSubsystem<UThalassaWorldSubsystem>() : nullptr;
}

int32 AThalassaSandboxGameMode::FindScenarioFromCommandLine() const
{
	FString Wanted;
	if (!FParse::Value(FCommandLine::Get(), TEXT("ThalassaScenario="), Wanted))
	{
		return StartScenarioIndex;
	}
	if (Wanted.IsNumeric())
	{
		return FCString::Atoi(*Wanted);
	}
	for (int32 I = 0; I < Scenarios.Num(); ++I)
	{
		const UThalassaSandboxScenario* Defaults = Scenarios[I] ? Scenarios[I]->GetDefaultObject<UThalassaSandboxScenario>() : nullptr;
		if (Defaults && (Defaults->DisplayName.Equals(Wanted, ESearchCase::IgnoreCase) ||
		                 Scenarios[I]->GetName().Contains(Wanted)))
		{
			return I;
		}
	}
	UE_LOG(LogThalassa, Warning, TEXT("Sandbox: no scenario '%s', using %d"), *Wanted, StartScenarioIndex);
	return StartScenarioIndex;
}

void AThalassaSandboxGameMode::BeginPlay()
{
	Super::BeginPlay();
	bSelectAllEveryFrame = FParse::Param(FCommandLine::Get(), TEXT("ThalassaSelectAll"));
	(void)FParse::Value(FCommandLine::Get(), TEXT("ThalassaShowTooltip="), PinnedTooltipSlot);
	bOpenShop = FParse::Param(FCommandLine::Get(), TEXT("ThalassaOpenShop"));
	(void)FParse::Value(FCommandLine::Get(), TEXT("ThalassaShowShopTooltip="), PinnedShopTooltipItem);
	(void)FParse::Value(FCommandLine::Get(), TEXT("ThalassaOpenItemMenu="), PinnedItemMenuSlot);
	if (bBakeNavMapFromLevel)
	{
		UThalassaWorldSubsystem* Sim = GetSim();
		if (!Sim || !Sim->BakeNavMapFromLevel(NavBake))
		{
			UE_LOG(LogThalassa, Warning, TEXT("Sandbox: no nav map baked from the level; units walk straight lines"));
		}
	}
	if (UThalassaWorldSubsystem* Sim = GetSim())
	{
		SimTickedHandle = Sim->OnSimTicked.AddUObject(this, &AThalassaSandboxGameMode::HandleSimTicked);
	}
	StartScenario(FindScenarioFromCommandLine());
}

void AThalassaSandboxGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UThalassaWorldSubsystem* Sim = GetSim())
	{
		Sim->OnSimTicked.Remove(SimTickedHandle);
	}
	SimTickedHandle.Reset();
	Super::EndPlay(EndPlayReason);
}

void AThalassaSandboxGameMode::HandleSimTicked(int64 Tick)
{
	if (ActiveScenario)
	{
		ActiveScenario->OnSimTick(GetSim(), Tick);
	}
}

void AThalassaSandboxGameMode::StartScenario(int32 Index)
{
	UThalassaWorldSubsystem* Sim = GetSim();
	if (!Sim || Scenarios.Num() == 0)
	{
		UE_LOG(LogThalassa, Error, TEXT("Sandbox: no world subsystem or no scenarios"));
		return;
	}
	ActiveIndex = ((Index % Scenarios.Num()) + Scenarios.Num()) % Scenarios.Num();
	const TSubclassOf<UThalassaSandboxScenario> Class = Scenarios[ActiveIndex];
	if (!Class)
	{
		UE_LOG(LogThalassa, Error, TEXT("Sandbox: scenario slot %d is empty"), ActiveIndex);
		return;
	}

	Presenter->ClearActors();  // entity handles of the previous match mean nothing in the new one
	ActiveScenario = NewObject<UThalassaSandboxScenario>(this, Class);
	if (bRecord)
	{
		Sim->StartRecordedMatch(ActiveScenario->Seed);
	}
	else
	{
		Sim->StartMatch(ActiveScenario->Seed);
	}
	Sim->SetLocalPlayer(1, 0);
	ActiveScenario->Setup(Sim);
	bAutoSaved = false;
	LastSaveMessage.Reset();

	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		if (AThalassaCameraPawn* Camera = Cast<AThalassaCameraPawn>(PC->GetPawn()))
		{
			// Scripted windowed runs may look elsewhere (a screenshot of another part of a big level).
			FVector Focus = ActiveScenario->CameraFocus;
			FParse::Value(FCommandLine::Get(), TEXT("ThalassaCameraX="), Focus.X);
			FParse::Value(FCommandLine::Get(), TEXT("ThalassaCameraY="), Focus.Y);
			Camera->FocusOn(Focus, /*bSnap=*/true);
		}
	}
	UE_LOG(LogThalassa, Log, TEXT("Sandbox: scenario %d '%s' (seed %lld), %d entities"), ActiveIndex,
	       *ActiveScenario->DisplayName, ActiveScenario->Seed, Sim->GetAllEntities().Num());
}

void AThalassaSandboxGameMode::CycleScenario(int32 Delta)
{
	StartScenario(ActiveIndex + Delta);
}

bool AThalassaSandboxGameMode::SaveReplay()
{
	UThalassaWorldSubsystem* Sim = GetSim();
	if (!Sim || !Sim->IsRecording())
	{
		LastSaveMessage = TEXT("not recording (bRecord is off)");
		return false;
	}
	const FString Path = UThalassaReplaySubsystem::GetDefaultReplayPath(ReplayName);
	const bool bOk = Sim->SaveRecordedReplay(Path);
	LastSaveMessage = FString::Printf(TEXT("%s %s (tick %lld)"), bOk ? TEXT("saved") : TEXT("FAILED to save"), *Path,
	                                  Sim->GetCurrentTick());
	UE_LOG(LogThalassa, Log, TEXT("Sandbox: replay %s"), *LastSaveMessage);
	return bOk;
}

void AThalassaSandboxGameMode::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (bSelectAllEveryFrame)
	{
		if (AThalassaPlayerControllerBase* PC = Cast<AThalassaPlayerControllerBase>(GetWorld()->GetFirstPlayerController()))
		{
			PC->SelectAll();  // units spawned since the last frame join (creep waves)
		}
	}
	if (PinnedTooltipSlot >= 0)
	{
		const AThalassaPlayerControllerBase* PC = Cast<AThalassaPlayerControllerBase>(GetWorld()->GetFirstPlayerController());
		UThalassaHudWidget* Hud = PC ? PC->GetHudWidget() : nullptr;
		if (Hud && Hud->GetAbilityTooltipSlot() != PinnedTooltipSlot)
		{
			Hud->ShowAbilityTooltip(PinnedTooltipSlot);
		}
	}
	if (PinnedItemMenuSlot >= 0)
	{
		const AThalassaPlayerControllerBase* PC = Cast<AThalassaPlayerControllerBase>(GetWorld()->GetFirstPlayerController());
		UThalassaHudWidget* Hud = PC ? PC->GetHudWidget() : nullptr;
		const UThalassaHudSlotWidget* ItemSlot = Hud ? Hud->GetItemSlot(PinnedItemMenuSlot) : nullptr;
		if (Hud && ItemSlot && !Hud->IsItemMenuOpen())
		{
			Hud->OpenItemMenu(*ItemSlot);
		}
	}
	if (bOpenShop || PinnedShopTooltipItem > 0)
	{
		const AThalassaPlayerControllerBase* PC = Cast<AThalassaPlayerControllerBase>(GetWorld()->GetFirstPlayerController());
		UThalassaHudWidget* Hud = PC ? PC->GetHudWidget() : nullptr;
		if (Hud && bOpenShop)
		{
			Hud->SetShopOpen(true);
			bOpenShop = false;  // once: the player may close it
		}
		const UThalassaShopWidget* Shop = Hud ? Hud->GetShopWidget() : nullptr;
		if (Hud && Shop && Hud->IsShopShown() && PinnedShopTooltipItem > 0)
		{
			Hud->ShowSlotTooltip(Shop->FindTile(PinnedShopTooltipItem));
		}
	}
	UThalassaWorldSubsystem* Sim = GetSim();
	if (!Sim || !Sim->IsMatchRunning())
	{
		return;
	}

	const int64 Tick = Sim->GetCurrentTick();
	const double MatchSeconds = static_cast<double>(Tick) / static_cast<double>(UThalassaWorldSubsystem::kTicksPerSecond);
	if (!bAutoSaved && AutoSaveAfterSeconds > 0.0f && MatchSeconds >= static_cast<double>(AutoSaveAfterSeconds))
	{
		bAutoSaved = true;
		(void)SaveReplay();
	}
}

void AThalassaSandboxGameMode::GetStatusLines(TArray<FString>& OutLines) const
{
	const UThalassaWorldSubsystem* Sim = GetSim();
	OutLines.Add(FString::Printf(TEXT("THALASSA SANDBOX  scenario %d/%d: %s"), ActiveIndex + 1, Scenarios.Num(),
	                             ActiveScenario ? *ActiveScenario->DisplayName : TEXT("-")));
	if (ActiveScenario && !ActiveScenario->Description.IsEmpty())
	{
		OutLines.Add(ActiveScenario->Description);
	}
	if (Sim && ActiveScenario)
	{
		const FString Progress = ActiveScenario->GetProgress(GetSim());
		if (!Progress.IsEmpty())
		{
			OutLines.Add(Progress);
		}
	}
	// Cheats of the selected units (G / C), so it is clear why a hero does not die or casts for free.
	const AThalassaSandboxPlayerController* PC = GetWorld() ? Cast<AThalassaSandboxPlayerController>(GetWorld()->GetFirstPlayerController()) : nullptr;
	if (Sim && PC)
	{
		TArray<FString> Cheats;
		for (const FThalassaEntityHandle& Unit : PC->GetCommandableSelection())
		{
			const FThalassaEntityInfo Info = Sim->GetEntityInfo(Unit);
			if (Info.bGodMode || Info.bFreeSpells)
			{
				Cheats.Add(FString::Printf(TEXT("%s%s%s"), *Info.Name, Info.bGodMode ? TEXT(" GOD MODE") : TEXT(""),
				                           Info.bFreeSpells ? TEXT(" FREE SPELLS") : TEXT("")));
			}
		}
		if (!Cheats.IsEmpty())
		{
			OutLines.Add(TEXT("cheats: ") + FString::Join(Cheats, TEXT(", ")));
		}
	}
	if (bBakeNavMapFromLevel)
	{
		OutLines.Add(Sim && Sim->HasNavMap() ? TEXT("nav map baked from the level (F9: debug overlay)")
		                                     : TEXT("nav map bake FAILED (see the log): units walk straight lines"));
	}
	if (Sim)
	{
		const int64 Tick = Sim->GetCurrentTick();
		OutLines.Add(FString::Printf(TEXT("tick %lld (%.1f s)  speed x%.2f%s%s  entities %d"), Tick,
		                             static_cast<double>(Tick) / static_cast<double>(UThalassaWorldSubsystem::kTicksPerSecond),
		                             Sim->GetTimeScale(), Sim->IsPaused() ? TEXT("  PAUSED") : TEXT(""),
		                             Sim->IsRecording() ? TEXT("  REC") : TEXT(""), Sim->GetAllEntities().Num()));
		OutLines.Add(ThalassaSimQueries::DescribeVisionView(Sim->GetPresentedSim(), Sim->GetVisionTeam()));
		float MeanMs = 0.0f;
		float MaxMs = 0.0f;
		int64 Ticks = 0;
		Sim->GetTickCost(MeanMs, MaxMs, Ticks);
		OutLines.Add(FString::Printf(TEXT("simulation tick %.3f ms mean, %.2f ms max (%lld ticks)"), MeanMs, MaxMs, Ticks));
	}
	if (!LastSaveMessage.IsEmpty())
	{
		OutLines.Add(LastSaveMessage);
	}
}
