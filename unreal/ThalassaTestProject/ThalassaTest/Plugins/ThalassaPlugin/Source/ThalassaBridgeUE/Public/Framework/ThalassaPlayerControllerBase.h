#pragma once

#include <optional>

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"

#include "Core/ThalassaEntityHandle.h"
#include "Core/ThalassaPlayerStatus.h"
#include "Core/ThalassaSimEvents.h"
#include "Presentation/ThalassaGroundMarkers.h"
#include "thalassa/sim/commands.hpp"

#include "ThalassaPlayerControllerBase.generated.h"

class AThalassaUnitActor;
class AThalassaUnitOutline;
class UNiagaraSystem;
class UThalassaAnnouncerWidget;
class UThalassaHudWidget;
class UThalassaKillFeedWidget;
class UThalassaMinimapWidget;
class UThalassaSelectionBoxWidget;
enum class EThalassaHudCourierAction : uint8;
enum class EThalassaItemAction : uint8;

// What the next left click aims at while the cursor is a crosshair.
UENUM(BlueprintType)
enum class EThalassaAimMode : uint8
{
	None,
	AttackMove,  // the attack-move key
	Ability,     // a HUD ability button (an ability that needs a unit / point)
	Item,        // a HUD item button (an active that needs a unit / point)
};

// AThalassaPlayerControllerBase: MOBA/RTS input shared by every Thalassa mode. Selection and cursor picking live
// here; HOW an order reaches the simulation is up to the subclass (SendCommand; local match: UThalassaWorldSubsystem, network:
// UThalassaNetClientSubsystem). This base issues no orders at all (CanCommand = false), which suits the replay
// viewer: you can still select units to inspect them in the HUD.
//
// Selection follows Dota 2 (rules in Framework/ThalassaSelection.h, docs/selection.md); it happens when the left
// button is released, so a press can still become a drag:
//   Left click unit        select only it (any unit; units you cannot command are only inspected)
//   Shift + left click     add your unit to the group / remove it
//   Left click ground      the selection stays
//   Left drag              green box (UThalassaSelectionBoxWidget): selects your units it touches, heroes first
//   Shift + left drag      adds them to the group
//   F2 (SelectAllKey)      select all units you can command (not the courier, as in Dota)
//   F3 (SelectCourierKey)  select your courier (docs/courier.md)
//   F4 (CourierDeliverKey) your courier delivers the stash's items to your hero; Shift + F4: it flies home
//   B (ShopKey)            open / close the shop window (docs/shop.md; also a click on the HUD's gold); in it a right
//                          click buys, dropping an item on it sells; Escape closes it when nothing is being aimed
//   K (SpellbookKey)       a spellbook hero's book panel (docs/arcanist_abilities.md; also the HUD's BOOK button):
//                          hover a spell and press Q W E R, or drag it onto an ability button, to put it in that slot
//   Right click an item    its menu: sell, drop, give to the courier (the courier flies over and takes it)
//   Drag an item outside   onto the ground: the hero walks there and drops it; onto your courier: it comes and takes
//   the HUD                it; onto another hero of yours: the hero walks over and gives it
//   Right click an item on the ground   the first selected hero walks to it and picks it up; hovering one shows its
//                          tooltip (and the outline)
//   Right click enemy     attack it (no marker: the unit is the target)
//   Right click ground     move there (group spread): a move order walks past enemies (Dota); the green marker (the UE
//                          Top Down template's cursor, MoveOrderEffect) plays where it points (not on a click on a
//                          unit of your team: the group moves to the ground under it, without a marker)
//   A / Space (AttackMoveKeys)  attack-move, like Dota's A: the cursor turns into a crosshair, then left click the
//                          ground = attack-move there (the group stops to fight what it meets, then walks on), left
//                          click a unit = attack it; right click / Escape / another order key cancels. With
//                          bQuickAttackMove the key orders at once at the cursor (Dota's "quick attack"). An
//                          attack-move to the ground plays the red marker (AttackOrderEffect) there; a unit clicked
//                          this way gets none
//   Mouse over a unit      Dota's hover outline (AThalassaUnitOutline, UnitOutlineClass): green for your team's
//                          units, red for enemies
//   Q W E R                cast ability slot 1-4 of the panel unit (below), aimed at the cursor (unit or ground)
//   Ctrl + Q W E R         learn (spend a skill point on) slot 1-4
//   Alt + left click       local ping there (ground or minimap; Ping): the minimap's ring and a Niagara marker on
//                          the ground (PingEffect)
//   H                      show / hide the key help in the HUD
// The HUD (UThalassaHudWidget, docs/hud.md) is created here for the local player from HudWidgetClass. It shows the
// panel unit: the first selected unit, else the player's hero (Dota always has one selected). Its buttons order that
// unit like Dota: an ability / item that needs no target acts at once, the others start aiming (crosshair; the next
// left click picks the unit or ground point, right click / Escape cancels), "+" learns, dragging an item moves it.
// The shop window's buys and sells and the item menu's orders go to the shopper (GetShopper): the panel unit if it is a
// hero you command, else your hero (also while it is dead: it buys into the stash).
// Dota's announcer banner after hero kills ("FIRST BLOOD", "DOUBLE KILL" ... "RAMPAGE"; UThalassaAnnouncerWidget,
// docs/kill_streaks.md) is created here for the local player from AnnouncerWidgetClass and fed the presenter's events;
// so is Dota's kill feed (UThalassaKillFeedWidget, docs/kill_feed.md) from KillFeedWidgetClass.
// The minimap (UThalassaMinimapWidget, docs/minimap.md) is created here for the local player from MinimapWidgetClass.
// LMB / drag on it moves the camera (the widget handles that; the selection is kept), RMB moves the selection there,
// Q W E R aim at that ground point: while the cursor is over the minimap, GetGroundPointUnderCursor returns the
// minimap's point and GetUnitUnderCursor returns null.
// Ctrl + digits stay free for the nav debug layers (UThalassaNavDebugSubsystem). The camera is AThalassaCameraPawn.
// Keys are bound directly (BindKey), so nothing has to be configured in the project.
// Another game's controller (AThalassaRtsPlayerController, docs/rts.md) keeps the selection, picking, move / attack
// orders and the minimap, and takes over the rest through the protected hooks: WantsMobaHud (no Dota HUD, announcer
// or kill feed), HandleLeftPress / HandleRightClick / HandleEscape (consume a click or key first), OnCommandKey (Q W E R)
// and OnShopKey.
UCLASS(Config = Game)
class THALASSABRIDGEUE_API AThalassaPlayerControllerBase : public APlayerController
{
	GENERATED_BODY()

public:
	AThalassaPlayerControllerBase();

	// The selection's entity handles, commandable units only (also read by a game mode's status lines).
	TArray<FThalassaEntityHandle> GetCommandableSelection() const;

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void SetupInputComponent() override;
	virtual void PlayerTick(float DeltaTime) override;

	UPROPERTY(EditAnywhere, Category = "Thalassa")
	TEnumAsByte<ECollisionChannel> ClickTraceChannel = ECC_Visibility;

	// Speed for orders to units without a UnitDef (Unreal units/s); def-based units use their own move speed.
	UPROPERTY(EditAnywhere, Category = "Thalassa")
	float MoveOrderSpeed = 400.0f;

	// A tree-target ability / item (Quelling Blade) aims at the standing tree nearest the cursor's ground point whose
	// trunk outline is at most this far from it (trees are level instances, not actors to click; docs/dota_map.md).
	UPROPERTY(EditAnywhere, Category = "Thalassa", meta = (ClampMin = "0"))
	float TreePickRadiusCm = 150.0f;

	// Keys that start an attack-move (default A and Space, Dota's A; config:
	// [/Script/ThalassaBridgeUE.ThalassaPlayerControllerBase] in DefaultGame.ini, read when input is set up).
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Input")
	TArray<FKey> AttackMoveKeys;

	// The attack-move key orders at once at the cursor instead of waiting for a left click (Dota's quick attack).
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Input")
	bool bQuickAttackMove = false;

	// Selects every unit you can command (default F2).
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Input")
	FKey SelectAllKey;

	// Selects the viewer's courier (default F3; docs/courier.md).
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Input")
	FKey SelectCourierKey;

	// The viewer's courier delivers (default F4); with Shift it flies home.
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Input")
	FKey CourierDeliverKey;

	// Opens / closes the HUD's shop window (default B; docs/shop.md).
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Input")
	FKey ShopKey;

	// Opens / closes the HUD's spellbook panel of a spellbook hero (default K; docs/arcanist_abilities.md).
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Input")
	FKey SpellbookKey;

	// What the next left click aims at (crosshair cursor while not None).
	UFUNCTION(BlueprintPure, Category = "Thalassa")
	EThalassaAimMode GetAimMode() const { return AimMode; }
	// The ability / item slot being aimed (-1 when not aiming one).
	UFUNCTION(BlueprintPure, Category = "Thalassa")
	int32 GetAimSlot() const { return AimSlot; }
	UFUNCTION(BlueprintPure, Category = "Thalassa")
	bool IsAimingAttackMove() const { return AimMode == EThalassaAimMode::AttackMove; }

	// The attack-move key: aim (or, with bQuickAttackMove, order at the cursor). Nothing without a commandable
	// selection.
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	void BeginAttackMove();

	// The selection's attack-move at the cursor: a unit under it is attacked, else the ground point is attack-moved
	// to. Ends the aiming. Returns whether an order was sent.
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	bool AttackMoveAtCursor();

	// Stops aiming (attack-move, ability or item; no order).
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	void CancelAim();

	// --- The panel unit (the HUD's unit) and its orders -----------------------------------------------------------
	// The unit the HUD shows: the first selected unit, else the viewer's hero; refreshed every player tick.
	UFUNCTION(BlueprintPure, Category = "Thalassa|HUD")
	FThalassaEntityHandle GetPanelUnit() const { return PanelUnit; }
	UFUNCTION(BlueprintPure, Category = "Thalassa|HUD")
	bool IsPanelUnitCommandable() const { return bPanelUnitCommandable; }
	// Re-picks the panel unit now and passes it to the HUD (PlayerTick does it every frame).
	void RefreshPanelUnit();

	// Ability Slot (0-3) of the panel unit, as Dota's button: no target = cast now, else aim. False: nothing to order.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	bool ActivateAbility(int32 Slot);
	// The item in inventory Slot (0-5) of the panel unit: an active without a target is used now, else aimed.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	bool ActivateItem(int32 Slot);
	// Spends a skill point of the panel unit on ability Slot.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	bool LearnAbility(int32 Slot);
	// Swaps item slots FromSlot / ToSlot (0-8) of the panel unit.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	bool MoveItem(int32 FromSlot, int32 ToSlot);
	// A spellbook hero (the panel unit; docs/arcanist_abilities.md): puts book spell BookIndex into ability Slot (0-3),
	// trading places with a slot it already holds (ThalassaSpellbook::LoadoutWithSpellInSlot). False: not a commandable
	// spellbook hero, or the move breaks a slot rule. The simulation applies it in the base / while dead, else queues it.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	bool PutSpellInSlot(int32 BookIndex, int32 Slot);
	// --- Shop (docs/shop.md) ----------------------------------------------------------------------------------------
	// Who the shop buys for: the panel unit if it is a hero this player commands, else the player's hero (alive or
	// waiting to respawn) if it may command it; invalid: no trading (an observer, a replay).
	UFUNCTION(BlueprintPure, Category = "Thalassa|Shop")
	FThalassaEntityHandle GetShopper() const;
	// The shopper buys ItemId (the HUD's shop window). False: no shopper. The simulation decides the rest (shop in
	// range or the stash, gold, room; a refusal is an ItemFailed event).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Shop")
	bool BuyItem(int32 ItemId);
	// The shopper sells Slot (0-8 its own, at a shop; 9-14 its stash, anywhere).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Shop")
	bool SellItem(int32 Slot);
	// Item orders of the shopper (docs/shop.md; the simulation decides): drop slot 0-8 at Location (it walks there),
	// give it to Receiver (another hero of yours: it walks there; your courier: the courier comes for it), or to the
	// courier; PickUpItem: the first selected hero you command (else the shopper) picks up GroundItem.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Shop")
	bool DropItem(int32 Slot, FVector Location);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Shop")
	bool GiveItem(int32 Slot, FThalassaEntityHandle Receiver);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Shop")
	bool GiveItemToCourier(int32 Slot);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Shop")
	bool PickUpItem(FThalassaEntityHandle GroundItem);

	// The aimed ability / item at the cursor (a unit under it, else the ground point). Ends the aiming; false when
	// nothing was aimed or there is no point under the cursor.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|HUD")
	bool AimedOrderAtCursor();

	// The HUD Widget Blueprint (parent UThalassaHudWidget) shown for the local player. The project's default comes from
	// config ([/Script/ThalassaBridgeUE.ThalassaPlayerControllerBase] HudWidgetClass in DefaultGame.ini; the test
	// project uses /Game/Thalassa/UI/WBP_ThalassaHud, made by Scripts/create_thalassa_hud.py). Unset: no HUD.
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|HUD")
	TSoftClassPtr<UThalassaHudWidget> HudWidgetClass;

	// Under the minimap (10), above the selection box (5).
	UPROPERTY(EditAnywhere, Category = "Thalassa|HUD")
	int32 HudZOrder = 8;

	// The HUD widget on screen (null: none configured, not a local player, or not begun play yet).
	UFUNCTION(BlueprintPure, Category = "Thalassa|HUD")
	UThalassaHudWidget* GetHudWidget() const { return HudWidget; }

	// The announcer Widget Blueprint (parent UThalassaAnnouncerWidget) shown for the local player. The project's
	// default comes from config ([/Script/ThalassaBridgeUE.ThalassaPlayerControllerBase] AnnouncerWidgetClass in
	// DefaultGame.ini; the test project uses /Game/Thalassa/UI/WBP_ThalassaAnnouncer, made by
	// Scripts/create_thalassa_hud.py). Unset: no announcer.
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|HUD")
	TSoftClassPtr<UThalassaAnnouncerWidget> AnnouncerWidgetClass;

	// Above the HUD (8), under the minimap (10): it takes no clicks.
	UPROPERTY(EditAnywhere, Category = "Thalassa|HUD")
	int32 AnnouncerZOrder = 9;

	// The announcer on screen (null: none configured, not a local player, or not begun play yet).
	UFUNCTION(BlueprintPure, Category = "Thalassa|HUD")
	UThalassaAnnouncerWidget* GetAnnouncerWidget() const { return AnnouncerWidget; }

	// The kill feed Widget Blueprint (parent UThalassaKillFeedWidget) shown for the local player. The project's default
	// comes from config ([/Script/ThalassaBridgeUE.ThalassaPlayerControllerBase] KillFeedWidgetClass in DefaultGame.ini;
	// the test project uses /Game/Thalassa/UI/WBP_ThalassaKillFeed, made by Scripts/create_thalassa_kill_feed.py).
	// Unset: no kill feed.
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|HUD")
	TSoftClassPtr<UThalassaKillFeedWidget> KillFeedWidgetClass;

	// With the announcer (9): above the HUD, under the minimap; it takes no clicks.
	UPROPERTY(EditAnywhere, Category = "Thalassa|HUD")
	int32 KillFeedZOrder = 9;

	// The kill feed on screen (null: none configured, not a local player, or not begun play yet).
	UFUNCTION(BlueprintPure, Category = "Thalassa|HUD")
	UThalassaKillFeedWidget* GetKillFeedWidget() const { return KillFeedWidget; }

	// The minimap Widget Blueprint (parent UThalassaMinimapWidget) shown for the local player. The project's default
	// comes from config ([/Script/ThalassaBridgeUE.ThalassaPlayerControllerBase] MinimapWidgetClass in
	// DefaultGame.ini; the test project uses /ThalassaPlugin/UI/WBP_ThalassaMinimap). Unset: no minimap.
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Minimap")
	TSoftClassPtr<UThalassaMinimapWidget> MinimapWidgetClass;

	UPROPERTY(EditAnywhere, Category = "Thalassa|Minimap")
	int32 MinimapZOrder = 10;

	// The marker of a local ping in the world (a Niagara system played once at the ground point). The project's
	// default comes from config ([/Script/ThalassaBridgeUE.ThalassaPlayerControllerBase] PingEffect in
	// DefaultGame.ini; the test project uses /ThalassaPlugin/FX/NS_ThalassaPing, generated by
	// Scripts/create_thalassa_assets.py). Unset: pings show on the minimap only.
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Ping")
	TSoftObjectPtr<UNiagaraSystem> PingEffect;

	// Height of the marker above the ground point (Unreal units): keeps it off the floor's surface.
	UPROPERTY(EditAnywhere, Category = "Thalassa|Ping")
	float PingEffectHeight = 5.0f;

	// At most this many markers play at once; a new ping ends the oldest (the minimap has its own MaxPings).
	UPROPERTY(EditAnywhere, Category = "Thalassa|Ping", meta = (ClampMin = "1"))
	int32 MaxPingEffects = 4;

	// A local ping at the ground point WorldLocation (Alt + left click calls it): the minimap's ring when there is a
	// minimap, and the PingEffect marker in the world. Local only: other players do not see it.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Ping")
	void Ping(FVector WorldLocation);

	// The ping markers playing now (at most MaxPingEffects).
	[[nodiscard]] int32 GetPingEffectCount() const { return PingMarkers.Num(); }

	// The marker of a move order on the ground (Niagara, played once where a right click on the ground sends the
	// selection; docs/selection.md "Order markers"). The project's default comes from config
	// ([/Script/ThalassaBridgeUE.ThalassaPlayerControllerBase] MoveOrderEffect in DefaultGame.ini; the test project uses
	// /Game/Thalassa/FX/Orders/FX_OrderMarker_Move: the UE Top Down template's cursor arrows in green, made by
	// Scripts/create_thalassa_order_markers.py). Unset: no marker.
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Orders")
	TSoftObjectPtr<UNiagaraSystem> MoveOrderEffect;

	// The marker of an attack order: played at the attacked unit's feet (right click on an enemy, attack-move key + left
	// click on a unit) or on the ground point of an attack-move. The test project uses FX_OrderMarker_Attack (the same
	// arrows in the template's red, MI_Cursor_Red). Unset: no marker.
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Orders")
	TSoftObjectPtr<UNiagaraSystem> AttackOrderEffect;

	// Height of an order marker above the ground point (Unreal units): keeps it off the floor's surface.
	UPROPERTY(EditAnywhere, Category = "Thalassa|Orders")
	float OrderEffectHeight = 2.0f;

	// At most this many order markers play at once; a new order ends the oldest (click spam does not pile up).
	UPROPERTY(EditAnywhere, Category = "Thalassa|Orders", meta = (ClampMin = "1"))
	int32 MaxOrderEffects = 3;

	// The order markers playing now (at most MaxOrderEffects).
	[[nodiscard]] int32 GetOrderEffectCount() const { return OrderMarkers.Num(); }

	// The hover outline (AThalassaUnitOutline subclass) spawned for the local player. The project's default comes from
	// config ([/Script/ThalassaBridgeUE.ThalassaPlayerControllerBase] UnitOutlineClass in DefaultGame.ini; the test
	// project uses /ThalassaPlugin/Blueprints/BP_ThalassaUnitOutline). Unset: no outline.
	UPROPERTY(Config, EditAnywhere, Category = "Thalassa|Outline")
	TSoftClassPtr<AThalassaUnitOutline> UnitOutlineClass;

	// The hover outline in the world (null: none configured, not a local player, or not begun play yet).
	[[nodiscard]] AThalassaUnitOutline* GetUnitOutline() const { return UnitOutline; }

	// Picks the unit under the cursor (GetUnitUnderCursor; none while a box is dragged or the cursor is over the UI),
	// remembers it for the next pick and outlines it; PlayerTick calls it.
	void UpdateHover();

	// The drag selection box drawn for the local player (default: the native UThalassaSelectionBoxWidget; a Blueprint
	// subclass restyles it). None: box selection still works, it is just not drawn.
	UPROPERTY(EditAnywhere, Category = "Thalassa|Selection")
	TSubclassOf<UThalassaSelectionBoxWidget> SelectionBoxWidgetClass;

	// Below the minimap: a box dragged across it does not cover the map.
	UPROPERTY(EditAnywhere, Category = "Thalassa|Selection")
	int32 SelectionBoxZOrder = 5;

	// Mouse travel (viewport pixels) after which a left button press becomes a box drag instead of a click.
	UPROPERTY(EditAnywhere, Category = "Thalassa|Selection", meta = (ClampMin = "0"))
	float DragSelectThresholdPixels = 6.0f;

	// The selection in group order (the first unit is the one Q W E R cast with).
	UFUNCTION(BlueprintPure, Category = "Thalassa")
	TArray<AThalassaUnitActor*> GetSelectedUnits() const;

	// Replaces the selection (rings shown / hidden); hidden actors and projectiles are skipped. No rules applied: the
	// input below goes through ClickSelect / BoxSelect.
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	void SetSelection(const TArray<AThalassaUnitActor*>& Units);

	// A left click on Unit with the Dota rules (also for a HUD that lists units, e.g. a group panel).
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	void ClickSelect(AThalassaUnitActor* Unit, bool bShift);

	// A drag box (viewport pixels) with the Dota rules: the commandable units whose selection ring touches it on screen.
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	void BoxSelect(const FBox2D& ScreenBox, bool bShift);

	// Selects every unit this player can command, heroes first, the courier left out (SelectAllKey, F2; Dota). Nothing
	// of yours on the map: the selection stays.
	UFUNCTION(BlueprintCallable, Category = "Thalassa")
	void SelectAll();

	// Selects the viewer's courier (SelectCourierKey, F3; the HUD's courier button). False: no courier drawn (none, or
	// dead).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Courier")
	bool SelectCourier();

	// The viewer's courier gets Order (CourierDeliverKey, F4 / Shift + F4; the HUD's courier buttons). False: no courier
	// this player commands, or it is dead. Whether there is anything to deliver is the simulation's call (a refusal is
	// a CourierFailed event).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Courier")
	bool OrderCourier(EThalassaCourierOrder Order);

	// The viewer's dead hero buys back (the HUD's BUYBACK button; docs/respawn.md). False: no dead hero this player
	// commands. Whether the gold and the cooldown allow it is the simulation's call (a refusal is a BuybackFailed event).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Hero")
	bool BuyBack();

	// The drag box widget on screen (null: none configured, not a local player, or not begun play yet).
	UThalassaSelectionBoxWidget* GetSelectionBoxWidget() const { return SelectionBoxWidget; }

	UFUNCTION(BlueprintPure, Category = "Thalassa")
	bool IsHelpVisible() const { return bShowHelp; }

	// The minimap widget on screen (null: none configured, not a local player, or not begun play yet).
	UFUNCTION(BlueprintPure, Category = "Thalassa|Minimap")
	UThalassaMinimapWidget* GetMinimapWidget() const { return MinimapWidget; }

	// Is the mouse cursor over the minimap (or dragging the camera on it)?
	bool IsCursorOverMinimap() const;
	// Over the minimap or the HUD's panel: clicks there are the widgets', the world under them is not picked.
	virtual bool IsCursorOverUi() const;

	// Lines for the HUD's key help.
	virtual void GetHelpLines(TArray<FString>& OutLines) const;

	// The unit actor under the cursor (null if none) and the ground point under it (falls back to the Z = 0 plane
	// so an empty level works). The unit is the one every click, order, aim and the hover outline use: the mesh the
	// cursor trace hits, else the unit whose pick capsule the cursor ray passes through (ThalassaSelection::PickCapsule:
	// its selection ring's radius x PickRadiusScale, up to the top of its meshes), so a still cursor keeps a swaying,
	// animated unit and the gaps around thin meshes count. The unit hovered last frame is kept while the cursor is still
	// on it (ThalassaSelection::PickSticky): two overlapping units never flicker (docs/selection.md, "Picking a unit").
	AThalassaUnitActor* GetUnitUnderCursor() const;
	// The same picking at a viewport pixel (a drag released there), without the hover's stickiness; null if none.
	AThalassaUnitActor* GetUnitAtScreenPosition(const FVector2D& ScreenPixel) const;

	// The pick capsule's radius as a share of the unit's selection ring radius (GetUnitUnderCursor).
	UPROPERTY(EditAnywhere, Category = "Thalassa|Selection", meta = (ClampMin = "0"))
	float PickRadiusScale = 0.8f;
	bool GetGroundPointUnderCursor(FVector& OutPoint) const;
	// The ground point under a viewport pixel (the world only: no minimap).
	bool GetGroundPointAtScreenPosition(const FVector2D& ScreenPixel, FVector& OutPoint) const;

protected:
	// --- What subclasses decide ----------------------------------------------------------------------------------
	// May this player give orders to Entity (a unit, also a hero waiting to respawn)? The base: never (replays).
	virtual bool CanCommandEntity(const FThalassaEntityHandle& Entity) const;
	// May this player give orders to Unit? (Selection is always allowed: inspecting is harmless.) A drawn unit that is no
	// projectile and CanCommandEntity.
	bool CanCommand(const AThalassaUnitActor& Unit) const;
	// Is Target hostile to the player (right click attacks instead of moving)?
	virtual bool IsEnemyOfPlayer(const AThalassaUnitActor& Target) const;
	// Takes an order of this player to the simulation. The base: nowhere (replays).
	virtual void SendCommand(const thalassa::sim::Command& Command);

	// Hooks for another game's controller (see the class comment). WantsMobaHud: create the Dota HUD, announcer and kill
	// feed (BeginPlay). HandleLeftPress / HandleRightClick / HandleEscape: true = the press is handled, the default
	// behavior is skipped. OnCommandKey: Q W E R (slot 0-3; default: cast / learn, OnAbilityKey). OnShopKey: B.
	virtual bool WantsMobaHud() const { return true; }
	virtual bool HandleLeftPress() { return false; }
	virtual bool HandleRightClick() { return false; }
	virtual bool HandleEscape() { return false; }
	virtual void OnCommandKey(int32 Slot) { OnAbilityKey(Slot); }
	virtual void OnShopKey();

	// --- Helpers for subclasses ----------------------------------------------------------------------------------
	// Every order goes through here (Core/ThalassaOrders.h makes them); nothing = not an order.
	void SendOrder(const std::optional<thalassa::sim::Command>& Order);
	// bAttackMove: attack-move orders (stop to fight on the way) instead of move orders (walk past enemies).
	void SendGroupMove(const TArray<FThalassaEntityHandle>& Units, const FVector& Destination, bool bAttackMove);
	void BindKeyLambda(const FKey& Key, TFunction<void()> Handler);
	bool IsCtrlDown() const;
	bool IsShiftDown() const;
	bool IsAltDown() const;
	void ClearSelection();
	// Drops actors that were destroyed or hidden (their entity is gone, or it went into the fog).
	void PruneSelection();

private:
	void OnLeftPressed();
	void OnLeftReleased();
	// While the left button is held: turns the press into a drag past the threshold and draws the box.
	void UpdateLeftDrag();
	void EndLeftDrag();
	void OnRightClick();
	void OnAbilityKey(int32 Slot);
	void OnToggleHelp() { bShowHelp = !bShowHelp; }
	// The unit / ground point an aimed order picks under the cursor (OutTarget invalid: none). False: no point at all.
	bool GetCursorAim(FThalassaEntityHandle& OutTarget, FVector& OutPoint) const;
	// For a tree-target slot of Unit (an ability, or an item when bItem): InOutTarget becomes the standing tree nearest
	// Point (TreePickRadiusCm), or invalid if none. Other slots: unchanged.
	void AimAtTree(const FThalassaEntityHandle& Unit, bool bItem, int32 Slot, const FVector& Point,
	               FThalassaEntityHandle& InOutTarget) const;
	void BeginAim(EThalassaAimMode Mode, int32 Slot);

	void CreateMinimapWidget();
	void CreateSelectionBoxWidget();
	void CreateHudWidget();
	void CreateAnnouncerWidget();
	void CreateKillFeedWidget();
	// Binds OnPresentedSimEvent to the presenter once (the HUD and the announcer both need its events).
	void ListenToPresentedEvents();
	void CreateUnitOutline();

	// The HUD's buttons (OnAbilityClicked ...).
	UFUNCTION()
	void OnHudAbilityClicked(int32 Slot);
	UFUNCTION()
	void OnHudLearnClicked(int32 Slot);
	UFUNCTION()
	void OnHudItemClicked(int32 Slot);
	UFUNCTION()
	void OnHudItemMoved(int32 FromSlot, int32 ToSlot);
	UFUNCTION()
	void OnHudCourierClicked(EThalassaHudCourierAction Action);
	UFUNCTION()
	void OnHudBuybackClicked() { (void)BuyBack(); }
	UFUNCTION()
	void OnHudShopItemBought(int32 ItemId) { (void)BuyItem(ItemId); }
	UFUNCTION()
	void OnHudItemAction(EThalassaItemAction Action, int32 Slot);
	UFUNCTION()
	void OnHudItemDraggedToWorld(int32 Slot, FVector2D ScreenPosition);
	UFUNCTION()
	void OnHudSpellChosen(int32 BookIndex, int32 Slot) { (void)PutSpellInSlot(BookIndex, Slot); }
	void OnSpellbookKey();
	// The unit picked among the drawn unit actors by the ray Origin + t Direction (TraceUnit: the mesh a trace hit,
	// KeptUnit: the one kept from last frame); ThalassaSelection::PickSticky.
	AThalassaUnitActor* PickUnitOnRay(const FVector& Origin, const FVector& Direction, const AThalassaUnitActor* TraceUnit,
	                                  const AThalassaUnitActor* KeptUnit) const;
	// Escape: cancels the aiming, else closes the shop window.
	void OnEscapeKey();
	void OnCourierDeliverKey() { (void)OrderCourier(IsShiftDown() ? EThalassaCourierOrder::Return : EThalassaCourierOrder::Deliver); }
	void OnSelectCourierKey() { (void)SelectCourier(); }
	// The viewer's courier actor, if it is drawn (null: no courier, or dead / not drawn).
	AThalassaUnitActor* FindViewerCourierActor() const;

	// The presenter's events: a last hit of the viewer shows its gold over the world (UThalassaHudWidget::ShowGoldPopup);
	// kill streaks go to the announcer, hero deaths to the kill feed.
	UFUNCTION()
	void OnPresentedSimEvent(const FThalassaSimEvent& Event);

	// Every ping reaches the world through here: the minimap's OnPingAdded (its own Alt+LMB and Ping), or Ping
	// directly without a minimap.
	UFUNCTION()
	void OnMinimapPing(FVector WorldLocation);
	void SpawnPingEffect(const FVector& WorldLocation);
	// The order marker Effect at the ground point Destination.
	void PlayOrderEffect(const TSoftObjectPtr<UNiagaraSystem>& Effect, const FVector& Destination);
	// Effect, loaded once and kept loaded (a marker never waits for a load); null if unset or it does not load (warned
	// once).
	UNiagaraSystem* ResolveEffect(const TSoftObjectPtr<UNiagaraSystem>& Effect);

	UPROPERTY(Transient)
	TObjectPtr<UThalassaMinimapWidget> MinimapWidget;

	UPROPERTY(Transient)
	TObjectPtr<UThalassaSelectionBoxWidget> SelectionBoxWidget;

	UPROPERTY(Transient)
	TObjectPtr<UThalassaHudWidget> HudWidget;

	UPROPERTY(Transient)
	TObjectPtr<UThalassaAnnouncerWidget> AnnouncerWidget;

	UPROPERTY(Transient)
	TObjectPtr<UThalassaKillFeedWidget> KillFeedWidget;

	FThalassaEntityHandle PanelUnit;
	bool bPanelUnitCommandable = false;

	UPROPERTY(Transient)
	TObjectPtr<AThalassaUnitOutline> UnitOutline;

	// The unit under the cursor last player tick (UpdateHover); GetUnitUnderCursor prefers it.
	TWeakObjectPtr<AThalassaUnitActor> HoveredUnit;

	// The marker effects loaded so far (ResolveEffect); a null value: that path does not load.
	UPROPERTY(Transient)
	TMap<FSoftObjectPath, TObjectPtr<UNiagaraSystem>> LoadedEffects;
	FThalassaGroundMarkers PingMarkers;
	FThalassaGroundMarkers OrderMarkers;

	// Left button state between press and release (viewport pixels).
	bool bLeftPressed = false;
	bool bLeftDragging = false;
	EThalassaAimMode AimMode = EThalassaAimMode::None;
	int32 AimSlot = -1;
	FThalassaEntityHandle AimUnit;  // who casts / uses the aimed ability or item
	FVector2D LeftPressPosition = FVector2D::ZeroVector;
	FVector2D LeftCursorPosition = FVector2D::ZeroVector;

	UPROPERTY()
	TArray<TObjectPtr<AThalassaUnitActor>> SelectedUnits;
	bool bShowHelp = true;
};
