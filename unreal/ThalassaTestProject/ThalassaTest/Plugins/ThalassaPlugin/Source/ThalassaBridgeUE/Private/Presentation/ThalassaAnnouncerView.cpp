#include "Presentation/ThalassaAnnouncerView.h"

#define LOCTEXT_NAMESPACE "ThalassaAnnouncer"

namespace ThalassaAnnouncer
{
	bool MultiKillAnnouncement(int32 Count, EThalassaAnnouncement& Out)
	{
		static constexpr EThalassaAnnouncement Calls[] = {EThalassaAnnouncement::DoubleKill, EThalassaAnnouncement::TripleKill,
		                                                  EThalassaAnnouncement::UltraKill, EThalassaAnnouncement::Rampage};
		if (Count < kFirstMultiKill)
		{
			return false;
		}
		Out = Calls[FMath::Min(Count - kFirstMultiKill, static_cast<int32>(UE_ARRAY_COUNT(Calls)) - 1)];
		return true;
	}

	bool StreakAnnouncement(int32 Streak, EThalassaAnnouncement& Out)
	{
		static constexpr EThalassaAnnouncement Calls[] = {
			EThalassaAnnouncement::KillingSpree, EThalassaAnnouncement::Dominating, EThalassaAnnouncement::MegaKill,
			EThalassaAnnouncement::Unstoppable,  EThalassaAnnouncement::WickedSick, EThalassaAnnouncement::MonsterKill,
			EThalassaAnnouncement::Godlike,      EThalassaAnnouncement::BeyondGodlike};
		if (Streak < kFirstStreak)
		{
			return false;
		}
		Out = Calls[FMath::Min(Streak - kFirstStreak, static_cast<int32>(UE_ARRAY_COUNT(Calls)) - 1)];
		return true;
	}

	void AnnouncementsFor(const FThalassaSimEvent& Event, TArray<FThalassaAnnouncementRequest>& Out)
	{
		EThalassaAnnouncement Kind;
		switch (Event.Type)
		{
		case EThalassaSimEventType::FirstBlood:
			Out.Add({EThalassaAnnouncement::FirstBlood, Event.Source, Event.Target});
			break;
		case EThalassaSimEventType::HeroKilled:
			if (MultiKillAnnouncement(FMath::RoundToInt(Event.Value2), Kind))
			{
				Out.Add({Kind, Event.Source, FThalassaEntityHandle()});
			}
			if (StreakAnnouncement(FMath::RoundToInt(Event.Value), Kind))
			{
				Out.Add({Kind, Event.Source, FThalassaEntityHandle()});
			}
			break;
		case EThalassaSimEventType::StreakEnded:
			if (FMath::RoundToInt(Event.Value) >= kFirstStreak)
			{
				Out.Add({EThalassaAnnouncement::Shutdown, Event.Source, Event.Target});
			}
			break;
		default:
			break;
		}
	}

	bool NamesVictim(EThalassaAnnouncement Kind)
	{
		return Kind == EThalassaAnnouncement::FirstBlood || Kind == EThalassaAnnouncement::Shutdown;
	}

	FText DefaultTitle(EThalassaAnnouncement Kind)
	{
		switch (Kind)
		{
		case EThalassaAnnouncement::FirstBlood: return LOCTEXT("FirstBlood", "FIRST BLOOD");
		case EThalassaAnnouncement::DoubleKill: return LOCTEXT("DoubleKill", "DOUBLE KILL");
		case EThalassaAnnouncement::TripleKill: return LOCTEXT("TripleKill", "TRIPLE KILL");
		case EThalassaAnnouncement::UltraKill: return LOCTEXT("UltraKill", "ULTRA KILL");
		case EThalassaAnnouncement::Rampage: return LOCTEXT("Rampage", "RAMPAGE");
		case EThalassaAnnouncement::KillingSpree: return LOCTEXT("KillingSpree", "KILLING SPREE");
		case EThalassaAnnouncement::Dominating: return LOCTEXT("Dominating", "DOMINATING");
		case EThalassaAnnouncement::MegaKill: return LOCTEXT("MegaKill", "MEGA KILL");
		case EThalassaAnnouncement::Unstoppable: return LOCTEXT("Unstoppable", "UNSTOPPABLE");
		case EThalassaAnnouncement::WickedSick: return LOCTEXT("WickedSick", "WICKED SICK");
		case EThalassaAnnouncement::MonsterKill: return LOCTEXT("MonsterKill", "MONSTER KILL");
		case EThalassaAnnouncement::Godlike: return LOCTEXT("Godlike", "GODLIKE");
		case EThalassaAnnouncement::BeyondGodlike: return LOCTEXT("BeyondGodlike", "BEYOND GODLIKE");
		case EThalassaAnnouncement::Shutdown: return LOCTEXT("Shutdown", "SHUT DOWN");
		}
		return FText::GetEmpty();
	}

	void BannerMotion(float Age, float Lifetime, float PopSeconds, float FadeSeconds, float PopScale, float& OutScale,
	                  float& OutOpacity)
	{
		if (Lifetime <= 0.0f || Age >= Lifetime)
		{
			OutScale = 1.0f;
			OutOpacity = 0.0f;
			return;
		}
		Age = FMath::Max(Age, 0.0f);
		OutScale = 1.0f;
		OutOpacity = 1.0f;
		if (PopSeconds > 0.0f && Age < PopSeconds)
		{
			const float T = Age / PopSeconds;
			const float Eased = 1.0f - FMath::Square(1.0f - T);  // fast at first, then settling (ease out)
			OutScale = FMath::Lerp(PopScale, 1.0f, Eased);
			OutOpacity = Eased;
		}
		const float Left = Lifetime - Age;
		if (FadeSeconds > 0.0f && Left < FadeSeconds)
		{
			OutOpacity = FMath::Min(OutOpacity, Left / FadeSeconds);
		}
	}
}

#undef LOCTEXT_NAMESPACE
