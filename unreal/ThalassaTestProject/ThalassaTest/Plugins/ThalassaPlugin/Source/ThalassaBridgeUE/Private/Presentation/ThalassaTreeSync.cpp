#include "Presentation/ThalassaTreeSync.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"

#include "Core/ThalassaStats.h"
#include "thalassa/sim/sim_world.hpp"

DECLARE_CYCLE_STAT(TEXT("Tree sync"), STAT_ThalassaTreeSync, STATGROUP_Thalassa);

namespace
{
	constexpr double kCellCm = 10.0;
}

FIntPoint FThalassaTreeSync::CellOf(const FVector& Location)
{
	return FIntPoint(FMath::FloorToInt32(Location.X / kCellCm), FMath::FloorToInt32(Location.Y / kCellCm));
}

void FThalassaTreeSync::Gather(const UWorld& World)
{
	bGathered = true;
	Instances.Reset();
	ByCell.Reset();
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		if (!It->ActorHasTag(TreeTag))
		{
			continue;
		}
		TInlineComponentArray<UInstancedStaticMeshComponent*> Components(*It);
		for (UInstancedStaticMeshComponent* Component : Components)
		{
			for (int32 Index = 0; Index < Component->GetInstanceCount(); ++Index)
			{
				FInstance Instance;
				Instance.Component = Component;
				Instance.Index = Index;
				if (Component->GetInstanceTransform(Index, Instance.Transform, /*bWorldSpace=*/true))
				{
					ByCell.Add(CellOf(Instance.Transform.GetLocation()), Instances.Add(Instance));
				}
			}
		}
	}
}

int32 FThalassaTreeSync::FindInstance(const FVector& Location) const
{
	// A tree's location went cm -> m -> cm: it may land just across a cell edge, so look at the neighbours too.
	const FIntPoint Cell = CellOf(Location);
	int32 Best = INDEX_NONE;
	double BestDistanceSq = kCellCm * kCellCm;
	for (int32 DY = -1; DY <= 1; ++DY)
	{
		for (int32 DX = -1; DX <= 1; ++DX)
		{
			if (const int32* Found = ByCell.Find(Cell + FIntPoint(DX, DY)))
			{
				const double DistanceSq = FVector::DistSquared2D(Instances[*Found].Transform.GetLocation(), Location);
				if (DistanceSq <= BestDistanceSq)
				{
					BestDistanceSq = DistanceSq;
					Best = *Found;
				}
			}
		}
	}
	return Best;
}

void FThalassaTreeSync::SetHidden(FInstance& Instance, bool bHidden, TSet<UInstancedStaticMeshComponent*>& Dirty)
{
	UInstancedStaticMeshComponent* Component = Instance.Component.Get();
	if (Instance.bHidden == bHidden || !Component)
	{
		return;
	}
	Instance.bHidden = bHidden;
	HiddenCount += bHidden ? 1 : -1;
	FTransform Transform = Instance.Transform;
	if (bHidden)
	{
		Transform.SetScale3D(FVector::ZeroVector);  // a zero-size instance draws nothing and keeps its index
	}
	Component->UpdateInstanceTransform(Instance.Index, Transform, /*bWorldSpace=*/true, /*bMarkRenderStateDirty=*/false,
	                                   /*bTeleport=*/true);
	Dirty.Add(Component);
}

void FThalassaTreeSync::Flush(const TSet<UInstancedStaticMeshComponent*>& Dirty)
{
	for (UInstancedStaticMeshComponent* Component : Dirty)
	{
		Component->MarkRenderStateDirty();
	}
}

void FThalassaTreeSync::Reset()
{
	TSet<UInstancedStaticMeshComponent*> Dirty;
	for (FInstance& Instance : Instances)
	{
		SetHidden(Instance, false, Dirty);
	}
	Flush(Dirty);
	ByEntity.Reset();
	LastSim = nullptr;
	LastStamp = MAX_uint64;
}

void FThalassaTreeSync::Update(const UWorld& World, const thalassa::sim::SimWorld* Sim)
{
	SCOPE_CYCLE_COUNTER(STAT_ThalassaTreeSync);
	if (!bGathered)
	{
		Gather(World);
	}
	if (Instances.IsEmpty())
	{
		return;
	}
	if (Sim != LastSim)
	{
		Reset();  // another world: its entities mean nothing to the old matching
		LastSim = Sim;
	}
	if (!Sim)
	{
		return;
	}
	// Trees change only together with the obstacle revision; without a nav map there is none, so check every tick.
	const uint64 Revision = ThalassaSimQueries::GetObstacleRevision(Sim);
	const uint64 Stamp = Sim->nav_world() ? Revision : static_cast<uint64>(Sim->ticks_simulated());
	if (Stamp == LastStamp)
	{
		return;
	}
	LastStamp = Stamp;

	ThalassaSimQueries::GetTrees(Sim, Trees);
	TSet<UInstancedStaticMeshComponent*> Dirty;
	for (const FThalassaTreeState& Tree : Trees)
	{
		const uint64 Key = (static_cast<uint64>(static_cast<uint32>(Tree.Entity.Generation)) << 32) |
		                   static_cast<uint64>(static_cast<uint32>(Tree.Entity.Index));
		int32 Index = INDEX_NONE;
		if (const int32* Known = ByEntity.Find(Key))
		{
			Index = *Known;
		}
		else
		{
			Index = FindInstance(Tree.Location);
			if (Index == INDEX_NONE)
			{
				continue;  // a tree the level does not draw (spawned by hand): nothing to show or hide
			}
			ByEntity.Add(Key, Index);
		}
		SetHidden(Instances[Index], !Tree.bStanding, Dirty);
	}
	Flush(Dirty);
}
