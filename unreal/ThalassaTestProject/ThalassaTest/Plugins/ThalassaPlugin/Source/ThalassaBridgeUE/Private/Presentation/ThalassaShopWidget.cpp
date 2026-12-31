#include "Presentation/ThalassaShopWidget.h"

#include "Blueprint/DragDropOperation.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/WrapBox.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"

#include "Presentation/ThalassaHudButton.h"
#include "Presentation/ThalassaHudSlotWidget.h"
#include "Presentation/ThalassaHudWidget.h"
#include "Presentation/ThalassaWidgetLayout.h"

namespace ThalassaShopLayout
{
	UTextBlock* MakeLabel(UWidgetTree& Tree, const FSlateFontInfo& Font, const FLinearColor& Color, const FString& Text)
	{
		UTextBlock* Label = Tree.ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		Label->SetFont(Font);
		Label->SetColorAndOpacity(FSlateColor(Color));
		Label->SetShadowOffset(FVector2D(1.0, 1.0));
		Label->SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.8f));
		Label->SetText(FText::FromString(Text));
		Label->SetVisibility(ESlateVisibility::HitTestInvisible);
		return Label;
	}
}

void UThalassaShopWidget::Setup(UThalassaHudWidget* InHud, const FThalassaHudStyle& HudStyle, UMaterialInterface* CooldownMaterial)
{
	using namespace ThalassaWidgetLayout;
	using ThalassaShopLayout::MakeLabel;
	Hud = InHud;
	Style = HudStyle;
	Cooldown = CooldownMaterial;
	SetIsFocusable(false);
	if (!WidgetTree || WidgetTree->RootWidget)
	{
		return;  // built already
	}

	USizeBox* Width = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ShopWidth"));
	Width->SetWidthOverride(Style.ShopWidth);
	WidgetTree->RootWidget = Width;
	UBorder* Panel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("ShopPanel"));
	Panel->SetBrush(Style.ShopBackground);
	Panel->SetPadding(Style.ShopPadding);
	Panel->SetVisibility(ESlateVisibility::Visible);  // takes the clicks and the drops for the whole window
	Width->SetContent(Panel);
	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Column->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Panel->SetContent(Column);

	// Title and the close button.
	UHorizontalBox* Header = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	Header->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Stack(Column, Header, HAlign_Fill);
	Row(Header, MakeLabel(*WidgetTree, Style.TitleFont, Style.TextColor, TEXT("SHOP")), VAlign_Center)
		->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	UThalassaHudButton* Close = WidgetTree->ConstructWidget<UThalassaHudButton>(UThalassaHudButton::StaticClass(), TEXT("ShopClose"));
	FButtonStyle CloseStyle;
	CloseStyle.SetNormal(Style.ItemSlot.Frame);
	CloseStyle.SetHovered(Style.ItemSlot.HoverFrame);
	CloseStyle.SetPressed(Style.ItemSlot.HoverFrame);
	CloseStyle.SetNormalPadding(FMargin(8.0f, 2.0f));
	CloseStyle.SetPressedPadding(FMargin(8.0f, 3.0f, 8.0f, 1.0f));
	Close->SetStyle(CloseStyle);
	Close->SetContent(MakeLabel(*WidgetTree, Style.TextFont, Style.TextColor, TEXT("X")));
	Close->OnClicked.AddDynamic(this, &UThalassaShopWidget::HandleCloseClicked);
	Row(Header, Close, VAlign_Center);

	LocationText = MakeLabel(*WidgetTree, Style.SmallFont, Style.ShopAtShopColor, FString());
	Stack(Column, LocationText, HAlign_Left, FMargin(0.0f, 4.0f, 0.0f, 6.0f));

	SectionBox = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ShopSections"));
	SectionBox->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Stack(Column, SectionBox, HAlign_Fill);

	// The sell strip (the whole window takes the drop; the strip says so).
	UBorder* Sell = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("ShopSell"));
	Sell->SetBrush(Style.ShopSellBackground);
	Sell->SetPadding(FMargin(8.0f, 6.0f));
	Sell->SetHorizontalAlignment(HAlign_Center);
	Sell->SetVisibility(ESlateVisibility::HitTestInvisible);
	Sell->SetContent(MakeLabel(*WidgetTree, Style.SmallFont, Style.GoldColor, TEXT("RIGHT CLICK AN ITEM TO SELL IT (OR DRAG IT HERE)")));
	Stack(Column, Sell, HAlign_Fill, FMargin(0.0f, 8.0f, 0.0f, 0.0f));
}

bool UThalassaShopWidget::SameItems(const FThalassaShopView& A, const FThalassaShopView& B)
{
	if (A.Sections.Num() != B.Sections.Num())
	{
		return false;
	}
	for (int32 S = 0; S < A.Sections.Num(); ++S)
	{
		const FThalassaShopSectionView& X = A.Sections[S];
		const FThalassaShopSectionView& Y = B.Sections[S];
		if (X.Title != Y.Title || X.Items.Num() != Y.Items.Num())
		{
			return false;
		}
		for (int32 I = 0; I < X.Items.Num(); ++I)
		{
			if (X.Items[I].ItemId != Y.Items[I].ItemId)
			{
				return false;
			}
		}
	}
	return true;
}

void UThalassaShopWidget::SetView(const FThalassaShopView& View, const TMap<int32, TObjectPtr<UTexture2D>>& Icons)
{
	if (!SectionBox || (bHasView && View == Shown))
	{
		return;
	}
	const bool bRebuild = !bHasView || !SameItems(View, Shown);
	Shown = View;
	bHasView = true;
	if (bRebuild)
	{
		RebuildSections();
	}
	const bool bAtShop = View.Location == EThalassaShopLocation::BaseShop || View.Location == EThalassaShopLocation::SideShop;
	LocationText->SetText(FText::FromString(ThalassaShop::DescribeLocation(View.Location)));
	LocationText->SetColorAndOpacity(FSlateColor(bAtShop ? Style.ShopAtShopColor : Style.ShopAwayColor));
	int32 Tile = 0;
	for (const FThalassaShopSectionView& Section : Shown.Sections)
	{
		for (const FThalassaShopItemView& Item : Section.Items)
		{
			if (Tiles.IsValidIndex(Tile))
			{
				const TObjectPtr<UTexture2D>* Icon = Icons.Find(Item.ItemId);
				Tiles[Tile]->SetView(ThalassaShop::MakeTile(Item), Icon ? Icon->Get() : nullptr);
			}
			++Tile;
		}
	}
}

void UThalassaShopWidget::RebuildSections()
{
	using namespace ThalassaWidgetLayout;
	SectionBox->ClearChildren();
	Tiles.Reset();
	const float Gap = Style.SlotSpacing * 0.5f;
	for (const FThalassaShopSectionView& Section : Shown.Sections)
	{
		Stack(SectionBox, ThalassaShopLayout::MakeLabel(*WidgetTree, Style.SmallFont, Style.LabelColor, Section.Title), HAlign_Left,
		      FMargin(0.0f, 4.0f, 0.0f, 3.0f));
		UWrapBox* Grid = WidgetTree->ConstructWidget<UWrapBox>(UWrapBox::StaticClass());
		Grid->SetInnerSlotPadding(FVector2D(Gap, Gap));
		Grid->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		for (int32 I = 0; I < Section.Items.Num(); ++I)
		{
			UThalassaHudSlotWidget* Tile = WidgetTree->ConstructWidget<UThalassaHudSlotWidget>(UThalassaHudSlotWidget::StaticClass());
			Tile->Setup(Hud.Get(), EThalassaHudSlotKind::Shop, Tiles.Num(), Style.ShopSlot, Style, Cooldown);
			Grid->AddChildToWrapBox(Tile);
			Tiles.Add(Tile);
		}
		Stack(SectionBox, Grid, HAlign_Fill);
	}
}

FText UThalassaShopWidget::GetLocationText() const
{
	return LocationText ? LocationText->GetText() : FText::GetEmpty();
}

UThalassaHudSlotWidget* UThalassaShopWidget::FindTile(int32 ItemId) const
{
	for (const TObjectPtr<UThalassaHudSlotWidget>& Tile : Tiles)
	{
		if (Tile && Tile->GetView().Id == ItemId)
		{
			return Tile.Get();
		}
	}
	return nullptr;
}

FReply UThalassaShopWidget::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Handled();  // a press on the window never selects or orders in the world behind it
}

bool UThalassaShopWidget::NativeOnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
                                       UDragDropOperation* InOperation)
{
	const UThalassaHudSlotWidget* From = InOperation ? Cast<UThalassaHudSlotWidget>(InOperation->Payload) : nullptr;
	UThalassaHudWidget* Owner = Hud.Get();
	if (!From || !Owner)
	{
		return false;
	}
	Owner->HandleSellDropped(*From);
	return true;
}

void UThalassaShopWidget::HandleCloseClicked()
{
	if (UThalassaHudWidget* Owner = Hud.Get())
	{
		Owner->SetShopOpen(false);
	}
}
