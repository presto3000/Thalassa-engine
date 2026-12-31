#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaSimEvents.h"
#include "Framework/ThalassaLocalPlayerController.h"
#include "Rts/ThalassaRtsCommandCard.h"
#include "Rts/ThalassaRtsHudWidget.h"

#include "ThalassaRtsPlayerController.generated.h"

class AThalassaBuildingGhost;
class UMaterialInterface;
class UStaticMesh;

// AThalassaRtsPlayerController: StarCraft 2 style input for a local Rts match (docs/rts.md). From the base it keeps the
// selection (click, Shift, drag box), the hover outline, the minimap, attack-move (A) and plain orders; it adds:
//   Right click            smart order: workers on a crystal field harvest it, workers carrying a load on your
//                          headquarters deliver it, buildings set their rally point (on a field: new workers harvest
//                          it), other units move / attack
//   Q W E R T              the command card of the first selected unit (StarCraft 2's grid keys): a building trains
//                          (the selected one with the shortest queue), workers start placing a building
//   Placing                a green / red ghost of the footprint on the building grid follows the cursor; left click =
//                          the nearest selected worker goes to build it (Shift: keep placing), right click / Escape
//                          stops placing
//   Escape                 cancels the last unit in the selected building's queue (or the building under
//                          construction)
//   S                      stop: the selected units stand where they are (their orders end)
//   Ctrl + 1..0            make the selection a control group; Shift + digit adds to it; the digit selects it,
//                          twice quickly also centers the camera on it
// The HUD is UThalassaRtsHudWidget (resources, selection, command card; no Dota HUD). Refused orders of your units
// show their reason ("Not enough crystals.") from the simulation's RtsOrderFailed events.
UCLASS(Config = Game)
class THALASSABRIDGEUE_API AThalassaRtsPlayerController : public AThalassaLocalPlayerController
{
	GENERATED_BODY()

public:
	AThalassaRtsPlayerController();

	virtual void BeginPlay() override;
	virtual void SetupInputComponent() override;
	virtual void PlayerTick(float DeltaTime) override;
	virtual void GetHelpLines(TArray<FString>& OutLines) const override;

	// The placement ghost's look ([/Script/ThalassaBridgeUE.ThalassaRtsPlayerController] in DefaultGame.ini; the test
	// project: the engine's plane and /Game/Thalassa/Rts/M_ThalassaPlacementGhost from Scripts/create_thalassa_rts.py).
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Rts")
	TSoftObjectPtr<UStaticMesh> PlacementMesh;
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Rts")
	TSoftObjectPtr<UMaterialInterface> PlacementMaterial;

	// The HUD's class (a Widget Blueprint child may restyle it); unset: UThalassaRtsHudWidget itself.
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Rts")
	TSoftClassPtr<UThalassaRtsHudWidget> RtsHudWidgetClass;
	UPROPERTY(EditAnywhere, Category = "Thalassa|Rts")
	int32 RtsHudZOrder = 8;

	// Buildings snap to this grid (StarCraft 2: 1 m cells).
	UPROPERTY(EditAnywhere, Category = "Thalassa|Rts", meta = (ClampMin = "1"))
	float BuildGridCm = 100.0f;

	// A digit pressed twice within this time centers the camera on the control group.
	UPROPERTY(EditAnywhere, Category = "Thalassa|Rts", meta = (ClampMin = "0"))
	float GroupDoubleTapSeconds = 0.35f;

	// --- What the keys and clicks do (public for tests and scripted runs) -----------------------------------
	// The selection's entity handles in selection order (every selected unit, commandable or not).
	TArray<FThalassaEntityHandle> GetSelectionHandles() const;
	// The command card of the selection (ThalassaRtsCommandCard::Make for the viewer).
	TArray<FThalassaRtsCardEntry> GetCommandCard() const;
	// The command card's Slot (Q W E R T): train, or start placing. False: no such button / refused at once.
	bool PressCommandCard(int32 Slot);
	// Starts placing BuildingDefId (some selected worker must build it). False: no worker of the selection can.
	bool BeginPlacement(int32 BuildingDefId);
	void CancelPlacement();
	[[nodiscard]] int32 GetPlacementDefId() const { return PlacementDefId; }
	// Orders the nearest selected worker to build the placed building at Location (snapped to the grid). bKeepPlacing:
	// stay in placement (Shift). False: no worker could take it.
	bool PlaceBuildingAt(const FVector& Location, bool bKeepPlacing = false);
	// The smart order of a right click on Clicked (may be null) / the ground point Ground. False: nothing to order.
	bool SmartOrder(const AThalassaUnitActor* Clicked, const FVector& Ground);
	// S: the selected units stop.
	void StopSelection();
	// Escape's production part: cancels the last queued unit of the first selected building, or the building itself
	// while it is under construction. False: nothing to cancel.
	bool CancelLastProduction();
	// Control groups (0..9).
	void SetControlGroup(int32 Group, bool bAdd);
	bool SelectControlGroup(int32 Group);
	[[nodiscard]] const TArray<FThalassaEntityHandle>& GetControlGroup(int32 Group) const;
	// What the HUD shows now.
	FThalassaRtsHudView BuildHudView() const;

	UFUNCTION(BlueprintPure, Category = "Thalassa|Rts")
	UThalassaRtsHudWidget* GetRtsHud() const { return RtsHud; }
	[[nodiscard]] AThalassaBuildingGhost* GetGhost() const { return Ghost; }

protected:
	virtual bool WantsMobaHud() const override { return false; }
	virtual bool HandleLeftPress() override;
	virtual bool HandleRightClick() override;
	virtual bool HandleEscape() override;
	virtual void OnCommandKey(int32 Slot) override { (void)PressCommandCard(Slot); }
	virtual void OnShopKey() override {}
	virtual bool IsCursorOverUi() const override;

private:
	static constexpr int32 kGroups = 10;

	const thalassa::sim::SimWorld* GetPresentedSim() const;
	int32 GetViewerPlayer() const;
	void CreateRtsHud();
	void ListenToSimEvents();
	void UpdateGhost();
	void OnGroupKey(int32 Group);
	void ShowRefusal(EThalassaRtsResult Result);

	UFUNCTION()
	void OnCardClicked(int32 Slot) { (void)PressCommandCard(Slot); }
	UFUNCTION()
	void OnPresentedEvent(const FThalassaSimEvent& Event);

	UPROPERTY(Transient)
	TObjectPtr<UThalassaRtsHudWidget> RtsHud;
	UPROPERTY(Transient)
	TObjectPtr<AThalassaBuildingGhost> Ghost;
	int32 PlacementDefId = 0;
	TArray<FThalassaEntityHandle> Groups[kGroups];
	int32 LastGroupKey = -1;
	double LastGroupKeySeconds = 0.0;
	bool bListeningToEvents = false;
};
