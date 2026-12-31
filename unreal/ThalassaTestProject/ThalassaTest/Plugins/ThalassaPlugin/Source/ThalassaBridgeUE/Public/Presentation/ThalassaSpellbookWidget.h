#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"

#include "Core/ThalassaSpellbook.h"
#include "Presentation/ThalassaHudStyle.h"

#include "ThalassaSpellbookWidget.generated.h"

class UMaterialInterface;
class UTextBlock;
class UTexture2D;
class UThalassaHudSlotWidget;
class UThalassaHudWidget;

// A spellbook hero's book panel (docs/arcanist_abilities.md), part of the match HUD (UThalassaHudWidget makes, places
// above the bottom panel and feeds it):
//   [ SPELLBOOK                               X ]
//     IN BASE: CHANGES APPLY AT ONCE                 where a change applies (else: queued for the base)
//     [Q missile][W nova][E seal][ ward ][ bolt ][ icicle ][ blizzard ][R starfall]
//     HOVER A SPELL AND PRESS Q W E R, OR DRAG IT ONTO A SLOT
// Each tile: the spell's icon (or initials), the hotkey of the slot it is in (dimmed in the book only), ">W" where a
// queued loadout moves it, its cooldown. Hovering a tile shows its tooltip and makes Q W E R put it into that slot
// (the player controller asks GetHoveredSpellIndex); dragging it onto an ability button does the same. Every press on
// the panel is handled: nothing reaches the world under it.
UCLASS(NotBlueprintable)
class THALASSABRIDGEUE_API UThalassaSpellbookWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	// Builds the tree. Hud receives the hovers, drags and the close button.
	void Setup(UThalassaHudWidget* InHud, const FThalassaHudStyle& HudStyle, UMaterialInterface* CooldownMaterial);

	// Shows Status (bCommandable: the tiles may be dragged). Icons: the HUD's AbilityIcons (missing: initials).
	void SetStatus(const FThalassaSpellbookStatus& Status, const TArray<FString>& Hotkeys, bool bCommandable,
	               const TMap<int32, TObjectPtr<UTexture2D>>& Icons);

	[[nodiscard]] int32 GetTileCount() const { return Tiles.Num(); }
	[[nodiscard]] UThalassaHudSlotWidget* GetTile(int32 BookIndex) const;
	[[nodiscard]] FText GetStateText() const;

protected:
	virtual FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;

private:
	UFUNCTION()
	void HandleCloseClicked();

	TWeakObjectPtr<UThalassaHudWidget> Hud;
	FThalassaHudStyle Style;

	UPROPERTY(Transient) TObjectPtr<UTextBlock> StateText;
	UPROPERTY(Transient) TArray<TObjectPtr<UThalassaHudSlotWidget>> Tiles;  // by book index
};
