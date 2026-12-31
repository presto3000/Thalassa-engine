#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"

#include "Core/ThalassaEntityHandle.h"
#include "Core/ThalassaSimQueries.h"
#include "Presentation/ThalassaHudStyle.h"
#include "Presentation/ThalassaHudView.h"
#include "Presentation/ThalassaShopView.h"

#include "ThalassaHudWidget.generated.h"

class IThalassaSimSource;
class UBorder;
class UCanvasPanel;
class UHorizontalBox;
class UImage;
class UMaterialInterface;
class UOverlay;
class UProgressBar;
class UTextBlock;
class UTexture2D;
class UThalassaHudButton;
class UThalassaHudSlotWidget;
class UThalassaHudTooltipWidget;
class UThalassaShopWidget;
class UThalassaSpellbookWidget;
class UVerticalBox;
class UWidget;
enum class EThalassaHudSlotKind : uint8;

// The HUD's courier buttons (docs/courier.md).
UENUM(BlueprintType)
enum class EThalassaHudCourierAction : uint8
{
	Select,   // the courier button: select the courier
	Deliver,  // deliver the stash's items to the hero
	Return,   // fly home
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FThalassaHudSlotSignature, int32, Slot);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FThalassaHudCourierSignature, EThalassaHudCourierAction, Action);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FThalassaHudBuybackSignature);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FThalassaHudItemMoveSignature, int32, FromSlot, int32, ToSlot);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FThalassaHudItemActionSignature, EThalassaItemAction, Action, int32, Slot);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FThalassaHudItemDragSignature, int32, Slot, FVector2D, ScreenPosition);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FThalassaHudSpellSignature, int32, BookIndex, int32, Slot);

// The match HUD in Dota 2's layout (docs/hud.md): a bottom panel for the shown unit (portrait with level and XP bar,
// name, damage / armor / magic resistance / move speed, four ability buttons with HP and mana bars under them, the
// 6 + 3 inventory with gold) plus its buffs / debuffs above, and the match clock with day / night at the top; under the
// clock the respawn countdown while the viewer's hero is dead, and over the world Dota's floating "+38" of a last hit
// (ShowGoldPopup). Hovering an ability button shows Dota's ability tooltip above it (UThalassaHudTooltipWidget: target,
// damage type, the numbers of every level with the current one highlighted, cooldown, mana, AbilityDescriptions);
// hovering an item (inventory, backpack, stash, shop) shows its tooltip (price, bonuses, active, what selling pays).
// Above the panel's right end the viewer's courier strip (docs/courier.md): the courier button with what it does
// ("AT BASE", "DELIVERING", "DEAD 45"; a click selects it), DELIVER and HOME, and the stash's items when it holds any.
// Dota's shop window (UThalassaShopWidget, docs/shop.md) at the right: opened by a click on the gold or ToggleShop (the
// controller's shop key); a right click on a shop item buys it. A right click on an item of the hero or the stash opens
// its menu (sell, drop, give to the courier; docs/shop.md); dragging an item onto the shop sells it, out onto the world
// drops it there (or gives it to the unit under the cursor).
// A spellbook hero (docs/arcanist_abilities.md) gets a BOOK button above the panel and the book panel
// (UThalassaSpellbookWidget) over it: ToggleSpellbook (the controller's spellbook key) or the button opens it; a book
// spell dragged onto an ability button, or hovered while the controller's Q W E R is pressed, goes into that slot.
// It reads the active IThalassaSimSource every frame (presentation only) and never sends a command: clicks are
// broadcast (OnAbilityClicked, OnLearnClicked, OnItemClicked, OnItemMoved, OnShopItemBought, OnItemAction,
// OnItemDraggedToWorld) and the
// player controller turns them into orders, as for the minimap. Which unit it shows is the controller's choice (SetShownUnit: the selection, else the
// player's hero).
// Its tree is built in C++ (UE's Python cannot fill a Widget Blueprint's designer); everything it looks like is
// Style + the icon maps below, set in the Class Defaults of the Widget Blueprint that Scripts/create_thalassa_hud.py
// generates. The native class works without any asset (plain boxes, the engine font, initials instead of icons).
UCLASS(Blueprintable)
class THALASSABRIDGEUE_API UThalassaHudWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	// --- Looks (Class Defaults of the Widget Blueprint) ------------------------------------------------------------
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|HUD")
	FThalassaHudStyle Style;
	// UI material for the cooldown sweep: scalar parameter Progress (0..1 of the cooldown left, dark clockwise from
	// 12 o'clock like Dota) and vector parameter Color (Style.CooldownShade). Unset: a plain dark overlay.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|HUD")
	TObjectPtr<UMaterialInterface> CooldownMaterial;
	// Icons by AbilityDef / ItemDef id and portraits by UnitDef id (GameData ids are the keys: data, not code). A missing
	// entry shows the name's initials.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|HUD")
	TMap<int32, TObjectPtr<UTexture2D>> AbilityIcons;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|HUD")
	TMap<int32, TObjectPtr<UTexture2D>> ItemIcons;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|HUD")
	TMap<int32, TObjectPtr<UTexture2D>> Portraits;
	// Display names by UnitDef id ("Beast" for the footman row that draws it); missing: the GameData name.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|HUD")
	TMap<int32, FText> UnitDisplayNames;
	// Tooltip descriptions by AbilityDef / ItemDef id (presentation text; the numbers come from GameData). Missing: no
	// description line.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|HUD")
	TMap<int32, FText> AbilityDescriptions;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|HUD")
	TMap<int32, FText> ItemDescriptions;
	// The shop window's sections (Dota's "Consumables", "Attributes" ...: GameData item ids in order). Items no section
	// names are listed last under "OTHER"; empty: one section of every item, cheapest first.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|HUD")
	TArray<FThalassaShopCategory> ShopCategories;
	// Hotkey labels of the ability slots (the controller's Q W E R).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|HUD")
	TArray<FString> AbilityHotkeys = {TEXT("Q"), TEXT("W"), TEXT("E"), TEXT("R")};
	// Hotkey labels of the courier buttons (the controller's SelectCourierKey / CourierDeliverKey).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|HUD")
	FString CourierSelectHotkey = TEXT("F3");
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|HUD")
	FString CourierDeliverHotkey = TEXT("F4");
	// Hotkey label of the BOOK button (the controller's SpellbookKey).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|HUD")
	FString SpellbookHotkey = TEXT("K");

	// --- What it shows ---------------------------------------------------------------------------------------------
	// The unit of the bottom panel (invalid: the panel hides) and whether this player may command it (enables the
	// learn buttons and clicks; an enemy or a replay unit is only shown).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	void SetShownUnit(FThalassaEntityHandle Unit, bool bCommandable);
	UFUNCTION(BlueprintPure, Category = "Thalassa|HUD")
	FThalassaEntityHandle GetShownUnit() const { return ShownUnit; }
	[[nodiscard]] bool IsShownUnitCommandable() const { return bShownCommandable; }

	// Re-reads the simulation of Source (null: hides the panel) and updates every element; NativeTick calls it with the
	// world's active source. Public for tests.
	void Refresh(const IThalassaSimSource* Source);

	// A floating "+Amount" in gold rising from WorldLocation (a last hit of the viewer; the player controller calls it
	// from the presenter's GoldEarned events). Popups (gold and miss) are pooled; each lasts Style.GoldPopupSeconds.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	void ShowGoldPopup(FVector WorldLocation, int32 Amount);
	// A floating Style.MissText rising from WorldLocation (an attack that missed: the controller calls it from the
	// presenter's AttackMissed events, ThalassaHud::IsMissPopupFor).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	void ShowMissPopup(FVector WorldLocation);

	// Shows the tooltip of ability slot AbilitySlot (0-3) of the shown unit above its button (-1: hides it). Public for
	// tests and scripted screenshots. It stays while the slot has an ability.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	void ShowAbilityTooltip(int32 AbilitySlot);
	// Shows the tooltip of SlotWidget (an ability, item, stash or shop slot of this HUD; null hides it): what hovering
	// a slot does. It stays while the slot shows something.
	void ShowSlotTooltip(const UThalassaHudSlotWidget* SlotWidget);
	[[nodiscard]] bool IsTooltipShown() const;
	// The ability slot whose tooltip is shown (-1: none, or another kind of slot).
	[[nodiscard]] int32 GetAbilityTooltipSlot() const;
	[[nodiscard]] const FThalassaTooltipView& GetTooltipView() const;
	[[nodiscard]] const UThalassaHudTooltipWidget* GetTooltipWidget() const { return Tooltip; }

	// --- Shop window (docs/shop.md) ----------------------------------------------------------------------------------
	// Opens / closes it. It is shown while open and the player may trade (SetCanTrade).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	void SetShopOpen(bool bOpen);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	void ToggleShop() { SetShopOpen(!bShopOpen); }
	UFUNCTION(BlueprintPure, Category = "Thalassa|HUD")
	bool IsShopOpen() const { return bShopOpen; }
	[[nodiscard]] bool IsShopShown() const;
	[[nodiscard]] UThalassaShopWidget* GetShopWidget() const { return Shop; }
	// May this player buy and sell now (the controller: it commands a hero; false in replays)? Also makes the stash's
	// items draggable (onto the shop, to sell them) and enables the item menu.
	void SetCanTrade(bool bInCanTrade) { bCanTrade = bInCanTrade; }
	[[nodiscard]] bool CanTrade() const { return bCanTrade; }

	// --- Spellbook panel (docs/arcanist_abilities.md) ----------------------------------------------------------------
	// Opens / closes it. It is shown while open and the shown unit is a spellbook hero this player commands.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	void SetSpellbookOpen(bool bOpen);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	void ToggleSpellbook() { SetSpellbookOpen(!bSpellbookOpen); }
	UFUNCTION(BlueprintPure, Category = "Thalassa|HUD")
	bool IsSpellbookOpen() const { return bSpellbookOpen; }
	[[nodiscard]] bool IsSpellbookShown() const;
	[[nodiscard]] bool IsSpellbookButtonShown() const;
	[[nodiscard]] UThalassaSpellbookWidget* GetSpellbookWidget() const { return Spellbook; }
	// The book index of the spell under the cursor in the shown panel (-1: none): Q W E R put it into that slot.
	[[nodiscard]] int32 GetHoveredSpellIndex() const;

	// --- Item menu (a right click on an item slot; docs/shop.md) -----------------------------------------------------
	// Opens the menu of SlotWidget (an inventory, backpack or stash slot of this HUD) next to it; nothing for a slot the
	// player may not use (an enemy's, a replay) or an empty one. A right click on the slot calls it.
	void OpenItemMenu(const UThalassaHudSlotWidget& SlotWidget);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	void CloseItemMenu();
	[[nodiscard]] bool IsItemMenuOpen() const;
	[[nodiscard]] const TArray<FThalassaItemMenuEntry>& GetItemMenuEntries() const { return ItemMenuEntries; }
	// The same as clicking line Index of the open menu: broadcasts OnItemAction (if enabled) and closes it.
	void ChooseItemMenuEntry(int32 Index);

	// The entity info of the last Refresh (bValid false: nothing shown).
	[[nodiscard]] const FThalassaEntityInfo& GetShownInfo() const { return ShownInfo; }
	[[nodiscard]] bool IsPanelVisible() const;
	[[nodiscard]] UThalassaHudSlotWidget* GetAbilitySlot(int32 Index) const;
	[[nodiscard]] UThalassaHudSlotWidget* GetItemSlot(int32 Index) const;
	[[nodiscard]] FText GetClockText() const;
	[[nodiscard]] FText GetHealthText() const;
	[[nodiscard]] FText GetManaText() const;
	[[nodiscard]] FText GetGoldText() const;
	[[nodiscard]] int32 GetShownModifierCount() const;
	[[nodiscard]] bool IsRespawnShown() const;
	[[nodiscard]] FText GetRespawnText() const;
	// The buyback button in that banner: can it be pressed, its label and its hint line.
	[[nodiscard]] bool IsBuybackEnabled() const;
	[[nodiscard]] FText GetBuybackText() const;
	[[nodiscard]] FText GetBuybackHint() const;
	[[nodiscard]] int32 GetActivePopupCount() const;
	// The courier strip (docs/courier.md): shown while the viewer has a courier; its button line; the stash's slots.
	[[nodiscard]] bool IsCourierStripShown() const;
	[[nodiscard]] FText GetCourierStateText() const;
	[[nodiscard]] bool IsStashShown() const;
	[[nodiscard]] UThalassaHudSlotWidget* GetStashSlot(int32 Index) const;
	[[nodiscard]] FText GetPopupText(int32 Index) const;
	// Ages the popups by DeltaSeconds and places them over the world (NativeTick calls it). Public for tests.
	void TickPopups(float DeltaSeconds);

	// The bottom block (buffs + panel) in viewport pixels, as the debug HUD's canvas uses them; false while it is hidden
	// or before its first layout.
	bool GetPanelViewportRect(FBox2D& OutRect) const;

	// Is the cursor over a part of the HUD that takes clicks (the bottom panel)? The controller then picks no unit.
	UFUNCTION(BlueprintPure, Category = "Thalassa|HUD")
	bool IsCursorOverHud() const;

	// --- Clicks (the player controller binds these) ----------------------------------------------------------------
	// A clickable ability button (slot 0-3) was clicked: cast it (aim first unless it needs no target).
	UPROPERTY(BlueprintAssignable, Category = "Thalassa|HUD")
	FThalassaHudSlotSignature OnAbilityClicked;
	// The "+" above an ability: spend a skill point on it.
	UPROPERTY(BlueprintAssignable, Category = "Thalassa|HUD")
	FThalassaHudSlotSignature OnLearnClicked;
	// A clickable item (inventory slot 0-5, has an active) was clicked: use it (aim first unless it needs no target).
	UPROPERTY(BlueprintAssignable, Category = "Thalassa|HUD")
	FThalassaHudSlotSignature OnItemClicked;
	// An item was dragged onto another item slot (0-8, backpack included): swap them.
	UPROPERTY(BlueprintAssignable, Category = "Thalassa|HUD")
	FThalassaHudItemMoveSignature OnItemMoved;
	// A shop item was right clicked (or double clicked): buy it (the ItemDef id).
	UPROPERTY(BlueprintAssignable, Category = "Thalassa|HUD")
	FThalassaHudSlotSignature OnShopItemBought;
	// An item action (the item menu, or an item dropped on the shop window = Sell). Slot: for Sell Command::sell_item's
	// slot (0-8 the shown hero's, 9-14 the stash), for Drop / GiveToCourier the hero's slot 0-8.
	UPROPERTY(BlueprintAssignable, Category = "Thalassa|HUD")
	FThalassaHudItemActionSignature OnItemAction;
	// An item of the shown hero (slot 0-8) was dragged out onto the world and released at ScreenPosition (Slate's
	// absolute desktop space): drop it there, or give it to the unit there (the controller picks).
	UPROPERTY(BlueprintAssignable, Category = "Thalassa|HUD")
	FThalassaHudItemDragSignature OnItemDraggedToWorld;
	// A book spell (BookIndex) was dropped on ability button Slot (0-3): put it into that slot.
	UPROPERTY(BlueprintAssignable, Category = "Thalassa|HUD")
	FThalassaHudSpellSignature OnSpellChosen;

	// The item on the ground under the cursor (the controller's hover; invalid: none): its tooltip shows above it.
	void SetHoveredGroundItem(const FThalassaEntityHandle& Item) { HoveredGroundItem = Item; }

	// Is AbsolutePosition (Slate's absolute desktop space) over a part of the HUD that takes clicks (the panel, the
	// courier strip, the shop window, the item menu)? A drag released there is no drop on the world.
	[[nodiscard]] bool IsOverHudAt(const FVector2D& AbsolutePosition) const;
	// A courier button was clicked (select the courier, deliver, home).
	UPROPERTY(BlueprintAssignable, Category = "Thalassa|HUD")
	FThalassaHudCourierSignature OnCourierClicked;
	// The same as clicking the button of Action (tests, scripted runs).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	void ClickCourierButton(EThalassaHudCourierAction Action) { OnCourierClicked.Broadcast(Action); }

	// The BUYBACK button was clicked (enabled only while the viewer's dead hero can buy back).
	UPROPERTY(BlueprintAssignable, Category = "Thalassa|HUD")
	FThalassaHudBuybackSignature OnBuybackClicked;

	// Called by the slot widgets.
	void HandleSlotClicked(const UThalassaHudSlotWidget& SlotWidget);
	void HandleLearnClicked(const UThalassaHudSlotWidget& SlotWidget);
	void HandleItemDropped(const UThalassaHudSlotWidget& From, const UThalassaHudSlotWidget& To);
	void HandleSlotHovered(const UThalassaHudSlotWidget& SlotWidget, bool bHovered);
	void HandleShopItemBought(const UThalassaHudSlotWidget& ShopSlot);
	// An item slot (inventory, backpack, stash) was dropped on the shop window.
	void HandleSellDropped(const UThalassaHudSlotWidget& From);
	// An item slot's drag ended over no widget (the world) at AbsolutePosition.
	void HandleItemDraggedToWorld(const UThalassaHudSlotWidget& From, const FVector2D& AbsolutePosition);
	// A book spell tile was dropped on an ability button.
	void HandleSpellDropped(const UThalassaHudSlotWidget& From, const UThalassaHudSlotWidget& To);

	// Builds the tree. Here rather than in NativeOnInitialized, which UUserWidget skips for a native class without a
	// player (tests, previews): the HUD is complete whoever creates it.
	virtual bool Initialize() override;

protected:
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;

private:
	void BuildTree();
	UWidget* BuildPortraitColumn();
	UWidget* BuildStatsColumn();
	UWidget* BuildCenterColumn();
	UWidget* BuildItemColumn();
	UWidget* BuildClock();
	UWidget* BuildRespawnBanner();
	UWidget* BuildCourierStrip();
	// A text button (Label over Hotkey, or over another small second line; the courier strip, BOOK, BUYBACK); the caller
	// binds its OnClicked.
	UThalassaHudButton* MakeTextButton(const FString& Label, const FString& Hotkey, TObjectPtr<UTextBlock>* OutLabel = nullptr,
	                                   TObjectPtr<UTextBlock>* OutSecondLine = nullptr);
	void RefreshRespawn(const FThalassaPlayerStatus& Viewer);
	void RefreshCourier(const FThalassaPlayerStatus& Viewer);
	UFUNCTION()
	void HandleCourierSelectClicked() { ClickCourierButton(EThalassaHudCourierAction::Select); }
	UFUNCTION()
	void HandleCourierDeliverClicked() { ClickCourierButton(EThalassaHudCourierAction::Deliver); }
	UFUNCTION()
	void HandleCourierReturnClicked() { ClickCourierButton(EThalassaHudCourierAction::Return); }
	UFUNCTION()
	void HandleBuybackClicked() { OnBuybackClicked.Broadcast(); }
	UFUNCTION()
	void HandleGoldClicked() { ToggleShop(); }
	UWidget* BuildItemMenu();
	// The open menu's lines from the current statuses (the slot emptied: closed).
	void RefreshItemMenu();
	TArray<FThalassaItemMenuEntry> MakeItemMenuFor(const UThalassaHudSlotWidget& SlotWidget) const;
	UFUNCTION()
	void HandleItemMenu0() { ChooseItemMenuEntry(0); }
	UFUNCTION()
	void HandleItemMenu1() { ChooseItemMenuEntry(1); }
	UFUNCTION()
	void HandleItemMenu2() { ChooseItemMenuEntry(2); }
	void RefreshShop(const thalassa::sim::SimWorld* Sim, const FThalassaPlayerStatus& Viewer);
	// The BOOK button and the book panel from ShownInfo.
	void RefreshSpellbook();
	UFUNCTION()
	void HandleSpellbookButtonClicked() { ToggleSpellbook(); }
	UWidget* MakeBar(const FProgressBarStyle& BarStyle, float Height, TObjectPtr<UProgressBar>& OutBar,
	                 TObjectPtr<UTextBlock>& OutText, TObjectPtr<UTextBlock>& OutRegen);
	UTextBlock* MakeText(const FSlateFontInfo& Font, const FLinearColor& Color);
	UThalassaHudSlotWidget* MakeSlot(EThalassaHudSlotKind Kind, int32 Index, const FThalassaHudSlotStyle& SlotStyle);

	void RefreshPanel(const thalassa::sim::SimWorld* Sim, int32 ViewerPlayerId);
	void RefreshModifiers();
	// The tooltip of the hovered slot (TooltipAnchor; hidden without one) and its place next to it.
	void RefreshTooltip(const thalassa::sim::SimWorld* Sim);
	FThalassaTooltipView MakeTooltip(const thalassa::sim::SimWorld* Sim, const UThalassaHudSlotWidget& Anchor) const;
	FThalassaTooltipView MakeItemTooltipFor(const thalassa::sim::SimWorld* Sim, int32 ItemId) const;
	// The tooltip of the hovered item on the ground (empty without one) and its place above it on screen.
	FThalassaTooltipView MakeGroundItemTooltip(const thalassa::sim::SimWorld* Sim, FVector& OutLocation) const;
	void PlaceTooltip(const UThalassaHudSlotWidget& Anchor);
	void PlaceTooltipOverWorld(const FVector& Location);
	static void SetTextIfChanged(UTextBlock* Block, const FString& Text);
	UTexture2D* FindIcon(const TMap<int32, TObjectPtr<UTexture2D>>& Icons, int32 Id) const;

	FThalassaEntityHandle ShownUnit;
	bool bShownCommandable = false;
	FThalassaEntityInfo ShownInfo;
	bool bBuilt = false;

	UPROPERTY(Transient) TObjectPtr<UCanvasPanel> HudRoot;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> BottomStack;
	UPROPERTY(Transient) TObjectPtr<UBorder> Panel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> NameText;
	UPROPERTY(Transient) TObjectPtr<UImage> PortraitImage;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PortraitInitials;
	UPROPERTY(Transient) TObjectPtr<UWidget> LevelBadge;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LevelText;
	UPROPERTY(Transient) TObjectPtr<UProgressBar> XpBar;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> DamageText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ArmorText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> MagicResistText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SpeedText;
	UPROPERTY(Transient) TObjectPtr<UWidget> AbilityRow;
	UPROPERTY(Transient) TArray<TObjectPtr<UThalassaHudSlotWidget>> AbilitySlots;
	UPROPERTY(Transient) TObjectPtr<UProgressBar> HealthBar;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HealthText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HealthRegenText;
	UPROPERTY(Transient) TObjectPtr<UWidget> ManaBarBox;
	UPROPERTY(Transient) TObjectPtr<UProgressBar> ManaBar;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ManaText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ManaRegenText;
	UPROPERTY(Transient) TObjectPtr<UWidget> ItemColumn;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> GoldText;
	UPROPERTY(Transient) TArray<TObjectPtr<UThalassaHudSlotWidget>> ItemSlots;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> ModifierRow;
	UPROPERTY(Transient) TArray<TObjectPtr<UWidget>> ModifierChips;
	UPROPERTY(Transient) TArray<TObjectPtr<UImage>> ModifierFrames;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> ModifierLabels;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> ModifierTimes;
	TArray<FString> ModifierTips;  // the chips' tooltips as last set
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ClockText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> DayNightText;
	UPROPERTY(Transient) TObjectPtr<UWidget> RespawnBanner;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> RespawnText;
	UPROPERTY(Transient) TObjectPtr<UThalassaHudButton> BuybackButton;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BuybackText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BuybackHint;
	UPROPERTY(Transient) TObjectPtr<UWidget> CourierStrip;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CourierStateText;
	UPROPERTY(Transient) TObjectPtr<UWidget> StashRow;
	UPROPERTY(Transient) TArray<TObjectPtr<UThalassaHudSlotWidget>> StashSlots;
	UPROPERTY(Transient) TObjectPtr<UThalassaHudTooltipWidget> Tooltip;
	TWeakObjectPtr<const UThalassaHudSlotWidget> TooltipAnchor;  // the slot whose tooltip is shown (none: hidden)
	FThalassaEntityHandle HoveredGroundItem;                     // else this item on the ground's
	UPROPERTY(Transient) TObjectPtr<UWidget> BackpackRow;        // hidden for a courier (6 carried slots)
	UPROPERTY(Transient) TObjectPtr<UThalassaShopWidget> Shop;
	bool bShopOpen = false;
	UPROPERTY(Transient) TObjectPtr<UThalassaSpellbookWidget> Spellbook;
	UPROPERTY(Transient) TObjectPtr<UWidget> SpellbookButton;
	bool bSpellbookOpen = false;
	bool bCanTrade = false;
	UPROPERTY(Transient) TObjectPtr<UBorder> ItemMenu;
	UPROPERTY(Transient) TArray<TObjectPtr<UWidget>> ItemMenuButtons;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> ItemMenuLabels;
	TArray<FThalassaItemMenuEntry> ItemMenuEntries;
	TWeakObjectPtr<const UThalassaHudSlotWidget> ItemMenuSlot;  // the slot whose menu is open
	FThalassaPlayerStatus ViewerStatus;  // the viewer's status of the last Refresh (tooltips of stash and shop items)
	// World popups (gold, miss), pooled: index I is free while PopupAges[I] < 0. A gold popup shows its coin.
	void ShowPopup(const FVector& WorldLocation, const FString& Text, const FLinearColor& Color, bool bCoin);
	UPROPERTY(Transient) TArray<TObjectPtr<UHorizontalBox>> PopupBoxes;
	UPROPERTY(Transient) TArray<TObjectPtr<UImage>> PopupCoins;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> PopupTexts;
	TArray<FVector> PopupLocations;
	TArray<float> PopupAges;
};
