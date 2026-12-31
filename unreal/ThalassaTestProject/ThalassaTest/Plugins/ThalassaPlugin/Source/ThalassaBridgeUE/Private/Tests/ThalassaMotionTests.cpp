// Unreal automation tests for unit motion in the presentation (docs/unit_motion.md): actors drawn between the last two
// simulation ticks (IThalassaSimSource::GetTickAlpha, UThalassaPresenterComponent), health bars following the drawn
// units (IThalassaDrawnLocations), and actors turning at their turn rate instead of snapping. Run headless:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "Components/InstancedStaticMeshComponent.h"

#include "Core/ThalassaSimQueries.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Net/ThalassaNetClientSubsystem.h"
#include "Presentation/ThalassaHealthBars.h"
#include "Presentation/ThalassaPresenterComponent.h"
#include "Presentation/ThalassaUnitActor.h"

namespace ThalassaMotionTests
{
	constexpr int32 kCreepDef = 104;
	constexpr float kTick = 1.0f / 60.0f;

	// A presenter on its own actor in the test world.
	UThalassaPresenterComponent* NewPresenter(const FThalassaTestWorld& Test)
	{
		AActor* Owner = Test.World->SpawnActor<AActor>();
		UThalassaPresenterComponent* Presenter = NewObject<UThalassaPresenterComponent>(Owner);
		Presenter->RegisterComponent();
		return Presenter;
	}

	FVector SimLocation(const UThalassaWorldSubsystem& Local, const FThalassaEntityHandle& Entity)
	{
		return Local.GetEntityTransform(Entity).GetLocation();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMotionInterpolationTest, "Thalassa.Presentation.MotionInterpolation", kThalassaTestFlags)
bool FThalassaMotionInterpolationTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaMotionTests;
	FThalassaTestWorld Test(TEXT("ThalassaMotionInterpolationTest"));
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Local))
	{
		return false;
	}
	UThalassaPresenterComponent* Presenter = NewPresenter(Test);
	Local->StartMatch(41);
	const FThalassaEntityHandle Creep = Local->SpawnUnitFromDef(kCreepDef, FVector::ZeroVector, 2, 1);
	Local->MoveUnitTo(Creep, FVector(5000.0, 0.0, 0.0), 0.0f);
	TestEqual(TEXT("nothing ran yet: alpha 1"), Local->GetTickAlpha(), 1.0f);

	// First sight: drawn where it is.
	TestEqual(TEXT("two ticks of real time"), Local->AdvanceTime(kTick * 2.0f + 0.0001f), 2);
	Presenter->Present(*Local);
	AThalassaUnitActor* Actor = Presenter->FindActor(Creep);
	if (!TestNotNull(TEXT("the creep has an actor"), Actor))
	{
		return false;
	}
	TestTrue(TEXT("first sight: drawn at its simulated location"), Actor->GetActorLocation().Equals(SimLocation(*Local, Creep), 0.01));

	// One more tick, then half a tick of real time: drawn half way between the last two ticks, one tick behind.
	const FVector AtTick2 = SimLocation(*Local, Creep);
	TestEqual(TEXT("one tick"), Local->AdvanceTime(kTick), 1);
	Presenter->Present(*Local);
	const FVector AtTick3 = SimLocation(*Local, Creep);
	TestTrue(TEXT("the creep walks"), AtTick3.X > AtTick2.X + 1.0);
	TestEqual(TEXT("frame without a tick"), Local->AdvanceTime(kTick * 0.5f), 0);
	const float Alpha = Local->GetTickAlpha();
	TestTrue(TEXT("alpha about one half"), FMath::IsNearlyEqual(Alpha, 0.5f, 0.02f));
	Presenter->Present(*Local);
	TestTrue(TEXT("drawn between the last two ticks"),
	         Actor->GetActorLocation().Equals(FMath::Lerp(AtTick2, AtTick3, static_cast<double>(Alpha)), 0.01));

	// Health bars stay on the drawn unit, not on the simulated location.
	const AThalassaHealthBars* Bars = Presenter->GetHealthBars();
	FTransform Bar;
	if (TestTrue(TEXT("one bar"), Bars && Bars->GetBarCount() == 1) &&
	    TestTrue(TEXT("bar transform"), Bars->GetBarsComponent()->GetInstanceTransform(0, Bar, /*bWorldSpace=*/true)))
	{
		// The bar's lower edge is straight above the drawn unit (a creep's height); the bar grows from it along its own
		// up axis, by half its drawn height.
		const FVector LowerEdge = Actor->GetActorLocation() + FVector(0.0, 0.0, static_cast<double>(Bars->CreepBar.HeightAboveGround));
		const FVector Offset = Bar.GetLocation() - LowerEdge;
		const FVector BarUp = Bar.GetRotation().GetAxisY();
		const double HalfHeight = Bar.GetScale3D().Y * static_cast<double>(Bars->MeshSize) * 0.5;
		TestTrue(TEXT("the bar is above the drawn unit"), (Offset - BarUp * FVector::DotProduct(Offset, BarUp)).Size() < 0.01 &&
			FMath::IsNearlyEqual(FMath::Abs(FVector::DotProduct(Offset, BarUp)), HalfHeight, 0.01));
	}

	// Several ticks in one frame: drawn from about one tick of velocity before the last tick.
	TestEqual(TEXT("three ticks in one frame"), Local->AdvanceTime(kTick * 2.5f), 3);
	Presenter->Present(*Local);
	FVector Now;
	FVector Velocity;
	TestTrue(TEXT("motion query"), ThalassaSimQueries::GetMotion(Local->GetPresentedSim(), Creep, Now, Velocity));
	TestTrue(TEXT("still walking"), Velocity.X > 0.0);
	const FVector OneTickBack = Now - Velocity * static_cast<double>(kTick);
	TestTrue(TEXT("drawn between the estimated last tick and now"),
	         Actor->GetActorLocation().Equals(FMath::Lerp(OneTickBack, Now, static_cast<double>(Local->GetTickAlpha())), 0.05));

	// Paused or stepped by hand: exactly the presented tick.
	Local->SetPaused(true);
	TestEqual(TEXT("paused: alpha 1"), Local->GetTickAlpha(), 1.0f);
	Presenter->Present(*Local);
	TestTrue(TEXT("paused: drawn at the tick"), Actor->GetActorLocation().Equals(SimLocation(*Local, Creep), 0.01));
	Local->SetPaused(false);
	Local->StepTicks(1);
	TestEqual(TEXT("stepped: alpha 1"), Local->GetTickAlpha(), 1.0f);
	Presenter->Present(*Local);
	TestTrue(TEXT("stepped: drawn at the tick"), Actor->GetActorLocation().Equals(SimLocation(*Local, Creep), 0.01));

	// A new match is a jump: drawn where the new world has it.
	Local->StartMatch(42);
	const FThalassaEntityHandle Fresh = Local->SpawnUnitFromDef(kCreepDef, FVector(-3000.0, 0.0, 0.0), 2, 1);
	Local->MoveUnitTo(Fresh, FVector(-5000.0, 0.0, 0.0), 0.0f);
	(void)Local->AdvanceTime(kTick * 1.5f);
	Presenter->Present(*Local);
	const AThalassaUnitActor* FreshActor = Presenter->FindActor(Fresh);
	TestTrue(TEXT("new match: drawn at its simulated location"),
	         FreshActor && FreshActor->GetActorLocation().Equals(SimLocation(*Local, Fresh), 0.01));

	// A source without a clock to follow draws its tick as is.
	const UThalassaNetClientSubsystem* Net = Test.World->GetSubsystem<UThalassaNetClientSubsystem>();
	TestTrue(TEXT("network client not joined: alpha 1"), Net && Net->GetTickAlpha() == 1.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaMotionTurningTest, "Thalassa.Presentation.MotionTurning", kThalassaTestFlags)
bool FThalassaMotionTurningTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaMotionTests;
	FThalassaTestWorld Test(TEXT("ThalassaMotionTurningTest"));
	UThalassaWorldSubsystem* Local = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Local))
	{
		return false;
	}
	UThalassaPresenterComponent* Presenter = NewPresenter(Test);
	Local->StartMatch(43);
	const FThalassaEntityHandle Creep = Local->SpawnUnitFromDef(kCreepDef, FVector::ZeroVector, 2, 1);
	Local->MoveUnitTo(Creep, FVector(5000.0, 0.0, 0.0), 0.0f);
	Local->StepTicks(1);
	Presenter->Present(*Local);
	AThalassaUnitActor* Actor = Presenter->FindActor(Creep);
	if (!TestNotNull(TEXT("the creep has an actor"), Actor))
	{
		return false;
	}
	TestTrue(TEXT("first sight: faces where it walks (+X)"), FMath::IsNearlyEqual(Actor->GetActorRotation().Yaw, 0.0, 0.01));

	// A new order 15 m to the side (+Y, yaw 90; about 2.7 s of walking): one tick turns it by at most a tick's worth
	// of the turn rate.
	const FVector Here = SimLocation(*Local, Creep);
	Local->MoveUnitTo(Creep, Here + FVector(0.0, 1500.0, 0.0), 0.0f);
	Local->StepTicks(1);
	Presenter->Present(*Local);
	const double MaxPerTick = static_cast<double>(Actor->TurnRateDegreesPerSecond) * static_cast<double>(kTick);
	const double Yaw = Actor->GetActorRotation().Yaw;
	TestTrue(TEXT("turning, not snapped"), Yaw > 0.1 && Yaw < 90.0 - 0.1);
	TestTrue(TEXT("by at most the turn rate"), Yaw <= MaxPerTick + 0.01);

	// Half a second later it faces the new way; once it arrives and stops it keeps facing it (no snap to yaw 0).
	Local->StepTicks(30);
	Presenter->Present(*Local);
	TestTrue(TEXT("turned to the new heading"), FMath::IsNearlyEqual(Actor->GetActorRotation().Yaw, 90.0, 0.5));
	Local->StepTicks(240);
	Presenter->Present(*Local);
	FVector At;
	FVector Velocity;
	(void)ThalassaSimQueries::GetMotion(Local->GetPresentedSim(), Creep, At, Velocity);
	TestTrue(TEXT("arrived and stopped"), Velocity.IsNearlyZero());
	TestTrue(TEXT("standing: keeps its facing"), FMath::IsNearlyEqual(Actor->GetActorRotation().Yaw, 90.0, 0.5));

	// Turn rate 0: turns at once.
	Actor->TurnRateDegreesPerSecond = 0.0f;
	Local->MoveUnitTo(Creep, At + FVector(-300.0, 0.0, 0.0), 0.0f);
	Local->StepTicks(1);
	Presenter->Present(*Local);
	TestTrue(TEXT("turn rate 0: faces -X at once"), FMath::IsNearlyEqual(FMath::Abs(Actor->GetActorRotation().Yaw), 180.0, 0.01));
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
