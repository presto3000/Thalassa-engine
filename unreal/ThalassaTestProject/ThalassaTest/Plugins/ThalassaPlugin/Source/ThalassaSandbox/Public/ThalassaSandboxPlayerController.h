#pragma once

#include "CoreMinimal.h"

#include "Framework/ThalassaLocalPlayerController.h"

#include "ThalassaSandboxPlayerController.generated.h"

class UThalassaWorldSubsystem;
class AThalassaSandboxGameMode;

// AThalassaSandboxPlayerController: the test level's input. Everything of AThalassaLocalPlayerController (select,
// move, attack, Q W E R cast, Ctrl+Q W E R learn) plus test tools. Orders go to UThalassaWorldSubsystem as ordinary
// commands, so the simulation still decides what is legal.
//   1 .. 9          spawn the 1st .. 9th UnitDef of the GameData (by id: 6 = the Wizard) at the cursor for you
//                   (player 1, team 0); Shift + 1 .. 9 the same for the enemy (player 2, team 1)
//   L / Shift+L     the selected heroes gain a level / reach the last level (30)
//   G / C           cheats on the selected units (docs/cheats.md): god mode / free spells, on or off
//   T / Shift+T     apply the current modifier to the unit under the cursor / pick the next modifier
//   P               pause / resume          N   one tick (while paused)
//   - / =           slower / faster         0   normal speed
//   F5 save replay  F6 restart scenario     F7 / F8 previous / next scenario
// Which units you command is the game mode's AThalassaSandboxGameMode::bControlAnyUnit: any unit in the sandbox (handy
// to drive both sides of a test), only your own on the Dota map.
UCLASS()
class THALASSASANDBOX_API AThalassaSandboxPlayerController : public AThalassaLocalPlayerController
{
	GENERATED_BODY()

public:
	virtual void SetupInputComponent() override;
	virtual void GetHelpLines(TArray<FString>& OutLines) const override;

	UFUNCTION(BlueprintPure, Category = "Thalassa Sandbox")
	int32 GetCurrentModifierId() const;

	// The cheat keys' effect on the selection you may command: turns god mode (G) / free spells (C) on for all of them,
	// or off when every one has it already; the other cheat stays as it was. L: +1 level, Shift+L: the last level.
	void ToggleSelectionCheat(bool bGodMode);
	void LevelUpSelection(bool bToMax);

protected:
	virtual bool CanCommandAnyUnit() const override;
	virtual bool IsEnemyOfPlayer(const AThalassaUnitActor& Target) const override;

private:
	AThalassaSandboxGameMode* GetSandbox() const;
	void OnSpawnKey(int32 DefIndex);
	void OnModifierKey();
	void OnTimeScale(float Factor);

	int32 ModifierIndex = 0;
};
