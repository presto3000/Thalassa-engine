// Unreal automation tests for Dota's kill feed (docs/kill_feed.md): the rules (ThalassaKillFeed), the configured Widget
// Blueprints with their designer trees (Scripts/create_thalassa_kill_feed.py: WBP_ThalassaKillFeed with the EntryList
// panel, WBP_ThalassaKillFeedEntry with the bound texts), lines added, capped and aged out, and a local match whose
// hero deaths become lines. Run:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "Framework/ThalassaPlayerControllerBase.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Presentation/ThalassaKillFeedWidget.h"

namespace ThalassaKillFeedTestHelpers
{
	// The project's kill feed class (Config/DefaultGame.ini), or null after reporting why.
	UClass* ConfiguredFeedClass(FAutomationTestBase& Test)
	{
		UClass* Class = GetDefault<AThalassaPlayerControllerBase>()->KillFeedWidgetClass.LoadSynchronous();
		if (!Test.TestNotNull(TEXT("KillFeedWidgetClass is configured and loads"), Class) ||
		    !Test.TestTrue(TEXT("a Widget Blueprint of UThalassaKillFeedWidget"), Class->IsChildOf(UThalassaKillFeedWidget::StaticClass()) &&
		                   !Class->HasAnyClassFlags(CLASS_Abstract)))
		{
			return nullptr;
		}
		return Class;
	}

	FThalassaKillFeedEntry Entry(const TCHAR* Killer, const TCHAR* Victim, bool bDenied = false)
	{
		FThalassaKillFeedEntry Out;
		Out.KillerName = FText::FromString(Killer);
		Out.VictimName = FText::FromString(Victim);
		Out.bDenied = bDenied;
		return Out;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaKillFeedRulesTest, "Thalassa.KillFeed.Rules", kThalassaTestFlags)
bool FThalassaKillFeedRulesTest::RunTest(const FString& Parameters)
{
	FThalassaSimEvent Event;
	Event.Type = EThalassaSimEventType::HeroDied;
	TestFalse(TEXT("a hero death without a hero: nothing"), ThalassaKillFeed::IsFeedEvent(Event));
	Event.Target = FThalassaEntityHandle(thalassa::core::ecs::Entity{3, 1});
	TestTrue(TEXT("a hero death: a line"), ThalassaKillFeed::IsFeedEvent(Event));
	Event.Type = EThalassaSimEventType::UnitDied;
	TestFalse(TEXT("other deaths (creeps): nothing"), ThalassaKillFeed::IsFeedEvent(Event));

	TestEqual(TEXT("full at first"), ThalassaKillFeed::EntryOpacity(0.0f, 10.0f, 1.0f), 1.0f);
	TestEqual(TEXT("fading in the last second"), ThalassaKillFeed::EntryOpacity(9.5f, 10.0f, 1.0f), 0.5f);
	TestEqual(TEXT("over"), ThalassaKillFeed::EntryOpacity(10.0f, 10.0f, 1.0f), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaKillFeedConfiguredWidgetTest, "Thalassa.KillFeed.ConfiguredWidget", kThalassaTestFlags)
bool FThalassaKillFeedConfiguredWidgetTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaKillFeedTestHelpers;
	UClass* FeedClass = ConfiguredFeedClass(*this);
	if (!FeedClass)
	{
		return false;
	}
	const UThalassaKillFeedWidget* Defaults = GetDefault<UThalassaKillFeedWidget>(FeedClass);
	if (!TestNotNull(TEXT("its line class (WBP_ThalassaKillFeedEntry)"), Defaults->EntryClass.Get()))
	{
		return false;
	}
	TestTrue(TEXT("the heroes' display names"), Defaults->UnitDisplayNames.Contains(101) && Defaults->UnitDisplayNames.Contains(106));

	FThalassaTestWorld Test(TEXT("ThalassaKillFeedConfiguredWidgetTest"));
	UThalassaKillFeedWidget* Feed = CreateWidget<UThalassaKillFeedWidget>(Test.World, FeedClass);
	if (!TestNotNull(TEXT("kill feed widget"), Feed))
	{
		return false;
	}
	Feed->AddEntry(Entry(TEXT("Assassin"), TEXT("Wizard")));
	if (!TestEqual(TEXT("a line (the designer tree has its EntryList)"), Feed->GetEntryCount(), 1))
	{
		return false;
	}
	const UThalassaKillFeedEntryWidget* Line = Feed->GetEntryWidget(0);
	TestTrue(TEXT("the line is the configured class"), Line && Line->GetClass() == Defaults->EntryClass.Get());
	TestEqual(TEXT("its action"), Line ? Line->GetActionText().ToString() : FString(), FString(TEXT("killed")));
	Feed->AddEntry(Entry(TEXT("Wizard"), TEXT("Wizard"), /*bDenied=*/true));
	Feed->AddEntry(Entry(TEXT(""), TEXT("Beast")));
	TestEqual(TEXT("a deny"), Feed->GetEntryWidget(1)->GetActionText().ToString(), FString(TEXT("denied")));
	TestEqual(TEXT("no killer left: died"), Feed->GetEntryWidget(2)->GetActionText().ToString(), FString(TEXT("died")));

	for (int32 I = 0; I < Feed->MaxEntries + 2; ++I)
	{
		Feed->AddEntry(Entry(TEXT("Assassin"), TEXT("Wizard")));
	}
	TestEqual(TEXT("at most MaxEntries lines"), Feed->GetEntryCount(), Feed->MaxEntries);
	Feed->TickEntries(Feed->EntrySeconds * 0.5f);
	Feed->AddEntry(Entry(TEXT("Beast"), TEXT("Assassin")));
	Feed->TickEntries(Feed->EntrySeconds * 0.6f);
	TestEqual(TEXT("the old lines aged out, the new one stays"), Feed->GetEntryCount(), 1);
	Feed->TickEntries(Feed->EntrySeconds);
	TestEqual(TEXT("all gone"), Feed->GetEntryCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaKillFeedLocalMatchTest, "Thalassa.KillFeed.LocalMatch", kThalassaTestFlags)
bool FThalassaKillFeedLocalMatchTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaKillFeedTestHelpers;
	// The viewer's hero dies among enemy creeps: one line "Melee Creep killed Beast", the creep red, the hero green.
	UClass* FeedClass = ConfiguredFeedClass(*this);
	FThalassaTestWorld Test(TEXT("ThalassaKillFeedLocalMatchTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	UThalassaKillFeedWidget* Feed = FeedClass ? CreateWidget<UThalassaKillFeedWidget>(Test.World, FeedClass) : nullptr;
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("kill feed widget"), Feed))
	{
		return false;
	}
	Sim->StartMatch(6);
	const int32 Player = Sim->GetLocalPlayerId();
	(void)Sim->SpawnUnitFromDef(101, FVector::ZeroVector, Player, Sim->GetLocalTeam());
	for (int32 I = 0; I < 4; ++I)
	{
		const FVector Around(150.0 * FMath::Cos(I * UE_HALF_PI), 150.0 * FMath::Sin(I * UE_HALF_PI), 0.0);
		(void)Sim->SpawnUnitFromDef(104, Around, 9, 1 - Sim->GetLocalTeam());
	}
	for (int32 Steps = 0; !Sim->GetPlayerStatus(Player).bHeroDead && Steps < 600; ++Steps)
	{
		Sim->StepTicks(1);
		for (const FThalassaSimEvent& Event : Sim->DrainSimEvents())
		{
			Feed->HandleSimEvent(Event, Sim);
		}
	}
	if (!TestTrue(TEXT("the hero died"), Sim->GetPlayerStatus(Player).bHeroDead) ||
	    !TestEqual(TEXT("one line: only the hero's death"), Feed->GetEntryCount(), 1))
	{
		return false;
	}
	const FThalassaKillFeedEntry& Line = Feed->GetEntryWidget(0)->GetEntry();
	TestEqual(TEXT("the killer"), Line.KillerName.ToString(), FString(TEXT("Melee Creep")));
	TestEqual(TEXT("the victim by its display name"), Line.VictimName.ToString(), FString(TEXT("Beast")));
	TestFalse(TEXT("not a deny"), Line.bDenied);
	TestEqual(TEXT("an enemy in red"), Line.KillerColor, Feed->NameColors.Enemy);
	TestEqual(TEXT("yours in green"), Line.VictimColor, Feed->NameColors.Own);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
