#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaPlayerStatus.h"
#include "Core/ThalassaSimQueries.h"
#include "Presentation/ThalassaHudView.h"

#include "ThalassaShopView.generated.h"

// What the shop window (UThalassaShopWidget, docs/shop.md) shows, as plain data computed by pure functions from the
// item table and the viewer's status. Which item can be bought is the simulation's own rule
// (ThalassaSimQueries::CanBuyItem); the widgets only copy these views into UMG.

// A group of the shop window (Dota's "Consumables", "Attributes" ...). Presentation data: set in the HUD's Class
// Defaults (Scripts/create_thalassa_hud.py); the items are GameData ids, shown in this order.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaShopCategory
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Shop") FString Name;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Shop") TArray<int32> ItemIds;
};

// What the item menu (a right click on an item slot; docs/shop.md) can do with an item.
UENUM(BlueprintType)
enum class EThalassaItemAction : uint8
{
	Sell,           // at a shop (the hero's slots) or anywhere (the stash)
	Drop,           // on the ground where the hero stands
	GiveToCourier,  // the hero hands it to its courier (which comes over)
};

// One line of the item menu: "SELL (275)", "DROP", "GIVE TO COURIER"; a disabled line says why ("SELL (275): AT A SHOP").
struct FThalassaItemMenuEntry
{
	EThalassaItemAction Action = EThalassaItemAction::Sell;
	FString Label;
	bool bEnabled = false;

	bool operator==(const FThalassaItemMenuEntry& Other) const = default;
};

// Where the viewer's hero shops from (Dota): at its base shop, at a side shop (an NPC shopkeeper), away from both
// (base items go to the stash, the courier brings them) or dead (the same, into the stash).
enum class EThalassaShopLocation : uint8
{
	NoHero,
	BaseShop,
	SideShop,
	Away,
	Dead,
};

// One item of the shop window and whether the viewer's hero could buy it now.
struct FThalassaShopItemView
{
	int32 ItemId = 0;
	FString Name;
	int32 Cost = 0;
	int32 Shops = 0;  // ThalassaShops bits
	EThalassaItemResult Result = EThalassaItemResult::NoHero;  // Ok: a right click buys it
	bool bToStash = false;  // bought now, it would wait in the stash

	bool CanBuy() const { return Result == EThalassaItemResult::Ok; }
	bool operator==(const FThalassaShopItemView& Other) const = default;
};

struct FThalassaShopSectionView
{
	FString Title;
	TArray<FThalassaShopItemView> Items;

	bool operator==(const FThalassaShopSectionView& Other) const = default;
};

struct FThalassaShopView
{
	EThalassaShopLocation Location = EThalassaShopLocation::NoHero;
	int32 Gold = 0;
	TArray<FThalassaShopSectionView> Sections;

	bool operator==(const FThalassaShopView& Other) const = default;
};

namespace ThalassaShop
{
	// The sections of the window: one per Category (its items that exist in Defs, in its order; a category without any
	// is left out), then "OTHER" with the items no category names, cheapest first. No categories: one "ITEMS" section,
	// cheapest first. Offers are not filled (Result NoHero): see FillOffers.
	THALASSABRIDGEUE_API TArray<FThalassaShopSectionView> MakeSections(const TArray<FThalassaItemDefInfo>& Defs,
	                                                                   const TArray<FThalassaShopCategory>& Categories);
	// Fills every item's Result / bToStash for Hero from the simulation (ThalassaSimQueries::CanBuyItem).
	THALASSABRIDGEUE_API void FillOffers(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Hero,
	                                     TArray<FThalassaShopSectionView>& Sections);
	// Where Viewer shops from (its hero's ShopsInRange; a base shop wins over a side shop).
	THALASSABRIDGEUE_API EThalassaShopLocation Locate(const FThalassaPlayerStatus& Viewer);
	// The window's location line: "BASE SHOP", "SIDE SHOP", "AWAY FROM A SHOP: ITEMS GO TO THE STASH", "DEAD: ITEMS GO
	// TO THE STASH" ("" without a hero).
	THALASSABRIDGEUE_API FString DescribeLocation(EThalassaShopLocation Location);
	// The tile of Item: icon / initials, its cost in the corner, "S" (top left) for an item only a side shop sells,
	// dimmed while it cannot be bought; clickable (hover highlight) when it can.
	THALASSABRIDGEUE_API FThalassaHudSlotView MakeTile(const FThalassaShopItemView& Item);
	// A shop tile tooltip's last line: "RIGHT CLICK TO BUY" (" - INTO THE STASH" when it would wait there), or why it
	// cannot be bought ("NOT ENOUGH GOLD: 120 MORE", "ONLY AT A SIDE SHOP", "NO ROOM IN THE STASH" ...: bOutWarning).
	THALASSABRIDGEUE_API FString BuyFooter(const FThalassaShopItemView& Item, int32 Gold, bool& bOutWarning);
	// An owned item tooltip's last line: what selling it pays and how (a right click: the item menu). bStash: a stash
	// item (sells anywhere); otherwise only at a shop (bAtShop), else "SELLS FOR 275 AT A SHOP". "" for no value.
	THALASSABRIDGEUE_API FString SellFooter(int32 SellValue, bool bStash, bool bAtShop);
	// The slot number a sale of Kind's slot Index sends (Command::sell_item): 0-8 the hero's slots, 9-14 the stash.
	THALASSABRIDGEUE_API int32 SellSlot(bool bStash, int32 Index);
	// The item menu of Item (a right click; Dota's): a hero slot can be sold (at a shop: bAtShop), dropped and given to
	// the courier (bCourierReady: the player's courier is alive); a stash slot can only be sold. Empty for an empty slot.
	THALASSABRIDGEUE_API TArray<FThalassaItemMenuEntry> MakeItemMenu(const FThalassaItemStatus& Item, bool bStash, bool bAtShop,
	                                                                 bool bCourierReady);
}
