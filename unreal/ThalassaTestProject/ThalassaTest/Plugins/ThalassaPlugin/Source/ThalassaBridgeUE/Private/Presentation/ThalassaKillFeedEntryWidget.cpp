#include "Presentation/ThalassaKillFeedEntryWidget.h"

#include "Components/TextBlock.h"

#define LOCTEXT_NAMESPACE "ThalassaKillFeed"

UThalassaKillFeedEntryWidget::UThalassaKillFeedEntryWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	KilledText = LOCTEXT("Killed", "killed");
	DeniedText = LOCTEXT("Denied", "denied");
	DiedText = LOCTEXT("Died", "died");
}

void UThalassaKillFeedEntryWidget::SetEntry(const FThalassaKillFeedEntry& InEntry)
{
	Entry = InEntry;
	const bool bKiller = !Entry.KillerName.IsEmpty();
	if (KillerText)
	{
		KillerText->SetText(Entry.KillerName);
		KillerText->SetColorAndOpacity(FSlateColor(Entry.KillerColor));
		KillerText->SetVisibility(bKiller ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
	if (VictimText)
	{
		VictimText->SetText(Entry.VictimName);
		VictimText->SetColorAndOpacity(FSlateColor(Entry.VictimColor));
	}
	if (ActionText)
	{
		ActionText->SetText(GetActionText());
		ActionText->SetColorAndOpacity(FSlateColor(Entry.bDenied ? DeniedColor : ActionColor));
	}
	OnEntrySet(Entry);
}

FText UThalassaKillFeedEntryWidget::GetActionText() const
{
	return Entry.KillerName.IsEmpty() ? DiedText : Entry.bDenied ? DeniedText : KilledText;
}

#undef LOCTEXT_NAMESPACE
