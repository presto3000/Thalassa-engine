// Unreal automation tests for the front end (docs/front_end.md): the flow of UThalassaFrontEndSubsystem (menu ->
// searching -> lobby -> post-match -> menu, the 5v5 refusal, the hero pick rules), the replay index and its sidecar
// files, the native widget's pages and clicks, the match game mode's hero placement and the server status probe
// without a server. Level changes (opening the match / menu map) are left out: the maps are unset here; the whole loop
// with real levels is the scripted run in docs/front_end.md (-ThalassaAutoMatch). Run:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "Core/ThalassaMapContent.h"
#include "FrontEnd/ThalassaFrontEndSubsystem.h"
#include "FrontEnd/ThalassaFrontEndWidget.h"
#include "FrontEnd/ThalassaMatchGameMode.h"
#include "FrontEnd/ThalassaReplayIndex.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Net/ThalassaMatchmakingSession.h"
#include "Net/ThalassaServerStatusProbe.h"
#include "thalassa/net/session_protocol.hpp"

namespace ThalassaFrontEndTestIds
{
	// GameData ids (thalassa/sim/game_data.hpp): the hero pool and a unit outside it.
	constexpr int32 kBeast = 101;
	constexpr int32 kMeleeCreep = 104;
	constexpr int32 kWizard = 106;
	constexpr int32 kAssassin = 107;
	constexpr int32 kArcanist = 108;

	// A standalone game instance (its own world context and world) whose subsystems exist, torn down with the object.
	// The front end's maps are cleared, so nothing travels.
	struct FTestGameInstance
	{
		UGameInstance* Instance = nullptr;
		UThalassaFrontEndSubsystem* FrontEnd = nullptr;

		FTestGameInstance()
		{
			Instance = NewObject<UGameInstance>(GEngine);
			Instance->AddToRoot();
			Instance->InitializeStandalone(TEXT("ThalassaFrontEndTestWorld"));
			FrontEnd = Instance->GetSubsystem<UThalassaFrontEndSubsystem>();
			if (FrontEnd)
			{
				FrontEnd->MenuMap.Reset();
				FrontEnd->MatchMap.Reset();
				FrontEnd->SoloSearchSeconds = 0.5f;
			}
		}
		~FTestGameInstance()
		{
			UWorld* World = Instance->GetWorld();
			Instance->Shutdown();
			if (World)
			{
				GEngine->DestroyWorldContext(World);
				World->DestroyWorld(/*bInformEngineOfWorld=*/false);
			}
			Instance->RemoveFromRoot();
		}
		FTestGameInstance(const FTestGameInstance&) = delete;
		FTestGameInstance& operator=(const FTestGameInstance&) = delete;
	};

	FThalassaMatchSummary MakeSummary(EThalassaMatchOutcome Outcome)
	{
		FThalassaMatchSummary Summary;
		Summary.Outcome = Outcome;
		Summary.WinnerTeam = Outcome == EThalassaMatchOutcome::Victory ? 0 : -1;
		Summary.DurationSeconds = 754.0f;
		Summary.EndedAt = FDateTime(2026, 11, 11, 15, 30, 12);
		Summary.ReplayName = TEXT("match_20261111_153012");
		FThalassaMatchPlayerResult Me;
		Me.PlayerId = 1;
		Me.Name = TEXT("Player");
		Me.HeroDefId = kAssassin;
		Me.Level = 7;
		Me.LastHits = 23;
		Me.GoldEarned = 2450;
		Me.bLocal = true;
		Summary.Players.Add(Me);
		return Summary;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaFrontEndFlowTest, "Thalassa.FrontEnd.Flow", kThalassaTestFlags)
bool FThalassaFrontEndFlowTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaFrontEndTestIds;
	FTestGameInstance Game;
	UThalassaFrontEndSubsystem* FrontEnd = Game.FrontEnd;
	if (!TestNotNull(TEXT("front end subsystem"), FrontEnd))
	{
		return false;
	}
	TestEqual(TEXT("starts in the menu"), FrontEnd->GetState(), EThalassaFrontEndState::Menu);
	TArray<int32> Pool;
	for (const FThalassaUnitDefInfo& Hero : FrontEnd->GetHeroPool())
	{
		Pool.Add(Hero.DefId);
	}
	TestEqual(TEXT("the hero pool: Beast, Wizard, Assassin, Arcanist"), Pool, TArray<int32>{kBeast, kWizard, kAssassin, kArcanist});

	FrontEnd->SetMode(EThalassaMatchMode::FiveVsFive);
	TestFalse(TEXT("5v5 cannot be searched without a server"), FrontEnd->StartSearch());
	TestEqual(TEXT("still in the menu"), FrontEnd->GetState(), EThalassaFrontEndState::Menu);
	TestFalse(TEXT("with a reason"), FrontEnd->GetMessage().IsEmpty());

	FrontEnd->SetMode(EThalassaMatchMode::Solo);
	TestTrue(TEXT("the message clears"), FrontEnd->GetMessage().IsEmpty());
	TestTrue(TEXT("Solo searches"), FrontEnd->StartSearch());
	TestEqual(TEXT("searching"), FrontEnd->GetState(), EThalassaFrontEndState::Searching);
	FrontEnd->SetMode(EThalassaMatchMode::FiveVsFive);
	TestEqual(TEXT("the mode is fixed while searching"), FrontEnd->GetMode(), EThalassaMatchMode::Solo);
	FrontEnd->CancelSearch();
	TestEqual(TEXT("cancelled"), FrontEnd->GetState(), EThalassaFrontEndState::Menu);

	TestTrue(TEXT("search again"), FrontEnd->StartSearch());
	FrontEnd->Tick(0.25f);
	TestEqual(TEXT("not found before SoloSearchSeconds"), FrontEnd->GetState(), EThalassaFrontEndState::Searching);
	FrontEnd->Tick(0.3f);
	TestEqual(TEXT("Solo found: the lobby"), FrontEnd->GetState(), EThalassaFrontEndState::Lobby);
	const FThalassaMatchSetup& Lobby = FrontEnd->GetLobby();
	TestEqual(TEXT("you alone"), Lobby.Players.Num(), 1);
	const FThalassaLobbyPlayer* Me = Lobby.FindLocalPlayer();
	if (!TestNotNull(TEXT("the local player"), Me))
	{
		return false;
	}
	TestEqual(TEXT("player 1"), Me->PlayerId, 1);
	TestEqual(TEXT("team 0"), Me->Team, 0);
	TestEqual(TEXT("no hero yet"), Me->HeroDefId, 0);
	TestFalse(TEXT("cannot start without a hero"), FrontEnd->CanStartMatch());
	TestFalse(TEXT("a lane creep is not in the pool"), FrontEnd->PickHero(kMeleeCreep));
	TestTrue(TEXT("pick the Assassin"), FrontEnd->PickHero(kAssassin));
	TestTrue(TEXT("pick again: the Wizard"), FrontEnd->PickHero(kWizard));
	TestEqual(TEXT("the last pick counts"), FrontEnd->GetLobby().FindLocalPlayer()->HeroDefId, kWizard);
	TestTrue(TEXT("ready"), FrontEnd->CanStartMatch());
	TestFalse(TEXT("no match map configured: refused"), FrontEnd->StartMatch());
	TestEqual(TEXT("back in the lobby"), FrontEnd->GetState(), EThalassaFrontEndState::Lobby);
	TestTrue(TEXT("with a reason"), FrontEnd->GetMessage().ToString().Contains(TEXT("MatchMap")));
	TestEqual(TEXT("no pending match outside InMatch"), FrontEnd->GetPendingMatch(), static_cast<const FThalassaMatchSetup*>(nullptr));
	FrontEnd->LeaveLobby();
	TestEqual(TEXT("left the lobby"), FrontEnd->GetState(), EThalassaFrontEndState::Menu);

	AddExpectedError(TEXT("MenuMap is not configured"), EAutomationExpectedErrorFlags::Contains, 1);
	FrontEnd->ReportMatchEnded(MakeSummary(EThalassaMatchOutcome::Victory));
	TestEqual(TEXT("the statistics"), FrontEnd->GetState(), EThalassaFrontEndState::PostMatch);
	TestEqual(TEXT("the summary is kept"), FrontEnd->GetLastSummary().Players.Num(), 1);
	FrontEnd->OnMenuShown();
	TestEqual(TEXT("the menu level keeps the statistics up"), FrontEnd->GetState(), EThalassaFrontEndState::PostMatch);
	FrontEnd->ReturnToMenu();
	TestEqual(TEXT("continue: the menu"), FrontEnd->GetState(), EThalassaFrontEndState::Menu);
	TestFalse(TEXT("an unknown replay is not watched"), FrontEnd->WatchReplay(TEXT("no_such_replay_here")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaReplayIndexTest, "Thalassa.FrontEnd.ReplayIndex", kThalassaTestFlags)
bool FThalassaReplayIndexTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaFrontEndTestIds;
	TestEqual(TEXT("replay names from the end time"), ThalassaReplayIndex::MakeMatchReplayName(FDateTime(2026, 11, 11, 15, 30, 12)),
	          FString(TEXT("match_20261111_153012")));
	TestTrue(TEXT("the default folder is Saved/Replays"), ThalassaReplayIndex::GetDefaultFolder().EndsWith(TEXT("Saved/Replays")));

	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("ThalassaReplayIndex"));
	IFileManager::Get().DeleteDirectory(*Folder, /*RequireExists=*/false, /*Tree=*/true);
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Folder, false, true); };
	const FString Old = Folder / TEXT("sandbox.thr");
	const FString New = Folder / TEXT("match_20261111_153012.thr");
	TestTrue(TEXT("write a sandbox replay"), FFileHelper::SaveStringToFile(TEXT("not really a replay"), *Old));
	TestTrue(TEXT("write a match replay"), FFileHelper::SaveStringToFile(TEXT("not really a replay either"), *New));
	IFileManager::Get().SetTimeStamp(*Old, FDateTime(2026, 11, 1));
	IFileManager::Get().SetTimeStamp(*New, FDateTime(2026, 11, 11));
	TestTrue(TEXT("write its summary"), ThalassaReplayIndex::WriteSidecar(New, TEXT("/Game/Thalassa/Maps/Lvl_ThalassaDota"),
	                                                                      MakeSummary(EThalassaMatchOutcome::Victory)));
	TestTrue(TEXT("a stray sidecar file is ignored"), FFileHelper::SaveStringToFile(TEXT("{}"), *(Folder / TEXT("lonely.json"))));

	const TArray<FThalassaReplayEntry> Entries = ThalassaReplayIndex::List(Folder);
	if (!TestEqual(TEXT("two replays"), Entries.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("newest first"), Entries[0].Name, FString(TEXT("match_20261111_153012")));
	TestTrue(TEXT("the match replay has its summary"), Entries[0].bHasSummary);
	TestEqual(TEXT("and its map"), Entries[0].MapPackage, FString(TEXT("/Game/Thalassa/Maps/Lvl_ThalassaDota")));
	TestEqual(TEXT("the outcome survives"), Entries[0].Summary.Outcome, EThalassaMatchOutcome::Victory);
	TestEqual(TEXT("the duration survives"), Entries[0].Summary.DurationSeconds, 754.0f);
	TestEqual(TEXT("the end time survives"), Entries[0].Summary.EndedAt, FDateTime(2026, 11, 11, 15, 30, 12));
	if (TestEqual(TEXT("the scoreboard survives"), Entries[0].Summary.Players.Num(), 1))
	{
		TestEqual(TEXT("hero"), Entries[0].Summary.Players[0].HeroDefId, kAssassin);
		TestEqual(TEXT("last hits"), Entries[0].Summary.Players[0].LastHits, 23);
		TestTrue(TEXT("local"), Entries[0].Summary.Players[0].bLocal);
	}
	TestFalse(TEXT("the sandbox replay has none"), Entries[1].bHasSummary);
	TestTrue(TEXT("its size is known"), Entries[1].SizeBytes > 0);
	TestEqual(TEXT("at most one"), ThalassaReplayIndex::List(Folder, 1).Num(), 1);

	// A sidecar of another version is not trusted.
	TestTrue(TEXT("rewrite it"), FFileHelper::SaveStringToFile(TEXT("{\"version\": 99, \"mapPackage\": \"\", \"summary\": {}}"),
	                                                       *FPaths::ChangeExtension(New, TEXT("json"))));
	FThalassaReplaySidecar Sidecar;
	TestFalse(TEXT("another version: refused"), ThalassaReplayIndex::ReadSidecar(New, Sidecar));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaFrontEndWidgetTest, "Thalassa.FrontEnd.Widget", kThalassaTestFlags)
bool FThalassaFrontEndWidgetTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaFrontEndTestIds;
	FTestGameInstance Game;
	UThalassaFrontEndSubsystem* FrontEnd = Game.FrontEnd;
	if (!TestNotNull(TEXT("front end subsystem"), FrontEnd))
	{
		return false;
	}
	UThalassaFrontEndWidget* Widget = CreateWidget<UThalassaFrontEndWidget>(Game.Instance->GetWorld(), UThalassaFrontEndWidget::StaticClass());
	if (!TestNotNull(TEXT("the native widget"), Widget))
	{
		return false;
	}
	Widget->SetFrontEnd(FrontEnd);
	Widget->Refresh(FrontEnd);
	TestEqual(TEXT("the menu page"), Widget->GetPage(), EThalassaFrontEndPage::Menu);
	TestEqual(TEXT("one big button"), Widget->GetPlayButtonText().ToString(), FString(TEXT("FIND MATCH")));
	TestEqual(TEXT("server not asked yet"), Widget->GetServerStateText().ToString(), FString(TEXT("CHECKING...")));
	TestEqual(TEXT("a row per listed replay"), Widget->GetReplayRowCount(), FrontEnd->GetReplays().Num());

	Widget->ClickMode(EThalassaMatchMode::FiveVsFive);
	Widget->ClickPlay();
	Widget->Refresh(FrontEnd);
	TestFalse(TEXT("5v5: the reason is shown"), Widget->GetMessageText().IsEmpty());
	Widget->ClickMode(EThalassaMatchMode::Solo);
	Widget->ClickPlay();
	Widget->Refresh(FrontEnd);
	TestTrue(TEXT("the button shows the search"), Widget->GetPlayButtonText().ToString().StartsWith(TEXT("SEARCHING")));
	FrontEnd->Tick(1.0f);
	Widget->Refresh(FrontEnd);
	TestEqual(TEXT("the lobby page"), Widget->GetPage(), EThalassaFrontEndPage::Lobby);
	TestEqual(TEXT("a card per hero of the pool"), Widget->GetHeroCardCount(), 4);
	TestFalse(TEXT("START waits for a pick"), Widget->IsStartEnabled());
	TestEqual(TEXT("a local lobby starts"), Widget->GetStartButtonText().ToString(), FString(TEXT("START MATCH")));
	Widget->ClickHero(kWizard);
	Widget->Refresh(FrontEnd);
	TestTrue(TEXT("START once picked"), Widget->IsStartEnabled());
	TestEqual(TEXT("names from GameData without a configured one"), Widget->GetHeroName(kWizard).ToString(), FString(TEXT("Wizard")));
	Widget->HeroDisplayNames.Add(kBeast, FText::FromString(TEXT("Beast")));
	TestEqual(TEXT("a configured display name wins"), Widget->GetHeroName(kBeast).ToString(), FString(TEXT("Beast")));
	Widget->ClickLeaveLobby();
	Widget->Refresh(FrontEnd);
	TestEqual(TEXT("LEAVE: the menu"), Widget->GetPage(), EThalassaFrontEndPage::Menu);

	AddExpectedError(TEXT("MenuMap is not configured"), EAutomationExpectedErrorFlags::Contains, 1);
	FrontEnd->ReportMatchEnded(MakeSummary(EThalassaMatchOutcome::Defeat));
	Widget->Refresh(FrontEnd);
	TestEqual(TEXT("the post-match page"), Widget->GetPage(), EThalassaFrontEndPage::PostMatch);
	TestEqual(TEXT("the outcome"), Widget->GetOutcomeText().ToString(), FString(TEXT("DEFEAT")));
	TestEqual(TEXT("a scoreboard row per player"), Widget->GetScoreboardRowCount(), 1);
	Widget->ClickContinue();
	Widget->Refresh(FrontEnd);
	TestEqual(TEXT("CONTINUE: the menu"), Widget->GetPage(), EThalassaFrontEndPage::Menu);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMatchHeroesTest, "Thalassa.FrontEnd.MatchHeroes", kThalassaTestFlags)
bool FThalassaMatchHeroesTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaFrontEndTestIds;
	FThalassaTestWorld Test(TEXT("ThalassaMatchHeroesTest"));
	for (int32 Team = 0; Team < 2; ++Team)
	{
		AThalassaMapMarker* Start = Test.World->SpawnActor<AThalassaMapMarker>(
			AThalassaMapMarker::StaticClass(), FTransform(FVector(Team == 0 ? -2000.0 : 2000.0, 0.0, 0.0)));
		Start->Kind = EThalassaMapMarkerKind::HeroStart;
		Start->Team = Team;
	}
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Sim))
	{
		return false;
	}
	Sim->StartMatch(5);
	FThalassaMatchSetup Setup;
	const auto Add = [&Setup](int32 PlayerId, int32 Team, int32 Hero)
	{
		FThalassaLobbyPlayer Player;
		Player.PlayerId = PlayerId;
		Player.Team = Team;
		Player.HeroDefId = Hero;
		Player.bLocal = PlayerId == 1;
		Setup.Players.Add(Player);
	};
	Add(1, 0, kAssassin);
	Add(2, 0, kBeast);
	Add(3, 1, kWizard);
	AThalassaMatchGameMode::SpawnHeroes(*Sim, Setup, CollectThalassaMapContent(*Test.World), 200.0f);

	TMap<int32, FVector> HeroOf;  // player -> where its hero stands
	for (const FThalassaEntityHandle& Entity : Sim->GetAllEntities())
	{
		const FThalassaEntityInfo Info = Sim->GetEntityInfo(Entity);
		int32 Owner = -1;
		int32 Team = -1;
		bool bFound = false;
		Sim->GetEntityOwnership(Entity, Owner, Team, bFound);
		if (bFound && Info.Kind == EThalassaUnitKind::Hero)
		{
			HeroOf.Add(Owner, Sim->GetEntityTransform(Entity).GetLocation());
			const FThalassaLobbyPlayer* Seat = Setup.Players.FindByPredicate([Owner](const FThalassaLobbyPlayer& P) { return P.PlayerId == Owner; });
			if (TestNotNull(TEXT("a hero of a lobby player"), Seat))
			{
				TestEqual(TEXT("the picked hero"), Info.DefId, Seat->HeroDefId);
				TestEqual(TEXT("on the seat's team"), Team, Seat->Team);
			}
		}
	}
	TestEqual(TEXT("a hero per lobby player"), HeroOf.Num(), 3);
	if (HeroOf.Num() == 3)
	{
		TestTrue(TEXT("the first hero on its team's start"), HeroOf[1].Equals(FVector(-2000.0, 0.0, HeroOf[1].Z), 1.0));
		TestTrue(TEXT("a teammate beside it"), FVector::Dist2D(HeroOf[1], HeroOf[2]) > 150.0);
		TestTrue(TEXT("the enemy at the other start"), HeroOf[3].Equals(FVector(2000.0, 0.0, HeroOf[3].Z), 1.0));
	}
	return true;
}

// The online lobby without a server: the mirror of the server's message and what a search does when nobody answers. The
// whole path against a real server is the scripted run in docs/matchmaking.md (-ThalassaAutoOnline).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaOnlineLobbyTest, "Thalassa.FrontEnd.OnlineLobby", kThalassaTestFlags)
bool FThalassaOnlineLobbyTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaFrontEndTestIds;
	thalassa::net::LobbyStateMsg Msg;
	Msg.unique_heroes = false;
	Msg.your_seat = 1;
	Msg.seats.push_back({1, 0, 107, true, "Ania"});
	Msg.seats.push_back({2, 1, 0, false, FThalassaMatchmakingSession::ToProtocolName(TEXT("Za\x017C\x00F3\x0142\x0107"))});
	FThalassaMatchSetup Lobby;
	Lobby.MatchId = 4;
	UThalassaFrontEndSubsystem::MirrorLobby(Msg, Lobby);
	TestTrue(TEXT("online"), Lobby.bOnline);
	TestFalse(TEXT("duplicates allowed"), Lobby.bUniqueHeroes);
	if (!TestEqual(TEXT("two seats"), Lobby.Players.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("the other is locked"), Lobby.Players[0].bLocked && !Lobby.Players[0].bLocal);
	TestEqual(TEXT("with its hero"), Lobby.Players[0].HeroDefId, kAssassin);
	TestTrue(TEXT("we are the second seat"), Lobby.Players[1].bLocal);
	TestEqual(TEXT("on team 1"), Lobby.Players[1].Team, 1);
	TestEqual(TEXT("names survive UTF-8"), Lobby.Players[1].Name, FString(TEXT("Za\x017C\x00F3\x0142\x0107")));

	TestEqual(TEXT("control characters go"), FString(UTF8_TO_TCHAR(FThalassaMatchmakingSession::ToProtocolName(TEXT("a\nb")).c_str())), FString(TEXT("ab")));
	const std::string Long = FThalassaMatchmakingSession::ToProtocolName(FString::ChrN(40, TEXT('\x0142')));
	TestEqual(TEXT("cut between characters"), static_cast<int32>(Long.size()), 24);
	TestTrue(TEXT("still a valid name"), thalassa::net::valid_player_name(Long));

	FThalassaMatchmakingSession Session;
	TestEqual(TEXT("off"), Session.GetState(), EThalassaMatchmakingState::Off);
	TestTrue(TEXT("a session starts"), Session.Start(TEXT("127.0.0.1"), 9, TEXT("Ania"), 100.0));
	Session.Tick(101.0);
	TestEqual(TEXT("logging in"), Session.GetState(), EThalassaMatchmakingState::Connecting);
	TestFalse(TEXT("no lobby to pick in"), Session.PickHero(kAssassin));
	Session.Tick(106.0);
	TestEqual(TEXT("nobody answers"), Session.GetState(), EThalassaMatchmakingState::Failed);
	TestFalse(TEXT("with a reason"), Session.GetError().IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaServerProbeOfflineTest, "Thalassa.FrontEnd.ServerProbeOffline", kThalassaTestFlags)
bool FThalassaServerProbeOfflineTest::RunTest(const FString& Parameters)
{
	FThalassaServerStatusProbe Probe;
	TestEqual(TEXT("unknown before the first check"), Probe.GetStatus().State, EThalassaServerState::Unknown);
	TestTrue(TEXT("our protocol is known"), Probe.GetStatus().ClientProtocol > 0);
	Probe.Configure(TEXT("127.0.0.1"), 9, /*IntervalSeconds=*/5.0f, /*TimeoutSeconds=*/0.2f);  // the discard port: no Thalassa server
	Probe.Tick(100.0);
	TestTrue(TEXT("a check is in flight"), Probe.IsChecking());
	Probe.Tick(100.1);
	TestTrue(TEXT("still waiting within the timeout"), Probe.IsChecking());
	Probe.Tick(100.5);
	TestFalse(TEXT("done after the timeout"), Probe.IsChecking());
	TestEqual(TEXT("offline"), Probe.GetStatus().State, EThalassaServerState::Offline);
	TestEqual(TEXT("one check"), Probe.GetStatus().Checks, 1);
	TestEqual(TEXT("the address asked"), Probe.GetStatus().Address, FString(TEXT("127.0.0.1:9")));
	Probe.Tick(101.0);
	TestFalse(TEXT("the next check waits for the interval"), Probe.IsChecking());
	Probe.CheckNow();
	Probe.Tick(101.1);
	TestTrue(TEXT("CheckNow asks at once"), Probe.IsChecking());

	Probe.Configure(TEXT("not a host name .invalid"), 27015, 5.0f, 0.2f);
	TestEqual(TEXT("a new address forgets the status"), Probe.GetStatus().State, EThalassaServerState::Unknown);
	Probe.Tick(200.0);
	TestEqual(TEXT("an unresolvable host is offline at once"), Probe.GetStatus().State, EThalassaServerState::Offline);
	TestFalse(TEXT("and says why"), Probe.GetStatus().Error.IsEmpty());
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
