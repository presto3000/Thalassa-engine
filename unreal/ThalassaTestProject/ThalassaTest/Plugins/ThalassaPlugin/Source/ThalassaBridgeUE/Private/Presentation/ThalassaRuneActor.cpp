#include "Presentation/ThalassaRuneActor.h"

#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

#include "Presentation/ThalassaMinimapIconComponent.h"

AThalassaRuneActor::AThalassaRuneActor()
{
	PrimaryActorTick.bCanEverTick = true;  // turning and floating; the presenter places the actor
	RuneIcon = CreateDefaultSubobject<UThalassaMinimapIconComponent>(TEXT("RuneIcon"));
	RuneIcon->Icon.Size = 9.0f;
	RuneIcon->Icon.bTintByRelation = false;  // its own color: a rune belongs to nobody
	RuneIcon->Icon.DrawOrder = 1;            // over creeps, under heroes
}

void AThalassaRuneActor::NativeOnPresented(const FThalassaEntityInfo& Info)
{
	Super::NativeOnPresented(Info);
	RuneId = Info.RuneId;
	const FLinearColor Color = RuneColors.FindRef(RuneId, FLinearColor::White);
	RuneIcon->Icon.Brush.TintColor = FSlateColor(Color);
	if (UStaticMeshComponent* Body = GetBodyMesh())
	{
		RestLocation = Body->GetRelativeLocation();
		for (int32 Index = 0; Index < Body->GetNumMaterials(); ++Index)
		{
			if (UMaterialInstanceDynamic* Material = Body->CreateDynamicMaterialInstance(Index))
			{
				Material->SetVectorParameterValue(ColorParameter, Color);
			}
		}
	}
}

void AThalassaRuneActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Age += DeltaSeconds;
	if (UStaticMeshComponent* Body = GetBodyMesh())
	{
		const float Phase = Age / FMath::Max(FloatSeconds, 0.1f) * UE_TWO_PI;
		Body->SetRelativeLocationAndRotation(RestLocation + FVector(0.0, 0.0, FloatHeightCm * (0.5f - 0.5f * FMath::Cos(Phase))),
		                                     FRotator(0.0, FMath::Fmod(Age * TurnDegreesPerSecond, 360.0f), 0.0));
	}
}
