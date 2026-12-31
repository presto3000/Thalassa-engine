#pragma once

#include "CoreMinimal.h"

#include "Framework/ThalassaPlayerControllerBase.h"

#include "ThalassaNetPlayerController.generated.h"

class UThalassaNetClientSubsystem;

// AThalassaNetPlayerController: input for a networked match. Selection, move, attack and Q W E R casting come from
// AThalassaPlayerControllerBase; only YOUR units can be commanded (the server enforces it too). Orders go through
// UThalassaNetClientSubsystem: moves / attacks are predicted instantly and validated by the server.
//   1 / 2 / 3   ask the server to spawn unit type 101 / 102 / 103 at the cursor (server rules apply:
//               your own side only, capped, rate limited; start the server with --client-spawns)
//   4 / 5       ask the server to build building type 1 (house) / 2 (tower) at the cursor
UCLASS()
class THALASSABRIDGEUE_API AThalassaNetPlayerController : public AThalassaPlayerControllerBase
{
	GENERATED_BODY()

public:
	virtual void SetupInputComponent() override;
	virtual void GetHelpLines(TArray<FString>& OutLines) const override;

protected:
	virtual bool CanCommandEntity(const FThalassaEntityHandle& Entity) const override;
	virtual void SendCommand(const thalassa::sim::Command& Command) override;

private:
	UThalassaNetClientSubsystem* GetNet() const;
	void RequestSpawnAtCursor(int32 UnitType);
	void RequestBuildingAtCursor(int32 BuildingType);
};
