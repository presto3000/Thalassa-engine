#include "Presentation/ThalassaSpellbookWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"

#include "Presentation/ThalassaHudButton.h"
#include "Presentation/ThalassaHudSlotWidget.h"
#include "Presentation/ThalassaHudView.h"
#include "Presentation/ThalassaHudWidget.h"
#include "Presentation/ThalassaWidgetLayout.h"

#include "thalassa/sim/components.hpp"

namespace ThalassaSpellbookLayout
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

void UThalassaSpellbookWidget::Setup(UThalassaHudWidget* InHud, const FThalassaHudStyle& HudStyle, UMaterialInterface* CooldownMaterial)
{
	using namespace ThalassaWidgetLayout;
	using ThalassaSpellbookLayout::MakeLabel;
	Hud = InHud;
	Style = HudStyle;
	SetIsFocusable(false);
	if (!WidgetTree || WidgetTree->RootWidget)
	{
		return;  // built already
	}

	UBorder* Panel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("SpellbookPanel"));
	Panel->SetBrush(Style.ShopBackground);
	Panel->SetPadding(Style.ShopPadding);
	Panel->SetVisibility(ESlateVisibility::Visible);  // takes the clicks for the whole panel
	WidgetTree->RootWidget = Panel;
	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Column->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Panel->SetContent(Column);

	// Title and the close button.
	UHorizontalBox* Header = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	Header->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Stack(Column, Header, HAlign_Fill);
	Row(Header, MakeLabel(*WidgetTree, Style.TitleFont, Style.TextColor, TEXT("SPELLBOOK")), VAlign_Center)
		->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	UThalassaHudButton* Close =
		WidgetTree->ConstructWidget<UThalassaHudButton>(UThalassaHudButton::StaticClass(), TEXT("SpellbookClose"));
	FButtonStyle CloseStyle;
	CloseStyle.SetNormal(Style.ItemSlot.Frame);
	CloseStyle.SetHovered(Style.ItemSlot.HoverFrame);
	CloseStyle.SetPressed(Style.ItemSlot.HoverFrame);
	CloseStyle.SetNormalPadding(FMargin(8.0f, 2.0f));
	CloseStyle.SetPressedPadding(FMargin(8.0f, 3.0f, 8.0f, 1.0f));
	Close->SetStyle(CloseStyle);
	Close->SetContent(MakeLabel(*WidgetTree, Style.TextFont, Style.TextColor, TEXT("X")));
	Close->OnClicked.AddDynamic(this, &UThalassaSpellbookWidget::HandleCloseClicked);
	Row(Header, Close, VAlign_Center, FMargin(Style.ColumnSpacing, 0.0f, 0.0f, 0.0f));

	StateText = MakeLabel(*WidgetTree, Style.SmallFont, Style.ShopAtShopColor, FString());
	Stack(Column, StateText, HAlign_Left, FMargin(0.0f, 4.0f, 0.0f, 6.0f));

	// One tile per book entry, in book order (a book is at most kSpellbookSize spells; empty entries stay hidden).
	UHorizontalBox* Tray = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("SpellbookTiles"));
	Tray->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Stack(Column, Tray, HAlign_Center);
	for (std::uint32_t I = 0; I < thalassa::sim::components::kSpellbookSize; ++I)
	{
		UThalassaHudSlotWidget* Tile = WidgetTree->ConstructWidget<UThalassaHudSlotWidget>(UThalassaHudSlotWidget::StaticClass());
		Tile->Setup(InHud, EThalassaHudSlotKind::Spellbook, static_cast<int32>(I), Style.ShopSlot, Style, CooldownMaterial);
		Row(Tray, Tile, VAlign_Top, FMargin(I == 0 ? 0.0f : Style.SlotSpacing, 0.0f, 0.0f, 0.0f));
		Tiles.Add(Tile);
	}

	Stack(Column, MakeLabel(*WidgetTree, Style.SmallFont, Style.LabelColor,
	                        TEXT("HOVER A SPELL AND PRESS Q W E R, OR DRAG IT ONTO A SLOT (ULTIMATES: R ONLY)")),
	      HAlign_Center, FMargin(0.0f, 6.0f, 0.0f, 0.0f));
}

void UThalassaSpellbookWidget::SetStatus(const FThalassaSpellbookStatus& Status, const TArray<FString>& Hotkeys, bool bCommandable,
                                         const TMap<int32, TObjectPtr<UTexture2D>>& Icons)
{
	if (!StateText)
	{
		return;
	}
	const FString State = ThalassaHud::DescribeSpellbookState(Status);
	if (!StateText->GetText().ToString().Equals(State, ESearchCase::CaseSensitive))
	{
		StateText->SetText(FText::FromString(State));
	}
	StateText->SetColorAndOpacity(FSlateColor(Status.bCanChangeNow ? Style.ShopAtShopColor : Style.ShopAwayColor));
	for (int32 I = 0; I < Tiles.Num(); ++I)
	{
		const FThalassaHudSlotView View = Status.Spells.IsValidIndex(I)
			? ThalassaHud::MakeSpellbookTile(Status.Spells[I], Status.bQueued, Hotkeys, bCommandable)
			: FThalassaHudSlotView();
		const TObjectPtr<UTexture2D>* Icon = View.IsEmpty() ? nullptr : Icons.Find(View.Id);
		Tiles[I]->SetView(View, Icon ? Icon->Get() : nullptr);
		Tiles[I]->SetVisibility(View.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	}
}

UThalassaHudSlotWidget* UThalassaSpellbookWidget::GetTile(int32 BookIndex) const
{
	return Tiles.IsValidIndex(BookIndex) ? Tiles[BookIndex].Get() : nullptr;
}

FText UThalassaSpellbookWidget::GetStateText() const
{
	return StateText ? StateText->GetText() : FText::GetEmpty();
}

FReply UThalassaSpellbookWidget::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Handled();  // a press on the panel never selects or orders in the world behind it
}

void UThalassaSpellbookWidget::HandleCloseClicked()
{
	if (UThalassaHudWidget* Owner = Hud.Get())
	{
		Owner->SetSpellbookOpen(false);
	}
}
