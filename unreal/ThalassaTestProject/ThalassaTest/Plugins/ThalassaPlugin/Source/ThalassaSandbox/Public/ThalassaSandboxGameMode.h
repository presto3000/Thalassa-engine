#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaNavMapBake.h"
#include "Framework/ThalassaGameModeBase.h"

#include "ThalassaSandboxGameMode.generated.h"

class UThalassaSandboxScenario;
class UThalassaWorldSubsystem;

// AThalassaSandboxGameMode: the TEST LEVEL mode. A local, recorded Thalassa match whose content comes from a list
// of scenarios (UThalassaSandboxScenario), with time control and the debug HUD, so a new simulation feature can be
// tried in Unreal minutes after it lands in the libraries:
//   1. add the feature (and its GameData rows) in libs/, rebuild windows-release, rebuild the editor target;
//   2. add a scenario that sets the situation up (or use "Empty" and the spawn keys);
//   3. open /Game/Thalassa/Maps/Lvl_ThalassaSandbox and press Play.
// Keys: see AThalassaSandboxPlayerController (H shows them in game).
//
// Command line (also for headless smoke runs with -game -nullrhi):
//   -ThalassaScenario=<index or display name>   start with that scenario
//   -ThalassaAutoQuit=<seconds>                  log a summary after that much play time and quit (any mode)
//   -ThalassaCameraX=<cm> -ThalassaCameraY=<cm>  the camera starts there instead of the scenario's CameraFocus
//   -ThalassaSelectAll                           every frame, select every unit you can command (bControlAnyUnit: all),
//                                                so a scripted windowed run shows selection rings in its screenshots
//   -ThalassaShowTooltip=<slot>                  every frame, show the HUD's tooltip of ability slot 0-3 of the panel unit
//                                                (as if hovered), for screenshots of the tooltip (docs/hud.md)
//   -ThalassaOpenShop                            open the HUD's shop window once the HUD is up (docs/shop.md)
//   -ThalassaShowShopTooltip=<item id>           every frame the shop window is shown, show that item's tooltip
//   -ThalassaOpenItemMenu=<slot>                 every frame, open the item menu of the panel unit's slot 0-8 (as if right
//                                                clicked), for screenshots of the menu
UCLASS()
class THALASSASANDBOX_API AThalassaSandboxGameMode : public AThalassaGameModeBase
{
	GENERATED_BODY()

public:
	AThalassaSandboxGameMode();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaTime) override;
	virtual void GetStatusLines(TArray<FString>& OutLines) const override;

	// The scenarios F7 / F8 cycle through. Default: Empty, Ability lab, Lane, Team fight, Stress, Beast, Wizard, Assassin.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Sandbox")
	TArray<TSubclassOf<UThalassaSandboxScenario>> Scenarios;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Sandbox")
	int32 StartScenarioIndex = 1;

	// Record every match so F5 can save it as Saved/Replays/<ReplayName>.thr (open it with the replay viewer).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Sandbox")
	bool bRecord = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Sandbox")
	FString ReplayName = TEXT("sandbox");

	// Save the replay automatically after this much match time (0 = only on F5).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Sandbox")
	float AutoSaveAfterSeconds = 0.0f;

	// The player may command ANY unit (both teams, neutrals): handy to drive both sides of a test. Off: only the local
	// player's own units, as in a real match (AThalassaDotaMapGameMode); others can only be selected for inspection.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Sandbox")
	bool bControlAnyUnit = true;

	// Bake the navigation map from the level before the first scenario (tagged floor = extent, tagged walls =
	// blocked; see ThalassaNavMapBake.h), so units route around the level's walls. Every scenario of this game mode
	// then runs on that map. Off for the wall-less sandbox arena; AThalassaNavGridGameMode turns it on.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Sandbox|Nav")
	bool bBakeNavMapFromLevel = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Sandbox|Nav")
	FThalassaNavBakeSettings NavBake;

	UFUNCTION(BlueprintCallable, Category = "Thalassa Sandbox")
	void StartScenario(int32 Index);

	UFUNCTION(BlueprintCallable, Category = "Thalassa Sandbox")
	void RestartScenario() { StartScenario(ActiveIndex); }

	UFUNCTION(BlueprintCallable, Category = "Thalassa Sandbox")
	void CycleScenario(int32 Delta);

	UFUNCTION(BlueprintCallable, Category = "Thalassa Sandbox")
	bool SaveReplay();

	UFUNCTION(BlueprintPure, Category = "Thalassa Sandbox")
	UThalassaSandboxScenario* GetActiveScenario() const { return ActiveScenario; }

private:
	UThalassaWorldSubsystem* GetSim() const;
	int32 FindScenarioFromCommandLine() const;

	UPROPERTY()
	TObjectPtr<UThalassaSandboxScenario> ActiveScenario;

	// UThalassaWorldSubsystem::OnSimTicked: the active scenario's OnSimTick, once per simulated tick.
	void HandleSimTicked(int64 Tick);

	int32 ActiveIndex = 0;
	FDelegateHandle SimTickedHandle;
	bool bAutoSaved = false;
	bool bSelectAllEveryFrame = false;  // -ThalassaSelectAll
	int32 PinnedTooltipSlot = -1;       // -ThalassaShowTooltip
	bool bOpenShop = false;             // -ThalassaOpenShop (opens the HUD's shop window once)
	int32 PinnedShopTooltipItem = 0;    // -ThalassaShowShopTooltip=<item id> (while the shop window is shown)
	int32 PinnedItemMenuSlot = -1;      // -ThalassaOpenItemMenu=<slot>
	FString LastSaveMessage;
};
