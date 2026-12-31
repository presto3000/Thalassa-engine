#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"

#include "Presentation/ThalassaHudStyle.h"
#include "Presentation/ThalassaHudView.h"

#include "ThalassaHudSlotWidget.generated.h"

class UHorizontalBox;
class UImage;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USizeBox;
class UTextBlock;
class UTexture2D;
class UThalassaHudWidget;

enum class EThalassaHudSlotKind : uint8
{
	Ability,
	Item,   // inventory or backpack (the slot index says which)
	Stash,  // the player's stash (docs/courier.md): never clicked or dropped on; dragged onto the shop window to sell
	Shop,   // an item of the shop window (docs/shop.md): a right click / double click buys it
	Spellbook,  // a spell of the book panel (docs/arcanist_abilities.md; the index is its book index): dragged onto an
	            // ability button, or hovered while Q W E R is pressed, it goes into that slot
};

// One ability or item button of the HUD (docs/hud.md). Made and styled by UThalassaHudWidget (Setup builds its tree:
// UE's Python cannot); it shows an FThalassaHudSlotView:
//   [ + ]           learn button (abilities with a free skill point)
//   [Q        ]     hotkey, icon (or the name's initials), the shade of its state,
//   [   12    ]     the cooldown sweep (CooldownMaterial: parameters Progress 0..1 and Color) and seconds left,
//   [       90]     the corner number (mana cost / charges)
//   [■ ■ □ □]       level pips (abilities)
// Input: a left click on a clickable slot (or on "+") goes to the HUD widget, which broadcasts it; items are dragged
// onto another item slot to move them (backpack included), onto the shop window to sell them, or out onto the world to
// drop them there / give them to the unit under the cursor; a right click on an item opens its menu (sell, drop, give
// to the courier); a right click or a double click on a shop item buys it. Hovering tells the HUD (its tooltip). Every press on the slot is handled, so it
// never reaches the world under it. The slot never takes keyboard focus (Q W E R keep working).
UCLASS(NotBlueprintable)
class THALASSABRIDGEUE_API UThalassaHudSlotWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	// Builds the tree. Owner receives the clicks / drops; CooldownMaterial may be null (plain dark overlay instead).
	void Setup(UThalassaHudWidget* InOwner, EThalassaHudSlotKind InKind, int32 InSlotIndex, const FThalassaHudSlotStyle& InStyle,
	           const FThalassaHudStyle& HudStyle, UMaterialInterface* CooldownMaterial);

	// Shows View with Icon (null: the initials). Cheap when nothing changed.
	void SetView(const FThalassaHudSlotView& View, UTexture2D* Icon);

	[[nodiscard]] const FThalassaHudSlotView& GetView() const { return View; }
	[[nodiscard]] EThalassaHudSlotKind GetKind() const { return Kind; }
	[[nodiscard]] int32 GetSlotIndex() const { return SlotIndex; }
	[[nodiscard]] UTexture2D* GetIcon() const { return IconTexture; }
	// The cooldown sweep's material instance (null without a CooldownMaterial).
	[[nodiscard]] UMaterialInstanceDynamic* GetCooldownMaterial() const { return CooldownInstance; }
	// Is Text of the corner / cooldown / learn button / initials shown? (tests)
	[[nodiscard]] bool IsLearnButtonShown() const;
	[[nodiscard]] FText GetCooldownText() const;
	[[nodiscard]] FText GetCornerText() const;
	[[nodiscard]] int32 GetShownPipCount() const;

protected:
	virtual FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void NativeOnMouseEnter(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void NativeOnMouseLeave(const FPointerEvent& InMouseEvent) override;
	virtual void NativeOnDragDetected(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent,
	                                  UDragDropOperation*& OutOperation) override;
	virtual bool NativeOnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	                          UDragDropOperation* InOperation) override;
	// No widget took the drop: it was released over the world (the HUD decides: drop / give there).
	virtual void NativeOnDragCancelled(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;

private:
	void ApplyShade();
	void ApplyCooldown();
	void ApplyPips();
	void ApplyHover();
	bool IsOverLearnButton(const FPointerEvent& MouseEvent) const;

	TWeakObjectPtr<UThalassaHudWidget> HudOwner;
	EThalassaHudSlotKind Kind = EThalassaHudSlotKind::Ability;
	int32 SlotIndex = 0;
	FThalassaHudSlotStyle Style;
	// The shades of FThalassaHudStyle (copied: the slot outlives no style change).
	FLinearColor Shades[5];
	FLinearColor CooldownShade = FLinearColor::Black;
	FThalassaHudSlotView View;
	bool bHasView = false;
	bool bPressed = false;  // a left press on the square that may still become a click (not a drag)
	bool bHovered = false;

	UPROPERTY(Transient) TObjectPtr<UTexture2D> IconTexture;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> CooldownInstance;
	UPROPERTY(Transient) TObjectPtr<USizeBox> LearnBox;
	UPROPERTY(Transient) TObjectPtr<UImage> LearnImage;
	UPROPERTY(Transient) TObjectPtr<UImage> FrameImage;
	UPROPERTY(Transient) TObjectPtr<UImage> IconImage;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> InitialsText;
	UPROPERTY(Transient) TObjectPtr<UImage> ShadeImage;
	UPROPERTY(Transient) TObjectPtr<UImage> CooldownImage;
	UPROPERTY(Transient) TObjectPtr<UImage> HoverImage;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CooldownText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HotkeyText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CornerText;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> PipRow;
	UPROPERTY(Transient) TArray<TObjectPtr<UImage>> Pips;
};
