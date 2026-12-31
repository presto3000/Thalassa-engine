#pragma once

#include "CoreMinimal.h"

#include "Framework/ThalassaPlayerControllerBase.h"

#include "ThalassaLocalPlayerController.generated.h"

class UThalassaWorldSubsystem;

// AThalassaLocalPlayerController: input for a LOCAL match (UThalassaWorldSubsystem): everything of
// AThalassaPlayerControllerBase (select, move, attack-move, Q W E R cast, Ctrl+Q W E R learn, items), with the orders
// sent to the local simulation as ordinary commands, so the simulation decides what is legal. As in a real match you
// command only the local player's own units; others are inspected. The match from the lobby
// (AThalassaMatchGameMode, docs/front_end.md) uses it as it is; the sandbox's controller adds its test keys and may
// command any unit (CanCommandAnyUnit).
UCLASS()
class THALASSABRIDGEUE_API AThalassaLocalPlayerController : public AThalassaPlayerControllerBase
{
	GENERATED_BODY()

protected:
	// True: every unit of the match may be commanded (both teams, neutrals), e.g. to drive both sides of a test.
	virtual bool CanCommandAnyUnit() const { return false; }

	UThalassaWorldSubsystem* GetSim() const;

	virtual bool CanCommandEntity(const FThalassaEntityHandle& Entity) const override;
	virtual void SendCommand(const thalassa::sim::Command& Command) override;
};
