#include "Presentation/ThalassaBuildingActor.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

AThalassaBuildingActor::AThalassaBuildingActor()
{
	// A building does not turn (it has no facing to show) and stays where it fell for no corpse.
	TurnRateDegreesPerSecond = 0.0f;
}

void AThalassaBuildingActor::PostInitializeComponents()
{
	Super::PostInitializeComponents();
	USceneComponent* Root = GetRootComponent();
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		const FThalassaBuildingPart& Part = Parts[Index];
		if (!Part.Mesh || !Root)
		{
			continue;
		}
		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(this, *FString::Printf(TEXT("Part%d"), Index));
		Component->SetStaticMesh(Part.Mesh);
		Component->SetRelativeTransform(Part.Transform);
		// Clicks on any part pick the building (the player controller traces ClickTraceChannel, Visibility by
		// default); nothing else collides with it (the simulation decides where units walk).
		Component->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Component->SetCollisionResponseToAllChannels(ECR_Ignore);
		Component->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
		Component->SetCanEverAffectNavigation(false);
		if (Part.Material)
		{
			for (int32 Slot = 0; Slot < Component->GetNumMaterials(); ++Slot)
			{
				Component->SetMaterial(Slot, Part.Material);
			}
		}
		Component->SetupAttachment(Root);
		Component->RegisterComponent();
		PartComponents.Add(Component);
	}
}
