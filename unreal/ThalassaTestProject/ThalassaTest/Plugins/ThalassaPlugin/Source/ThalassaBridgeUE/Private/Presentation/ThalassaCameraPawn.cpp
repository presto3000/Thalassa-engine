#include "Presentation/ThalassaCameraPawn.h"

#include "Camera/CameraComponent.h"
#include "Components/InputComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "InputCoreTypes.h"

#include "Core/ThalassaTerrain.h"

AThalassaCameraPawn::AThalassaCameraPawn()
{
	PrimaryActorTick.bCanEverTick = true;
	SetActorEnableCollision(false);

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	Arm = CreateDefaultSubobject<USpringArmComponent>(TEXT("Arm"));
	Arm->SetupAttachment(Root);
	Arm->bDoCollisionTest = false;
	Arm->bEnableCameraLag = true;
	Arm->CameraLagSpeed = 12.0f;
	Arm->TargetArmLength = DefaultZoom;
	Arm->SetRelativeRotation(FRotator(Pitch, 0.0f, 0.0f));

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(Arm, USpringArmComponent::SocketName);
}

void AThalassaCameraPawn::BeginPlay()
{
	Super::BeginPlay();
	StartLocation = GetActorLocation();
	bCameraLagByDefault = Arm->bEnableCameraLag;
	Arm->TargetArmLength = DefaultZoom;
	Arm->SetRelativeRotation(FRotator(Pitch, 0.0f, 0.0f));
}

void AThalassaCameraPawn::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);
	PlayerInputComponent->BindKey(EKeys::MouseScrollUp, IE_Pressed, this, &AThalassaCameraPawn::ZoomIn);
	PlayerInputComponent->BindKey(EKeys::MouseScrollDown, IE_Pressed, this, &AThalassaCameraPawn::ZoomOut);
	PlayerInputComponent->BindKey(EKeys::Home, IE_Pressed, this, &AThalassaCameraPawn::ResetView);
}

void AThalassaCameraPawn::ZoomIn()
{
	Arm->TargetArmLength = FMath::Clamp(Arm->TargetArmLength * 0.85f, MinZoom, MaxZoom);
}

void AThalassaCameraPawn::ZoomOut()
{
	Arm->TargetArmLength = FMath::Clamp(Arm->TargetArmLength / 0.85f, MinZoom, MaxZoom);
}

void AThalassaCameraPawn::ResetView()
{
	SetActorLocation(StartLocation);
	Arm->TargetArmLength = DefaultZoom;
}

void AThalassaCameraPawn::FocusOn(FVector WorldLocation, bool bSnap)
{
	SetActorLocation(FVector(WorldLocation.X, WorldLocation.Y, GetActorLocation().Z));
	if (bSnap)
	{
		Arm->bEnableCameraLag = false;
		SnapFramesLeft = 2;
	}
}

void AThalassaCameraPawn::FollowGround(float DeltaTime)
{
	const AThalassaTerrain* Terrain = AThalassaTerrain::Find(GetWorld());
	if (!Terrain || GroundFollowSpeed <= 0.0f)
	{
		return;
	}
	// The start height is above the simulation's flat ground; on high ground the same height above the terrain.
	const FVector At = GetActorLocation();
	const double Target = StartLocation.Z + Terrain->Field.HeightAt(At.X, At.Y);
	SetActorLocation(FVector(At.X, At.Y, FMath::FInterpTo(At.Z, Target, static_cast<double>(DeltaTime), GroundFollowSpeed)));
}

void AThalassaCameraPawn::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (SnapFramesLeft > 0 && --SnapFramesLeft == 0)
	{
		Arm->bEnableCameraLag = bCameraLagByDefault;
	}
	FollowGround(DeltaTime);

	const APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC)
	{
		return;
	}

	FVector2D Input = FVector2D::ZeroVector;  // X = forward (+X world), Y = right (+Y world)
	if (PC->IsInputKeyDown(EKeys::Up)) Input.X += 1.0;
	if (PC->IsInputKeyDown(EKeys::Down)) Input.X -= 1.0;
	if (PC->IsInputKeyDown(EKeys::Right)) Input.Y += 1.0;
	if (PC->IsInputKeyDown(EKeys::Left)) Input.Y -= 1.0;

	if (EdgePanPixels > 0.0f && !bEdgePanSuppressed)
	{
		float MouseX = 0.0f;
		float MouseY = 0.0f;
		int32 SizeX = 0;
		int32 SizeY = 0;
		PC->GetViewportSize(SizeX, SizeY);
		if (PC->GetMousePosition(MouseX, MouseY) && SizeX > 0 && SizeY > 0)
		{
			if (MouseX <= EdgePanPixels) Input.Y -= 1.0;
			if (MouseX >= static_cast<float>(SizeX) - EdgePanPixels) Input.Y += 1.0;
			if (MouseY <= EdgePanPixels) Input.X += 1.0;
			if (MouseY >= static_cast<float>(SizeY) - EdgePanPixels) Input.X -= 1.0;
		}
	}

	if (!Input.IsNearlyZero())
	{
		const double Speed = static_cast<double>(PanSpeed) * static_cast<double>(Arm->TargetArmLength / DefaultZoom);
		const FVector2D Dir = Input.GetSafeNormal();
		AddActorWorldOffset(FVector(Dir.X, Dir.Y, 0.0) * Speed * static_cast<double>(DeltaTime));
	}
}
