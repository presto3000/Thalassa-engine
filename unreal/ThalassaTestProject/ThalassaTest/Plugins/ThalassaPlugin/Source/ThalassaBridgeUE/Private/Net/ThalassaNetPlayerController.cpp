#include "Net/ThalassaNetPlayerController.h"

#include "Engine/World.h"
#include "InputCoreTypes.h"

#include "Net/ThalassaNetClientSubsystem.h"
#include "Presentation/ThalassaUnitActor.h"

UThalassaNetClientSubsystem* AThalassaNetPlayerController::GetNet() const
{
	UThalassaNetClientSubsystem* Net = GetWorld() ? GetWorld()->GetSubsystem<UThalassaNetClientSubsystem>() : nullptr;
	return (Net && Net->IsJoined()) ? Net : nullptr;
}

void AThalassaNetPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();
	BindKeyLambda(EKeys::One, [this]() { RequestSpawnAtCursor(101); });
	BindKeyLambda(EKeys::Two, [this]() { RequestSpawnAtCursor(102); });
	BindKeyLambda(EKeys::Three, [this]() { RequestSpawnAtCursor(103); });
	BindKeyLambda(EKeys::Four, [this]() { RequestBuildingAtCursor(1); });
	BindKeyLambda(EKeys::Five, [this]() { RequestBuildingAtCursor(2); });
}

void AThalassaNetPlayerController::GetHelpLines(TArray<FString>& OutLines) const
{
	Super::GetHelpLines(OutLines);
	OutLines.Add(TEXT("1 / 2 / 3 request footman / archer / scout | 4 / 5 request house / tower (server rules apply)"));
}

bool AThalassaNetPlayerController::CanCommandEntity(const FThalassaEntityHandle& Entity) const
{
	const UThalassaNetClientSubsystem* Net = GetNet();
	return Net && Net->IsOwnedByLocalPlayer(Entity);
}

void AThalassaNetPlayerController::SendCommand(const thalassa::sim::Command& Command)
{
	if (UThalassaNetClientSubsystem* Net = GetNet())
	{
		(void)Net->SubmitOrder(Command);
	}
}

void AThalassaNetPlayerController::RequestSpawnAtCursor(int32 UnitType)
{
	if (IsCtrlDown())
	{
		return;  // Ctrl + digit = nav debug layers
	}
	FVector Where;
	if (UThalassaNetClientSubsystem* Net = GetNet(); Net && GetGroundPointUnderCursor(Where))
	{
		(void)Net->RequestSpawn(UnitType, Where);
	}
}

void AThalassaNetPlayerController::RequestBuildingAtCursor(int32 BuildingType)
{
	if (IsCtrlDown())
	{
		return;
	}
	FVector Where;
	if (UThalassaNetClientSubsystem* Net = GetNet(); Net && GetGroundPointUnderCursor(Where))
	{
		(void)Net->RequestBuilding(BuildingType, Where);
	}
}
