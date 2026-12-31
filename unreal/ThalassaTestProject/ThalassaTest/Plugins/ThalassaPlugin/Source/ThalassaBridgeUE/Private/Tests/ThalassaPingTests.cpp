// Unreal automation tests for the local ping's world marker (AThalassaPlayerControllerBase::Ping / PingEffect,
// docs/minimap.md "Pings"): the configured Niagara system, a marker per ping at the ground point, at most
// MaxPingEffects at once. Niagara creates no components where nothing can render (-nullrhi, dedicated server): there
// the test checks the configuration and that a ping changes nothing; the markers themselves are checked by running it
// with rendering (without -nullrhi). Whether the marker looks right needs a window and is not covered here:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa.Ping; Quit" -unattended -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "UObject/UObjectIterator.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

#include "Framework/ThalassaPlayerControllerBase.h"
#include "Net/ThalassaNetPlayerController.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaPingEffectTest, "Thalassa.Ping.WorldMarker", kThalassaTestFlags)
bool FThalassaPingEffectTest::RunTest(const FString& Parameters)
{
	// The configured system (Config/DefaultGame.ini), also for controller subclasses (config is inherited).
	for (UClass* Controller : {AThalassaPlayerControllerBase::StaticClass(), AThalassaNetPlayerController::StaticClass()})
	{
		TestNotNull(*FString::Printf(TEXT("%s: PingEffect is configured and loads"), *Controller->GetName()),
		            GetDefault<AThalassaPlayerControllerBase>(Controller)->PingEffect.LoadSynchronous());
	}
	UNiagaraSystem* System = GetDefault<AThalassaPlayerControllerBase>()->PingEffect.LoadSynchronous();
	if (!System)
	{
		return false;
	}

	// A controller without a minimap (no BeginPlay in the test world): Ping spawns the marker itself.
	FThalassaTestWorld Test(TEXT("ThalassaPingEffectTest"));
	AThalassaPlayerControllerBase* Player = Test.World->SpawnActor<AThalassaPlayerControllerBase>();
	if (!TestNotNull(TEXT("controller"), Player))
	{
		return false;
	}
	const FVector Ground(1200.0, -800.0, 0.0);
	Player->Ping(Ground);
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("No rendering (-nullrhi): Niagara spawns no markers; run with rendering to check them."));
		TestEqual(TEXT("no rendering: no marker, nothing else happens"), Player->GetPingEffectCount(), 0);
		return true;
	}
	TestEqual(TEXT("one marker"), Player->GetPingEffectCount(), 1);
	const UNiagaraComponent* Marker = nullptr;
	for (TObjectIterator<UNiagaraComponent> It; It; ++It)
	{
		if (It->GetWorld() == Test.World)
		{
			Marker = *It;
		}
	}
	if (TestNotNull(TEXT("marker component in the world"), Marker))
	{
		TestTrue(TEXT("plays the configured system"), Marker->GetAsset() == System);
		TestTrue(TEXT("at the ground point, PingEffectHeight above it"), Marker->GetComponentLocation().Equals(
			Ground + FVector(0.0, 0.0, static_cast<double>(Player->PingEffectHeight)), 1e-3));
	}

	// Ping spam: the oldest markers end, at most MaxPingEffects play.
	for (int32 I = 0; I < Player->MaxPingEffects + 3; ++I)
	{
		Player->Ping(Ground + FVector(100.0 * I, 0.0, 0.0));
	}
	TestEqual(TEXT("at most MaxPingEffects"), Player->GetPingEffectCount(), Player->MaxPingEffects);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
