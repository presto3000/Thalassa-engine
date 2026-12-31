#include "Presentation/ThalassaShopView.h"

namespace ThalassaShop
{
	namespace ShopDetail  // named: unity builds join .cpp files
	{
		FThalassaShopItemView ToItemView(const FThalassaItemDefInfo& Def)
		{
			FThalassaShopItemView Item;
			Item.ItemId = Def.ItemId;
			Item.Name = Def.Name;
			Item.Cost = Def.Cost;
			Item.Shops = Def.Shops;
			return Item;
		}

		void SortByCost(TArray<FThalassaShopItemView>& Items)
		{
			Items.StableSort([](const FThalassaShopItemView& A, const FThalassaShopItemView& B)
			{
				return A.Cost != B.Cost ? A.Cost < B.Cost : A.ItemId < B.ItemId;
			});
		}
	}

	TArray<FThalassaShopSectionView> MakeSections(const TArray<FThalassaItemDefInfo>& Defs,
	                                              const TArray<FThalassaShopCategory>& Categories)
	{
		using namespace ShopDetail;
		TArray<FThalassaShopSectionView> Sections;
		TSet<int32> Placed;
		for (const FThalassaShopCategory& Category : Categories)
		{
			FThalassaShopSectionView Section;
			Section.Title = Category.Name.ToUpper();
			for (const int32 Id : Category.ItemIds)
			{
				const FThalassaItemDefInfo* Def = Defs.FindByPredicate([Id](const FThalassaItemDefInfo& D) { return D.ItemId == Id; });
				if (Def && !Placed.Contains(Id))
				{
					Section.Items.Add(ToItemView(*Def));
					Placed.Add(Id);
				}
			}
			if (!Section.Items.IsEmpty())
			{
				Sections.Add(MoveTemp(Section));
			}
		}
		FThalassaShopSectionView Rest;
		Rest.Title = Categories.IsEmpty() ? TEXT("ITEMS") : TEXT("OTHER");
		for (const FThalassaItemDefInfo& Def : Defs)
		{
			if (!Placed.Contains(Def.ItemId))
			{
				Rest.Items.Add(ToItemView(Def));
			}
		}
		if (!Rest.Items.IsEmpty())
		{
			SortByCost(Rest.Items);
			Sections.Add(MoveTemp(Rest));
		}
		return Sections;
	}

	void FillOffers(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Hero,
	                TArray<FThalassaShopSectionView>& Sections)
	{
		for (FThalassaShopSectionView& Section : Sections)
		{
			for (FThalassaShopItemView& Item : Section.Items)
			{
				Item.Result = ThalassaSimQueries::CanBuyItem(Sim, Hero, Item.ItemId, Item.bToStash);
			}
		}
	}

	EThalassaShopLocation Locate(const FThalassaPlayerStatus& Viewer)
	{
		if (!Viewer.Hero.IsValid())
		{
			return EThalassaShopLocation::NoHero;
		}
		if (Viewer.bHeroDead)
		{
			return EThalassaShopLocation::Dead;
		}
		if ((Viewer.ShopsInRange & ThalassaShops::Base) != 0)
		{
			return EThalassaShopLocation::BaseShop;
		}
		return (Viewer.ShopsInRange & ThalassaShops::Npc) != 0 ? EThalassaShopLocation::SideShop : EThalassaShopLocation::Away;
	}

	FString DescribeLocation(EThalassaShopLocation Location)
	{
		switch (Location)
		{
		case EThalassaShopLocation::BaseShop: return TEXT("BASE SHOP");
		case EThalassaShopLocation::SideShop: return TEXT("SIDE SHOP");
		case EThalassaShopLocation::Away: return TEXT("AWAY FROM A SHOP: ITEMS GO TO THE STASH");
		case EThalassaShopLocation::Dead: return TEXT("DEAD: ITEMS GO TO THE STASH");
		case EThalassaShopLocation::NoHero: break;
		}
		return FString();
	}

	FThalassaHudSlotView MakeTile(const FThalassaShopItemView& Item)
	{
		FThalassaHudSlotView View;
		View.Id = Item.ItemId;
		if (View.IsEmpty())
		{
			return View;
		}
		View.Name = Item.Name;
		View.CornerText = FString::FromInt(Item.Cost);
		View.Hotkey = (Item.Shops & ThalassaShops::Base) == 0 ? TEXT("S") : TEXT("");  // a side shop item (Dota's marker)
		View.bClickable = Item.CanBuy();
		View.Shade = Item.CanBuy() ? EThalassaHudSlotShade::None : EThalassaHudSlotShade::Inactive;
		return View;
	}

	FString BuyFooter(const FThalassaShopItemView& Item, int32 Gold, bool& bOutWarning)
	{
		bOutWarning = !Item.CanBuy();
		switch (Item.Result)
		{
		case EThalassaItemResult::Ok:
			return Item.bToStash ? TEXT("RIGHT CLICK TO BUY - INTO THE STASH") : TEXT("RIGHT CLICK TO BUY");
		case EThalassaItemResult::NotEnoughGold:
			return FString::Printf(TEXT("NOT ENOUGH GOLD: %d MORE"), FMath::Max(1, Item.Cost - Gold));
		case EThalassaItemResult::NoShop: return TEXT("ONLY AT A SIDE SHOP");
		case EThalassaItemResult::InventoryFull: return TEXT("NO ROOM IN THE INVENTORY");
		case EThalassaItemResult::StashFull: return TEXT("NO ROOM IN THE STASH");
		case EThalassaItemResult::NoHero: return TEXT("NO HERO TO BUY FOR");
		default: break;
		}
		return TEXT("CANNOT BE BOUGHT");
	}

	FString SellFooter(int32 SellValue, bool bStash, bool bAtShop)
	{
		if (SellValue <= 0)
		{
			return FString();
		}
		if (bStash || bAtShop)
		{
			return FString::Printf(TEXT("SELLS FOR %d: RIGHT CLICK TO SELL"), SellValue);
		}
		return FString::Printf(TEXT("SELLS FOR %d AT A SHOP"), SellValue);
	}

	int32 SellSlot(bool bStash, int32 Index)
	{
		return bStash ? ThalassaHud::kItemSlots + Index : Index;
	}

	TArray<FThalassaItemMenuEntry> MakeItemMenu(const FThalassaItemStatus& Item, bool bStash, bool bAtShop, bool bCourierReady)
	{
		TArray<FThalassaItemMenuEntry> Menu;
		if (Item.ItemId == 0)
		{
			return Menu;
		}
		const auto Add = [&Menu](EThalassaItemAction Action, const FString& Label, bool bEnabled)
		{
			FThalassaItemMenuEntry Entry;
			Entry.Action = Action;
			Entry.Label = Label;
			Entry.bEnabled = bEnabled;
			Menu.Add(Entry);
		};
		const bool bCanSell = bStash || bAtShop;
		Add(EThalassaItemAction::Sell,
		    bCanSell ? FString::Printf(TEXT("SELL (%d)"), Item.SellValue) : FString::Printf(TEXT("SELL (%d): AT A SHOP"), Item.SellValue),
		    bCanSell);
		if (!bStash)
		{
			Add(EThalassaItemAction::Drop, TEXT("DROP"), true);
			Add(EThalassaItemAction::GiveToCourier, bCourierReady ? TEXT("GIVE TO COURIER") : TEXT("GIVE TO COURIER: NO COURIER"),
			    bCourierReady);
		}
		return Menu;
	}
}
