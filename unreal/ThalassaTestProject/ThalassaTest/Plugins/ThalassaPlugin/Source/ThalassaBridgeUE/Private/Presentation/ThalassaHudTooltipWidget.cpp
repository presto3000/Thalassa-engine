#include "Presentation/ThalassaHudTooltipWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/WrapBox.h"

#include "Presentation/ThalassaWidgetLayout.h"

void UThalassaHudTooltipWidget::Setup(const FThalassaHudStyle& HudStyle)
{
	using namespace ThalassaWidgetLayout;
	Style = HudStyle;
	if (!WidgetTree || WidgetTree->RootWidget)
	{
		return;  // built already
	}
	SetVisibility(ESlateVisibility::HitTestInvisible);

	USizeBox* Width = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("TooltipWidth"));
	Width->SetWidthOverride(Style.TooltipWidth);
	WidgetTree->RootWidget = Width;
	UBorder* Panel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("TooltipPanel"));
	Panel->SetBrush(Style.TooltipBackground);
	Panel->SetPadding(FMargin(0.0f));
	Width->SetContent(Panel);
	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Panel->SetContent(Column);

	// Header: the title left, the level right, on its own darker strip.
	UBorder* Header = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("TooltipHeader"));
	Header->SetBrush(Style.TooltipHeaderBackground);
	Header->SetPadding(Style.TooltipPadding);
	Stack(Column, Header, HAlign_Fill);
	UHorizontalBox* HeaderRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	Header->SetContent(HeaderRow);
	TitleText = MakeText(Style.TooltipTitleFont, Style.TooltipTitleColor, FString());
	UHorizontalBoxSlot* TitleSlot = Row(HeaderRow, TitleText, VAlign_Center);
	TitleSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	LevelText = MakeText(Style.TooltipFont, Style.TooltipLevelColor, FString());
	Row(HeaderRow, LevelText, VAlign_Center, FMargin(12.0f, 0.0f, 0.0f, 0.0f));

	Body = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("TooltipBody"));
	Stack(Column, Body, HAlign_Fill, Style.TooltipPadding);
}

UTextBlock* UThalassaHudTooltipWidget::MakeText(const FSlateFontInfo& Font, const FLinearColor& Color, const FString& Text) const
{
	UTextBlock* Made = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
	Made->SetFont(Font);
	Made->SetColorAndOpacity(FSlateColor(Color));
	Made->SetText(FText::FromString(Text));
	Made->SetVisibility(ESlateVisibility::HitTestInvisible);
	return Made;
}

UWidget* UThalassaHudTooltipWidget::MakeSeparator() const
{
	USizeBox* Line = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	Line->SetHeightOverride(1.0f);
	UImage* Fill = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
	Fill->SetColorAndOpacity(Style.TooltipSeparatorColor);
	Line->SetContent(Fill);
	return Line;
}

float UThalassaHudTooltipWidget::ContentWidth() const
{
	return FMath::Max(40.0f, Style.TooltipWidth - Style.TooltipPadding.Left - Style.TooltipPadding.Right);
}

UWrapBox* UThalassaHudTooltipWidget::MakeWrapBox(const FVector2D& InnerPadding) const
{
	// An explicit wrap width: a wrap box otherwise wraps at the width it got in the last frame, so a fresh tooltip
	// laid its rows out on one line first and broke them a frame later (the text jumped on hover).
	UWrapBox* Box = WidgetTree->ConstructWidget<UWrapBox>(UWrapBox::StaticClass());
	Box->SetExplicitWrapSize(true);
	Box->SetWrapSize(ContentWidth());
	Box->SetInnerSlotPadding(InnerPadding);
	return Box;
}

UWidget* UThalassaHudTooltipWidget::MakeRow(const FThalassaTooltipRow& RowView, const FLinearColor& LabelColor,
                                            const FLinearColor& ValueColor) const
{
	// A wrap box: a long list of values continues on the next line instead of widening the tooltip.
	UWrapBox* Line = MakeWrapBox(FVector2D::ZeroVector);
	Line->AddChildToWrapBox(MakeText(Style.TooltipFont, LabelColor, RowView.Label + TEXT(": ")));
	for (int32 I = 0; I < RowView.Values.Num(); ++I)
	{
		if (I > 0)
		{
			Line->AddChildToWrapBox(MakeText(Style.TooltipFont, Style.TooltipValueColor, TEXT(" / ")));
		}
		const bool bCurrent = I == RowView.Current;
		Line->AddChildToWrapBox(MakeText(Style.TooltipFont, bCurrent ? Style.TooltipCurrentValueColor : ValueColor,
		                                 RowView.Values[I]));
	}
	return Line;
}

void UThalassaHudTooltipWidget::SetView(const FThalassaTooltipView& View)
{
	if (bHasView && View == Shown)
	{
		return;
	}
	// The same rows with another header / footer (a shop item's "NOT ENOUGH GOLD: 120 MORE" counts down with the
	// income): change those texts only. A rebuild every time made the panel blink (new widgets have no size until laid
	// out).
	FThalassaTooltipView SameRows = View;
	SameRows.HeaderText = Shown.HeaderText;
	SameRows.bHeaderWarning = Shown.bHeaderWarning;
	SameRows.FooterText = Shown.FooterText;
	SameRows.bFooterWarning = Shown.bFooterWarning;
	const bool bFooterKept = View.FooterText.IsEmpty() == Shown.FooterText.IsEmpty();
	const bool bRowsSame = bHasView && SameRows == Shown && bFooterKept;
	Shown = View;
	bHasView = true;
	if (bRowsSame)
	{
		ApplyHeader();
		ApplyFooter();
		return;
	}
	Rebuild();
}

void UThalassaHudTooltipWidget::ApplyHeader()
{
	if (TitleText && LevelText)
	{
		TitleText->SetText(FText::FromString(Shown.Title));
		LevelText->SetText(FText::FromString(Shown.HeaderText));
		LevelText->SetColorAndOpacity(FSlateColor(Shown.bHeaderWarning ? Style.TooltipWarningColor : Style.TooltipLevelColor));
	}
}

void UThalassaHudTooltipWidget::ApplyFooter()
{
	if (FooterBlock)
	{
		FooterBlock->SetText(FText::FromString(Shown.FooterText));
		FooterBlock->SetColorAndOpacity(FSlateColor(Shown.bFooterWarning ? Style.TooltipWarningColor : Style.TooltipHintColor));
	}
}

void UThalassaHudTooltipWidget::Rebuild()
{
	using namespace ThalassaWidgetLayout;
	if (!Body)
	{
		return;  // not set up
	}
	++RebuildCount;
	ApplyHeader();
	Body->ClearChildren();
	FooterBlock = nullptr;
	const FMargin Line(0.0f, 2.0f);
	const FMargin Section(0.0f, 7.0f);

	// Properties on one wrapping line, the way Dota lists them.
	UWrapBox* Properties = MakeWrapBox(FVector2D(14.0, 2.0));
	for (const FThalassaTooltipRow& Property : Shown.Properties)
	{
		Properties->AddChildToWrapBox(MakeRow(Property, Style.TooltipLabelColor, Style.TooltipCurrentValueColor));
	}
	Stack(Body, Properties, HAlign_Fill, Line);
	Stack(Body, MakeSeparator(), HAlign_Fill, Section);

	if (!Shown.Description.IsEmpty())
	{
		UTextBlock* Description = MakeText(Style.TooltipDescriptionFont, Style.TooltipDescriptionColor, Shown.Description);
		Description->SetWrapTextAt(ContentWidth());  // fixed, not the last frame's width (see MakeWrapBox)
		Stack(Body, Description, HAlign_Fill, FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	}
	for (const FThalassaTooltipRow& Value : Shown.Values)
	{
		Stack(Body, MakeRow(Value, Style.TooltipLabelColor, Style.TooltipValueColor), HAlign_Fill, Line);
	}

	if (!Shown.Cooldown.Values.IsEmpty() || !Shown.Mana.Values.IsEmpty())
	{
		Stack(Body, MakeSeparator(), HAlign_Fill, Section);
		UWrapBox* Costs = MakeWrapBox(FVector2D(18.0, 2.0));
		if (!Shown.Cooldown.Values.IsEmpty())
		{
			Costs->AddChildToWrapBox(MakeRow(Shown.Cooldown, Style.TooltipCooldownColor, Style.TooltipValueColor));
		}
		if (!Shown.Mana.Values.IsEmpty())
		{
			Costs->AddChildToWrapBox(MakeRow(Shown.Mana, Style.ManaColor, Style.TooltipValueColor));
		}
		Stack(Body, Costs, HAlign_Fill, Line);
	}
	if (!Shown.FooterText.IsEmpty())
	{
		const FLinearColor FooterColor = Shown.bFooterWarning ? Style.TooltipWarningColor : Style.TooltipHintColor;
		FooterBlock = MakeText(Style.TooltipFont, FooterColor, Shown.FooterText);
		FooterBlock->SetWrapTextAt(ContentWidth());
		Stack(Body, FooterBlock, HAlign_Left,
		      FMargin(0.0f, 6.0f, 0.0f, 0.0f));
	}
	ForceLayoutPrepass();  // sized this frame: the canvas places it without a frame of zero size
}

