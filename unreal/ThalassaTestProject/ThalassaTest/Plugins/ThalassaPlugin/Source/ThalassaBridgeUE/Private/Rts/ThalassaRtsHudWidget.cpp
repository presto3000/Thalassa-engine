#include "Rts/ThalassaRtsHudWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/Overlay.h"
#include "Components/ProgressBar.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Styling/CoreStyle.h"

#include "Core/ThalassaLog.h"
#include "Presentation/ThalassaWidgetLayout.h"

#define LOCTEXT_NAMESPACE "ThalassaRtsHud"

// --- UThalassaRtsCardButton ----------------------------------------------------------------------------------------

void UThalassaRtsCardButton::Setup(UThalassaRtsHudWidget* InHud, int32 InSlot)
{
	Hud = InHud;
	CardSlot = InSlot;
	OnClicked.AddDynamic(this, &UThalassaRtsCardButton::HandleClicked);
}

void UThalassaRtsCardButton::HandleClicked()
{
	if (UThalassaRtsHudWidget* Owner = Hud.Get())
	{
		Owner->OnCardClicked.Broadcast(CardSlot);
	}
}

// --- UThalassaRtsHudWidget ------------------------------------------------------------------------------------------

bool UThalassaRtsHudWidget::Initialize()
{
	const bool bFirstInitialize = Super::Initialize();
	if (bFirstInitialize)
	{
		BuildTree();
	}
	return bFirstInitialize;
}

UTextBlock* UThalassaRtsHudWidget::MakeText(const FSlateFontInfo& InFont, const FLinearColor& Color)
{
	UTextBlock* Block = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
	Block->SetFont(InFont);
	Block->SetColorAndOpacity(FSlateColor(Color));
	Block->SetShadowOffset(FVector2D(1.0, 1.0));
	Block->SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.85f));
	Block->SetVisibility(ESlateVisibility::HitTestInvisible);
	return Block;
}

UBorder* UThalassaRtsHudWidget::MakePanel(UWidget* Content)
{
	UBorder* Border = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	Border->SetBrushColor(PanelColor);
	Border->SetPadding(FMargin(14.0f, 10.0f));
	Border->SetContent(Content);
	return Border;
}

void UThalassaRtsHudWidget::BuildTree()
{
	using namespace ThalassaWidgetLayout;
	if (bBuilt || !WidgetTree)
	{
		return;
	}
	if (WidgetTree->RootWidget)
	{
		UE_LOG(LogThalassa, Warning, TEXT("%s: the RTS HUD builds its own tree; the designer content is replaced"), *GetClass()->GetName());
	}
	bBuilt = true;
	if (!Font.HasValidFont())
	{
		Font = FCoreStyle::GetDefaultFontStyle("Bold", 13);
	}
	if (!TitleFont.HasValidFont())
	{
		TitleFont = FCoreStyle::GetDefaultFontStyle("Bold", 17);
	}
	if (!BannerFont.HasValidFont())
	{
		BannerFont = FCoreStyle::GetDefaultFontStyle("Bold", 54);
	}

	UOverlay* Root = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("RtsHudRoot"));
	WidgetTree->RootWidget = Root;

	// Top right: resources and supply.
	ResourcesText = MakeText(TitleFont, CrystalColor);
	UBorder* Resources = MakePanel(ResourcesText);
	Resources->SetVisibility(ESlateVisibility::HitTestInvisible);
	Overlay(Root, Resources, HAlign_Right, VAlign_Top, FMargin(0.0f, 16.0f, 16.0f, 0.0f));

	// Bottom: the selection panel, the command card to its right; both left of the minimap.
	UHorizontalBox* Bottom = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("Bottom"));
	Overlay(Root, Bottom, HAlign_Right, VAlign_Bottom, FMargin(0.0f, 0.0f, MinimapClearance, 16.0f));

	UVerticalBox* Selection = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	TitleText = MakeText(TitleFont, TextColor);
	LinesText = MakeText(Font, TextColor);
	ProgressBar = WidgetTree->ConstructWidget<UProgressBar>(UProgressBar::StaticClass());
	ProgressBar->SetFillColorAndOpacity(CrystalColor);
	ProgressText = MakeText(Font, TextColor);
	Stack(Selection, TitleText, HAlign_Left);
	Stack(Selection, LinesText, HAlign_Left, FMargin(0.0f, 4.0f, 0.0f, 0.0f));
	Stack(Selection, ProgressText, HAlign_Left, FMargin(0.0f, 6.0f, 0.0f, 2.0f));
	Stack(Selection, ProgressBar, HAlign_Fill);
	USizeBox* SelectionSize = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	SelectionSize->SetWidthOverride(380.0f);
	SelectionSize->SetMinDesiredHeight(CardButtonSize.Y + 20.0f);
	SelectionSize->AddChild(Selection);
	SelectionPanel = MakePanel(SelectionSize);
	Row(Bottom, SelectionPanel, VAlign_Bottom, FMargin(0.0f, 0.0f, 10.0f, 0.0f));

	UHorizontalBox* Card = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("CommandCard"));
	for (int32 Index = 0; Index < ThalassaRtsCommandCard::kSlots; ++Index)
	{
		UThalassaRtsCardButton* Button = WidgetTree->ConstructWidget<UThalassaRtsCardButton>(UThalassaRtsCardButton::StaticClass());
		Button->Setup(this, Index);
		Button->SetBackgroundColor(FLinearColor(0.1f, 0.2f, 0.28f, 1.0f));
		UTextBlock* Label = MakeText(Font, TextColor);
		Label->SetJustification(ETextJustify::Center);
		Label->SetAutoWrapText(true);
		Button->SetContent(Label);
		USizeBox* Size = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		Size->SetWidthOverride(CardButtonSize.X);
		Size->SetHeightOverride(CardButtonSize.Y);
		Size->AddChild(Button);
		Row(Card, Size, VAlign_Center, FMargin(Index == 0 ? 0.0f : 6.0f, 0.0f, 0.0f, 0.0f));
		CardButtons.Add(Button);
		CardTexts.Add(Label);
	}
	CardPanel = MakePanel(Card);
	Row(Bottom, CardPanel, VAlign_Bottom);

	// Messages above the panel, the banner in the middle.
	MessageText = MakeText(TitleFont, WarningColor);
	MessageText->SetJustification(ETextJustify::Center);
	Overlay(Root, MessageText, HAlign_Center, VAlign_Bottom, FMargin(0.0f, 0.0f, 0.0f, CardButtonSize.Y + 90.0f));
	BannerText = MakeText(BannerFont, TextColor);
	BannerText->SetJustification(ETextJustify::Center);
	Overlay(Root, BannerText, HAlign_Center, VAlign_Center);
	MessageText->SetVisibility(ESlateVisibility::Collapsed);
	BannerText->SetVisibility(ESlateVisibility::Collapsed);
}

void UThalassaRtsHudWidget::Refresh(const FThalassaRtsHudView& View)
{
	using namespace ThalassaWidgetLayout;
	if (!bBuilt)
	{
		return;
	}
	const bool bSupplyBlocked = View.Player.bValid && View.Player.SupplyUsed >= View.Player.SupplyCap &&
	                            View.Player.SupplyCap < View.Player.MaxSupply;
	ResourcesText->SetText(View.Player.bValid
		? FText::Format(LOCTEXT("Resources", "Crystals {0}    Gas {1}    Supply {2} / {3}"), View.Player.Crystals,
		                View.Player.Gas, View.Player.SupplyUsed, View.Player.SupplyCap)
		: FText::GetEmpty());
	ResourcesText->SetColorAndOpacity(FSlateColor(bSupplyBlocked ? WarningColor : CrystalColor));

	const bool bSelection = !View.SelectionTitle.IsEmpty();
	SelectionPanel->SetVisibility(ShownIf(bSelection, ESlateVisibility::Visible));
	TitleText->SetText(View.SelectionTitle);
	TArray<FString> Lines;
	for (const FText& Line : View.SelectionLines)
	{
		Lines.Add(Line.ToString());
	}
	LinesText->SetText(FText::FromString(FString::Join(Lines, TEXT("\n"))));
	ProgressBar->SetVisibility(ShownIf(View.bShowProgress));
	ProgressText->SetVisibility(ShownIf(View.bShowProgress));
	ProgressBar->SetPercent(View.Progress);
	ProgressText->SetText(View.ProgressLabel);

	CardPanel->SetVisibility(ShownIf(!View.Card.IsEmpty(), ESlateVisibility::Visible));
	for (int32 Index = 0; Index < CardButtons.Num(); ++Index)
	{
		const FThalassaRtsCardEntry* Entry = View.Card.FindByPredicate([Index](const FThalassaRtsCardEntry& E) { return E.Slot == Index; });
		UWidget* Box = CardButtons[Index]->GetParent();
		if (Box)
		{
			Box->SetVisibility(ShownIf(Entry != nullptr, ESlateVisibility::Visible));
		}
		if (!Entry)
		{
			continue;
		}
		const bool bUsable = Entry->bEnabled && Entry->bAffordable;
		CardButtons[Index]->SetIsEnabled(Entry->bEnabled);
		CardTexts[Index]->SetText(FText::Format(LOCTEXT("Card", "[{0}] {1}\n{2}"), FText::FromString(Entry->Key),
		                                       FText::FromString(Entry->Name), Entry->CostCrystals));
		CardTexts[Index]->SetColorAndOpacity(FSlateColor(bUsable ? TextColor : DisabledColor));
	}

	BannerText->SetText(View.Banner);
	BannerText->SetVisibility(ShownIf(!View.Banner.IsEmpty()));
}

void UThalassaRtsHudWidget::ShowMessage(const FText& Text, float Seconds)
{
	if (!MessageText)
	{
		return;
	}
	MessageText->SetText(Text);
	MessageText->SetVisibility(Text.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	MessageSecondsLeft = Seconds;
}

void UThalassaRtsHudWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (MessageSecondsLeft > 0.0f)
	{
		MessageSecondsLeft -= InDeltaTime;
		if (MessageSecondsLeft <= 0.0f && MessageText)
		{
			MessageText->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
}

bool UThalassaRtsHudWidget::IsCursorOverHud() const
{
	return (SelectionPanel && SelectionPanel->GetVisibility() == ESlateVisibility::Visible && SelectionPanel->IsHovered()) ||
	       (CardPanel && CardPanel->GetVisibility() == ESlateVisibility::Visible && CardPanel->IsHovered());
}

FText UThalassaRtsHudWidget::GetResourcesText() const { return ResourcesText ? ResourcesText->GetText() : FText::GetEmpty(); }
FText UThalassaRtsHudWidget::GetSelectionTitle() const { return TitleText ? TitleText->GetText() : FText::GetEmpty(); }
FText UThalassaRtsHudWidget::GetBannerText() const { return BannerText ? BannerText->GetText() : FText::GetEmpty(); }

FText UThalassaRtsHudWidget::GetMessageText() const
{
	return MessageText && MessageText->GetVisibility() != ESlateVisibility::Collapsed ? MessageText->GetText() : FText::GetEmpty();
}

int32 UThalassaRtsHudWidget::GetVisibleCardButtons() const
{
	int32 Count = 0;
	for (const TObjectPtr<UThalassaRtsCardButton>& Button : CardButtons)
	{
		const UWidget* Box = Button ? Button->GetParent() : nullptr;
		Count += Box && Box->GetVisibility() != ESlateVisibility::Collapsed ? 1 : 0;
	}
	return CardPanel && CardPanel->GetVisibility() != ESlateVisibility::Collapsed ? Count : 0;
}

FText UThalassaRtsHudWidget::GetCardButtonText(int32 Index) const
{
	return CardTexts.IsValidIndex(Index) && CardTexts[Index] ? CardTexts[Index]->GetText() : FText::GetEmpty();
}

void UThalassaRtsHudWidget::ClickCardButton(int32 Index)
{
	if (CardButtons.IsValidIndex(Index))
	{
		OnCardClicked.Broadcast(Index);
	}
}

#undef LOCTEXT_NAMESPACE
