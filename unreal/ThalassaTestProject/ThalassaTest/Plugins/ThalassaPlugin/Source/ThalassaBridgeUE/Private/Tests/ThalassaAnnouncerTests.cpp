// Unreal automation tests for Dota's kill announcer (docs/kill_streaks.md): the call rules
// (Presentation/ThalassaAnnouncerView.h), the native widget's queue and motion without any asset, a local match whose
// hero kills reach the widget through the simulation's events, and the configured Widget Blueprint
// (Scripts/create_thalassa_hud.py). Run:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "Framework/ThalassaPlayerControllerBase.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Presentation/ThalassaAnnouncerView.h"
#include "Presentation/ThalassaAnnouncerWidget.h"

namespace ThalassaAnnouncerTestHelpers
{
	FThalassaSimEvent StreakEvent(EThalassaSimEventType Type, float Value, float Value2)
	{
		FThalassaSimEvent Event;
		Event.Type = Type;
		Event.Value = Value;
		Event.Value2 = Value2;
		return Event;
	}

	// The calls Event earns as their titles, "DOUBLE KILL, KILLING SPREE" ("" for none).
	FString CallsFor(const FThalassaSimEvent& Event)
	{
		TArray<FThalassaAnnouncementRequest> Requests;
		ThalassaAnnouncer::AnnouncementsFor(Event, Requests);
		TArray<FString> Titles;
		for (const FThalassaAnnouncementRequest& Request : Requests)
		{
			Titles.Add(ThalassaAnnouncer::DefaultTitle(Request.Kind).ToString());
		}
		return FString::Join(Titles, TEXT(", "));
	}

	// The titles the widget shows, in order, from now until its queue is empty.
	FString PlayOut(UThalassaAnnouncerWidget& Widget)
	{
		TArray<FString> Titles;
		for (int32 Guard = 0; Widget.IsBannerShown() && Guard < 64; ++Guard)
		{
			Titles.Add(Widget.GetBannerTitle().ToString());
			Widget.TickBanner(Widget.Style.BannerSeconds + 1.0f);
		}
		return FString::Join(Titles, TEXT(", "));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaAnnouncerRulesTest, "Thalassa.Announcer.Rules", kThalassaTestFlags)
bool FThalassaAnnouncerRulesTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnnouncerTestHelpers;
	using EA = EThalassaAnnouncement;
	EThalassaAnnouncement Kind = EA::FirstBlood;
	TestFalse(TEXT("one kill is no multi-kill"), ThalassaAnnouncer::MultiKillAnnouncement(1, Kind));
	TestTrue(TEXT("2: double kill"), ThalassaAnnouncer::MultiKillAnnouncement(2, Kind) && Kind == EA::DoubleKill);
	TestTrue(TEXT("4: ultra kill"), ThalassaAnnouncer::MultiKillAnnouncement(4, Kind) && Kind == EA::UltraKill);
	TestTrue(TEXT("5: rampage"), ThalassaAnnouncer::MultiKillAnnouncement(5, Kind) && Kind == EA::Rampage);
	TestTrue(TEXT("7: still rampage"), ThalassaAnnouncer::MultiKillAnnouncement(7, Kind) && Kind == EA::Rampage);
	TestFalse(TEXT("2 kills are no streak"), ThalassaAnnouncer::StreakAnnouncement(2, Kind));
	TestTrue(TEXT("3: killing spree"), ThalassaAnnouncer::StreakAnnouncement(3, Kind) && Kind == EA::KillingSpree);
	TestTrue(TEXT("8: monster kill"), ThalassaAnnouncer::StreakAnnouncement(8, Kind) && Kind == EA::MonsterKill);
	TestTrue(TEXT("9: godlike"), ThalassaAnnouncer::StreakAnnouncement(9, Kind) && Kind == EA::Godlike);
	TestTrue(TEXT("12: beyond godlike"), ThalassaAnnouncer::StreakAnnouncement(12, Kind) && Kind == EA::BeyondGodlike);

	TestEqual(TEXT("first blood"), CallsFor(StreakEvent(EThalassaSimEventType::FirstBlood, 0.0f, 0.0f)), FString(TEXT("FIRST BLOOD")));
	TestEqual(TEXT("a plain kill: no call"), CallsFor(StreakEvent(EThalassaSimEventType::HeroKilled, 1.0f, 1.0f)), FString());
	TestEqual(TEXT("the multi-kill before the streak"), CallsFor(StreakEvent(EThalassaSimEventType::HeroKilled, 8.0f, 5.0f)),
	          FString(TEXT("RAMPAGE, MONSTER KILL")));
	TestEqual(TEXT("a streak alone"), CallsFor(StreakEvent(EThalassaSimEventType::HeroKilled, 4.0f, 1.0f)), FString(TEXT("DOMINATING")));
	TestEqual(TEXT("an ended streak of 2: no shutdown"), CallsFor(StreakEvent(EThalassaSimEventType::StreakEnded, 2.0f, 0.0f)), FString());
	TestEqual(TEXT("an ended streak of 3: shutdown"), CallsFor(StreakEvent(EThalassaSimEventType::StreakEnded, 3.0f, 0.0f)),
	          FString(TEXT("SHUT DOWN")));
	TestEqual(TEXT("other events: nothing"), CallsFor(StreakEvent(EThalassaSimEventType::UnitDied, 3.0f, 3.0f)), FString());
	TestTrue(TEXT("first blood and shutdown name the victim"), ThalassaAnnouncer::NamesVictim(EA::FirstBlood) &&
	         ThalassaAnnouncer::NamesVictim(EA::Shutdown) && !ThalassaAnnouncer::NamesVictim(EA::Rampage));
	TestEqual(TEXT("Dota's title"), ThalassaAnnouncer::DefaultTitle(EA::MonsterKill).ToString(), FString(TEXT("MONSTER KILL")));

	float Scale = 0.0f;
	float Opacity = 0.0f;
	ThalassaAnnouncer::BannerMotion(0.0f, 2.0f, 0.2f, 0.5f, 1.8f, Scale, Opacity);
	TestTrue(TEXT("pops in big and transparent"), Scale == 1.8f && Opacity == 0.0f);
	ThalassaAnnouncer::BannerMotion(1.0f, 2.0f, 0.2f, 0.5f, 1.8f, Scale, Opacity);
	TestTrue(TEXT("then stays at its size"), Scale == 1.0f && Opacity == 1.0f);
	ThalassaAnnouncer::BannerMotion(1.75f, 2.0f, 0.2f, 0.5f, 1.8f, Scale, Opacity);
	TestTrue(TEXT("fades at the end"), FMath::IsNearlyEqual(Opacity, 0.5f));
	ThalassaAnnouncer::BannerMotion(2.0f, 2.0f, 0.2f, 0.5f, 1.8f, Scale, Opacity);
	TestEqual(TEXT("over"), Opacity, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaAnnouncerNativeWidgetTest, "Thalassa.Announcer.NativeWidget", kThalassaTestFlags)
bool FThalassaAnnouncerNativeWidgetTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnnouncerTestHelpers;
	// The C++ class alone (no Widget Blueprint, no player): calls queue up and show one after the other.
	FThalassaTestWorld Test(TEXT("ThalassaAnnouncerNativeWidgetTest"));
	UThalassaAnnouncerWidget* Widget = CreateWidget<UThalassaAnnouncerWidget>(Test.World, UThalassaAnnouncerWidget::StaticClass());
	if (!TestNotNull(TEXT("native announcer"), Widget))
	{
		return false;
	}
	TestFalse(TEXT("nothing shown at first"), Widget->IsBannerShown());
	TestEqual(TEXT("every call has a native look"), Widget->Looks.Num(), static_cast<int32>(EThalassaAnnouncement::Shutdown) + 1);

	const FLinearColor Green(0.2f, 1.0f, 0.25f);
	Widget->Announce(EThalassaAnnouncement::FirstBlood, FText::FromString(TEXT("Beast")), Green,
	                 FText::FromString(TEXT("Wizard")), FLinearColor::Red);
	TestTrue(TEXT("shown at once"), Widget->IsBannerShown());
	TestEqual(TEXT("its title"), Widget->GetBannerTitle().ToString(), FString(TEXT("FIRST BLOOD")));
	TestEqual(TEXT("the killer"), Widget->GetBannerKiller().ToString(), FString(TEXT("Beast")));
	TestEqual(TEXT("the victim"), Widget->GetBannerVictim().ToString(), FString(TEXT("Wizard")));
	TestEqual(TEXT("the killer's color"), Widget->GetBannerKillerColor(), Green);

	Widget->TickBanner(Widget->Style.BannerSeconds - 0.1f);
	TestTrue(TEXT("still shown near its end"), Widget->IsBannerShown());
	Widget->TickBanner(0.2f);
	TestFalse(TEXT("over"), Widget->IsBannerShown());

	// A team fight: a shown banner hurries while others wait; the flood beyond MaxQueued drops the oldest waiting.
	Widget->Announce(EThalassaAnnouncement::DoubleKill, FText::FromString(TEXT("Beast")), Green, FText(), FLinearColor::White);
	Widget->TickBanner(Widget->Style.QueuedBannerSeconds + 0.1f);
	TestTrue(TEXT("alone it stays longer than a queued one"), Widget->IsBannerShown());
	Widget->Announce(EThalassaAnnouncement::TripleKill, FText::FromString(TEXT("Beast")), Green, FText(), FLinearColor::White);
	TestEqual(TEXT("one waiting"), Widget->GetQueuedCount(), 1);
	Widget->TickBanner(Widget->Style.FadeSeconds + 0.01f);
	TestEqual(TEXT("the shown one fades out, then the next shows"), Widget->GetBannerTitle().ToString(), FString(TEXT("TRIPLE KILL")));

	Widget->Style.MaxQueued = 2;
	for (const EThalassaAnnouncement Kind : {EThalassaAnnouncement::UltraKill, EThalassaAnnouncement::Rampage,
	                                         EThalassaAnnouncement::Godlike})
	{
		Widget->Announce(Kind, FText::FromString(TEXT("Beast")), Green, FText(), FLinearColor::White);
	}
	TestEqual(TEXT("at most MaxQueued waiting"), Widget->GetQueuedCount(), 2);
	TestEqual(TEXT("the oldest waiting call was dropped"), PlayOut(*Widget), FString(TEXT("TRIPLE KILL, RAMPAGE, GODLIKE")));
	TestFalse(TEXT("all over"), Widget->IsBannerShown());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaAnnouncerLocalMatchTest, "Thalassa.Announcer.LocalMatch", kThalassaTestFlags)
bool FThalassaAnnouncerLocalMatchTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaAnnouncerTestHelpers;
	// Three of the viewer's heroes (god mode) kill three enemy heroes at about the same time: the simulation's kill
	// streak events become FIRST BLOOD, DOUBLE KILL, TRIPLE KILL and KILLING SPREE (one player's three kills within
	// 18 s, its streak at three), named and colored for the viewer.
	FThalassaTestWorld Test(TEXT("ThalassaAnnouncerLocalMatchTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	UThalassaAnnouncerWidget* Widget = CreateWidget<UThalassaAnnouncerWidget>(Test.World, UThalassaAnnouncerWidget::StaticClass());
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("native announcer"), Widget))
	{
		return false;
	}
	Widget->UnitDisplayNames.Add(101, FText::FromString(TEXT("Beast")));
	Sim->StartMatch(7);
	const int32 Player = Sim->GetLocalPlayerId();
	const int32 Team = Sim->GetLocalTeam();
	TArray<int32> EnemyPlayers;
	for (int32 I = 0; I < 3; ++I)
	{
		const FVector Mine(0.0, 600.0 * I, 0.0);
		const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(101, Mine, Player, Team);
		Sim->SetCheats(Hero, /*bGodMode=*/true, /*bFreeSpells=*/false);
		const int32 Enemy = Player + 10 + I;
		EnemyPlayers.Add(Enemy);
		const FThalassaEntityHandle Victim = Sim->SpawnUnitFromDef(101, Mine + FVector(150.0, 0.0, 0.0), Enemy, 1 - Team);
		Sim->IssueAttack(Hero, Victim, 0.0f);
	}
	const auto AllDead = [&]()
	{
		return EnemyPlayers.FindByPredicate([Sim](int32 Enemy) { return !Sim->GetPlayerStatus(Enemy).bHeroDead; }) == nullptr;
	};
	TArray<FThalassaSimEvent> Events;
	for (int32 Ticks = 0; !AllDead() && Ticks < 60 * 40; ++Ticks)
	{
		Sim->StepTicks(1);
		Events.Append(Sim->DrainSimEvents());
	}
	if (!TestTrue(TEXT("the three enemy heroes died"), AllDead()))
	{
		return false;
	}
	for (const FThalassaSimEvent& Event : Events)
	{
		Widget->HandleSimEvent(Event, Sim);
	}
	TestEqual(TEXT("the first call"), Widget->GetBannerTitle().ToString(), FString(TEXT("FIRST BLOOD")));
	TestEqual(TEXT("names the killer by its display name"), Widget->GetBannerKiller().ToString(), FString(TEXT("Beast")));
	TestEqual(TEXT("and the victim"), Widget->GetBannerVictim().ToString(), FString(TEXT("Beast")));
	TestEqual(TEXT("the viewer's hero in the own color"), Widget->GetBannerKillerColor(), Widget->Style.NameColors.Own);
	TestEqual(TEXT("Dota's calls in order"), PlayOut(*Widget), FString(TEXT("FIRST BLOOD, DOUBLE KILL, TRIPLE KILL, KILLING SPREE")));
	const FThalassaPlayerStatus Status = Sim->GetPlayerStatus(Player);
	TestEqual(TEXT("the scoreboard agrees"), Status.HeroKills, 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaAnnouncerConfiguredWidgetTest, "Thalassa.Announcer.ConfiguredWidget", kThalassaTestFlags)
bool FThalassaAnnouncerConfiguredWidgetTest::RunTest(const FString& Parameters)
{
	// The project's announcer (Config/DefaultGame.ini -> the generated Widget Blueprint).
	UClass* WidgetClass = GetDefault<AThalassaPlayerControllerBase>()->AnnouncerWidgetClass.LoadSynchronous();
	if (!TestNotNull(TEXT("AnnouncerWidgetClass is configured and loads"), WidgetClass) ||
	    !TestTrue(TEXT("a Widget Blueprint of UThalassaAnnouncerWidget"), WidgetClass != UThalassaAnnouncerWidget::StaticClass() &&
	              WidgetClass->IsChildOf(UThalassaAnnouncerWidget::StaticClass())))
	{
		return false;
	}
	const UThalassaAnnouncerWidget* Defaults = GetDefault<UThalassaAnnouncerWidget>(WidgetClass);
	TestNotNull(TEXT("the project font"), Defaults->Style.TitleFont.FontObject.Get());
	TestEqual(TEXT("a look for every call"), Defaults->Looks.Num(), static_cast<int32>(EThalassaAnnouncement::Shutdown) + 1);
	TestTrue(TEXT("the heroes' display names"), Defaults->UnitDisplayNames.Contains(101) && Defaults->UnitDisplayNames.Contains(107));

	FThalassaTestWorld Test(TEXT("ThalassaAnnouncerConfiguredWidgetTest"));
	UThalassaAnnouncerWidget* Widget = CreateWidget<UThalassaAnnouncerWidget>(Test.World, WidgetClass);
	if (!TestNotNull(TEXT("announcer widget"), Widget))
	{
		return false;
	}
	Widget->Announce(EThalassaAnnouncement::Rampage, FText::FromString(TEXT("Assassin")), FLinearColor::Green, FText(),
	                 FLinearColor::White);
	TestEqual(TEXT("shows its call"), Widget->GetBannerTitle().ToString(), Defaults->Looks[EThalassaAnnouncement::Rampage].Title.ToString());
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
