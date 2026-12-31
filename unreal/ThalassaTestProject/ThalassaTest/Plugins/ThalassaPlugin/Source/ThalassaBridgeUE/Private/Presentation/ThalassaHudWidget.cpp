#include "Presentation/ThalassaHudWidget.h"

#include "Blueprint/SlateBlueprintLibrary.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Presentation/ThalassaHudButton.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ProgressBar.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"

#include "Core/ThalassaLog.h"
#include "Core/ThalassaSimSource.h"
#include "Presentation/ThalassaHudSlotWidget.h"
#include "Presentation/ThalassaHudTooltipWidget.h"
#include "Presentation/ThalassaHudView.h"
#include "Presentation/ThalassaShopWidget.h"
#include "Presentation/ThalassaSpellbookWidget.h"
#include "Presentation/ThalassaWidgetLayout.h"

bool UThalassaHudWidget::Initialize()
{
	const bool bFirstInitialize = Super::Initialize();
	if (bFirstInitialize)
	{
		SetIsFocusable(false);
		BuildTree();
	}
	return bFirstInitialize;
}

void UThalassaHudWidget::BuildTree()
{
	using namespace ThalassaWidgetLayout;
	if (bBuilt || !WidgetTree)
	{
		return;
	}
	if (WidgetTree->RootWidget)
	{
		UE_LOG(LogThalassa, Warning, TEXT("%s: the HUD builds its own tree; the designer content is replaced"), *GetClass()->GetName());
	}
	bBuilt = true;
	HudRoot = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("HudRoot"));
	HudRoot->SetVisibility(ESlateVisibility::SelfHitTestInvisible);  // empty screen space: clicks reach the world
	WidgetTree->RootWidget = HudRoot;

	// Bottom center: buffs row, then the panel.
	UVerticalBox* Bottom = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Bottom"));
	BottomStack = Bottom;
	Bottom->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	if (UCanvasPanelSlot* BottomSlot = HudRoot->AddChildToCanvas(Bottom))
	{
		BottomSlot->SetAnchors(FAnchors(0.5f, 1.0f));
		BottomSlot->SetAlignment(FVector2D(0.5, 1.0));
		BottomSlot->SetPosition(FVector2D(0.0, -Style.PanelBottomMargin));
		BottomSlot->SetAutoSize(true);
	}
	// A spellbook hero's book panel, on top of the stack (collapsed: takes no room).
	Spellbook = WidgetTree->ConstructWidget<UThalassaSpellbookWidget>(UThalassaSpellbookWidget::StaticClass(), TEXT("Spellbook"));
	Spellbook->Setup(this, Style, CooldownMaterial);
	Stack(Bottom, Spellbook, HAlign_Center, FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	Spellbook->SetVisibility(ESlateVisibility::Collapsed);
	// Above the panel: buffs / debuffs on the left, the BOOK button, the courier strip and the stash on the right.
	UHorizontalBox* AbovePanel = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("AbovePanel"));
	AbovePanel->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Stack(Bottom, AbovePanel, HAlign_Fill, FMargin(Style.PanelPadding.Left, 0.0f, Style.PanelPadding.Right, 4.0f));
	ModifierRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("Modifiers"));
	ModifierRow->SetVisibility(ESlateVisibility::SelfHitTestInvisible);  // tooltips on the chips
	Row(AbovePanel, ModifierRow, VAlign_Bottom)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	UThalassaHudButton* BookButton = MakeTextButton(TEXT("BOOK"), SpellbookHotkey);
	BookButton->OnClicked.AddDynamic(this, &UThalassaHudWidget::HandleSpellbookButtonClicked);
	BookButton->SetVisibility(ESlateVisibility::Collapsed);  // a spellbook hero only
	SpellbookButton = BookButton;
	Row(AbovePanel, BookButton, VAlign_Bottom, FMargin(0.0f, 0.0f, Style.ColumnSpacing, 0.0f));
	Row(AbovePanel, BuildCourierStrip(), VAlign_Bottom);

	Panel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("Panel"));
	Panel->SetBrush(Style.PanelBackground);
	Panel->SetPadding(Style.PanelPadding);
	Panel->SetVisibility(ESlateVisibility::Visible);  // clicks on the panel stop here (NativeOnMouseButtonDown)
	Stack(Bottom, Panel, HAlign_Center);

	UHorizontalBox* Columns = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("Columns"));
	Panel->SetContent(Columns);
	const FMargin Gap(Style.ColumnSpacing * 0.5f, 0.0f);
	Row(Columns, BuildPortraitColumn(), VAlign_Bottom, Gap);
	Row(Columns, BuildStatsColumn(), VAlign_Center, Gap);
	Row(Columns, BuildCenterColumn(), VAlign_Bottom, Gap);
	Row(Columns, BuildItemColumn(), VAlign_Bottom, Gap);

	if (UCanvasPanelSlot* ClockSlot = HudRoot->AddChildToCanvas(BuildClock()))
	{
		ClockSlot->SetAnchors(FAnchors(0.5f, 0.0f));
		ClockSlot->SetAlignment(FVector2D(0.5, 0.0));
		ClockSlot->SetSize(Style.ClockSize);
		ClockSlot->SetPosition(FVector2D(0.0, 0.0));
	}
	if (UCanvasPanelSlot* RespawnSlot = HudRoot->AddChildToCanvas(BuildRespawnBanner()))
	{
		RespawnSlot->SetAnchors(FAnchors(0.5f, 0.0f));
		RespawnSlot->SetAlignment(FVector2D(0.5, 0.0));
		RespawnSlot->SetSize(Style.RespawnSize);
		RespawnSlot->SetPosition(FVector2D(0.0, Style.ClockSize.Y + 6.0));
	}
	// Shop window: top right, under the kill feed's corner (docs/shop.md).
	Shop = WidgetTree->ConstructWidget<UThalassaShopWidget>(UThalassaShopWidget::StaticClass(), TEXT("Shop"));
	Shop->Setup(this, Style, CooldownMaterial);
	if (UCanvasPanelSlot* ShopSlot = HudRoot->AddChildToCanvas(Shop))
	{
		ShopSlot->SetAnchors(FAnchors(1.0f, 0.0f));
		ShopSlot->SetAlignment(FVector2D(1.0, 0.0));
		ShopSlot->SetPosition(FVector2D(-Style.ShopOffset.X, Style.ShopOffset.Y));
		ShopSlot->SetAutoSize(true);
		ShopSlot->SetZOrder(50);
	}
	Shop->SetVisibility(ESlateVisibility::Collapsed);
	if (UCanvasPanelSlot* MenuSlot = HudRoot->AddChildToCanvas(BuildItemMenu()))
	{
		MenuSlot->SetAutoSize(true);
		MenuSlot->SetAlignment(FVector2D(0.0, 1.0));
		MenuSlot->SetZOrder(90);
	}
	// Tooltip: placed next to the hovered slot (PlaceTooltip), drawn over everything else of the HUD.
	Tooltip = WidgetTree->ConstructWidget<UThalassaHudTooltipWidget>(UThalassaHudTooltipWidget::StaticClass(), TEXT("Tooltip"));
	Tooltip->Setup(Style);
	if (UCanvasPanelSlot* TooltipCanvasSlot = HudRoot->AddChildToCanvas(Tooltip))
	{
		TooltipCanvasSlot->SetAutoSize(true);
		TooltipCanvasSlot->SetAlignment(FVector2D(0.5, 1.0));
		TooltipCanvasSlot->SetZOrder(100);
	}
	Tooltip->SetVisibility(ESlateVisibility::Collapsed);

	Panel->SetVisibility(ESlateVisibility::Collapsed);  // until a unit is shown
	ModifierRow->SetVisibility(ESlateVisibility::Collapsed);
}

UTextBlock* UThalassaHudWidget::MakeText(const FSlateFontInfo& Font, const FLinearColor& Color)
{
	UTextBlock* Text = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
	Text->SetFont(Font);
	Text->SetColorAndOpacity(FSlateColor(Color));
	Text->SetShadowOffset(FVector2D(1.0, 1.0));
	Text->SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.8f));
	Text->SetVisibility(ESlateVisibility::HitTestInvisible);
	return Text;
}

UThalassaHudSlotWidget* UThalassaHudWidget::MakeSlot(EThalassaHudSlotKind Kind, int32 Index, const FThalassaHudSlotStyle& SlotStyle)
{
	UThalassaHudSlotWidget* Made = WidgetTree->ConstructWidget<UThalassaHudSlotWidget>(UThalassaHudSlotWidget::StaticClass());
	Made->Setup(this, Kind, Index, SlotStyle, Style, CooldownMaterial);
	return Made;
}

UWidget* UThalassaHudWidget::BuildPortraitColumn()
{
	using namespace ThalassaWidgetLayout;
	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PortraitColumn"));
	NameText = MakeText(Style.TitleFont, Style.TextColor);
	Stack(Column, NameText, HAlign_Center, FMargin(0.0f, 0.0f, 0.0f, 4.0f));

	USizeBox* PortraitBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PortraitBox"));
	PortraitBox->SetWidthOverride(Style.PortraitSize.X);
	PortraitBox->SetHeightOverride(Style.PortraitSize.Y);
	Stack(Column, PortraitBox, HAlign_Center);
	UOverlay* Layers = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("PortraitLayers"));
	PortraitBox->AddChild(Layers);
	UImage* Frame = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("PortraitFrame"));
	Frame->SetBrush(Style.PortraitFrame);
	Frame->SetVisibility(ESlateVisibility::HitTestInvisible);
	Overlay(Layers, Frame, HAlign_Fill, VAlign_Fill);
	PortraitImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Portrait"));
	PortraitImage->SetVisibility(ESlateVisibility::Collapsed);
	Overlay(Layers, PortraitImage, HAlign_Fill, VAlign_Fill, Style.PortraitPadding);
	PortraitInitials = MakeText(Style.AbilitySlot.CooldownFont, Style.TextColor);
	Overlay(Layers, PortraitInitials, HAlign_Center, VAlign_Center);

	USizeBox* BadgeBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LevelBadge"));
	BadgeBox->SetWidthOverride(Style.LevelBadgeSize.X);
	BadgeBox->SetHeightOverride(Style.LevelBadgeSize.Y);
	BadgeBox->SetVisibility(ESlateVisibility::HitTestInvisible);
	UOverlay* BadgeLayers = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass());
	BadgeBox->AddChild(BadgeLayers);
	UImage* Badge = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
	Badge->SetBrush(Style.LevelBadge);
	Overlay(BadgeLayers, Badge, HAlign_Fill, VAlign_Fill);
	LevelText = MakeText(Style.TextFont, Style.TextColor);
	Overlay(BadgeLayers, LevelText, HAlign_Center, VAlign_Center);
	Overlay(Layers, BadgeBox, HAlign_Center, VAlign_Bottom, FMargin(0.0f, 0.0f, 0.0f, -Style.LevelBadgeSize.Y * 0.35f));
	LevelBadge = BadgeBox;

	USizeBox* XpBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("XpBox"));
	XpBox->SetWidthOverride(Style.PortraitSize.X);
	XpBox->SetHeightOverride(Style.XpBarHeight);
	XpBar = WidgetTree->ConstructWidget<UProgressBar>(UProgressBar::StaticClass(), TEXT("XpBar"));
	XpBar->SetWidgetStyle(Style.XpBar);
	XpBar->SetFillColorAndOpacity(Style.XpColor);
	XpBar->SetVisibility(ESlateVisibility::HitTestInvisible);
	XpBox->AddChild(XpBar);
	Stack(Column, XpBox, HAlign_Center, FMargin(0.0f, Style.LevelBadgeSize.Y * 0.45f, 0.0f, 0.0f));
	return Column;
}

UWidget* UThalassaHudWidget::BuildStatsColumn()
{
	using namespace ThalassaWidgetLayout;
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("Stats"));
	Box->SetWidthOverride(130.0f);
	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Box->AddChild(Column);
	const auto AddStat = [&](const TCHAR* Label) -> UTextBlock*
	{
		UHorizontalBox* Line = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
		UTextBlock* Name = MakeText(Style.SmallFont, Style.LabelColor);
		Name->SetText(FText::FromString(Label));
		Row(Line, Name, VAlign_Center)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		UTextBlock* Value = MakeText(Style.TextFont, Style.TextColor);
		Row(Line, Value, VAlign_Center);
		Stack(Column, Line, HAlign_Fill, FMargin(0.0f, 2.0f));
		return Value;
	};
	DamageText = AddStat(TEXT("DAMAGE"));
	ArmorText = AddStat(TEXT("ARMOR"));
	MagicResistText = AddStat(TEXT("MAGIC RES."));
	SpeedText = AddStat(TEXT("MOVE SPEED"));
	return Box;
}

UWidget* UThalassaHudWidget::MakeBar(const FProgressBarStyle& BarStyle, float Height, TObjectPtr<UProgressBar>& OutBar,
                                     TObjectPtr<UTextBlock>& OutText, TObjectPtr<UTextBlock>& OutRegen)
{
	using namespace ThalassaWidgetLayout;
	const float Width = static_cast<float>(ThalassaHud::kAbilitySlots * Style.AbilitySlot.Size.X +
	                                       (ThalassaHud::kAbilitySlots - 1) * Style.SlotSpacing);
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	Box->SetWidthOverride(Width);
	Box->SetHeightOverride(Height);
	Box->SetVisibility(ESlateVisibility::HitTestInvisible);
	UOverlay* Layers = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass());
	Box->AddChild(Layers);
	OutBar = WidgetTree->ConstructWidget<UProgressBar>(UProgressBar::StaticClass());
	OutBar->SetWidgetStyle(BarStyle);
	Overlay(Layers, OutBar, HAlign_Fill, VAlign_Fill);
	OutText = MakeText(Style.TextFont, Style.TextColor);
	Overlay(Layers, OutText, HAlign_Center, VAlign_Center);
	OutRegen = MakeText(Style.SmallFont, Style.RegenColor);
	Overlay(Layers, OutRegen, HAlign_Right, VAlign_Center, FMargin(0.0f, 0.0f, 8.0f, 0.0f));
	return Box;
}

UWidget* UThalassaHudWidget::BuildCenterColumn()
{
	using namespace ThalassaWidgetLayout;
	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Center"));
	UHorizontalBox* Abilities = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("Abilities"));
	Abilities->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	for (int32 I = 0; I < ThalassaHud::kAbilitySlots; ++I)
	{
		UThalassaHudSlotWidget* AbilitySlot = MakeSlot(EThalassaHudSlotKind::Ability, I, Style.AbilitySlot);
		AbilitySlots.Add(AbilitySlot);
		Row(Abilities, AbilitySlot, VAlign_Bottom, FMargin(I == 0 ? 0.0f : Style.SlotSpacing, 0.0f, 0.0f, 0.0f));
	}
	AbilityRow = Abilities;
	Stack(Column, Abilities, HAlign_Center, FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	Stack(Column, MakeBar(Style.HealthBar, Style.HealthBarHeight, HealthBar, HealthText, HealthRegenText), HAlign_Center,
	      FMargin(0.0f, 0.0f, 0.0f, 3.0f));
	HealthBar->SetFillColorAndOpacity(Style.HealthColor);
	ManaBarBox = MakeBar(Style.ManaBar, Style.ManaBarHeight, ManaBar, ManaText, ManaRegenText);
	ManaBar->SetFillColorAndOpacity(Style.ManaColor);
	Stack(Column, ManaBarBox, HAlign_Center);
	return Column;
}

UWidget* UThalassaHudWidget::BuildItemColumn()
{
	using namespace ThalassaWidgetLayout;
	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Items"));
	Column->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	ItemColumn = Column;

	// Gold.
	UOverlay* Gold = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("Gold"));
	Gold->SetVisibility(ESlateVisibility::HitTestInvisible);
	UImage* GoldBack = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
	GoldBack->SetBrush(Style.GoldBackground);
	Overlay(Gold, GoldBack, HAlign_Fill, VAlign_Fill);
	UHorizontalBox* GoldLine = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	UImage* Coin = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
	Coin->SetBrush(ThalassaHudBrushes::Sized(Style.GoldIcon, Style.GoldIconSize));
	Row(GoldLine, Coin, VAlign_Center, FMargin(0.0f, 0.0f, 6.0f, 0.0f));
	GoldText = MakeText(Style.TextFont, Style.GoldColor);
	Row(GoldLine, GoldText, VAlign_Center);
	Overlay(Gold, GoldLine, HAlign_Right, VAlign_Center, FMargin(10.0f, 0.0f));
	// The background's texture size must not set the row's height: the coin does.
	USizeBox* GoldBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("GoldBox"));
	GoldBox->SetHeightOverride(Style.GoldIconSize.Y + 10.0f);
	GoldBox->SetVisibility(ESlateVisibility::HitTestInvisible);
	GoldBox->AddChild(Gold);
	// The gold is Dota's shop button: a click opens / closes the shop window.
	UThalassaHudButton* GoldButton = WidgetTree->ConstructWidget<UThalassaHudButton>(UThalassaHudButton::StaticClass(), TEXT("GoldButton"));
	FButtonStyle GoldButtonStyle;
	GoldButtonStyle.SetNormal(ThalassaHudBrushes::Solid(FLinearColor::Transparent));
	GoldButtonStyle.SetHovered(Style.ItemSlot.HoverFrame);
	GoldButtonStyle.SetPressed(Style.ItemSlot.HoverFrame);
	GoldButtonStyle.SetNormalPadding(FMargin(0.0f));
	GoldButtonStyle.SetPressedPadding(FMargin(0.0f));
	GoldButton->SetStyle(GoldButtonStyle);
	GoldButton->SetContent(GoldBox);
	GoldButton->SetToolTipText(FText::FromString(TEXT("Shop")));
	GoldButton->OnClicked.AddDynamic(this, &UThalassaHudWidget::HandleGoldClicked);
	Stack(Column, GoldButton, HAlign_Fill, FMargin(0.0f, 0.0f, 0.0f, 6.0f));

	// Inventory 3 x 2, then the backpack.
	const auto AddRow = [&](int32 First, int32 Count, const FThalassaHudSlotStyle& SlotStyle, const FMargin& RowPadding) -> UWidget*
	{
		UHorizontalBox* Line = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
		Line->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		for (int32 I = First; I < First + Count; ++I)
		{
			UThalassaHudSlotWidget* ItemSlot = MakeSlot(EThalassaHudSlotKind::Item, I, SlotStyle);
			ItemSlots.Add(ItemSlot);
			Row(Line, ItemSlot, VAlign_Top, FMargin(I == First ? 0.0f : Style.SlotSpacing, 0.0f, 0.0f, 0.0f));
		}
		Stack(Column, Line, HAlign_Center, RowPadding);
		return Line;
	};
	AddRow(0, 3, Style.ItemSlot, FMargin(0.0f, 0.0f, 0.0f, Style.SlotSpacing));
	AddRow(3, 3, Style.ItemSlot, FMargin(0.0f, 0.0f, 0.0f, Style.SlotSpacing * 1.5f));
	BackpackRow = AddRow(ThalassaHud::kInventorySlots, ThalassaHud::kItemSlots - ThalassaHud::kInventorySlots, Style.BackpackSlot,
	                     FMargin(0.0f));
	return Column;
}

UWidget* UThalassaHudWidget::BuildClock()
{
	using namespace ThalassaWidgetLayout;
	UOverlay* Clock = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("Clock"));
	Clock->SetVisibility(ESlateVisibility::HitTestInvisible);
	UImage* Back = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
	Back->SetBrush(Style.ClockBackground);
	Overlay(Clock, Back, HAlign_Fill, VAlign_Fill);
	UVerticalBox* Lines = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	ClockText = MakeText(Style.ClockFont, Style.TextColor);
	Stack(Lines, ClockText, HAlign_Center);
	DayNightText = MakeText(Style.SmallFont, Style.DayColor);
	Stack(Lines, DayNightText, HAlign_Center);
	Overlay(Clock, Lines, HAlign_Center, VAlign_Center);
	return Clock;
}

UThalassaHudButton* UThalassaHudWidget::MakeTextButton(const FString& Label, const FString& Hotkey, TObjectPtr<UTextBlock>* OutLabel,
                                                       TObjectPtr<UTextBlock>* OutSecondLine)
{
	using namespace ThalassaWidgetLayout;
	UThalassaHudButton* Button = WidgetTree->ConstructWidget<UThalassaHudButton>(UThalassaHudButton::StaticClass());
	FButtonStyle ButtonStyle;
	ButtonStyle.SetNormal(Style.ItemSlot.Frame);
	ButtonStyle.SetHovered(Style.ItemSlot.HoverFrame);
	ButtonStyle.SetPressed(Style.ItemSlot.HoverFrame);
	ButtonStyle.SetNormalPadding(FMargin(8.0f, 3.0f));
	ButtonStyle.SetPressedPadding(FMargin(8.0f, 4.0f, 8.0f, 2.0f));
	Button->SetStyle(ButtonStyle);
	UVerticalBox* Lines = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Lines->SetVisibility(ESlateVisibility::HitTestInvisible);
	UTextBlock* Text = MakeText(Style.TextFont, Style.TextColor);
	Text->SetText(FText::FromString(Label));
	Stack(Lines, Text, HAlign_Center);
	UTextBlock* Key = MakeText(Style.SmallFont, Style.LabelColor);
	Key->SetText(FText::FromString(Hotkey));
	Stack(Lines, Key, HAlign_Center);
	Button->SetContent(Lines);
	if (OutLabel)
	{
		*OutLabel = Text;
	}
	if (OutSecondLine)
	{
		*OutSecondLine = Key;
	}
	return Button;
}

UWidget* UThalassaHudWidget::BuildCourierStrip()
{
	using namespace ThalassaWidgetLayout;
	UHorizontalBox* Strip = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("CourierStrip"));
	Strip->SetVisibility(ESlateVisibility::Collapsed);  // until the viewer has a courier
	CourierStrip = Strip;

	// The stash: what was bought away from a shop, waiting at the base (shown only while it holds something).
	UHorizontalBox* Stash = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("Stash"));
	Stash->SetVisibility(ESlateVisibility::Collapsed);
	StashRow = Stash;
	UTextBlock* StashLabel = MakeText(Style.SmallFont, Style.LabelColor);
	StashLabel->SetText(FText::FromString(TEXT("STASH")));
	Row(Stash, StashLabel, VAlign_Center, FMargin(0.0f, 0.0f, 6.0f, 0.0f));
	for (int32 I = 0; I < ThalassaHud::kStashSlots; ++I)
	{
		UThalassaHudSlotWidget* StashSlot = MakeSlot(EThalassaHudSlotKind::Stash, I, Style.BackpackSlot);
		StashSlots.Add(StashSlot);
		Row(Stash, StashSlot, VAlign_Center, FMargin(I == 0 ? 0.0f : Style.SlotSpacing * 0.5f, 0.0f, 0.0f, 0.0f));
	}
	Row(Strip, Stash, VAlign_Bottom, FMargin(0.0f, 0.0f, Style.ColumnSpacing, 0.0f));

	UThalassaHudButton* Select = MakeTextButton(TEXT("COURIER"), CourierSelectHotkey, &CourierStateText);
	Select->OnClicked.AddDynamic(this, &UThalassaHudWidget::HandleCourierSelectClicked);
	Row(Strip, Select, VAlign_Bottom);
	UThalassaHudButton* Deliver = MakeTextButton(TEXT("DELIVER"), CourierDeliverHotkey);
	Deliver->OnClicked.AddDynamic(this, &UThalassaHudWidget::HandleCourierDeliverClicked);
	Row(Strip, Deliver, VAlign_Bottom, FMargin(Style.SlotSpacing, 0.0f, 0.0f, 0.0f));
	UThalassaHudButton* Home = MakeTextButton(TEXT("HOME"), TEXT("Shift+") + CourierDeliverHotkey);
	Home->OnClicked.AddDynamic(this, &UThalassaHudWidget::HandleCourierReturnClicked);
	Row(Strip, Home, VAlign_Bottom, FMargin(Style.SlotSpacing, 0.0f, 0.0f, 0.0f));
	return Strip;
}

void UThalassaHudWidget::RefreshCourier(const FThalassaPlayerStatus& Viewer)
{
	using ThalassaWidgetLayout::ShownIf;
	const bool bCourier = Viewer.Courier.IsValid();
	CourierStrip->SetVisibility(ShownIf(bCourier, ESlateVisibility::SelfHitTestInvisible));
	if (!bCourier)
	{
		return;
	}
	SetTextIfChanged(CourierStateText, ThalassaHud::FormatCourierState(Viewer.CourierState, Viewer.bCourierDead,
	                                                                  Viewer.CourierRespawnSeconds));
	StashRow->SetVisibility(ShownIf(ThalassaHud::CountItems(Viewer.Stash) > 0, ESlateVisibility::SelfHitTestInvisible));
	for (int32 I = 0; I < StashSlots.Num(); ++I)
	{
		// A stash slot is shown like a backpack slot: inactive, not clickable; dragged onto the shop it sells.
		const FThalassaItemStatus Status = Viewer.Stash.IsValidIndex(I) ? Viewer.Stash[I] : FThalassaItemStatus();
		StashSlots[I]->SetView(ThalassaHud::MakeItemSlot(Status, ThalassaHud::kItemSlots + I, bCanTrade),
		                       FindIcon(ItemIcons, Status.ItemId));
	}
}

UWidget* UThalassaHudWidget::BuildRespawnBanner()
{
	using namespace ThalassaWidgetLayout;
	UOverlay* Banner = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("Respawn"));
	UImage* Back = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
	Back->SetBrush(Style.RespawnBackground);
	Back->SetVisibility(ESlateVisibility::HitTestInvisible);
	Overlay(Banner, Back, HAlign_Fill, VAlign_Fill);
	RespawnText = MakeText(Style.RespawnFont, Style.RespawnColor);
	UVerticalBox* Lines = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Lines->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	RespawnText->SetVisibility(ESlateVisibility::HitTestInvisible);
	Stack(Lines, RespawnText, HAlign_Center);
	BuybackButton = MakeTextButton(FString(), FString(), &BuybackText, &BuybackHint);
	BuybackButton->OnClicked.AddDynamic(this, &UThalassaHudWidget::HandleBuybackClicked);
	Stack(Lines, BuybackButton, HAlign_Center, FMargin(0.0f, 4.0f, 0.0f, 0.0f));
	Overlay(Banner, Lines, HAlign_Center, VAlign_Center);
	Banner->SetVisibility(ESlateVisibility::Collapsed);  // shown while the viewer's hero is dead
	RespawnBanner = Banner;
	return Banner;
}

void UThalassaHudWidget::RefreshRespawn(const FThalassaPlayerStatus& Viewer)
{
	RespawnBanner->SetVisibility(ThalassaWidgetLayout::ShownIf(Viewer.bHeroDead, ESlateVisibility::SelfHitTestInvisible));
	if (Viewer.bHeroDead)
	{
		SetTextIfChanged(RespawnText, ThalassaHud::FormatRespawn(Viewer.RespawnSeconds));
		SetTextIfChanged(BuybackText, ThalassaHud::FormatBuyback(Viewer));
		SetTextIfChanged(BuybackHint, ThalassaHud::FormatBuybackHint(Viewer));
		if (BuybackButton->GetIsEnabled() != Viewer.bCanBuyBack)
		{
			BuybackButton->SetIsEnabled(Viewer.bCanBuyBack);
		}
	}
}

void UThalassaHudWidget::ShowGoldPopup(FVector WorldLocation, int32 Amount)
{
	ShowPopup(WorldLocation, ThalassaHud::FormatGoldPopup(Amount), Style.GoldColor, /*bCoin=*/true);
}

void UThalassaHudWidget::ShowMissPopup(FVector WorldLocation)
{
	ShowPopup(WorldLocation, Style.MissText.ToString(), Style.MissColor, /*bCoin=*/false);
}

void UThalassaHudWidget::ShowPopup(const FVector& WorldLocation, const FString& Text, const FLinearColor& Color, bool bCoin)
{
	using namespace ThalassaWidgetLayout;
	if (!bBuilt)
	{
		return;
	}
	int32 Index = PopupAges.IndexOfByPredicate([](float Age) { return Age < 0.0f; });
	if (Index == INDEX_NONE)
	{
		UHorizontalBox* Box = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
		Box->SetVisibility(ESlateVisibility::Collapsed);
		UImage* Coin = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
		Coin->SetBrush(ThalassaHudBrushes::Sized(Style.GoldIcon, Style.GoldPopupIconSize));
		Coin->SetVisibility(ESlateVisibility::HitTestInvisible);
		Row(Box, Coin, VAlign_Center, FMargin(0.0f, 0.0f, 3.0f, 0.0f));
		UTextBlock* Label = MakeText(Style.GoldPopupFont, Style.GoldColor);
		Row(Box, Label, VAlign_Center);
		if (UCanvasPanelSlot* PopupSlot = HudRoot->AddChildToCanvas(Box))
		{
			PopupSlot->SetAutoSize(true);
			PopupSlot->SetAlignment(FVector2D(0.5, 1.0));
		}
		Index = PopupBoxes.Add(Box);
		PopupCoins.Add(Coin);
		PopupTexts.Add(Label);
		PopupLocations.AddDefaulted();
		PopupAges.Add(-1.0f);
	}
	SetTextIfChanged(PopupTexts[Index], Text);
	PopupTexts[Index]->SetColorAndOpacity(FSlateColor(Color));
	PopupCoins[Index]->SetVisibility(bCoin ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	PopupLocations[Index] = WorldLocation + FVector(0.0, 0.0, static_cast<double>(Style.GoldPopupHeightCm));
	PopupAges[Index] = 0.0f;
	TickPopups(0.0f);  // placed before it is first drawn
}

void UThalassaHudWidget::TickPopups(float DeltaSeconds)
{
	APlayerController* Player = GetOwningPlayer();
	for (int32 I = 0; I < PopupAges.Num(); ++I)
	{
		if (PopupAges[I] < 0.0f)
		{
			continue;
		}
		PopupAges[I] += DeltaSeconds;
		float Rise = 0.0f;
		float Opacity = 0.0f;
		ThalassaHud::PopupMotion(PopupAges[I], Style.GoldPopupSeconds, Rise, Opacity);
		if (Opacity <= 0.0f)
		{
			PopupAges[I] = -1.0f;  // over: free for the next one
		}
		FVector2D Screen;
		const bool bOnScreen = Opacity > 0.0f && Player &&
			UWidgetLayoutLibrary::ProjectWorldLocationToWidgetPosition(Player, PopupLocations[I], Screen, false);
		UHorizontalBox* Box = PopupBoxes[I];
		Box->SetVisibility(ThalassaWidgetLayout::ShownIf(bOnScreen, ESlateVisibility::HitTestInvisible));
		if (bOnScreen)
		{
			Box->SetRenderOpacity(Opacity);
			if (UCanvasPanelSlot* PopupSlot = Cast<UCanvasPanelSlot>(Box->Slot))
			{
				PopupSlot->SetPosition(Screen - FVector2D(0.0, static_cast<double>(Rise * Style.GoldPopupRise)));
			}
		}
	}
}

void UThalassaHudWidget::SetShownUnit(FThalassaEntityHandle Unit, bool bCommandable)
{
	ShownUnit = Unit;
	bShownCommandable = bCommandable;
}

void UThalassaHudWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	Refresh(ThalassaSimSource::FindActive(GetWorld()));
	TickPopups(InDeltaTime);
}

void UThalassaHudWidget::SetTextIfChanged(UTextBlock* Block, const FString& Text)
{
	if (Block && !Block->GetText().ToString().Equals(Text, ESearchCase::CaseSensitive))
	{
		Block->SetText(FText::FromString(Text));
	}
}

UTexture2D* UThalassaHudWidget::FindIcon(const TMap<int32, TObjectPtr<UTexture2D>>& Icons, int32 Id) const
{
	const TObjectPtr<UTexture2D>* Found = Id != 0 ? Icons.Find(Id) : nullptr;
	return Found ? Found->Get() : nullptr;
}

void UThalassaHudWidget::Refresh(const IThalassaSimSource* Source)
{
	if (!bBuilt)
	{
		return;
	}
	const thalassa::sim::SimWorld* Sim = Source ? Source->GetPresentedSim() : nullptr;
	SetTextIfChanged(ClockText, ThalassaHud::FormatClock(ThalassaSimQueries::GetMatchTimeSeconds(Sim)));
	const bool bNight = ThalassaSimQueries::IsNight(Sim);
	SetTextIfChanged(DayNightText, Sim ? (bNight ? TEXT("NIGHT") : TEXT("DAY")) : TEXT(""));
	DayNightText->SetColorAndOpacity(FSlateColor(bNight ? Style.NightColor : Style.DayColor));
	const int32 ViewerPlayerId = Source ? Source->GetViewerPlayerId() : -1;
	ViewerStatus = Sim && ViewerPlayerId >= 0 ? ThalassaSimQueries::GetPlayerStatus(Sim, ViewerPlayerId) : FThalassaPlayerStatus();
	const FThalassaPlayerStatus& Viewer = ViewerStatus;
	RefreshRespawn(Viewer);
	RefreshCourier(Viewer);
	RefreshShop(Sim, Viewer);

	ShownInfo = FThalassaEntityInfo();
	if (Sim && ShownUnit.IsValid() && ThalassaSimQueries::IsVisibleToTeam(Sim, ShownUnit, Source->GetVisionTeam()))
	{
		ShownInfo = ThalassaSimQueries::GetEntityInfo(Sim, ShownUnit);
	}
	const bool bShow = ShownInfo.bValid && !ShownInfo.bIsProjectile && !ShownInfo.bIsGroundItem && !ShownInfo.bIsRune;
	Panel->SetVisibility(ThalassaWidgetLayout::ShownIf(bShow, ESlateVisibility::Visible));
	if (bShow)
	{
		RefreshPanel(Sim, ViewerPlayerId);
		RefreshModifiers();
	}
	else
	{
		ModifierRow->SetVisibility(ESlateVisibility::Collapsed);
	}
	RefreshSpellbook();
	RefreshItemMenu();
	RefreshTooltip(Sim);
}

UWidget* UThalassaHudWidget::BuildItemMenu()
{
	using namespace ThalassaWidgetLayout;
	ItemMenu = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("ItemMenu"));
	ItemMenu->SetBrush(Style.TooltipBackground);
	ItemMenu->SetPadding(FMargin(6.0f));
	ItemMenu->SetVisibility(ESlateVisibility::Collapsed);
	UVerticalBox* Lines = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	ItemMenu->SetContent(Lines);
	FButtonStyle LineStyle;
	LineStyle.SetNormal(ThalassaHudBrushes::Solid(FLinearColor::Transparent));
	LineStyle.SetHovered(Style.ItemSlot.HoverFrame);
	LineStyle.SetPressed(Style.ItemSlot.HoverFrame);
	LineStyle.SetDisabled(ThalassaHudBrushes::Solid(FLinearColor::Transparent));
	LineStyle.SetNormalPadding(FMargin(10.0f, 4.0f));
	LineStyle.SetPressedPadding(FMargin(10.0f, 5.0f, 10.0f, 3.0f));
	for (int32 I = 0; I < 3; ++I)  // the most lines a menu has (MakeItemMenu)
	{
		UThalassaHudButton* Line = WidgetTree->ConstructWidget<UThalassaHudButton>(UThalassaHudButton::StaticClass());
		Line->SetStyle(LineStyle);
		UTextBlock* Label = MakeText(Style.TextFont, Style.TextColor);
		Line->SetContent(Label);
		switch (I)
		{
		case 0: Line->OnClicked.AddDynamic(this, &UThalassaHudWidget::HandleItemMenu0); break;
		case 1: Line->OnClicked.AddDynamic(this, &UThalassaHudWidget::HandleItemMenu1); break;
		default: Line->OnClicked.AddDynamic(this, &UThalassaHudWidget::HandleItemMenu2); break;
		}
		Stack(Lines, Line, HAlign_Fill);
		ItemMenuButtons.Add(Line);
		ItemMenuLabels.Add(Label);
	}
	return ItemMenu;
}

TArray<FThalassaItemMenuEntry> UThalassaHudWidget::MakeItemMenuFor(const UThalassaHudSlotWidget& SlotWidget) const
{
	const int32 Index = SlotWidget.GetSlotIndex();
	const bool bCourierReady = ViewerStatus.Courier.IsValid() && !ViewerStatus.bCourierDead;
	if (SlotWidget.GetKind() == EThalassaHudSlotKind::Item && bShownCommandable && !ShownInfo.bItemsCarriedOnly &&
	    ShownInfo.Items.IsValidIndex(Index))
	{
		return ThalassaShop::MakeItemMenu(ShownInfo.Items[Index], /*bStash=*/false, ViewerStatus.ShopsInRange != 0, bCourierReady);
	}
	if (SlotWidget.GetKind() == EThalassaHudSlotKind::Stash && ViewerStatus.Stash.IsValidIndex(Index))
	{
		return ThalassaShop::MakeItemMenu(ViewerStatus.Stash[Index], /*bStash=*/true, false, bCourierReady);
	}
	return {};
}

void UThalassaHudWidget::OpenItemMenu(const UThalassaHudSlotWidget& SlotWidget)
{
	if (!ItemMenu || !bCanTrade)
	{
		return;
	}
	ItemMenuSlot = &SlotWidget;
	RefreshItemMenu();
	if (IsItemMenuOpen())
	{
		ShowSlotTooltip(nullptr);  // the menu takes the tooltip's place
	}
}

void UThalassaHudWidget::RefreshItemMenu()
{
	const UThalassaHudSlotWidget* SlotWidget = ItemMenuSlot.Get();
	ItemMenuEntries = SlotWidget && bCanTrade ? MakeItemMenuFor(*SlotWidget) : TArray<FThalassaItemMenuEntry>();
	if (ItemMenuEntries.IsEmpty())
	{
		ItemMenuSlot.Reset();
		ItemMenu->SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	for (int32 I = 0; I < ItemMenuButtons.Num(); ++I)
	{
		const bool bUsed = ItemMenuEntries.IsValidIndex(I);
		ItemMenuButtons[I]->SetVisibility(ThalassaWidgetLayout::ShownIf(bUsed, ESlateVisibility::Visible));
		if (bUsed)
		{
			ItemMenuButtons[I]->SetIsEnabled(ItemMenuEntries[I].bEnabled);
			SetTextIfChanged(ItemMenuLabels[I], ItemMenuEntries[I].Label);
			ItemMenuLabels[I]->SetColorAndOpacity(FSlateColor(ItemMenuEntries[I].bEnabled ? Style.TextColor : Style.LabelColor));
		}
	}
	ItemMenu->SetVisibility(ESlateVisibility::Visible);
	// Above the slot, its left edge at the slot's, in the HUD canvas' space: placed every frame like the tooltip (the
	// slot's geometry is the last layout's, stale on the frame the menu opens).
	if (UCanvasPanelSlot* MenuSlot = Cast<UCanvasPanelSlot>(ItemMenu->Slot))
	{
		const FGeometry& SlotGeometry = SlotWidget->GetCachedGeometry();
		MenuSlot->SetPosition(HudRoot->GetCachedGeometry().AbsoluteToLocal(SlotGeometry.LocalToAbsolute(FVector2D::ZeroVector)) -
		                      FVector2D(0.0, 4.0));
	}
}

void UThalassaHudWidget::CloseItemMenu()
{
	ItemMenuSlot.Reset();
	ItemMenuEntries.Reset();
	if (ItemMenu)
	{
		ItemMenu->SetVisibility(ESlateVisibility::Collapsed);
	}
}

bool UThalassaHudWidget::IsItemMenuOpen() const
{
	return ItemMenu && ItemMenu->GetVisibility() != ESlateVisibility::Collapsed;
}

void UThalassaHudWidget::ChooseItemMenuEntry(int32 Index)
{
	const UThalassaHudSlotWidget* SlotWidget = ItemMenuSlot.Get();
	if (!SlotWidget || !ItemMenuEntries.IsValidIndex(Index) || !ItemMenuEntries[Index].bEnabled)
	{
		CloseItemMenu();
		return;
	}
	const EThalassaItemAction Action = ItemMenuEntries[Index].Action;
	const bool bStash = SlotWidget->GetKind() == EThalassaHudSlotKind::Stash;
	const int32 ItemSlot = Action == EThalassaItemAction::Sell ? ThalassaShop::SellSlot(bStash, SlotWidget->GetSlotIndex())
	                                                           : SlotWidget->GetSlotIndex();
	CloseItemMenu();
	OnItemAction.Broadcast(Action, ItemSlot);
}

void UThalassaHudWidget::SetShopOpen(bool bOpen)
{
	bShopOpen = bOpen;
	if (Shop && !bOpen)
	{
		Shop->SetVisibility(ESlateVisibility::Collapsed);  // at once; Refresh shows it again when open
	}
}

bool UThalassaHudWidget::IsShopShown() const
{
	return Shop && Shop->GetVisibility() != ESlateVisibility::Collapsed;
}

void UThalassaHudWidget::RefreshShop(const thalassa::sim::SimWorld* Sim, const FThalassaPlayerStatus& Viewer)
{
	const bool bShow = bShopOpen && bCanTrade && Sim && Viewer.Hero.IsValid();
	Shop->SetVisibility(ThalassaWidgetLayout::ShownIf(bShow, ESlateVisibility::Visible));
	if (!bShow)
	{
		return;
	}
	// Rebuilt while open only: a dozen rows, and the window rebuilds its tiles only when the item list changes.
	FThalassaShopView View;
	View.Location = ThalassaShop::Locate(Viewer);
	View.Gold = Viewer.Gold;
	View.Sections = ThalassaShop::MakeSections(ThalassaSimQueries::GetItemDefs(Sim), ShopCategories);
	ThalassaShop::FillOffers(Sim, Viewer.Hero, View.Sections);
	Shop->SetView(View, ItemIcons);
}

void UThalassaHudWidget::SetSpellbookOpen(bool bOpen)
{
	bSpellbookOpen = bOpen;
	if (Spellbook && !bOpen)
	{
		Spellbook->SetVisibility(ESlateVisibility::Collapsed);  // at once; Refresh shows it again when open
	}
}

bool UThalassaHudWidget::IsSpellbookShown() const
{
	return Spellbook && Spellbook->GetVisibility() != ESlateVisibility::Collapsed;
}

bool UThalassaHudWidget::IsSpellbookButtonShown() const
{
	return SpellbookButton && SpellbookButton->GetVisibility() != ESlateVisibility::Collapsed;
}

int32 UThalassaHudWidget::GetHoveredSpellIndex() const
{
	const UThalassaHudSlotWidget* Anchor = TooltipAnchor.Get();
	return IsSpellbookShown() && Anchor && Anchor->GetKind() == EThalassaHudSlotKind::Spellbook && Anchor->IsHovered()
		? Anchor->GetSlotIndex()
		: -1;
}

void UThalassaHudWidget::RefreshSpellbook()
{
	const bool bBook = ShownInfo.bValid && ShownInfo.Spellbook.bValid && bShownCommandable;
	SpellbookButton->SetVisibility(ThalassaWidgetLayout::ShownIf(bBook, ESlateVisibility::Visible));
	const bool bShow = bBook && bSpellbookOpen;
	Spellbook->SetVisibility(ThalassaWidgetLayout::ShownIf(bShow, ESlateVisibility::Visible));
	if (bShow)
	{
		Spellbook->SetStatus(ShownInfo.Spellbook, AbilityHotkeys, bShownCommandable, AbilityIcons);
	}
}

void UThalassaHudWidget::ShowAbilityTooltip(int32 AbilitySlot)
{
	ShowSlotTooltip(AbilitySlots.IsValidIndex(AbilitySlot) ? AbilitySlots[AbilitySlot].Get() : nullptr);
}

void UThalassaHudWidget::ShowSlotTooltip(const UThalassaHudSlotWidget* SlotWidget)
{
	TooltipAnchor = SlotWidget;
	RefreshTooltip(ThalassaSimSource::FindActiveSim(GetWorld()));
}

bool UThalassaHudWidget::IsTooltipShown() const
{
	return Tooltip && Tooltip->GetVisibility() != ESlateVisibility::Collapsed;
}

int32 UThalassaHudWidget::GetAbilityTooltipSlot() const
{
	const UThalassaHudSlotWidget* Anchor = TooltipAnchor.Get();
	return Anchor && Anchor->GetKind() == EThalassaHudSlotKind::Ability ? Anchor->GetSlotIndex() : -1;
}

const FThalassaTooltipView& UThalassaHudWidget::GetTooltipView() const
{
	static const FThalassaTooltipView None;
	return IsTooltipShown() ? Tooltip->GetView() : None;
}

FThalassaTooltipView UThalassaHudWidget::MakeItemTooltipFor(const thalassa::sim::SimWorld* Sim, int32 ItemId) const
{
	const FThalassaItemDefInfo Info = ThalassaSimQueries::GetItemDefInfo(Sim, ItemId);
	const FText* Description = ItemDescriptions.Find(ItemId);
	return ThalassaHud::MakeItemTooltip(Info, ThalassaSimQueries::GetAbilityDefInfo(Sim, Info.AbilityId),
	                                    Description ? Description->ToString() : FString());
}

FThalassaTooltipView UThalassaHudWidget::MakeTooltip(const thalassa::sim::SimWorld* Sim, const UThalassaHudSlotWidget& Anchor) const
{
	FThalassaTooltipView View;
	const int32 Index = Anchor.GetSlotIndex();
	switch (Anchor.GetKind())
	{
	case EThalassaHudSlotKind::Ability:
		if (ShownInfo.bValid && ShownInfo.Abilities.IsValidIndex(Index) && ShownInfo.Abilities[Index].AbilityId != 0)
		{
			const FThalassaAbilityStatus& Ability = ShownInfo.Abilities[Index];
			const FText* Description = AbilityDescriptions.Find(Ability.AbilityId);
			View = ThalassaHud::MakeAbilityTooltip(ThalassaSimQueries::GetAbilityDefInfo(Sim, Ability.AbilityId), Ability.Level,
			                                       ShownInfo.Level, Description ? Description->ToString() : FString());
		}
		break;
	case EThalassaHudSlotKind::Item:
		if (ShownInfo.bValid && ShownInfo.Items.IsValidIndex(Index) && ShownInfo.Items[Index].ItemId != 0)
		{
			View = MakeItemTooltipFor(Sim, ShownInfo.Items[Index].ItemId);
			if (ShownInfo.bItemsCarriedOnly)
			{
				View.FooterText = TEXT("CARRIED BY THE COURIER: DELIVER BRINGS IT TO YOUR HERO");
			}
			else if (bShownCommandable && bCanTrade)
			{
				View.FooterText = ThalassaShop::SellFooter(ShownInfo.Items[Index].SellValue, /*bStash=*/false,
				                                           ViewerStatus.ShopsInRange != 0);
			}
		}
		break;
	case EThalassaHudSlotKind::Stash:
		if (ViewerStatus.Stash.IsValidIndex(Index) && ViewerStatus.Stash[Index].ItemId != 0)
		{
			View = MakeItemTooltipFor(Sim, ViewerStatus.Stash[Index].ItemId);
			if (bCanTrade)
			{
				View.FooterText = ThalassaShop::SellFooter(ViewerStatus.Stash[Index].SellValue, /*bStash=*/true, false);
			}
		}
		break;
	case EThalassaHudSlotKind::Shop:
		if (IsShopShown())
		{
			const int32 ItemId = Anchor.GetView().Id;
			const FThalassaShopView& Offers = Shop->GetView();
			for (const FThalassaShopSectionView& Section : Offers.Sections)
			{
				if (const FThalassaShopItemView* Item = Section.Items.FindByPredicate(
					    [ItemId](const FThalassaShopItemView& I) { return I.ItemId == ItemId; }))
				{
					View = MakeItemTooltipFor(Sim, ItemId);
					View.FooterText = ThalassaShop::BuyFooter(*Item, Offers.Gold, View.bFooterWarning);
					View.bHeaderWarning = Item->Result == EThalassaItemResult::NotEnoughGold;
					break;
				}
			}
		}
		break;
	case EThalassaHudSlotKind::Spellbook:
		if (IsSpellbookShown() && ShownInfo.Spellbook.Spells.IsValidIndex(Index) && ShownInfo.Spellbook.Spells[Index].AbilityId != 0)
		{
			const FThalassaSpellbookSpell& Spell = ShownInfo.Spellbook.Spells[Index];
			// Levels belong to the slots: the spell has its slot's level, out of the bar the level of the first slot it fits.
			int32 LevelSlot = Spell.Slot;
			for (int32 S = 0; LevelSlot < 0 && S < ShownInfo.Abilities.Num(); ++S)
			{
				LevelSlot = Spell.Fits(S) ? S : -1;
			}
			const int32 Level = ShownInfo.Abilities.IsValidIndex(LevelSlot) ? ShownInfo.Abilities[LevelSlot].Level : 0;
			const FText* Description = AbilityDescriptions.Find(Spell.AbilityId);
			View = ThalassaHud::MakeAbilityTooltip(ThalassaSimQueries::GetAbilityDefInfo(Sim, Spell.AbilityId), Level, ShownInfo.Level,
			                                       Description ? Description->ToString() : FString());
			View.FooterText = AbilityHotkeys.IsValidIndex(Spell.Slot)
				? FString::Printf(TEXT("IN SLOT %s"), *AbilityHotkeys[Spell.Slot])
				: FString(TEXT("IN THE BOOK: HOVER IT AND PRESS Q W E R TO SLOT IT"));
			View.bFooterWarning = false;
		}
		break;
	}
	return View;
}

void UThalassaHudWidget::RefreshTooltip(const thalassa::sim::SimWorld* Sim)
{
	if (!Tooltip)
	{
		return;
	}
	const UThalassaHudSlotWidget* Anchor = TooltipAnchor.Get();
	// MakeTooltip checks that the slot still shows something (a shop item only while the window is shown).
	FThalassaTooltipView View = Sim && Anchor && !IsItemMenuOpen() ? MakeTooltip(Sim, *Anchor) : FThalassaTooltipView();
	FVector GroundItemLocation = FVector::ZeroVector;
	const bool bOverSlot = !View.IsEmpty();
	if (!bOverSlot && Sim && !IsItemMenuOpen())
	{
		View = MakeGroundItemTooltip(Sim, GroundItemLocation);
	}
	if (View.IsEmpty())
	{
		Tooltip->SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	Tooltip->SetView(View);
	Tooltip->SetVisibility(ESlateVisibility::HitTestInvisible);
	if (bOverSlot)
	{
		PlaceTooltip(*Anchor);
	}
	else
	{
		PlaceTooltipOverWorld(GroundItemLocation);
	}
}

FThalassaTooltipView UThalassaHudWidget::MakeGroundItemTooltip(const thalassa::sim::SimWorld* Sim, FVector& OutLocation) const
{
	const FThalassaEntityInfo Item = HoveredGroundItem.IsValid() ? ThalassaSimQueries::GetEntityInfo(Sim, HoveredGroundItem)
	                                                             : FThalassaEntityInfo();
	if (Item.bValid && Item.bIsRune)
	{
		OutLocation = Item.Location;
		FThalassaTooltipView Rune;
		Rune.Title = Item.Name.ToUpper() + TEXT(" RUNE");
		Rune.Description = ThalassaSimQueries::DescribeRune(Sim, Item.RuneId);
		Rune.FooterText = TEXT("RIGHT CLICK TO TAKE IT");
		return Rune;
	}
	if (!Item.bValid || !Item.bIsGroundItem)
	{
		return FThalassaTooltipView();
	}
	OutLocation = Item.Location;
	FThalassaTooltipView View = MakeItemTooltipFor(Sim, Item.GroundItemId);
	const bool bMine = ViewerStatus.PlayerId >= 0 && Item.OwnerPlayer == ViewerStatus.PlayerId;
	View.FooterText = bMine ? TEXT("RIGHT CLICK TO PICK IT UP") : TEXT("ANOTHER PLAYER'S ITEM");
	View.bFooterWarning = !bMine;
	return View;
}

void UThalassaHudWidget::PlaceTooltipOverWorld(const FVector& Location)
{
	UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(Tooltip->Slot);
	APlayerController* Player = GetOwningPlayer();
	FVector2D Screen;
	if (!CanvasSlot || !Player ||
	    !UWidgetLayoutLibrary::ProjectWorldLocationToWidgetPosition(Player, Location + FVector(0.0, 0.0, 90.0), Screen, false))
	{
		Tooltip->SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	CanvasSlot->SetAlignment(FVector2D(0.5, 1.0));
	CanvasSlot->SetPosition(Screen);
}

void UThalassaHudWidget::PlaceTooltip(const UThalassaHudSlotWidget& Anchor)
{
	UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(Tooltip->Slot);
	if (!CanvasSlot)
	{
		return;
	}
	// Positions in the HUD canvas' space (zero before the first layout).
	const FGeometry& CanvasGeometry = HudRoot->GetCachedGeometry();
	const FGeometry& AnchorGeometry = Anchor.GetCachedGeometry();
	if (Anchor.GetKind() == EThalassaHudSlotKind::Shop && Shop)
	{
		// Left of the shop window, level with the hovered item.
		const FVector2D ShopLeft = CanvasGeometry.AbsoluteToLocal(Shop->GetCachedGeometry().LocalToAbsolute(FVector2D::ZeroVector));
		const FVector2D ItemTop = CanvasGeometry.AbsoluteToLocal(AnchorGeometry.LocalToAbsolute(FVector2D::ZeroVector));
		CanvasSlot->SetAlignment(FVector2D(1.0, 0.0));
		CanvasSlot->SetPosition(FVector2D(ShopLeft.X - static_cast<double>(Style.TooltipGap), ItemTop.Y));
		return;
	}
	// Above the slot, kept inside the screen sideways.
	const FVector2D TopCenter = CanvasGeometry.AbsoluteToLocal(
		AnchorGeometry.LocalToAbsolute(FVector2D(AnchorGeometry.GetLocalSize().X * 0.5, 0.0)));
	const double HalfWidth = static_cast<double>(Style.TooltipWidth) * 0.5 + 8.0;
	const double CanvasWidth = CanvasGeometry.GetLocalSize().X;
	const double X = CanvasWidth > 2.0 * HalfWidth ? FMath::Clamp(TopCenter.X, HalfWidth, CanvasWidth - HalfWidth) : TopCenter.X;
	CanvasSlot->SetAlignment(FVector2D(0.5, 1.0));
	CanvasSlot->SetPosition(FVector2D(X, TopCenter.Y - static_cast<double>(Style.TooltipGap)));
}

void UThalassaHudWidget::HandleSlotHovered(const UThalassaHudSlotWidget& SlotWidget, bool bHovered)
{
	if (bHovered)
	{
		ShowSlotTooltip(&SlotWidget);
	}
	else if (TooltipAnchor.Get() == &SlotWidget)
	{
		ShowSlotTooltip(nullptr);
	}
}

void UThalassaHudWidget::HandleShopItemBought(const UThalassaHudSlotWidget& ShopSlot)
{
	if (bCanTrade && IsShopShown() && ShopSlot.GetKind() == EThalassaHudSlotKind::Shop && !ShopSlot.GetView().IsEmpty())
	{
		OnShopItemBought.Broadcast(ShopSlot.GetView().Id);
	}
}

void UThalassaHudWidget::HandleSellDropped(const UThalassaHudSlotWidget& From)
{
	if (!bCanTrade || From.GetView().IsEmpty())
	{
		return;
	}
	if (From.GetKind() == EThalassaHudSlotKind::Item && bShownCommandable)
	{
		OnItemAction.Broadcast(EThalassaItemAction::Sell, ThalassaShop::SellSlot(/*bStash=*/false, From.GetSlotIndex()));
	}
	else if (From.GetKind() == EThalassaHudSlotKind::Stash)
	{
		OnItemAction.Broadcast(EThalassaItemAction::Sell, ThalassaShop::SellSlot(/*bStash=*/true, From.GetSlotIndex()));
	}
}

void UThalassaHudWidget::HandleItemDraggedToWorld(const UThalassaHudSlotWidget& From, const FVector2D& AbsolutePosition)
{
	if (bCanTrade && bShownCommandable && !ShownInfo.bItemsCarriedOnly && From.GetKind() == EThalassaHudSlotKind::Item &&
	    !From.GetView().IsEmpty() && !IsOverHudAt(AbsolutePosition))
	{
		OnItemDraggedToWorld.Broadcast(From.GetSlotIndex(), AbsolutePosition);
	}
}

void UThalassaHudWidget::HandleSpellDropped(const UThalassaHudSlotWidget& From, const UThalassaHudSlotWidget& To)
{
	if (bShownCommandable && IsSpellbookShown() && From.GetKind() == EThalassaHudSlotKind::Spellbook &&
	    To.GetKind() == EThalassaHudSlotKind::Ability && !From.GetView().IsEmpty())
	{
		OnSpellChosen.Broadcast(From.GetSlotIndex(), To.GetSlotIndex());
	}
}

bool UThalassaHudWidget::IsOverHudAt(const FVector2D& AbsolutePosition) const
{
	const auto Under = [&AbsolutePosition](const UWidget* Part)
	{
		return Part && Part->GetVisibility() != ESlateVisibility::Collapsed &&
			Part->GetCachedGeometry().IsUnderLocation(AbsolutePosition);
	};
	return Under(Panel) || Under(CourierStrip) || Under(Shop) || Under(ItemMenu) || Under(ModifierRow) || Under(Spellbook) ||
		Under(SpellbookButton) || (IsRespawnShown() && Under(BuybackButton));
}

void UThalassaHudWidget::RefreshPanel(const thalassa::sim::SimWorld* Sim, int32 ViewerPlayerId)
{
	using ThalassaWidgetLayout::ShownIf;
	const FThalassaEntityInfo& Info = ShownInfo;

	// Name and portrait.
	const FString Name = ThalassaHud::UnitDisplayName(Info, UnitDisplayNames).ToString();
	SetTextIfChanged(NameText, Name);
	UTexture2D* Portrait = FindIcon(Portraits, Info.DefId);
	if (Portrait && PortraitImage->GetBrush().GetResourceObject() != Portrait)
	{
		PortraitImage->SetBrushFromTexture(Portrait);
	}
	PortraitImage->SetVisibility(ShownIf(Portrait != nullptr, ESlateVisibility::HitTestInvisible));
	SetTextIfChanged(PortraitInitials, Portrait ? FString() : ThalassaHud::Initials(Name));

	// Level, XP.
	const bool bHero = Info.Level > 0;
	LevelBadge->SetVisibility(ShownIf(bHero, ESlateVisibility::HitTestInvisible));
	XpBar->SetVisibility(ShownIf(bHero, ESlateVisibility::HitTestInvisible));
	if (bHero)
	{
		SetTextIfChanged(LevelText, FString::FromInt(Info.Level));
		XpBar->SetPercent(ThalassaHud::XpFraction(Info.Xp, Info.XpLevelStart, Info.XpNextLevel));
	}

	// Stats.
	SetTextIfChanged(DamageText, FString::FromInt(FMath::RoundToInt(Info.AttackDamage)));
	SetTextIfChanged(ArmorText, FString::Printf(TEXT("%.1f"), Info.Armor));
	SetTextIfChanged(MagicResistText, FString::Printf(TEXT("%d%%"), FMath::RoundToInt(Info.MagicResist * 100.0f)));
	SetTextIfChanged(SpeedText, FString::FromInt(FMath::RoundToInt(Info.MoveSpeed)));

	// Abilities.
	AbilityRow->SetVisibility(ShownIf(Info.Abilities.Num() > 0));
	for (int32 I = 0; I < AbilitySlots.Num(); ++I)
	{
		const FThalassaAbilityStatus Status = Info.Abilities.IsValidIndex(I) ? Info.Abilities[I] : FThalassaAbilityStatus();
		const FString Hotkey = AbilityHotkeys.IsValidIndex(I) ? AbilityHotkeys[I] : FString();
		AbilitySlots[I]->SetView(ThalassaHud::MakeAbilitySlot(Status, Info.Mana, Hotkey, bShownCommandable),
		                         FindIcon(AbilityIcons, Status.AbilityId));
	}

	// Pools.
	HealthBar->SetPercent(Info.MaxHealth > 0.0f ? FMath::Clamp(Info.Health / Info.MaxHealth, 0.0f, 1.0f) : 0.0f);
	SetTextIfChanged(HealthText, ThalassaHud::FormatPool(Info.Health, Info.MaxHealth));
	SetTextIfChanged(HealthRegenText, ThalassaHud::FormatRegen(Info.HealthRegen));
	const bool bMana = Info.MaxMana > 0.0f;
	ManaBarBox->SetVisibility(ShownIf(bMana, ESlateVisibility::HitTestInvisible));
	if (bMana)
	{
		ManaBar->SetPercent(FMath::Clamp(Info.Mana / Info.MaxMana, 0.0f, 1.0f));
		SetTextIfChanged(ManaText, ThalassaHud::FormatPool(Info.Mana, Info.MaxMana));
		SetTextIfChanged(ManaRegenText, ThalassaHud::FormatRegen(Info.ManaRegen));
	}

	// Items and gold (the viewer's; an observer sees the shown unit's owner's).
	const bool bItems = Info.Items.Num() > 0;
	ItemColumn->SetVisibility(ShownIf(bItems));
	if (bItems)
	{
		// A courier's carried items: shown greyed, never used, moved or sold from the panel (docs/courier.md).
		const bool bCarrier = Info.bItemsCarriedOnly;
		BackpackRow->SetVisibility(ShownIf(!bCarrier, ESlateVisibility::SelfHitTestInvisible));
		for (int32 I = 0; I < ItemSlots.Num(); ++I)
		{
			const FThalassaItemStatus Status = Info.Items.IsValidIndex(I) ? Info.Items[I] : FThalassaItemStatus();
			FThalassaHudSlotView View = ThalassaHud::MakeItemSlot(Status, I, bShownCommandable && !bCarrier);
			if (bCarrier && !View.IsEmpty())
			{
				View.Shade = EThalassaHudSlotShade::Inactive;
			}
			ItemSlots[I]->SetView(View, FindIcon(ItemIcons, Status.ItemId));
		}
		const FThalassaPlayerStatus Player = ThalassaSimQueries::GetPlayerStatus(Sim, ViewerPlayerId >= 0 ? ViewerPlayerId : Info.OwnerPlayer);
		SetTextIfChanged(GoldText, Player.bHasWallet ? FString::FromInt(Player.Gold) : FString(TEXT("-")));
	}
}

void UThalassaHudWidget::RefreshModifiers()
{
	using namespace ThalassaWidgetLayout;
	const TArray<FThalassaModifierInfo>& Modifiers = ShownInfo.Modifiers;
	ModifierRow->SetVisibility(ShownIf(Modifiers.Num() > 0));
	while (ModifierChips.Num() < Modifiers.Num())
	{
		USizeBox* Chip = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		Chip->SetWidthOverride(Style.ModifierSize.X);
		Chip->SetHeightOverride(Style.ModifierSize.Y);
		Chip->SetVisibility(ESlateVisibility::Visible);  // its tooltip
		UOverlay* Layers = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass());
		Chip->AddChild(Layers);
		UImage* Frame = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
		Frame->SetBrush(Style.ModifierFrame);
		Frame->SetVisibility(ESlateVisibility::HitTestInvisible);
		Overlay(Layers, Frame, HAlign_Fill, VAlign_Fill);
		UTextBlock* Label = MakeText(Style.TextFont, Style.TextColor);
		Overlay(Layers, Label, HAlign_Center, VAlign_Center);
		UTextBlock* Time = MakeText(Style.SmallFont, Style.TextColor);
		Overlay(Layers, Time, HAlign_Right, VAlign_Bottom, FMargin(0.0f, 0.0f, 3.0f, 1.0f));
		Row(ModifierRow, Chip, VAlign_Bottom, FMargin(0.0f, 0.0f, 4.0f, 0.0f));
		ModifierChips.Add(Chip);
		ModifierFrames.Add(Frame);
		ModifierLabels.Add(Label);
		ModifierTimes.Add(Time);
		ModifierTips.AddDefaulted();
	}
	for (int32 I = 0; I < ModifierChips.Num(); ++I)
	{
		const bool bUsed = Modifiers.IsValidIndex(I);
		ModifierChips[I]->SetVisibility(ShownIf(bUsed, ESlateVisibility::Visible));
		if (!bUsed)
		{
			continue;
		}
		const FThalassaModifierInfo& Mod = Modifiers[I];
		ModifierFrames[I]->SetColorAndOpacity(Mod.bDebuff ? Style.DebuffColor : Style.BuffColor);
		SetTextIfChanged(ModifierLabels[I], ThalassaHud::Initials(Mod.Name));
		SetTextIfChanged(ModifierTimes[I], ThalassaHud::FormatCooldown(Mod.RemainingSeconds));
		const FString Tip = Mod.Stacks > 1 ? FString::Printf(TEXT("%s x%d"), *ThalassaHud::TitleCase(Mod.Name), Mod.Stacks)
		                                   : ThalassaHud::TitleCase(Mod.Name);
		if (!ModifierTips[I].Equals(Tip, ESearchCase::CaseSensitive))
		{
			ModifierTips[I] = Tip;
			ModifierChips[I]->SetToolTipText(FText::FromString(Tip));
		}
	}
}

FReply UThalassaHudWidget::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// Only the panel and the chips are hit-testable: a press on them never selects / orders in the world behind.
	return FReply::Handled();
}

bool UThalassaHudWidget::GetPanelViewportRect(FBox2D& OutRect) const
{
	if (!IsPanelVisible() || !BottomStack)
	{
		return false;
	}
	const FGeometry& Geometry = BottomStack->GetCachedGeometry();
	if (Geometry.GetLocalSize().IsNearlyZero())
	{
		return false;
	}
	FVector2D PixelMin, PixelMax, ViewportPosition;
	USlateBlueprintLibrary::LocalToViewport(const_cast<UThalassaHudWidget*>(this), Geometry, FVector2D::ZeroVector, PixelMin, ViewportPosition);
	USlateBlueprintLibrary::LocalToViewport(const_cast<UThalassaHudWidget*>(this), Geometry, Geometry.GetLocalSize(), PixelMax, ViewportPosition);
	OutRect = FBox2D(PixelMin, PixelMax);
	return true;
}

bool UThalassaHudWidget::IsCursorOverHud() const
{
	return (Panel && Panel->GetVisibility() == ESlateVisibility::Visible && Panel->IsHovered()) ||
		(ModifierRow && ModifierRow->IsHovered()) || (IsCourierStripShown() && CourierStrip->IsHovered()) ||
		(IsShopShown() && Shop->IsHovered()) || (IsItemMenuOpen() && ItemMenu->IsHovered()) ||
		(IsSpellbookShown() && Spellbook->IsHovered()) || (IsSpellbookButtonShown() && SpellbookButton->IsHovered()) ||
		(IsRespawnShown() && BuybackButton->IsHovered());
}

bool UThalassaHudWidget::IsCourierStripShown() const
{
	return CourierStrip && CourierStrip->GetVisibility() != ESlateVisibility::Collapsed;
}

FText UThalassaHudWidget::GetCourierStateText() const
{
	return CourierStateText ? CourierStateText->GetText() : FText::GetEmpty();
}

bool UThalassaHudWidget::IsStashShown() const
{
	return IsCourierStripShown() && StashRow && StashRow->GetVisibility() != ESlateVisibility::Collapsed;
}

UThalassaHudSlotWidget* UThalassaHudWidget::GetStashSlot(int32 Index) const
{
	return StashSlots.IsValidIndex(Index) ? StashSlots[Index].Get() : nullptr;
}

bool UThalassaHudWidget::IsPanelVisible() const
{
	return Panel && Panel->GetVisibility() == ESlateVisibility::Visible;
}

UThalassaHudSlotWidget* UThalassaHudWidget::GetAbilitySlot(int32 Index) const
{
	return AbilitySlots.IsValidIndex(Index) ? AbilitySlots[Index].Get() : nullptr;
}

UThalassaHudSlotWidget* UThalassaHudWidget::GetItemSlot(int32 Index) const
{
	return ItemSlots.IsValidIndex(Index) ? ItemSlots[Index].Get() : nullptr;
}

bool UThalassaHudWidget::IsRespawnShown() const
{
	return RespawnBanner && RespawnBanner->GetVisibility() != ESlateVisibility::Collapsed;
}

bool UThalassaHudWidget::IsBuybackEnabled() const
{
	return IsRespawnShown() && BuybackButton && BuybackButton->GetIsEnabled();
}

FText UThalassaHudWidget::GetBuybackText() const
{
	return BuybackText ? BuybackText->GetText() : FText::GetEmpty();
}

FText UThalassaHudWidget::GetBuybackHint() const
{
	return BuybackHint ? BuybackHint->GetText() : FText::GetEmpty();
}

FText UThalassaHudWidget::GetRespawnText() const
{
	return RespawnText ? RespawnText->GetText() : FText::GetEmpty();
}

int32 UThalassaHudWidget::GetActivePopupCount() const
{
	return PopupAges.FilterByPredicate([](float Age) { return Age >= 0.0f; }).Num();
}

FText UThalassaHudWidget::GetPopupText(int32 Index) const
{
	return PopupTexts.IsValidIndex(Index) && PopupTexts[Index] ? PopupTexts[Index]->GetText() : FText::GetEmpty();
}

FText UThalassaHudWidget::GetClockText() const
{
	return ClockText ? ClockText->GetText() : FText::GetEmpty();
}

FText UThalassaHudWidget::GetHealthText() const
{
	return HealthText ? HealthText->GetText() : FText::GetEmpty();
}

FText UThalassaHudWidget::GetManaText() const
{
	return ManaText ? ManaText->GetText() : FText::GetEmpty();
}

FText UThalassaHudWidget::GetGoldText() const
{
	return GoldText ? GoldText->GetText() : FText::GetEmpty();
}

int32 UThalassaHudWidget::GetShownModifierCount() const
{
	int32 Count = 0;
	for (const TObjectPtr<UWidget>& Chip : ModifierChips)
	{
		Count += Chip->GetVisibility() != ESlateVisibility::Collapsed ? 1 : 0;
	}
	return Count;
}

void UThalassaHudWidget::HandleSlotClicked(const UThalassaHudSlotWidget& SlotWidget)
{
	CloseItemMenu();
	if (!bShownCommandable)
	{
		return;
	}
	if (SlotWidget.GetKind() == EThalassaHudSlotKind::Ability)
	{
		OnAbilityClicked.Broadcast(SlotWidget.GetSlotIndex());
	}
	else if (SlotWidget.GetKind() == EThalassaHudSlotKind::Item)
	{
		OnItemClicked.Broadcast(SlotWidget.GetSlotIndex());
	}
}

void UThalassaHudWidget::HandleLearnClicked(const UThalassaHudSlotWidget& SlotWidget)
{
	if (bShownCommandable && SlotWidget.GetKind() == EThalassaHudSlotKind::Ability)
	{
		OnLearnClicked.Broadcast(SlotWidget.GetSlotIndex());
	}
}

void UThalassaHudWidget::HandleItemDropped(const UThalassaHudSlotWidget& From, const UThalassaHudSlotWidget& To)
{
	if (bShownCommandable && From.GetKind() == EThalassaHudSlotKind::Item && To.GetKind() == EThalassaHudSlotKind::Item &&
	    From.GetSlotIndex() != To.GetSlotIndex())
	{
		OnItemMoved.Broadcast(From.GetSlotIndex(), To.GetSlotIndex());
	}
}
