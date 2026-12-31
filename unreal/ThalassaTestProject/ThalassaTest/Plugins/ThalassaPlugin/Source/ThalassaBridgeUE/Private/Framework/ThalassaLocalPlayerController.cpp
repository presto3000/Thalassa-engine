#include "Framework/ThalassaLocalPlayerController.h"

#include "Engine/World.h"

#include "Local/ThalassaWorldSubsystem.h"
#include "Presentation/ThalassaUnitActor.h"

UThalassaWorldSubsystem* AThalassaLocalPlayerController::GetSim() const
{
	return GetWorld() ? GetWorld()->GetSubsystem<UThalassaWorldSubsystem>() : nullptr;
}

bool AThalassaLocalPlayerController::CanCommandEntity(const FThalassaEntityHandle& Entity) const
{
	const UThalassaWorldSubsystem* Sim = GetSim();
	if (!Sim)
	{
		return false;
	}
	int32 OwnerPlayer = -1;
	int32 Team = -1;
	bool bFound = false;
	Sim->GetEntityOwnership(Entity, OwnerPlayer, Team, bFound);
	return bFound && (CanCommandAnyUnit() || OwnerPlayer == Sim->GetLocalPlayerId());
}

void AThalassaLocalPlayerController::SendCommand(const thalassa::sim::Command& Command)
{
	if (UThalassaWorldSubsystem* Sim = GetSim())
	{
		Sim->SubmitOrder(Command);
	}
}
