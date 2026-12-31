#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaSimQueries.h"

class UInstancedStaticMeshComponent;
class UWorld;
namespace thalassa::sim { class SimWorld; }

// Draws the simulation's trees with the level's own tree instances (docs/dota_map.md): the instanced static mesh
// components on actors tagged TreeTag (the same instances CollectThalassaMapContent spawned the trees from). A cut tree's
// instance is hidden (scaled to zero), a regrown one shown again. Thousands of trees cost nothing per frame: the
// instances are re-checked only when the simulation's obstacle revision changes (a tree cut / regrown, a building
// fallen; without a nav map: every new tick), and only the instances whose state changed are touched, with one render
// state update per component.
//
// Trees are matched to instances by position (10 cm cells), so it works for every source: local match, net client,
// replay. An instance without a simulation tree stays visible. Presentation only. Owned by UThalassaPresenterComponent.
class THALASSABRIDGEUE_API FThalassaTreeSync
{
public:
	explicit FThalassaTreeSync(FName InTreeTag = TEXT("ThalassaTree")) : TreeTag(InTreeTag) {}

	// Brings the instances in line with Sim's trees (null Sim: every instance shown).
	void Update(const UWorld& World, const thalassa::sim::SimWorld* Sim);

	// Shows every instance again and forgets the matching (a new match starts).
	void Reset();

	// Instances found in the level / matched to a simulation tree / hidden now (for tests and `stat`-like logs).
	[[nodiscard]] int32 GetInstanceCount() const { return Instances.Num(); }
	[[nodiscard]] int32 GetMatchedCount() const { return ByEntity.Num(); }
	[[nodiscard]] int32 GetHiddenCount() const { return HiddenCount; }

private:
	struct FInstance
	{
		TWeakObjectPtr<UInstancedStaticMeshComponent> Component;
		int32 Index = INDEX_NONE;
		FTransform Transform;  // as authored (world space)
		bool bHidden = false;
	};

	void Gather(const UWorld& World);
	int32 FindInstance(const FVector& Location) const;
	void SetHidden(FInstance& Instance, bool bHidden, TSet<UInstancedStaticMeshComponent*>& Dirty);
	static void Flush(const TSet<UInstancedStaticMeshComponent*>& Dirty);
	static FIntPoint CellOf(const FVector& Location);

	FName TreeTag;
	bool bGathered = false;
	TArray<FInstance> Instances;
	TMap<FIntPoint, int32> ByCell;   // 10 cm cell of an instance's location -> Instances index
	TMap<uint64, int32> ByEntity;    // tree entity -> Instances index (matched on first sight)
	const void* LastSim = nullptr;   // identity only, never dereferenced
	uint64 LastStamp = MAX_uint64;
	int32 HiddenCount = 0;
	TArray<FThalassaTreeState> Trees;  // reused between updates
};
