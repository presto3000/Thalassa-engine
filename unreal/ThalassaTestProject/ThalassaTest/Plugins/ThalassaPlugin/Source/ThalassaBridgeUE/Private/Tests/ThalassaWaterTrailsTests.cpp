#include "Misc/AutomationTest.h"

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "Presentation/ThalassaWaterTrails.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaWaterTrailsTest, "Thalassa.Presentation.WaterTrails", kThalassaTestFlags)
bool FThalassaWaterTrailsTest::RunTest(const FString& Parameters)
{
	// Stamps every Spacing along the path, continuing across frames: one path split anywhere stamps the same points.
	TArray<FVector2D> Whole;
	const double WholeCarry = AThalassaWaterTrails::PlaceStamps(FVector2D(0.0, 0.0), FVector2D(100.0, 0.0), 30.0, 0.0, Whole);
	TestEqual(TEXT("stamps at 30, 60, 90"), Whole.Num(), 3);
	TestTrue(TEXT("... the first after one spacing"), Whole.Num() == 3 && Whole[0].Equals(FVector2D(30.0, 0.0), 1e-9) &&
	         Whole[2].Equals(FVector2D(90.0, 0.0), 1e-9));
	TestTrue(TEXT("carry: 10 walked since the last stamp"), FMath::IsNearlyEqual(WholeCarry, 10.0, 1e-9));
	TArray<FVector2D> Split;
	double Carry = AThalassaWaterTrails::PlaceStamps(FVector2D(0.0, 0.0), FVector2D(45.0, 0.0), 30.0, 0.0, Split);
	Carry = AThalassaWaterTrails::PlaceStamps(FVector2D(45.0, 0.0), FVector2D(100.0, 0.0), 30.0, Carry, Split);
	TestTrue(TEXT("split path: the same stamps"), Split.Num() == 3 && Split[1].Equals(FVector2D(60.0, 0.0), 1e-9));
	TestTrue(TEXT("... and carry"), FMath::IsNearlyEqual(Carry, WholeCarry, 1e-9));
	TArray<FVector2D> None;
	TestTrue(TEXT("standing still: no stamp, carry kept"),
	         FMath::IsNearlyEqual(AThalassaWaterTrails::PlaceStamps(FVector2D(5.0, 5.0), FVector2D(5.0, 5.0), 30.0, 12.0, None), 12.0) &&
	         None.IsEmpty());
	TestTrue(TEXT("diagonal: on the line"),
	         AThalassaWaterTrails::PlaceStamps(FVector2D(0.0, 0.0), FVector2D(30.0, 40.0), 25.0, 0.0, None) >= 0.0 && None.Num() == 2 &&
	         None[0].Equals(FVector2D(15.0, 20.0), 1e-9));

	// The fade: framerate-independent (two half steps fade as much as one whole step).
	const float One = AThalassaWaterTrails::FadeAlpha(0.1f, 1.6f);
	const float Half = AThalassaWaterTrails::FadeAlpha(0.05f, 1.6f);
	TestTrue(TEXT("fade compounds"), FMath::IsNearlyEqual(1.0f - One, (1.0f - Half) * (1.0f - Half), 1e-6f));
	TestEqual(TEXT("no time, no fade"), AThalassaWaterTrails::FadeAlpha(0.0f, 1.6f), 0.0f);
	TestTrue(TEXT("37 % left after FadeSeconds"), FMath::IsNearlyEqual(1.0f - AThalassaWaterTrails::FadeAlpha(1.6f, 1.6f), 0.3679f, 1e-3f));

	// The target covers the box centered on the actor: U along world X, V along world Y.
	FThalassaTestWorld Test(TEXT("ThalassaWaterTrailsTest"));
	AThalassaWaterTrails* Trails = Test.World->SpawnActor<AThalassaWaterTrails>(FVector(1000.0, -500.0, 0.0), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("spawned"), Trails))
	{
		return false;
	}
	Trails->SizeCm = FVector2D(4000.0, 2000.0);
	const FBox2D Box = Trails->GetWorldBox();
	TestTrue(TEXT("box"), Box.Min.Equals(FVector2D(-1000.0, -1500.0)) && Box.Max.Equals(FVector2D(3000.0, 500.0)));
	const FVector2D Target(1024.0, 512.0);
	TestTrue(TEXT("min corner = pixel 0, 0"), AThalassaWaterTrails::WorldToTarget(Box, Target, Box.Min).Equals(FVector2D::ZeroVector));
	TestTrue(TEXT("center = target center"),
	         AThalassaWaterTrails::WorldToTarget(Box, Target, FVector2D(1000.0, -500.0)).Equals(FVector2D(512.0, 256.0)));
	TestTrue(TEXT("world X runs along U"),
	         AThalassaWaterTrails::WorldToTarget(Box, Target, FVector2D(3000.0, -1500.0)).Equals(FVector2D(1024.0, 0.0)));
	Trails->SizeCm = FVector2D(0.0, 100.0);
	TestFalse(TEXT("no size: no box"), Trails->GetWorldBox().bIsValid);
	return true;
}
