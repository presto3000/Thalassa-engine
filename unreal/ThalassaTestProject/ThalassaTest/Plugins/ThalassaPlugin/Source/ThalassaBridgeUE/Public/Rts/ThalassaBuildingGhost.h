#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "ThalassaBuildingGhost.generated.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;

// The building placement preview of an Rts match (StarCraft 2's ghost): a flat box over the footprint the building would
// take, green where it fits, red where it does not. Its mesh and material are content (AThalassaRtsPlayerController's
// PlacementMesh / PlacementMaterial in DefaultGame.ini; the material's vector parameter ColorParameter tints it). Without
// a mesh it draws nothing and placement still works.
UCLASS(NotPlaceable, Transient)
class THALASSABRIDGEUE_API AThalassaBuildingGhost : public AActor
{
	GENERATED_BODY()

public:
	AThalassaBuildingGhost();

	// Mesh: a 100 x 100 cm plane (the engine's BasicShapes/Plane) scaled to the footprint.
	void SetLook(UStaticMesh* Mesh, UMaterialInterface* Material);

	// Shows the ghost centered at Center over a footprint of HalfExtent (Unreal units), green or red.
	void ShowAt(const FVector& Center, const FVector2D& HalfExtent, bool bFits);
	void HideGhost();

	[[nodiscard]] bool IsShown() const { return bShown; }
	[[nodiscard]] bool ShowsFit() const { return bFits; }

	UPROPERTY(EditAnywhere, Category = "Thalassa|Rts")
	FName ColorParameter = TEXT("Color");
	UPROPERTY(EditAnywhere, Category = "Thalassa|Rts")
	FLinearColor FitColor = FLinearColor(0.1f, 1.0f, 0.25f, 0.4f);
	UPROPERTY(EditAnywhere, Category = "Thalassa|Rts")
	FLinearColor BlockedColor = FLinearColor(1.0f, 0.1f, 0.1f, 0.4f);
	// Above the ground, so it never z-fights with it.
	UPROPERTY(EditAnywhere, Category = "Thalassa|Rts")
	float HeightCm = 6.0f;

private:
	UPROPERTY(VisibleAnywhere, Category = "Thalassa|Rts")
	TObjectPtr<UStaticMeshComponent> Footprint;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Tint;
	bool bShown = false;
	bool bFits = false;
};
