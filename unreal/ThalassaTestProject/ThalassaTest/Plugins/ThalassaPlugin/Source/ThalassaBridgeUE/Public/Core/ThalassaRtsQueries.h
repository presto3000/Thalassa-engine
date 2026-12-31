#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaEntityHandle.h"

#include "ThalassaRtsQueries.generated.h"

namespace thalassa::sim { class SimWorld; }

// Which game a match plays (mirrors thalassa::sim::RuleSet; docs/rule_sets.md): Moba = the Dota 2 rules, Rts =
// StarCraft 2 style rules (docs/rts.md). Chosen with the match's GameData (UThalassaWorldSubsystem::SetRuleSet).
UENUM(BlueprintType)
enum class EThalassaRuleSet : uint8
{
	Moba,
	Rts,
};

// Why an Rts command was refused (mirrors thalassa::sim::rts::RtsResult; SimEvent RtsOrderFailed's Value).
UENUM(BlueprintType)
enum class EThalassaRtsResult : uint8
{
	Ok,
	NotOwned,
	NotAWorker,
	BadTarget,
	CannotProduce,
	UnderConstruction,
	QueueFull,
	NotEnoughResources,
	NotEnoughSupply,
	Blocked,
	BadSlot,
	Unreachable,
};

// A player of an Rts match: resources and supply (the HUD's top right).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaRtsPlayerStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") bool bValid = false;  // false: no such player in the match
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 PlayerId = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 Team = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 Crystals = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 Gas = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 GatheredCrystals = 0;  // statistics
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 SupplyUsed = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 SupplyCap = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 MaxSupply = 0;
};

// One UnitDef's Rts numbers (command card buttons, tooltips, placement).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaRtsDefInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 DefId = 0;  // 0: no such UnitDef
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") bool bBuilding = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") bool bWorker = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") bool bDropOff = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 CostCrystals = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 CostGas = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") float BuildSeconds = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 SupplyCost = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") int32 SupplyProvided = 0;
	// A building: the units it trains; a worker: the buildings it builds (UnitDef ids, in command card order).
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") TArray<int32> Produces;
	// A building's footprint half extents (Unreal units); zero for units.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") FVector2D FootprintHalfExtent = FVector2D::ZeroVector;
};

// A building's production and construction (the HUD's selection panel).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaProductionStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") bool bValid = false;  // false: not a building of the match
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") bool bUnderConstruction = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") float ConstructionProgress = 1.0f;  // 0..1
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") TArray<int32> Queue;  // UnitDef ids, the first in production
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") float Progress = 0.0f;  // of Queue[0], 0..1
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") bool bWaitingForSupply = false;  // Queue[0] has not started
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") bool bHasRally = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Rts") FVector RallyPoint = FVector::ZeroVector;
};

// Read-only queries over an Rts match (thalassa/sim/rts/rts.hpp), for HUDs and the RTS controller. Every function
// takes the presented simulation (IThalassaSimSource::GetPresentedSim) and answers "nothing" without one.
namespace ThalassaRtsQueries
{
	THALASSABRIDGEUE_API EThalassaRuleSet GetRuleSet(const thalassa::sim::SimWorld* Sim);

	THALASSABRIDGEUE_API FThalassaRtsPlayerStatus GetPlayerStatus(const thalassa::sim::SimWorld* Sim, int32 PlayerId);

	THALASSABRIDGEUE_API FThalassaRtsDefInfo GetDefInfo(const thalassa::sim::SimWorld* Sim, int32 DefId);

	// The UnitDef of a unit / building (0: none).
	THALASSABRIDGEUE_API int32 GetDefId(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity);

	THALASSABRIDGEUE_API FThalassaProductionStatus GetProductionStatus(const thalassa::sim::SimWorld* Sim,
	                                                                   const FThalassaEntityHandle& Building);

	THALASSABRIDGEUE_API bool IsResourceField(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity);
	// What a resource field has left (0: none / not a field).
	THALASSABRIDGEUE_API int32 GetResourceAmount(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity);
	THALASSABRIDGEUE_API bool IsWorker(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity);
	// Whether Entity is a complete drop-off building of PlayerId.
	THALASSABRIDGEUE_API bool IsDropOffOf(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity,
	                                      int32 PlayerId);
	THALASSABRIDGEUE_API bool CarriesLoad(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Worker);

	// Could DefId (a building) go at Center now? The simulation's rule (rts::check_build_site); bUnitsBlock: units
	// standing there refuse it too (a worker about to start it), else they are ignored (an order: they may walk away).
	THALASSABRIDGEUE_API EThalassaRtsResult CheckBuildSite(const thalassa::sim::SimWorld* Sim, int32 DefId,
	                                                       const FVector& Center, bool bUnitsBlock = false);

	// Where a building of these half extents goes for a cursor at Location: its outline on the GridCm grid (StarCraft
	// 2's building grid), on the ground (Z = 0).
	THALASSABRIDGEUE_API FVector SnapBuildSite(const FVector& Location, const FVector2D& HalfExtent, float GridCm = 100.0f);

	// The player-facing message for a refusal ("Not enough crystals.", ...); empty for Ok.
	THALASSABRIDGEUE_API FText DescribeResult(EThalassaRtsResult Result);
}
