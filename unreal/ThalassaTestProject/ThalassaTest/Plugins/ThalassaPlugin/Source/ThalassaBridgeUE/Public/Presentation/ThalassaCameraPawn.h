#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"

#include "ThalassaCameraPawn.generated.h"

class UCameraComponent;
class USpringArmComponent;

// AThalassaCameraPawn: a top-down MOBA/RTS camera. It is only a viewpoint: it has no collision and nothing in the
// simulation knows about it.
//   Arrow keys or the mouse at the screen edge   pan
//   Mouse wheel                                  zoom
//   Home                                         back to the start point
// The minimap (UThalassaMinimapWidget) moves it with FocusOn.
UCLASS()
class THALASSABRIDGEUE_API AThalassaCameraPawn : public APawn
{
	GENERATED_BODY()

public:
	AThalassaCameraPawn();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

	// Pan speed at the default zoom, Unreal units per second (scales with the zoom).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Camera")
	float PanSpeed = 2500.0f;

	// Pixels from the viewport border that start edge panning (0 = off).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Camera")
	float EdgePanPixels = 12.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Camera")
	float MinZoom = 800.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Camera")
	float MaxZoom = 9000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Camera")
	float DefaultZoom = 3200.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Camera")
	float Pitch = -60.0f;

	// On a level with high ground (AThalassaTerrain) the focus point follows the ground's height under it, easing
	// towards it at this rate (FMath::FInterpTo speed; 0 = stays at its start height, as on a flat level).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Camera")
	float GroundFollowSpeed = 5.0f;

	// Moves the focus point's height towards the ground under it (Tick calls it; public for tests).
	void FollowGround(float DeltaTime);

	// Centers the view on WorldLocation. bSnap: jump there without the camera lag's glide (minimap clicks / drags).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Camera")
	void FocusOn(FVector WorldLocation, bool bSnap = false);

	// While true, the mouse at the screen edge does not pan (the cursor is on a HUD element such as the minimap).
	// Arrow keys still pan.
	void SetEdgePanSuppressed(bool bSuppressed) { bEdgePanSuppressed = bSuppressed; }

private:
	void ZoomIn();
	void ZoomOut();
	void ResetView();

	UPROPERTY(VisibleAnywhere, Category = "Thalassa|Camera")
	TObjectPtr<USpringArmComponent> Arm;

	UPROPERTY(VisibleAnywhere, Category = "Thalassa|Camera")
	TObjectPtr<UCameraComponent> Camera;

	FVector StartLocation = FVector::ZeroVector;
	bool bEdgePanSuppressed = false;
	bool bCameraLagByDefault = true;
	// Frames left with the camera lag switched off after a snapping FocusOn (the arm must update once without lag;
	// its tick may run before or after this pawn's).
	int32 SnapFramesLeft = 0;
};
