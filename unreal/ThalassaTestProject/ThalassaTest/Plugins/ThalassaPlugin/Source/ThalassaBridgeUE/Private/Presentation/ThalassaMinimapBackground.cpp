#include "Presentation/ThalassaMinimapBackground.h"

#include "Components/SceneComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"

AThalassaMinimapBackground::AThalassaMinimapBackground()
{
	PrimaryActorTick.bCanEverTick = false;
	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Static);
	SetRootComponent(Root);
}

FBox2D AThalassaMinimapBackground::GetWorldBox() const
{
	if (!Image || SizeCm.X <= 0.0 || SizeCm.Y <= 0.0)
	{
		return FBox2D(ForceInit);
	}
	const FVector2D Center(GetActorLocation());
	const FVector2D Half = SizeCm * 0.5;
	return FBox2D(Center - Half, Center + Half);
}

const AThalassaMinimapBackground* AThalassaMinimapBackground::FindInWorld(const UWorld* World)
{
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<AThalassaMinimapBackground> It(World); It; ++It)
	{
		if (It->GetWorldBox().bIsValid)
		{
			return *It;
		}
	}
	return nullptr;
}
