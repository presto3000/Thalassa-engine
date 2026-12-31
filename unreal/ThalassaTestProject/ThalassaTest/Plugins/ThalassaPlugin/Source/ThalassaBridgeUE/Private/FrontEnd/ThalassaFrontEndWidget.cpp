#include "FrontEnd/ThalassaFrontEndWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/WidgetSwitcher.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"

#include "Core/ThalassaLog.h"
#include "FrontEnd/ThalassaFrontEndSubsystem.h"
#include "Presentation/ThalassaHudView.h"
#include "Presentation/ThalassaWidgetLayout.h"

#define LOCTEXT_NAMESPACE "ThalassaFrontEnd"

namespace ThalassaFrontEndText
{
	FText Duration(float Seconds)
	{
		return FText::FromString(ThalassaHud::FormatClock(FMath::Max(static_cast<double>(Seconds), 0.0)));
	}

	FText Outcome(EThalassaMatchOutcome Outcome)
	{
		switch (Outcome)
		{
		case EThalassaMatchOutcome::Victory: return LOCTEXT("Victory", "VICTORY");
		case EThalassaMatchOutcome::Defeat: return LOCTEXT("Defeat", "DEFEAT");
		case EThalassaMatchOutcome::Abandoned: break;
		}
		return LOCTEXT("Abandoned", "MATCH ABANDONED");
	}

	FText Mode(EThalassaMatchMode Mode)
	{
		return Mode == EThalassaMatchMode::Solo ? LOCTEXT("Solo", "SOLO") : LOCTEXT("FiveVsFive", "5 VS 5");
	}
}

// --- UThalassaFrontEndButton ---------------------------------------------------------------------------------------

void UThalassaFrontEndButton::SetHandler(TFunction<void()> InHandler)
{
	Handler = MoveTemp(InHandler);
	OnClicked.AddUniqueDynamic(this, &UThalassaFrontEndButton::HandleClicked);
}

void UThalassaFrontEndButton::Press() const
{
	if (Handler && GetIsEnabled())
	{
		Handler();
	}
}

void UThalassaFrontEndButton::HandleClicked()
{
	Press();
}

// --- UThalassaFrontEndWidget: tree ---------------------------------------------------------------------------------

bool UThalassaFrontEndWidget::Initialize()
{
	const bool bFirstInitialize = Super::Initialize();
	if (bFirstInitialize)
	{
		BuildTree();
	}
	return bFirstInitialize;
}

UTextBlock* UThalassaFrontEndWidget::MakeText(const FSlateFontInfo& Font, const FLinearColor& Color, const FText& Text)
{
	UTextBlock* Block = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
	Block->SetFont(Font);
	Block->SetColorAndOpacity(FSlateColor(Color));
	Block->SetShadowOffset(FVector2D(1.0, 1.0));
	Block->SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.8f));
	Block->SetText(Text);
	Block->SetVisibility(ESlateVisibility::HitTestInvisible);
	return Block;
}

UThalassaFrontEndButton* UThalassaFrontEndWidget::MakeButton(const FButtonStyle& ButtonStyle, UWidget* Content, TFunction<void()> Handler)
{
	UThalassaFrontEndButton* Made = WidgetTree->ConstructWidget<UThalassaFrontEndButton>(UThalassaFrontEndButton::StaticClass());
	Made->SetStyle(ButtonStyle);
	Made->SetContent(Content);
	Made->SetHandler(MoveTemp(Handler));
	return Made;
}

UThalassaFrontEndButton* UThalassaFrontEndWidget::MakeTextButton(const FButtonStyle& ButtonStyle, const FText& Label,
                                                                 TFunction<void()> Handler, UTextBlock** OutLabel)
{
	UTextBlock* Text = MakeText(Style.ButtonFont, Style.TextColor, Label);
	Text->SetJustification(ETextJustify::Center);
	if (OutLabel)
	{
		*OutLabel = Text;
	}
	return MakeButton(ButtonStyle, Text, MoveTemp(Handler));
}

UWidget* UThalassaFrontEndWidget::MakePanel(UWidget* Content, float Width)
{
	UBorder* Border = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	Border->SetBrush(Style.Panel);
	Border->SetPadding(Style.PanelPadding);
	Border->SetContent(Content);
	if (Width <= 0.0f)
	{
		return Border;
	}
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	Box->SetWidthOverride(Width);
	Box->AddChild(Border);
	return Box;
}

void UThalassaFrontEndWidget::BuildTree()
{
	using namespace ThalassaWidgetLayout;
	if (bBuilt || !WidgetTree)
	{
		return;
	}
	if (WidgetTree->RootWidget)
	{
		UE_LOG(LogThalassa, Warning, TEXT("%s: the front end builds its own tree; the designer content is replaced"), *GetClass()->GetName());
	}
	bBuilt = true;
	UOverlay* Root = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("FrontEndRoot"));
	WidgetTree->RootWidget = Root;
	UImage* Background = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Background"));
	Background->SetBrush(Style.Background);
	Overlay(Root, Background, HAlign_Fill, VAlign_Fill);
	Pages = WidgetTree->ConstructWidget<UWidgetSwitcher>(UWidgetSwitcher::StaticClass(), TEXT("Pages"));
	Overlay(Root, Pages, HAlign_Fill, VAlign_Fill);
	Pages->AddChild(BuildMenuPage());       // EThalassaFrontEndPage::Menu
	Pages->AddChild(BuildLobbyPage());      // ::Lobby
	Pages->AddChild(BuildPostMatchPage());  // ::PostMatch
}

UWidget* UThalassaFrontEndWidget::BuildMenuPage()
{
	using namespace ThalassaWidgetLayout;
	UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("MenuPage"));
	const float M = Style.ScreenMargin;

	UVerticalBox* TitleBlock = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Stack(TitleBlock, MakeText(Style.TitleFont, Style.AccentColor, Title), HAlign_Left);
	Stack(TitleBlock, MakeText(Style.TextFont, Style.LabelColor, Subtitle), HAlign_Left);
	if (UCanvasPanelSlot* TitleSlot = Canvas->AddChildToCanvas(TitleBlock))
	{
		TitleSlot->SetAnchors(FAnchors(0.0f, 0.0f));
		TitleSlot->SetPosition(FVector2D(M, M));
		TitleSlot->SetAutoSize(true);
	}

	UVerticalBox* Side = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("SidePanels"));
	Stack(Side, BuildServerPanel(), HAlign_Fill, FMargin(0.0f, 0.0f, 0.0f, 16.0f));
	Stack(Side, BuildReplayPanel(), HAlign_Fill);
	if (UCanvasPanelSlot* SideSlot = Canvas->AddChildToCanvas(Side))
	{
		SideSlot->SetAnchors(FAnchors(1.0f, 0.0f));
		SideSlot->SetAlignment(FVector2D(1.0, 0.0));
		SideSlot->SetPosition(FVector2D(-M, M));
		SideSlot->SetAutoSize(true);
	}

	// Bottom center: the mode choice, the one button, the message.
	UVerticalBox* Play = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PlayBlock"));
	UHorizontalBox* Modes = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	const auto ModeButton = [this](EThalassaMatchMode Mode)
	{
		USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		Box->SetWidthOverride(Style.ModeButtonSize.X);
		Box->SetHeightOverride(Style.ModeButtonSize.Y);
		UThalassaFrontEndButton* Button = MakeTextButton(Style.Button, ThalassaFrontEndText::Mode(Mode), [this, Mode]() { ClickMode(Mode); });
		Box->AddChild(Button);
		return TPair<UWidget*, UThalassaFrontEndButton*>(Box, Button);
	};
	const TPair<UWidget*, UThalassaFrontEndButton*> Solo = ModeButton(EThalassaMatchMode::Solo);
	const TPair<UWidget*, UThalassaFrontEndButton*> Five = ModeButton(EThalassaMatchMode::FiveVsFive);
	SoloButton = Solo.Value;
	FiveVsFiveButton = Five.Value;
	Row(Modes, Solo.Key, VAlign_Center, FMargin(0.0f, 0.0f, 8.0f, 0.0f));
	Row(Modes, Five.Key, VAlign_Center);
	Stack(Play, Modes, HAlign_Center, FMargin(0.0f, 0.0f, 0.0f, 12.0f));

	USizeBox* PlayBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	PlayBox->SetWidthOverride(Style.PlayButtonSize.X);
	PlayBox->SetHeightOverride(Style.PlayButtonSize.Y);
	UTextBlock* Label = nullptr;
	PlayButton = MakeTextButton(Style.PrimaryButton, LOCTEXT("FindMatch", "FIND MATCH"), [this]() { ClickPlay(); }, &Label);
	PlayLabel = Label;
	PlayBox->AddChild(PlayButton);
	Stack(Play, PlayBox, HAlign_Center);
	MessageText = MakeText(Style.TextFont, Style.WarningColor);
	MessageText->SetJustification(ETextJustify::Center);
	MessageText->SetAutoWrapText(true);
	Stack(Play, MessageText, HAlign_Center, FMargin(0.0f, 10.0f, 0.0f, 0.0f));
	if (UCanvasPanelSlot* PlaySlot = Canvas->AddChildToCanvas(Play))
	{
		PlaySlot->SetAnchors(FAnchors(0.5f, 1.0f));
		PlaySlot->SetAlignment(FVector2D(0.5, 1.0));
		PlaySlot->SetPosition(FVector2D(0.0, -M * 2.0f));
		PlaySlot->SetAutoSize(true);
	}
	return Canvas;
}

UWidget* UThalassaFrontEndWidget::BuildServerPanel()
{
	using namespace ThalassaWidgetLayout;
	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ServerPanel"));
	UHorizontalBox* Header = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	UHorizontalBoxSlot* TitleSlot = Row(Header, MakeText(Style.HeadingFont, Style.TextColor, LOCTEXT("Server", "SERVER")), VAlign_Center);
	TitleSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	Row(Header, MakeTextButton(Style.Button, LOCTEXT("Check", "CHECK"), [this]()
	{
		if (UThalassaFrontEndSubsystem* FrontEnd = GetFrontEnd())
		{
			FrontEnd->CheckServerNow();
		}
	}), VAlign_Center);
	Stack(Column, Header, HAlign_Fill, FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	ServerStateText = MakeText(Style.HeadingFont, Style.LabelColor, LOCTEXT("Checking", "CHECKING..."));
	Stack(Column, ServerStateText, HAlign_Left);
	ServerDetailText = MakeText(Style.SmallFont, Style.LabelColor);
	Stack(Column, ServerDetailText, HAlign_Left, FMargin(0.0f, 4.0f, 0.0f, 0.0f));
	return MakePanel(Column, Style.SidePanelWidth);
}

UWidget* UThalassaFrontEndWidget::BuildReplayPanel()
{
	using namespace ThalassaWidgetLayout;
	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ReplayPanel"));
	Stack(Column, MakeText(Style.HeadingFont, Style.TextColor, LOCTEXT("Replays", "REPLAYS")), HAlign_Left, FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	NoReplaysText = MakeText(Style.SmallFont, Style.LabelColor, LOCTEXT("NoReplays", "No replays yet: finish a match to record one."));
	Stack(Column, NoReplaysText, HAlign_Left);
	USizeBox* ListBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	ListBox->SetMaxDesiredHeight(Style.ReplayListHeight);
	ReplayList = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("ReplayList"));
	ListBox->AddChild(ReplayList);
	Stack(Column, ListBox, HAlign_Fill);
	return MakePanel(Column, Style.SidePanelWidth);
}

UWidget* UThalassaFrontEndWidget::BuildLobbyPage()
{
	using namespace ThalassaWidgetLayout;
	UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("LobbyPage"));
	const float M = Style.ScreenMargin;

	UVerticalBox* Head = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Stack(Head, MakeText(Style.TitleFont, Style.AccentColor, LOCTEXT("ChooseHero", "CHOOSE YOUR HERO")), HAlign_Center);
	LobbyModeText = MakeText(Style.TextFont, Style.LabelColor);
	Stack(Head, LobbyModeText, HAlign_Center);
	if (UCanvasPanelSlot* HeadSlot = Canvas->AddChildToCanvas(Head))
	{
		HeadSlot->SetAnchors(FAnchors(0.5f, 0.0f));
		HeadSlot->SetAlignment(FVector2D(0.5, 0.0));
		HeadSlot->SetPosition(FVector2D(0.0, M));
		HeadSlot->SetAutoSize(true);
	}

	HeroCardRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("HeroCards"));
	if (UCanvasPanelSlot* CardSlot = Canvas->AddChildToCanvas(HeroCardRow))
	{
		CardSlot->SetAnchors(FAnchors(0.5f, 0.5f));
		CardSlot->SetAlignment(FVector2D(0.5, 0.5));
		CardSlot->SetAutoSize(true);
	}

	// The teams and their picks (left), Dota's lobby list.
	UVerticalBox* Teams = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Teams"));
	for (int32 Team = 0; Team < 2; ++Team)
	{
		Stack(Teams, MakeText(Style.HeadingFont, TeamColor(Team), Team == 0 ? LOCTEXT("Radiant", "RADIANT") : LOCTEXT("Dire", "DIRE")),
		      HAlign_Left, FMargin(0.0f, Team == 0 ? 0.0f : 14.0f, 0.0f, 4.0f));
		UTextBlock* Names = MakeText(Style.TextFont, Style.TextColor);
		TeamTexts.Add(Names);
		Stack(Teams, Names, HAlign_Left);
	}
	if (UCanvasPanelSlot* TeamSlot = Canvas->AddChildToCanvas(MakePanel(Teams, Style.SidePanelWidth * 0.75f)))
	{
		TeamSlot->SetAnchors(FAnchors(0.0f, 0.5f));
		TeamSlot->SetAlignment(FVector2D(0.0, 0.5));
		TeamSlot->SetPosition(FVector2D(M, 0.0));
		TeamSlot->SetAutoSize(true);
	}

	UHorizontalBox* Buttons = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	Row(Buttons, MakeTextButton(Style.Button, LOCTEXT("Leave", "LEAVE"), [this]() { ClickLeaveLobby(); }), VAlign_Center,
	    FMargin(0.0f, 0.0f, 16.0f, 0.0f));
	USizeBox* StartBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	StartBox->SetWidthOverride(Style.PlayButtonSize.X);
	StartBox->SetHeightOverride(Style.PlayButtonSize.Y);
	UTextBlock* StartText = nullptr;
	StartButton = MakeTextButton(Style.PrimaryButton, LOCTEXT("StartMatch", "START MATCH"), [this]() { ClickStart(); }, &StartText);
	StartLabel = StartText;
	StartBox->AddChild(StartButton);
	Row(Buttons, StartBox, VAlign_Center);
	if (UCanvasPanelSlot* ButtonSlot = Canvas->AddChildToCanvas(Buttons))
	{
		ButtonSlot->SetAnchors(FAnchors(0.5f, 1.0f));
		ButtonSlot->SetAlignment(FVector2D(0.5, 1.0));
		ButtonSlot->SetPosition(FVector2D(0.0, -M * 2.0f));
		ButtonSlot->SetAutoSize(true);
	}
	return Canvas;
}

UWidget* UThalassaFrontEndWidget::BuildPostMatchPage()
{
	using namespace ThalassaWidgetLayout;
	UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("PostMatchPage"));
	const float M = Style.ScreenMargin;

	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	OutcomeText = MakeText(Style.TitleFont, Style.TextColor);
	Stack(Column, OutcomeText, HAlign_Center);
	OutcomeDetailText = MakeText(Style.TextFont, Style.LabelColor);
	Stack(Column, OutcomeDetailText, HAlign_Center, FMargin(0.0f, 4.0f, 0.0f, 20.0f));
	Scoreboard = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Scoreboard"));
	Stack(Column, MakePanel(Scoreboard), HAlign_Center);
	USizeBox* ContinueBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	ContinueBox->SetWidthOverride(Style.PlayButtonSize.X);
	ContinueBox->SetHeightOverride(Style.PlayButtonSize.Y);
	ContinueBox->AddChild(MakeTextButton(Style.PrimaryButton, LOCTEXT("Continue", "CONTINUE"), [this]() { ClickContinue(); }));
	Stack(Column, ContinueBox, HAlign_Center, FMargin(0.0f, 24.0f, 0.0f, 0.0f));
	if (UCanvasPanelSlot* ColumnSlot = Canvas->AddChildToCanvas(Column))
	{
		ColumnSlot->SetAnchors(FAnchors(0.5f, 0.0f));
		ColumnSlot->SetAlignment(FVector2D(0.5, 0.0));
		ColumnSlot->SetPosition(FVector2D(0.0, M * 2.0f));
		ColumnSlot->SetAutoSize(true);
	}
	return Canvas;
}

// --- Refresh -------------------------------------------------------------------------------------------------------

UThalassaFrontEndSubsystem* UThalassaFrontEndWidget::GetFrontEnd() const
{
	if (FrontEndOverride.IsValid())
	{
		return FrontEndOverride.Get();
	}
	const UGameInstance* GameInstance = GetGameInstance();
	return GameInstance ? GameInstance->GetSubsystem<UThalassaFrontEndSubsystem>() : nullptr;
}

void UThalassaFrontEndWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	Refresh(GetFrontEnd());
}

void UThalassaFrontEndWidget::Refresh(const UThalassaFrontEndSubsystem* FrontEnd)
{
	if (!FrontEnd || !bBuilt)
	{
		return;
	}
	switch (FrontEnd->GetState())
	{
	case EThalassaFrontEndState::Lobby:
		Page = EThalassaFrontEndPage::Lobby;
		RefreshLobby(*FrontEnd);
		break;
	case EThalassaFrontEndState::PostMatch:
		Page = EThalassaFrontEndPage::PostMatch;
		RefreshPostMatch(*FrontEnd);
		break;
	default:  // Menu, Searching (and the moments a match or replay level is being opened)
		Page = EThalassaFrontEndPage::Menu;
		RefreshMenu(*FrontEnd);
		break;
	}
	Pages->SetActiveWidgetIndex(static_cast<int32>(Page));
}

void UThalassaFrontEndWidget::RefreshMenu(const UThalassaFrontEndSubsystem& FrontEnd)
{
	const bool bSearching = FrontEnd.GetState() == EThalassaFrontEndState::Searching;
	const bool bSolo = FrontEnd.GetMode() == EThalassaMatchMode::Solo;
	const int32 ModeLook = (bSolo ? 1 : 0) | (bSearching ? 2 : 0);
	if (ModeLook != ShownModeLook)  // restyling every frame would invalidate the buttons every frame
	{
		ShownModeLook = ModeLook;
		SoloButton->SetStyle(bSolo ? Style.SelectedButton : Style.Button);
		FiveVsFiveButton->SetStyle(bSolo ? Style.Button : Style.SelectedButton);
		SoloButton->SetIsEnabled(!bSearching);
		FiveVsFiveButton->SetIsEnabled(!bSearching);
	}
	const int32 Needed = FrontEnd.GetPlayersNeeded();
	PlayLabel->SetText(bSearching && Needed > 0
		? FText::Format(LOCTEXT("SearchingOnline", "SEARCHING {0}   {1}/{2}   CANCEL"), ThalassaFrontEndText::Duration(FrontEnd.GetSearchSeconds()),
		                FMath::Min(FrontEnd.GetPlayersWaiting(), Needed), Needed)
		: bSearching
		? FText::Format(LOCTEXT("Searching", "SEARCHING {0}   CANCEL"), ThalassaFrontEndText::Duration(FrontEnd.GetSearchSeconds()))
		: LOCTEXT("FindMatch", "FIND MATCH"));
	MessageText->SetText(FrontEnd.GetMessage());
	RefreshServer(FrontEnd);
	RefreshReplays(FrontEnd);
}

void UThalassaFrontEndWidget::RefreshServer(const UThalassaFrontEndSubsystem& FrontEnd)
{
	const FThalassaServerStatus& Status = FrontEnd.GetServerStatus();
	FText State;
	FLinearColor Color = Style.LabelColor;
	switch (Status.State)
	{
	case EThalassaServerState::Online:
		State = LOCTEXT("Online", "ONLINE");
		Color = Style.OnlineColor;
		break;
	case EThalassaServerState::Incompatible:
		State = LOCTEXT("Incompatible", "INCOMPATIBLE");
		Color = Style.IncompatibleColor;
		break;
	case EThalassaServerState::Offline:
		State = LOCTEXT("Offline", "OFFLINE");
		Color = Style.OfflineColor;
		break;
	case EThalassaServerState::Unknown:
		State = LOCTEXT("Checking", "CHECKING...");
		break;
	}
	ServerStateText->SetText(State);
	ServerStateText->SetColorAndOpacity(FSlateColor(Color));

	FString Detail = Status.Address;
	if (Status.State == EThalassaServerState::Online || Status.State == EThalassaServerState::Incompatible)
	{
		Detail += FString::Printf(TEXT("   ping %.0f ms"), Status.PingMs);
	}
	if (Status.State == EThalassaServerState::Online)
	{
		Detail += FString::Printf(TEXT("\n%d players in %d matches, %d searching   up %s"), Status.Players, Status.Matches, Status.Searching,
		                          *ThalassaFrontEndText::Duration(Status.UptimeSeconds).ToString());
	}
	else if (Status.State == EThalassaServerState::Incompatible)
	{
		Detail += Status.ServerProtocol != Status.ClientProtocol
			? FString::Printf(TEXT("\nprotocol %d, this game %d: rebuild one side"), Status.ServerProtocol, Status.ClientProtocol)
			: FString(TEXT("\nother game data (units, abilities): rebuild one side"));
	}
	else if (Status.State == EThalassaServerState::Offline)
	{
		Detail += Status.Error.IsEmpty() ? FString(TEXT("\nno answer: Solo works without the server")) : TEXT("\n") + Status.Error;
	}
	ServerDetailText->SetText(FText::FromString(Detail));
}

void UThalassaFrontEndWidget::RefreshReplays(const UThalassaFrontEndSubsystem& FrontEnd)
{
	using namespace ThalassaWidgetLayout;
	const TArray<FThalassaReplayEntry>& Replays = FrontEnd.GetReplays();
	TArray<FString> Names;
	for (const FThalassaReplayEntry& Entry : Replays)
	{
		Names.Add(Entry.Name);
	}
	NoReplaysText->SetVisibility(ShownIf(Replays.IsEmpty()));
	if (Names == ShownReplayNames)
	{
		return;
	}
	ShownReplayNames = Names;
	ReplayList->ClearChildren();
	ReplayButtons.Reset();
	for (int32 I = 0; I < Replays.Num(); ++I)
	{
		const FThalassaReplayEntry& Entry = Replays[I];
		UHorizontalBox* Line = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
		UVerticalBox* Texts = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
		FText Headline = FText::FromString(Entry.Name);
		FLinearColor HeadColor = Style.TextColor;
		FString Info = Entry.Modified.ToString(TEXT("%Y-%m-%d %H:%M"));
		if (Entry.bHasSummary)
		{
			const FThalassaMatchSummary& S = Entry.Summary;
			const FThalassaMatchPlayerResult* Me = S.Players.FindByPredicate([](const FThalassaMatchPlayerResult& P) { return P.bLocal; });
			Headline = FText::Format(LOCTEXT("ReplayHeadline", "{0}  {1}"), ThalassaFrontEndText::Outcome(S.Outcome),
			                         Me ? GetHeroName(Me->HeroDefId) : FText::GetEmpty());
			HeadColor = S.Outcome == EThalassaMatchOutcome::Victory ? Style.VictoryColor
				: S.Outcome == EThalassaMatchOutcome::Defeat ? Style.DefeatColor : Style.TextColor;
			Info += FString::Printf(TEXT("   %s   %s"), *ThalassaFrontEndText::Mode(S.Mode).ToString(),
			                        *ThalassaFrontEndText::Duration(S.DurationSeconds).ToString());
		}
		else
		{
			Info += FString::Printf(TEXT("   %lld KB"), Entry.SizeBytes / 1024);
		}
		Stack(Texts, MakeText(Style.TextFont, HeadColor, Headline), HAlign_Left);
		Stack(Texts, MakeText(Style.SmallFont, Style.LabelColor, FText::FromString(Info)), HAlign_Left);
		Row(Line, Texts, VAlign_Center)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		UThalassaFrontEndButton* Watch = MakeTextButton(Style.Button, LOCTEXT("Watch", "WATCH"), [this, I]() { ClickWatch(I); });
		ReplayButtons.Add(Watch);
		Row(Line, Watch, VAlign_Center, FMargin(8.0f, 0.0f, 0.0f, 0.0f));
		ReplayList->AddChild(Line);
		if (UScrollBoxSlot* LineSlot = Cast<UScrollBoxSlot>(Line->Slot))
		{
			LineSlot->SetPadding(FMargin(0.0f, 3.0f));
		}
	}
}

void UThalassaFrontEndWidget::RebuildHeroCards(const UThalassaFrontEndSubsystem& FrontEnd)
{
	using namespace ThalassaWidgetLayout;
	HeroCardRow->ClearChildren();
	HeroCards.Reset();
	HeroCardIds.Reset();
	for (const FThalassaUnitDefInfo& Hero : FrontEnd.GetHeroPool())
	{
		const int32 Id = Hero.DefId;
		USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		Box->SetWidthOverride(Style.HeroCardSize.X);
		Box->SetHeightOverride(Style.HeroCardSize.Y);
		UVerticalBox* Card = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
		const TObjectPtr<UTexture2D>* Portrait = HeroPortraits.Find(Id);
		if (Portrait && *Portrait)
		{
			UImage* Picture = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
			Picture->SetBrushFromTexture(*Portrait);
			Picture->SetVisibility(ESlateVisibility::HitTestInvisible);
			Stack(Card, Picture, HAlign_Fill)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		else
		{
			UTextBlock* Initials = MakeText(Style.TitleFont, Style.AccentColor,
			                                FText::FromString(ThalassaHud::Initials(GetHeroName(Id).ToString())));
			UVerticalBoxSlot* InitialsSlot = Stack(Card, Initials, HAlign_Center);
			InitialsSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			InitialsSlot->SetVerticalAlignment(VAlign_Center);
		}
		Stack(Card, MakeText(Style.ButtonFont, Style.TextColor, GetHeroName(Id)), HAlign_Center, FMargin(0.0f, 6.0f, 0.0f, 0.0f));
		Box->AddChild(Card);
		UThalassaFrontEndButton* Button = MakeButton(Style.Button, Box, [this, Id]() { ClickHero(Id); });
		Row(HeroCardRow, Button, VAlign_Center, FMargin(10.0f, 0.0f));
		HeroCards.Add(Button);
		HeroCardIds.Add(Id);
	}
}

void UThalassaFrontEndWidget::RefreshLobby(const UThalassaFrontEndSubsystem& FrontEnd)
{
	if (HeroCards.Num() != FrontEnd.GetHeroPool().Num())
	{
		RebuildHeroCards(FrontEnd);
	}
	const FThalassaMatchSetup& Lobby = FrontEnd.GetLobby();
	// Only when a pick, a seat or the mode changed: setting styles and texts every frame invalidates them every frame.
	const int32 SecondsLeft = Lobby.bOnline ? FMath::CeilToInt32(FrontEnd.GetPickSecondsLeft()) : 0;
	FString Signature = FString::Printf(TEXT("%d:%d:%d"), static_cast<int32>(Lobby.Mode), HeroCards.Num(), SecondsLeft);
	for (const FThalassaLobbyPlayer& P : Lobby.Players)
	{
		Signature += FString::Printf(TEXT("|%d,%d,%d,%d,%d,%s"), P.PlayerId, P.Team, P.HeroDefId, P.bLocked ? 1 : 0, P.bLocal ? 1 : 0, *P.Name);
	}
	if (Signature == ShownLobby)
	{
		return;
	}
	ShownLobby = MoveTemp(Signature);
	const FThalassaLobbyPlayer* Me = Lobby.FindLocalPlayer();
	for (int32 I = 0; I < HeroCards.Num(); ++I)
	{
		const int32 Id = HeroCardIds[I];
		const bool bMine = Me && Me->HeroDefId == Id;
		const bool bTaken = Lobby.bUniqueHeroes && Lobby.Players.ContainsByPredicate([Id](const FThalassaLobbyPlayer& P) { return !P.bLocal && P.HeroDefId == Id; });
		HeroCards[I]->SetStyle(bMine ? Style.SelectedButton : Style.Button);
		HeroCards[I]->SetIsEnabled(!bTaken && !(Me && Me->bLocked && !bMine));
	}
	LobbyModeText->SetText(Lobby.Mode == EThalassaMatchMode::Solo
		? LOCTEXT("SoloLobby", "SOLO: you against the map's creeps and towers, no opponents")
		: FText::Format(LOCTEXT("TeamLobby", "{0} VS {0}   {1} s to pick"), Lobby.Players.Num() / 2, SecondsLeft));
	const bool bLocked = Me && Me->bLocked;
	StartLabel->SetText(!Lobby.bOnline ? LOCTEXT("StartMatch", "START MATCH")
		: bLocked ? LOCTEXT("Locked", "WAITING FOR THE OTHERS") : LOCTEXT("LockIn", "LOCK IN"));
	for (int32 Team = 0; Team < TeamTexts.Num(); ++Team)
	{
		TArray<FString> Lines;
		for (const FThalassaLobbyPlayer& P : Lobby.Players)
		{
			if (P.Team == Team)
			{
				Lines.Add(FString::Printf(TEXT("%s%s   %s%s"), *P.Name, P.bLocal ? TEXT(" (you)") : TEXT(""),
				                          P.HeroDefId ? *GetHeroName(P.HeroDefId).ToString() : TEXT("picking..."),
				                          Lobby.bOnline && P.HeroDefId && !P.bLocked ? TEXT("?") : TEXT("")));
			}
		}
		TeamTexts[Team]->SetText(Lines.IsEmpty() ? LOCTEXT("NoPlayers", "-") : FText::FromString(FString::Join(Lines, TEXT("\n"))));
	}
	StartButton->SetIsEnabled(FrontEnd.CanStartMatch());
}

UWidget* UThalassaFrontEndWidget::MakeScoreboardRow(const TArray<FText>& Cells, const FLinearColor& Color, const FSlateFontInfo& Font)
{
	using namespace ThalassaWidgetLayout;
	static const float Widths[] = {200.0f, 160.0f, 70.0f, 60.0f, 60.0f, 70.0f, 70.0f, 100.0f};
	UHorizontalBox* Line = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	for (int32 I = 0; I < Cells.Num() && I < static_cast<int32>(UE_ARRAY_COUNT(Widths)); ++I)
	{
		USizeBox* Cell = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		Cell->SetWidthOverride(Widths[I]);
		Cell->AddChild(MakeText(Font, Color, Cells[I]));
		Row(Line, Cell, VAlign_Center);
	}
	return Line;
}

void UThalassaFrontEndWidget::RebuildScoreboard(const FThalassaMatchSummary& Summary)
{
	using namespace ThalassaWidgetLayout;
	Scoreboard->ClearChildren();
	ScoreboardRows = 0;
	Stack(Scoreboard, MakeScoreboardRow({LOCTEXT("ColPlayer", "PLAYER"), LOCTEXT("ColHero", "HERO"), LOCTEXT("ColLevel", "LEVEL"),
	                                     LOCTEXT("ColKills", "K"), LOCTEXT("ColDeaths", "D"), LOCTEXT("ColLastHits", "LH"),
	                                     LOCTEXT("ColDenies", "DN"), LOCTEXT("ColGold", "GOLD")},
	                                    Style.LabelColor, Style.SmallFont),
	      HAlign_Left, FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	for (const FThalassaMatchPlayerResult& P : Summary.Players)
	{
		const FText Name = FText::FromString(P.bLocal ? P.Name + TEXT(" (you)") : P.Name);
		Stack(Scoreboard, MakeScoreboardRow({Name, GetHeroName(P.HeroDefId), FText::AsNumber(P.Level), FText::AsNumber(P.Kills),
		                                     FText::AsNumber(P.Deaths), FText::AsNumber(P.LastHits), FText::AsNumber(P.Denies),
		                                     FText::AsNumber(P.GoldEarned)},
		                                    TeamColor(P.Team), Style.TextFont),
		      HAlign_Left, FMargin(0.0f, 2.0f));
		++ScoreboardRows;
	}
}

void UThalassaFrontEndWidget::RefreshPostMatch(const UThalassaFrontEndSubsystem& FrontEnd)
{
	const FThalassaMatchSummary& Summary = FrontEnd.GetLastSummary();
	if (Summary.EndedAt == ShownSummaryTime && ScoreboardRows == Summary.Players.Num())
	{
		return;
	}
	ShownSummaryTime = Summary.EndedAt;
	OutcomeText->SetText(ThalassaFrontEndText::Outcome(Summary.Outcome));
	OutcomeText->SetColorAndOpacity(FSlateColor(Summary.Outcome == EThalassaMatchOutcome::Victory ? Style.VictoryColor
		: Summary.Outcome == EThalassaMatchOutcome::Defeat ? Style.DefeatColor : Style.TextColor));
	const FText Replay = Summary.ReplayName.IsEmpty() ? LOCTEXT("NoReplaySaved", "replay not saved")
	                                                  : FText::Format(LOCTEXT("ReplaySaved", "replay {0}"), FText::FromString(Summary.ReplayName));
	OutcomeDetailText->SetText(FText::Format(LOCTEXT("OutcomeDetail", "{0}   {1}   {2}"), ThalassaFrontEndText::Mode(Summary.Mode),
	                                         ThalassaFrontEndText::Duration(Summary.DurationSeconds), Replay));
	RebuildScoreboard(Summary);
}

FLinearColor UThalassaFrontEndWidget::TeamColor(int32 Team) const
{
	return Style.TeamColors.IsValidIndex(Team) ? Style.TeamColors[Team] : Style.TextColor;
}

// --- Queries for tests ---------------------------------------------------------------------------------------------

FText UThalassaFrontEndWidget::GetPlayButtonText() const { return PlayLabel ? PlayLabel->GetText() : FText::GetEmpty(); }
FText UThalassaFrontEndWidget::GetServerStateText() const { return ServerStateText ? ServerStateText->GetText() : FText::GetEmpty(); }
FText UThalassaFrontEndWidget::GetMessageText() const { return MessageText ? MessageText->GetText() : FText::GetEmpty(); }
FText UThalassaFrontEndWidget::GetOutcomeText() const { return OutcomeText ? OutcomeText->GetText() : FText::GetEmpty(); }
FText UThalassaFrontEndWidget::GetStartButtonText() const { return StartLabel ? StartLabel->GetText() : FText::GetEmpty(); }
bool UThalassaFrontEndWidget::IsStartEnabled() const { return StartButton && StartButton->GetIsEnabled(); }

FText UThalassaFrontEndWidget::GetHeroName(int32 HeroDefId) const
{
	if (const FText* Name = HeroDisplayNames.Find(HeroDefId))
	{
		return *Name;
	}
	for (const FThalassaUnitDefInfo& Def : ThalassaSimQueries::GetHeroPool())
	{
		if (Def.DefId == HeroDefId)
		{
			return FText::FromString(ThalassaHud::TitleCase(Def.Name));  // "wizard" -> "Wizard"
		}
	}
	return FText::AsNumber(HeroDefId);
}

// --- Clicks --------------------------------------------------------------------------------------------------------

void UThalassaFrontEndWidget::ClickMode(EThalassaMatchMode Mode)
{
	if (UThalassaFrontEndSubsystem* FrontEnd = GetFrontEnd())
	{
		FrontEnd->SetMode(Mode);
	}
}

void UThalassaFrontEndWidget::ClickPlay()
{
	if (UThalassaFrontEndSubsystem* FrontEnd = GetFrontEnd())
	{
		if (FrontEnd->GetState() == EThalassaFrontEndState::Searching)
		{
			FrontEnd->CancelSearch();
		}
		else
		{
			(void)FrontEnd->StartSearch();
		}
	}
}

void UThalassaFrontEndWidget::ClickHero(int32 HeroDefId)
{
	if (UThalassaFrontEndSubsystem* FrontEnd = GetFrontEnd())
	{
		(void)FrontEnd->PickHero(HeroDefId);
	}
}

void UThalassaFrontEndWidget::ClickStart()
{
	if (UThalassaFrontEndSubsystem* FrontEnd = GetFrontEnd())
	{
		(void)FrontEnd->StartMatch();
	}
}

void UThalassaFrontEndWidget::ClickLeaveLobby()
{
	if (UThalassaFrontEndSubsystem* FrontEnd = GetFrontEnd())
	{
		FrontEnd->LeaveLobby();
	}
}

void UThalassaFrontEndWidget::ClickContinue()
{
	if (UThalassaFrontEndSubsystem* FrontEnd = GetFrontEnd())
	{
		FrontEnd->ReturnToMenu();
	}
}

void UThalassaFrontEndWidget::ClickWatch(int32 ReplayIndex)
{
	UThalassaFrontEndSubsystem* FrontEnd = GetFrontEnd();
	if (FrontEnd && FrontEnd->GetReplays().IsValidIndex(ReplayIndex))
	{
		(void)FrontEnd->WatchReplay(FrontEnd->GetReplays()[ReplayIndex].Name);
	}
}

#undef LOCTEXT_NAMESPACE
