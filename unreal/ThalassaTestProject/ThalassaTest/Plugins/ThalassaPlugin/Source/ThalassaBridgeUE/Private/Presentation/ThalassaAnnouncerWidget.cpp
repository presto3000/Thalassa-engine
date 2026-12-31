#include "Presentation/ThalassaAnnouncerWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"
#include "Styling/CoreStyle.h"

#include "Core/ThalassaLog.h"
#include "Core/ThalassaSimQueries.h"
#include "Core/ThalassaSimSource.h"
#include "Presentation/ThalassaHudView.h"
#include "Presentation/ThalassaWidgetLayout.h"

FThalassaAnnouncerStyle::FThalassaAnnouncerStyle()
{
	Background.TintColor = FSlateColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.55f));
	TitleFont = FCoreStyle::GetDefaultFontStyle("Bold", 44);
	TitleFont.OutlineSettings.OutlineSize = 2;
	NameFont = FCoreStyle::GetDefaultFontStyle("Bold", 18);
	Separator = FText::FromString(TEXT("  >  "));
}

UThalassaAnnouncerWidget::UThalassaAnnouncerWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Dota's calls with a color per tier: first blood red, multi-kills from orange to red, streaks from cyan through
	// violet to gold, a shutdown gold (it pays in Dota).
	const auto Set = [this](EThalassaAnnouncement Kind, const FLinearColor& Color)
	{
		FThalassaAnnouncementLook& Look = Looks.Add(Kind);
		Look.Title = ThalassaAnnouncer::DefaultTitle(Kind);
		Look.Color = Color;
	};
	Set(EThalassaAnnouncement::FirstBlood, FLinearColor(1.0f, 0.12f, 0.08f));
	Set(EThalassaAnnouncement::DoubleKill, FLinearColor(1.0f, 0.62f, 0.15f));
	Set(EThalassaAnnouncement::TripleKill, FLinearColor(1.0f, 0.48f, 0.1f));
	Set(EThalassaAnnouncement::UltraKill, FLinearColor(1.0f, 0.32f, 0.06f));
	Set(EThalassaAnnouncement::Rampage, FLinearColor(1.0f, 0.12f, 0.04f));
	Set(EThalassaAnnouncement::KillingSpree, FLinearColor(0.3f, 0.85f, 1.0f));
	Set(EThalassaAnnouncement::Dominating, FLinearColor(0.35f, 0.6f, 1.0f));
	Set(EThalassaAnnouncement::MegaKill, FLinearColor(0.55f, 0.42f, 1.0f));
	Set(EThalassaAnnouncement::Unstoppable, FLinearColor(0.75f, 0.32f, 1.0f));
	Set(EThalassaAnnouncement::WickedSick, FLinearColor(0.95f, 0.25f, 0.9f));
	Set(EThalassaAnnouncement::MonsterKill, FLinearColor(1.0f, 0.28f, 0.55f));
	Set(EThalassaAnnouncement::Godlike, FLinearColor(1.0f, 0.72f, 0.12f));
	Set(EThalassaAnnouncement::BeyondGodlike, FLinearColor(1.0f, 0.86f, 0.35f));
	Set(EThalassaAnnouncement::Shutdown, FLinearColor(1.0f, 0.78f, 0.2f));
}

bool UThalassaAnnouncerWidget::Initialize()
{
	const bool bFirstInitialize = Super::Initialize();
	if (bFirstInitialize)
	{
		SetIsFocusable(false);
		BuildTree();
	}
	return bFirstInitialize;
}

UTextBlock* UThalassaAnnouncerWidget::MakeText(const FSlateFontInfo& Font) const
{
	UTextBlock* Text = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
	Text->SetFont(Font);
	Text->SetShadowOffset(FVector2D(2.0, 2.0));
	Text->SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.85f));
	Text->SetVisibility(ESlateVisibility::HitTestInvisible);
	return Text;
}

void UThalassaAnnouncerWidget::BuildTree()
{
	using namespace ThalassaWidgetLayout;
	if (bBuilt || !WidgetTree)
	{
		return;
	}
	if (WidgetTree->RootWidget)
	{
		UE_LOG(LogThalassa, Warning, TEXT("%s: the announcer builds its own tree; the designer content is replaced"),
		       *GetClass()->GetName());
	}
	bBuilt = true;
	Root = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("AnnouncerRoot"));
	Root->SetVisibility(ESlateVisibility::HitTestInvisible);  // never takes a click from the world
	WidgetTree->RootWidget = Root;

	Banner = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("Banner"));
	Banner->SetBrush(Style.Background);
	Banner->SetPadding(Style.Padding);
	Banner->SetHorizontalAlignment(HAlign_Center);
	Banner->SetRenderTransformPivot(FVector2D(0.5, 0.5));  // pops in from its center
	if (UCanvasPanelSlot* BannerSlot = Root->AddChildToCanvas(Banner))
	{
		BannerSlot->SetAnchors(FAnchors(0.5f, Style.TopFraction));
		BannerSlot->SetAlignment(FVector2D(0.5, 0.5));
		BannerSlot->SetPosition(FVector2D::ZeroVector);
		BannerSlot->SetAutoSize(true);
	}

	UVerticalBox* Lines = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Lines"));
	Banner->SetContent(Lines);
	TitleText = MakeText(Style.TitleFont);
	TitleText->SetJustification(ETextJustify::Center);
	Stack(Lines, TitleText, HAlign_Center);

	UHorizontalBox* Names = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("Names"));
	Stack(Lines, Names, HAlign_Center, FMargin(0.0f, 2.0f, 0.0f, 0.0f));
	KillerText = MakeText(Style.NameFont);
	SeparatorText = MakeText(Style.NameFont);
	SeparatorText->SetText(Style.Separator);
	SeparatorText->SetColorAndOpacity(FSlateColor(Style.SeparatorColor));
	VictimText = MakeText(Style.NameFont);
	Row(Names, KillerText, VAlign_Center);
	Row(Names, SeparatorText, VAlign_Center);
	Row(Names, VictimText, VAlign_Center);

	Banner->SetVisibility(ESlateVisibility::Collapsed);  // until the first call
}

FThalassaAnnouncementLook UThalassaAnnouncerWidget::GetLook(EThalassaAnnouncement Kind) const
{
	if (const FThalassaAnnouncementLook* Look = Looks.Find(Kind))
	{
		return *Look;
	}
	FThalassaAnnouncementLook Default;
	Default.Title = ThalassaAnnouncer::DefaultTitle(Kind);
	return Default;
}

void UThalassaAnnouncerWidget::HandleSimEvent(const FThalassaSimEvent& Event, const IThalassaSimSource* Source)
{
	TArray<FThalassaAnnouncementRequest> Requests;
	ThalassaAnnouncer::AnnouncementsFor(Event, Requests);
	const thalassa::sim::SimWorld* Sim = Source ? Source->GetPresentedSim() : nullptr;
	for (const FThalassaAnnouncementRequest& Request : Requests)
	{
		FCall Call;
		Call.Kind = Request.Kind;
		Call.Killer = ThalassaHud::UnitDisplayName(Sim, Request.Killer, UnitDisplayNames);
		if (ThalassaAnnouncer::NamesVictim(Request.Kind))
		{
			Call.Victim = ThalassaHud::UnitDisplayName(Sim, Request.Victim, UnitDisplayNames);
		}
		if (Source)
		{
			Call.KillerColor = ThalassaHud::ViewerRelationColor(*Source, Request.Killer, Style.NameColors);
			Call.VictimColor = ThalassaHud::ViewerRelationColor(*Source, Request.Victim, Style.NameColors);
		}
		Enqueue(MoveTemp(Call));
	}
}

void UThalassaAnnouncerWidget::Announce(EThalassaAnnouncement Kind, FText KillerName, FLinearColor KillerColor,
                                        FText VictimName, FLinearColor VictimColor)
{
	Enqueue(FCall{Kind, MoveTemp(KillerName), KillerColor, MoveTemp(VictimName), VictimColor});
}

void UThalassaAnnouncerWidget::Enqueue(FCall&& Call)
{
	if (Style.MaxQueued > 0 && Queue.Num() >= Style.MaxQueued)
	{
		Queue.RemoveAt(0);  // the flood of a team fight: the oldest waiting call goes
	}
	Queue.Add(MoveTemp(Call));
	if (!bShowing)
	{
		ShowNext();
		return;
	}
	// Others wait now: the shown banner hurries, but still fades out.
	Lifetime = FMath::Min(Lifetime, FMath::Max(Style.QueuedBannerSeconds, Age + Style.FadeSeconds));
}

void UThalassaAnnouncerWidget::ShowNext()
{
	using namespace ThalassaWidgetLayout;
	if (Queue.IsEmpty())
	{
		bShowing = false;
		if (Banner)
		{
			Banner->SetVisibility(ESlateVisibility::Collapsed);
		}
		return;
	}
	Shown = Queue[0];
	Queue.RemoveAt(0);
	bShowing = true;
	Age = 0.0f;
	Lifetime = Queue.IsEmpty() ? Style.BannerSeconds : Style.QueuedBannerSeconds;

	const FThalassaAnnouncementLook Look = GetLook(Shown.Kind);
	if (Banner)
	{
		TitleText->SetText(Look.Title);
		TitleText->SetColorAndOpacity(FSlateColor(Look.Color));
		KillerText->SetText(Shown.Killer);
		KillerText->SetColorAndOpacity(FSlateColor(Shown.KillerColor));
		KillerText->SetVisibility(ShownIf(!Shown.Killer.IsEmpty(), ESlateVisibility::HitTestInvisible));
		const bool bVictim = !Shown.Victim.IsEmpty();
		VictimText->SetText(Shown.Victim);
		VictimText->SetColorAndOpacity(FSlateColor(Shown.VictimColor));
		VictimText->SetVisibility(ShownIf(bVictim, ESlateVisibility::HitTestInvisible));
		SeparatorText->SetVisibility(ShownIf(bVictim && !Shown.Killer.IsEmpty(), ESlateVisibility::HitTestInvisible));
		Banner->SetVisibility(ESlateVisibility::HitTestInvisible);
	}
	if (Look.Sound)
	{
		UGameplayStatics::PlaySound2D(this, Look.Sound);
	}
	ApplyMotion();
}

void UThalassaAnnouncerWidget::ApplyMotion()
{
	if (!Banner)
	{
		return;
	}
	float Scale = 1.0f;
	float Opacity = 0.0f;
	ThalassaAnnouncer::BannerMotion(Age, Lifetime, Style.PopSeconds, Style.FadeSeconds, Style.PopScale, Scale, Opacity);
	Banner->SetRenderScale(FVector2D(Scale, Scale));
	Banner->SetRenderOpacity(Opacity);
}

void UThalassaAnnouncerWidget::TickBanner(float DeltaSeconds)
{
	if (!bShowing)
	{
		return;
	}
	Age += DeltaSeconds;
	if (Age >= Lifetime)
	{
		ShowNext();
		return;
	}
	ApplyMotion();
}

void UThalassaAnnouncerWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	TickBanner(InDeltaTime);
}

FText UThalassaAnnouncerWidget::GetBannerTitle() const
{
	return bShowing ? GetLook(Shown.Kind).Title : FText::GetEmpty();
}

FText UThalassaAnnouncerWidget::GetBannerKiller() const
{
	return bShowing ? Shown.Killer : FText::GetEmpty();
}

FText UThalassaAnnouncerWidget::GetBannerVictim() const
{
	return bShowing ? Shown.Victim : FText::GetEmpty();
}

FLinearColor UThalassaAnnouncerWidget::GetBannerTitleColor() const
{
	return GetLook(Shown.Kind).Color;
}

FLinearColor UThalassaAnnouncerWidget::GetBannerKillerColor() const
{
	return Shown.KillerColor;
}
