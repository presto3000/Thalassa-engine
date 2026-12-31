#include "Rts/ThalassaBuildingGhost.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"

#include "Core/ThalassaTerrain.h"

AThalassaBuildingGhost::AThalassaBuildingGhost()
{
	PrimaryActorTick.bCanEverTick = false;
	Footprint = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Footprint"));
	Footprint->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Footprint->SetCastShadow(false);
	Footprint->SetGenerateOverlapEvents(false);
	Footprint->SetHiddenInGame(true);
	RootComponent = Footprint;
}

void AThalassaBuildingGhost::SetLook(UStaticMesh* Mesh, UMaterialInterface* Material)
{
	Footprint->SetStaticMesh(Mesh);
	Tint = Material ? UMaterialInstanceDynamic::Create(Material, this) : nullptr;
	if (Tint)
	{
		Footprint->SetMaterial(0, Tint);
	}
}

void AThalassaBuildingGhost::ShowAt(const FVector& Center, const FVector2D& HalfExtent, bool bInFits)
{
	bShown = true;
	bFits = bInFits;
	const FVector Ground = ThalassaTerrain::Lift(GetWorld(), Center);  // on the drawn ground (a level with high ground)
	SetActorLocation(FVector(Ground.X, Ground.Y, Ground.Z + HeightCm));
	SetActorScale3D(FVector(HalfExtent.X / 50.0, HalfExtent.Y / 50.0, 1.0));  // the plane is 100 x 100 cm
	if (Tint)
	{
		Tint->SetVectorParameterValue(ColorParameter, bInFits ? FitColor : BlockedColor);
	}
	Footprint->SetHiddenInGame(Footprint->GetStaticMesh() == nullptr);
}

void AThalassaBuildingGhost::HideGhost()
{
	bShown = false;
	Footprint->SetHiddenInGame(true);
}
