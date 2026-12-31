#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaPlayerStatus.h"
#include "Core/ThalassaSimEvents.h"
#include "Core/ThalassaSimQueries.h"
#include "Presentation/ThalassaRelationColors.h"

class IThalassaSimSource;

// What the HUD (UThalassaHudWidget, docs/hud.md) shows, as plain data computed by pure functions from the simulation's
// statuses. The widgets only copy these views into UMG; the rules (Dota's slot states, number formats) live here so
// they are testable without a viewport.

// How a slot's icon is shaded (Dota): Unlearned grey, NoMana blue, Disabled grey (stunned / silenced), Inactive dim
// (in the backpack or still waiting after a move out of it).
enum class EThalassaHudSlotShade : uint8
{
	None,
	Unlearned,
	NoMana,
	Disabled,
	Inactive,
};

// One ability or item button.
struct FThalassaHudSlotView
{
	int32 Id = 0;  // AbilityDef / ItemDef id; 0 = empty slot
	FString Name;  // GameData name ("savage roar")
	FString Hotkey;
	FString CornerText;    // abilities: mana cost; items: charges
	FString CooldownText;  // seconds left, "" when ready
	float CooldownFraction = 0.0f;  // 0..1 of the cooldown (or backpack wait) left: the dark sweep
	int32 Level = 0;     // abilities: learned level ...
	int32 MaxLevel = 0;  // ... of this many (the level pips; 0 = no pips)
	EThalassaHudSlotShade Shade = EThalassaHudSlotShade::None;
	EThalassaAbilityTarget Target = EThalassaAbilityTarget::None;
	bool bLearnable = false;  // the "+" above an ability: a skill point can go there now
	bool bClickable = false;  // a click casts / uses it (commandable unit, learned ability / item active in the inventory)
	bool bDraggable = false;  // an item the player may move to another slot

	bool IsEmpty() const { return Id == 0; }
	// Same look (texts compared case-sensitively); the widgets update only on a change.
	bool SameAs(const FThalassaHudSlotView& Other) const;
};

// One line of an ability tooltip: "DAMAGE: 60 / 90 / 120 / 150" with the current level's value highlighted (Current:
// its index in Values; -1 = none, e.g. not learned). One value when every level has the same.
struct FThalassaTooltipRow
{
	FString Label;  // "DAMAGE"
	TArray<FString> Values;
	int32 Current = -1;

	bool operator==(const FThalassaTooltipRow& Other) const = default;
};

// Dota's tooltip of an ability or an item as plain data (ThalassaHud::MakeAbilityTooltip / MakeItemTooltip), shown by
// UThalassaHudTooltipWidget:
//   SAVAGE ROAR                      LEVEL 2 / 4      SHORT BLADE                         450 GOLD
//   ABILITY: No Target   AFFECTS: Enemy Units         SOLD AT: Base Shop
//   <description>                                     <description>
//   DAMAGE: 60 / 90 / 120 / 150   RADIUS: 600         DAMAGE: +10
//   COOLDOWN: 14 / 13 / 12 / 11   MANA: 75 / 90 ...   (the active's cooldown and mana)
//   NEXT LEVEL AT HERO LEVEL 6                        RIGHT CLICK TO BUY
struct FThalassaTooltipView
{
	FString Title;
	FString HeaderText;           // right of the title: "LEVEL 2 / 4" / "NOT LEARNED" / an item's "450 GOLD"
	bool bHeaderWarning = false;  // not learned / an item the viewer cannot afford
	TArray<FThalassaTooltipRow> Properties;  // ABILITY / AFFECTS / DAMAGE TYPE; SOLD AT / CONSUMABLE / ACTIVE (one value each)
	FString Description;  // presentation text (UThalassaHudWidget::AbilityDescriptions / ItemDescriptions); may be empty
	TArray<FThalassaTooltipRow> Values;      // an item's bonuses, then per level: damage, heal, the modifier, radius ...
	FThalassaTooltipRow Cooldown;            // Values empty: none
	FThalassaTooltipRow Mana;
	// The last line: "NEXT LEVEL AT HERO LEVEL 6", an item's "RIGHT CLICK TO BUY" / "NOT ENOUGH GOLD" / "SELLS FOR 275".
	FString FooterText;
	bool bFooterWarning = false;

	bool IsEmpty() const { return Title.IsEmpty(); }
	bool operator==(const FThalassaTooltipView& Other) const = default;
};

namespace ThalassaHud
{
	// The slots of FThalassaEntityInfo::Items: 0-5 the inventory, 6-8 the backpack.
	inline constexpr int32 kInventorySlots = 6;
	inline constexpr int32 kItemSlots = 9;
	inline constexpr int32 kStashSlots = 6;  // the player's stash (docs/courier.md)
	static_assert(kStashSlots == static_cast<int32>(thalassa::sim::components::kStashSlots), "stash size out of sync");
	inline constexpr int32 kAbilitySlots = 4;

	// Seconds left as Dota shows them: whole seconds rounded up ("12", "1"); "" when nothing is left.
	THALASSABRIDGEUE_API FString FormatCooldown(float RemainingSeconds);
	// Remaining / Total clamped to 0..1 (0 when Total is unknown).
	THALASSABRIDGEUE_API float CooldownFraction(float RemainingSeconds, float TotalSeconds);
	// A pool as "820 / 1000" (whole numbers, current rounded up like Dota: a unit at 0.4 HP still shows 1).
	THALASSABRIDGEUE_API FString FormatPool(float Current, float Max);
	// Regeneration per second as "+2.5" ("" when there is none).
	THALASSABRIDGEUE_API FString FormatRegen(float PerSecond);
	// Match time as "mm:ss" ("h:mm:ss" from one hour on).
	THALASSABRIDGEUE_API FString FormatClock(double Seconds);
	// The respawn countdown of a dead hero (docs/respawn.md): whole seconds rounded up, "RESPAWN IN 23".
	THALASSABRIDGEUE_API FString FormatRespawn(float Seconds);
	// The buyback button under it: "BUYBACK 246", and the line below it: "READY", or why it cannot be pressed now:
	// "READY IN 07:45", "34 GOLD SHORT".
	THALASSABRIDGEUE_API FString FormatBuyback(const FThalassaPlayerStatus& Viewer);
	THALASSABRIDGEUE_API FString FormatBuybackHint(const FThalassaPlayerStatus& Viewer);
	// The courier button's line (docs/courier.md): "AT BASE", "TO STASH", "DELIVERING", "RETURNING", "PICKING UP" (coming for given items), or "DEAD 45" (whole
	// seconds rounded up) while it waits to respawn.
	THALASSABRIDGEUE_API FString FormatCourierState(EThalassaCourierState State, bool bDead, float RespawnSeconds);
	// How many of the stash's slots hold an item.
	THALASSABRIDGEUE_API int32 CountItems(const TArray<FThalassaItemStatus>& Slots);
	// Does Event earn ViewerPlayerId a gold popup? Dota shows the "+38" of a kill's bounty to its killer only: a
	// GoldEarned with a killer (Source; team shares have none), for the viewer, of a positive amount.
	THALASSABRIDGEUE_API bool IsGoldPopupFor(const FThalassaSimEvent& Event, int32 ViewerPlayerId);
	// A last hit's floating gold (Dota): "+38".
	THALASSABRIDGEUE_API FString FormatGoldPopup(int32 Amount);
	// Does an AttackMissed earn ViewerPlayerId a "miss" popup? Dota shows it for the viewer's own attacks and for attacks
	// on the viewer's units: the attacker's or the target's owner (SourceOwner / TargetOwner, -1: none) is the viewer.
	THALASSABRIDGEUE_API bool IsMissPopupFor(const FThalassaSimEvent& Event, int32 SourceOwner, int32 TargetOwner,
	                                         int32 ViewerPlayerId);
	// A world popup's look (gold, miss) at Age of Lifetime seconds: how far it has risen (0..1 of its rise) and its
	// opacity (full for the first half, then fading out). Opacity 0 once it is over.
	THALASSABRIDGEUE_API void PopupMotion(float Age, float Lifetime, float& OutRise, float& OutOpacity);
	// Up to two capitals from a name ("savage roar" -> "SR", "hammer" -> "HA"): the icon of a slot without a texture.
	THALASSABRIDGEUE_API FString Initials(const FString& Name);
	// "savage roar" -> "Savage Roar" (tooltips, the unit name).
	THALASSABRIDGEUE_API FString TitleCase(const FString& Name);
	// What players call a unit: its DisplayNames entry by UnitDef id ("Beast" for the footman row), else its GameData
	// name in title case. The HUD, the announcer and the kill feed share this rule.
	THALASSABRIDGEUE_API FText UnitDisplayName(const FThalassaEntityInfo& Info, const TMap<int32, FText>& DisplayNames);
	// The same for an entity of Sim; empty when it is gone (e.g. a killer that died in the same tick).
	THALASSABRIDGEUE_API FText UnitDisplayName(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity,
	                                           const TMap<int32, FText>& DisplayNames);
	// Entity's color by its relation to Source's viewer (your team green, enemies red).
	THALASSABRIDGEUE_API FLinearColor ViewerRelationColor(const IThalassaSimSource& Source, const FThalassaEntityHandle& Entity,
	                                                      const FThalassaRelationColors& Colors);
	// The XP bar's fill 0..1 (1 at max level).
	THALASSABRIDGEUE_API float XpFraction(int32 Xp, int32 LevelStart, int32 NextLevel);

	// An ability button of a unit with UnitMana. Not commandable (an enemy, a replay): shown, never clickable.
	THALASSABRIDGEUE_API FThalassaHudSlotView MakeAbilitySlot(const FThalassaAbilityStatus& Status, float UnitMana,
	                                                          const FString& Hotkey, bool bCommandable);
	// An item button for slot SlotIndex (0-8; from kItemSlots on a stash slot, shown like the backpack). Draggable when
	// commandable (onto another slot to move it, onto the shop window to sell it).
	THALASSABRIDGEUE_API FThalassaHudSlotView MakeItemSlot(const FThalassaItemStatus& Status, int32 SlotIndex,
	                                                       bool bCommandable);
	// A spell of the book panel (docs/arcanist_abilities.md): the hotkey of the slot it is in now ("" and dimmed while
	// it is in the book only), the slot it moves to when a queued loadout applies as the corner (">W", "-" when it
	// leaves the bar), the seconds left of its cooldown (which follows the spell out of its slot). Draggable onto an
	// ability button when commandable.
	THALASSABRIDGEUE_API FThalassaHudSlotView MakeSpellbookTile(const FThalassaSpellbookSpell& Spell, bool bQueued,
	                                                            const TArray<FString>& Hotkeys, bool bCommandable);
	// The book panel's state line: where a change applies ("IN BASE: CHANGES APPLY AT ONCE" / "AWAY: CHANGES APPLY
	// WHEN YOU REACH THE BASE"), and that a loadout is queued.
	THALASSABRIDGEUE_API FString DescribeSpellbookState(const FThalassaSpellbookStatus& Status);

	// A tooltip number: whole when it is ("150"), else one decimal ("2.5").
	THALASSABRIDGEUE_API FString FormatTooltipNumber(float Value);
	// A per-level row from PerLevel (index 0 = level 1) with the value of Level highlighted (Level 0: none). Every level
	// equal: one value. Empty Values when every level is 0 (the row is then left out).
	THALASSABRIDGEUE_API FThalassaTooltipRow MakeTooltipRow(const FString& Label, const TArray<float>& PerLevel, int32 Level);
	// The whole tooltip of Info for a unit that has it at Level (0 = not learned) and is at HeroLevel (0 = no hero).
	THALASSABRIDGEUE_API FThalassaTooltipView MakeAbilityTooltip(const FThalassaAbilityDefInfo& Info, int32 Level,
	                                                            int32 HeroLevel, const FString& Description);
	// An item's tooltip: its price, who sells it, charges, bonuses and its active (Active: the item's AbilityDef, used at
	// level 1; bValid false for a passive item). No footer: the shop / the slot adds what a click or a drag would do.
	THALASSABRIDGEUE_API FThalassaTooltipView MakeItemTooltip(const FThalassaItemDefInfo& Info, const FThalassaAbilityDefInfo& Active,
	                                                         const FString& Description);
}
