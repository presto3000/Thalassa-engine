#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"

#include "Presentation/ThalassaHudStyle.h"
#include "Presentation/ThalassaShopView.h"

#include "ThalassaShopWidget.generated.h"

class UMaterialInterface;
class UTextBlock;
class UTexture2D;
class UThalassaHudSlotWidget;
class UThalassaHudWidget;
class UVerticalBox;
class UWrapBox;

// Dota's shop window (docs/shop.md), part of the match HUD (UThalassaHudWidget makes, places and feeds it):
//   [ SHOP                                  X ]
//     BASE SHOP                                   where the hero shops from (AWAY / DEAD: items go to the stash)
//     CONSUMABLES
//     [potion 110][ring 175][blade 100]           the items of each section: icon, cost, "S" = side shop only;
//     ATTRIBUTES                                  dimmed while it cannot be bought
//     ...
//   [ DRAG AN ITEM HERE TO SELL IT ]
// A right click (or a double click) on an item buys it, dropping an inventory, backpack or stash item on the window
// sells it; both go to the HUD, which broadcasts them for the player controller (the simulation decides). Hovering an
// item shows its tooltip (the HUD's). Every press on the window is handled: nothing reaches the world under it.
UCLASS(NotBlueprintable)
class THALASSABRIDGEUE_API UThalassaShopWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	// Builds the tree. Hud receives the buys, sells, hovers and the close button.
	void Setup(UThalassaHudWidget* InHud, const FThalassaHudStyle& HudStyle, UMaterialInterface* CooldownMaterial);

	// Shows View (cheap when nothing changed; the item tiles are rebuilt only when the sections' items change). Icons:
	// the HUD's ItemIcons (a missing one shows the initials).
	void SetView(const FThalassaShopView& View, const TMap<int32, TObjectPtr<UTexture2D>>& Icons);

	[[nodiscard]] const FThalassaShopView& GetView() const { return Shown; }
	[[nodiscard]] FText GetLocationText() const;
	// The tile of ItemId (null if the window does not list it).
	[[nodiscard]] UThalassaHudSlotWidget* FindTile(int32 ItemId) const;
	[[nodiscard]] int32 GetTileCount() const { return Tiles.Num(); }

protected:
	virtual FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual bool NativeOnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	                          UDragDropOperation* InOperation) override;

private:
	UFUNCTION()
	void HandleCloseClicked();
	void RebuildSections();
	static bool SameItems(const FThalassaShopView& A, const FThalassaShopView& B);

	TWeakObjectPtr<UThalassaHudWidget> Hud;
	FThalassaHudStyle Style;
	FThalassaShopView Shown;
	bool bHasView = false;

	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> Cooldown;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LocationText;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> SectionBox;
	UPROPERTY(Transient) TArray<TObjectPtr<UThalassaHudSlotWidget>> Tiles;  // in section order
};
