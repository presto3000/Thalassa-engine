#include "Presentation/ThalassaKillFeedWidget.h"

#include "Components/PanelWidget.h"
#include "Components/VerticalBoxSlot.h"

#include "Core/ThalassaLog.h"
#include "Core/ThalassaSimSource.h"
#include "Presentation/ThalassaHudView.h"

namespace ThalassaKillFeed
{
	bool IsFeedEvent(const FThalassaSimEvent& Event)
	{
		return Event.Type == EThalassaSimEventType::HeroDied && Event.Target.IsValid();
	}

	float EntryOpacity(float Age, float Lifetime, float FadeSeconds)
	{
		if (Age >= Lifetime)
		{
			return 0.0f;
		}
		const float Left = Lifetime - Age;
		return FadeSeconds > 0.0f && Left < FadeSeconds ? Left / FadeSeconds : 1.0f;
	}
}

void UThalassaKillFeedWidget::HandleSimEvent(const FThalassaSimEvent& Event, const IThalassaSimSource* Source)
{
	if (!ThalassaKillFeed::IsFeedEvent(Event))
	{
		return;
	}
	const thalassa::sim::SimWorld* Sim = Source ? Source->GetPresentedSim() : nullptr;
	FThalassaKillFeedEntry Entry;
	Entry.KillerName = ThalassaHud::UnitDisplayName(Sim, Event.Source, UnitDisplayNames);
	Entry.VictimName = ThalassaHud::UnitDisplayName(Sim, Event.Target, UnitDisplayNames);
	Entry.bDenied = Event.Value2 > 0.5f;
	if (Source)
	{
		Entry.KillerColor = ThalassaHud::ViewerRelationColor(*Source, Event.Source, NameColors);
		Entry.VictimColor = ThalassaHud::ViewerRelationColor(*Source, Event.Target, NameColors);
	}
	AddEntry(Entry);
}

void UThalassaKillFeedWidget::AddEntry(const FThalassaKillFeedEntry& Entry)
{
	if (!EntryList || !EntryClass)
	{
		if (!bWarnedNoEntryClass)
		{
			bWarnedNoEntryClass = true;
			UE_LOG(LogThalassa, Warning, TEXT("%s: no EntryList or EntryClass, the kill feed shows nothing"), *GetClass()->GetName());
		}
		return;
	}
	while (MaxEntries > 0 && Lines.Num() >= MaxEntries)
	{
		RemoveOldest();
	}
	UThalassaKillFeedEntryWidget* Line = CreateWidget<UThalassaKillFeedEntryWidget>(this, EntryClass);
	if (!Line)
	{
		return;
	}
	Line->SetEntry(Entry);
	Line->SetVisibility(ESlateVisibility::HitTestInvisible);
	if (UVerticalBoxSlot* LineSlot = Cast<UVerticalBoxSlot>(EntryList->AddChild(Line)))
	{
		LineSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, EntrySpacing));
		LineSlot->SetHorizontalAlignment(EntryAlignment);
	}
	Lines.Add(Line);
	Ages.Add(0.0f);
}

void UThalassaKillFeedWidget::RemoveOldest()
{
	if (Lines.IsEmpty())
	{
		return;
	}
	if (Lines[0])
	{
		Lines[0]->RemoveFromParent();
	}
	Lines.RemoveAt(0);
	Ages.RemoveAt(0);
}

void UThalassaKillFeedWidget::TickEntries(float DeltaSeconds)
{
	for (float& Age : Ages)
	{
		Age += DeltaSeconds;
	}
	while (!Ages.IsEmpty() && Ages[0] >= EntrySeconds)
	{
		RemoveOldest();  // the oldest ages first: lines leave from the top
	}
	for (int32 I = 0; I < Lines.Num(); ++I)
	{
		if (Lines[I])
		{
			Lines[I]->SetRenderOpacity(ThalassaKillFeed::EntryOpacity(Ages[I], EntrySeconds, FadeSeconds));
		}
	}
}

UThalassaKillFeedEntryWidget* UThalassaKillFeedWidget::GetEntryWidget(int32 Index) const
{
	return Lines.IsValidIndex(Index) ? Lines[Index].Get() : nullptr;
}

void UThalassaKillFeedWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	TickEntries(InDeltaTime);
}
