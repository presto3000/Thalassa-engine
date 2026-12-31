#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaEntityHandle.h"

#include "ThalassaRtsCommandCard.generated.h"

namespace thalassa::sim { class SimWorld; }

// What a command card button does (docs/rts.md).
UENUM(BlueprintType)
enum class EThalassaRtsCardAction : uint8
{
	Train,  // the selected building queues the unit
	Build,  // the selected workers' nearest one builds the building (the controller first asks where: placement)
};

// One button of StarCraft 2's command card: slot 0-4 on the keys Q W E R T (StarCraft 2's grid layout).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaRtsCardEntry
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 Slot = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") FString Key;  // "Q" .. "T"
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") EThalassaRtsCardAction Action = EThalassaRtsCardAction::Train;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 DefId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 CostCrystals = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 SupplyCost = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") float BuildSeconds = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") bool bAffordable = false;  // the player has the crystals now
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") bool bEnabled = false;     // false: the building is unfinished
};

// The command card's rules, as pure functions over the presented simulation (tests call them directly). The card
// follows the first unit of the selection (StarCraft 2's active group): a building of PlayerId that trains units shows
// its units (Train), a worker of PlayerId its buildings (Build); anything else no buttons.
namespace ThalassaRtsCommandCard
{
	inline constexpr int32 kSlots = 5;

	// "Q", "W", "E", "R", "T" (empty past the card).
	THALASSABRIDGEUE_API FString SlotKey(int32 Slot);

	THALASSABRIDGEUE_API TArray<FThalassaRtsCardEntry> Make(const thalassa::sim::SimWorld* Sim,
	                                                        const TArray<FThalassaEntityHandle>& Selection, int32 PlayerId);

	// Which selected building trains DefId: among the selected finished buildings that train it, the one with the
	// shortest queue (StarCraft 2 spreads a group's production); ties go to the earlier in the selection. Invalid: none.
	THALASSABRIDGEUE_API FThalassaEntityHandle PickTrainer(const thalassa::sim::SimWorld* Sim,
	                                                       const TArray<FThalassaEntityHandle>& Selection, int32 DefId);

	// Which selected worker builds DefId at Site: the nearest one that can (StarCraft 2). Invalid: none.
	THALASSABRIDGEUE_API FThalassaEntityHandle PickBuilder(const thalassa::sim::SimWorld* Sim,
	                                                       const TArray<FThalassaEntityHandle>& Selection, int32 DefId,
	                                                       const FVector& Site);
}
