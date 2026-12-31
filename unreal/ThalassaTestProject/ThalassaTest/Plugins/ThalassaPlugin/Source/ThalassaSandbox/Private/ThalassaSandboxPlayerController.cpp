#include "ThalassaSandboxPlayerController.h"

#include "Engine/World.h"
#include "InputCoreTypes.h"

#include "ThalassaSandboxGameMode.h"
#include "Core/ThalassaSimQueries.h"
#include "Presentation/ThalassaUnitActor.h"
#include "Local/ThalassaWorldSubsystem.h"

AThalassaSandboxGameMode* AThalassaSandboxPlayerController::GetSandbox() const
{
	return GetWorld() ? GetWorld()->GetAuthGameMode<AThalassaSandboxGameMode>() : nullptr;
}

void AThalassaSandboxPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();
	if (!InputComponent)
	{
		return;
	}
	const FKey Digits[] = {EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six, EKeys::Seven,
	                       EKeys::Eight, EKeys::Nine};
	for (int32 I = 0; I < static_cast<int32>(UE_ARRAY_COUNT(Digits)); ++I)
	{
		BindKeyLambda(Digits[I], [this, I]() { OnSpawnKey(I); });
	}
	BindKeyLambda(EKeys::G, [this]() { ToggleSelectionCheat(/*bGodMode=*/true); });
	BindKeyLambda(EKeys::C, [this]() { ToggleSelectionCheat(/*bGodMode=*/false); });
	BindKeyLambda(EKeys::L, [this]() { LevelUpSelection(/*bToMax=*/IsShiftDown()); });
	BindKeyLambda(EKeys::T, [this]() { OnModifierKey(); });
	BindKeyLambda(EKeys::P, [this]()
	{
		if (UThalassaWorldSubsystem* Sim = GetSim()) { Sim->SetPaused(!Sim->IsPaused()); }
	});
	BindKeyLambda(EKeys::N, [this]()
	{
		if (UThalassaWorldSubsystem* Sim = GetSim()) { Sim->StepTicks(1); }
	});
	BindKeyLambda(EKeys::Hyphen, [this]() { OnTimeScale(0.5f); });
	BindKeyLambda(EKeys::Equals, [this]() { OnTimeScale(2.0f); });
	BindKeyLambda(EKeys::Zero, [this]() { OnTimeScale(0.0f); });
	BindKeyLambda(EKeys::V, [this]()
	{
		if (UThalassaWorldSubsystem* Sim = GetSim())
		{
			Sim->SetVisionTeam(ThalassaSimQueries::GetNextVisionTeam(Sim->GetPresentedSim(), Sim->GetVisionTeam()));
		}
	});
	BindKeyLambda(EKeys::F5, [this]() { if (AThalassaSandboxGameMode* GM = GetSandbox()) { (void)GM->SaveReplay(); } });
	BindKeyLambda(EKeys::F6, [this]() { if (AThalassaSandboxGameMode* GM = GetSandbox()) { ClearSelection(); GM->RestartScenario(); } });
	BindKeyLambda(EKeys::F7, [this]() { if (AThalassaSandboxGameMode* GM = GetSandbox()) { ClearSelection(); GM->CycleScenario(-1); } });
	BindKeyLambda(EKeys::F8, [this]() { if (AThalassaSandboxGameMode* GM = GetSandbox()) { ClearSelection(); GM->CycleScenario(+1); } });
}

void AThalassaSandboxPlayerController::GetHelpLines(TArray<FString>& OutLines) const
{
	Super::GetHelpLines(OutLines);
	FString Spawns;
	if (const UThalassaWorldSubsystem* Sim = GetSim())
	{
		const TArray<FThalassaUnitDefInfo> Defs = Sim->GetUnitDefs();
		for (int32 I = 0; I < Defs.Num() && I < 9; ++I)
		{
			Spawns += FString::Printf(TEXT("%s%d %s"), I ? TEXT(", ") : TEXT(""), I + 1, *Defs[I].Name);
		}
	}
	OutLines.Add(FString::Printf(TEXT("Spawn at cursor: %s | Shift = enemy"), *Spawns));
	const UThalassaWorldSubsystem* Sim = GetSim();
	const FString ModifierName = Sim ? ThalassaSimQueries::GetModifierName(Sim->GetPresentedSim(), GetCurrentModifierId()) : FString();
	OutLines.Add(FString::Printf(TEXT("T apply modifier '%s' to unit under cursor | Shift+T next modifier"), *ModifierName));
	OutLines.Add(TEXT("Selection: L +1 level | Shift+L level 30 | G god mode | C free spells (no mana, no cooldowns)"));
	OutLines.Add(TEXT("P pause | N step 1 tick | - / = speed | 0 normal speed | V fog view (own team / all / per team)"));
	OutLines.Add(TEXT("F5 save replay | F6 restart scenario | F7 / F8 previous / next scenario"));
}

int32 AThalassaSandboxPlayerController::GetCurrentModifierId() const
{
	const UThalassaWorldSubsystem* Sim = GetSim();
	const TArray<FThalassaModifierInfo> Defs = Sim ? Sim->GetModifierDefs() : TArray<FThalassaModifierInfo>();
	return Defs.Num() > 0 ? Defs[ModifierIndex % Defs.Num()].ModifierId : 0;
}

bool AThalassaSandboxPlayerController::CanCommandAnyUnit() const
{
	const AThalassaSandboxGameMode* GM = GetSandbox();
	return GM == nullptr || GM->bControlAnyUnit;
}

bool AThalassaSandboxPlayerController::IsEnemyOfPlayer(const AThalassaUnitActor& Target) const
{
	// Commanding any unit, the selection may belong to either side: "enemy" means enemy of the selected unit.
	const UThalassaWorldSubsystem* Sim = GetSim();
	const TArray<FThalassaEntityHandle> Selection = GetCommandableSelection();
	if (!Sim || Selection.Num() == 0)
	{
		return Super::IsEnemyOfPlayer(Target);
	}
	int32 SelectedOwner = -1, SelectedTeam = -1, TargetOwner = -1, TargetTeam = -1;
	bool bSelectedFound = false, bTargetFound = false;
	Sim->GetEntityOwnership(Selection[0], SelectedOwner, SelectedTeam, bSelectedFound);
	Sim->GetEntityOwnership(Target.EntityHandle, TargetOwner, TargetTeam, bTargetFound);
	return bSelectedFound && bTargetFound && SelectedTeam != TargetTeam;
}

void AThalassaSandboxPlayerController::OnSpawnKey(int32 DefIndex)
{
	if (IsCtrlDown())
	{
		return;  // Ctrl + digit = nav debug layers
	}
	UThalassaWorldSubsystem* Sim = GetSim();
	FVector Where;
	if (!Sim || !GetGroundPointUnderCursor(Where))
	{
		return;
	}
	const TArray<FThalassaUnitDefInfo> Defs = Sim->GetUnitDefs();
	if (!Defs.IsValidIndex(DefIndex))
	{
		return;
	}
	const bool bEnemy = IsShiftDown();
	(void)Sim->SpawnUnitFromDef(Defs[DefIndex].DefId, Where, bEnemy ? 2 : Sim->GetLocalPlayerId(), bEnemy ? 1 : Sim->GetLocalTeam());
}

void AThalassaSandboxPlayerController::ToggleSelectionCheat(bool bGodMode)
{
	UThalassaWorldSubsystem* Sim = GetSim();
	const TArray<FThalassaEntityHandle> Selection = GetCommandableSelection();
	if (!Sim || Selection.IsEmpty())
	{
		return;
	}
	bool bAllHaveIt = true;
	for (const FThalassaEntityHandle& Unit : Selection)
	{
		const FThalassaEntityInfo Info = Sim->GetEntityInfo(Unit);
		bAllHaveIt = bAllHaveIt && (bGodMode ? Info.bGodMode : Info.bFreeSpells);
	}
	for (const FThalassaEntityHandle& Unit : Selection)
	{
		const FThalassaEntityInfo Info = Sim->GetEntityInfo(Unit);
		Sim->SetCheats(Unit, bGodMode ? !bAllHaveIt : Info.bGodMode, bGodMode ? Info.bFreeSpells : !bAllHaveIt);
	}
}

void AThalassaSandboxPlayerController::LevelUpSelection(bool bToMax)
{
	if (UThalassaWorldSubsystem* Sim = GetSim())
	{
		for (const FThalassaEntityHandle& Unit : GetCommandableSelection())
		{
			Sim->GrantLevels(Unit, bToMax ? MAX_int32 : 1);  // non-heroes have no levels: nothing happens
		}
	}
}

void AThalassaSandboxPlayerController::OnModifierKey()
{
	if (IsShiftDown())
	{
		++ModifierIndex;
		return;
	}
	UThalassaWorldSubsystem* Sim = GetSim();
	const AThalassaUnitActor* Target = GetUnitUnderCursor();
	if (Sim && Target)
	{
		Sim->ApplyModifier(Target->EntityHandle, GetCurrentModifierId(), FThalassaEntityHandle{});
	}
}

void AThalassaSandboxPlayerController::OnTimeScale(float Factor)
{
	if (IsCtrlDown())
	{
		return;  // Ctrl + 0 / - / = = nav debug layers
	}
	if (UThalassaWorldSubsystem* Sim = GetSim())
	{
		Sim->SetTimeScale(Factor <= 0.0f ? 1.0f : Sim->GetTimeScale() * Factor);
	}
}
