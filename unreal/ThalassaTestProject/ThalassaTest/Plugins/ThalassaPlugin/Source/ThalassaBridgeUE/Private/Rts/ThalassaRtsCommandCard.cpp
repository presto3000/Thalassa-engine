#include "Rts/ThalassaRtsCommandCard.h"

#include "Core/ThalassaConversions.h"
#include "Core/ThalassaRtsQueries.h"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/sim_world.hpp"

namespace
{
	namespace comp = thalassa::sim::components;

	bool Owns(const thalassa::sim::SimWorld& Sim, const FThalassaEntityHandle& Entity, int32 PlayerId)
	{
		const thalassa::core::ecs::World& W = Sim.world();
		const thalassa::core::ecs::Entity E = Entity.ToEntity();
		return PlayerId >= 0 && W.is_alive(E) && W.has<comp::Owner>(E) &&
		       W.get<comp::Owner>(E).player.value() == static_cast<std::uint32_t>(PlayerId);
	}
}

namespace ThalassaRtsCommandCard
{
	FString SlotKey(int32 Slot)
	{
		static const TCHAR* const Keys[kSlots] = {TEXT("Q"), TEXT("W"), TEXT("E"), TEXT("R"), TEXT("T")};
		return Slot >= 0 && Slot < kSlots ? FString(Keys[Slot]) : FString();
	}

	TArray<FThalassaRtsCardEntry> Make(const thalassa::sim::SimWorld* Sim, const TArray<FThalassaEntityHandle>& Selection,
	                                   int32 PlayerId)
	{
		TArray<FThalassaRtsCardEntry> Card;
		if (!Sim || Selection.IsEmpty() || !Owns(*Sim, Selection[0], PlayerId))
		{
			return Card;
		}
		const FThalassaRtsDefInfo Maker = ThalassaRtsQueries::GetDefInfo(Sim, ThalassaRtsQueries::GetDefId(Sim, Selection[0]));
		if (Maker.DefId == 0 || (!Maker.bBuilding && !Maker.bWorker))
		{
			return Card;
		}
		const FThalassaProductionStatus Production = ThalassaRtsQueries::GetProductionStatus(Sim, Selection[0]);
		const FThalassaRtsPlayerStatus Player = ThalassaRtsQueries::GetPlayerStatus(Sim, PlayerId);
		for (int32 Slot = 0; Slot < Maker.Produces.Num() && Slot < kSlots; ++Slot)
		{
			const FThalassaRtsDefInfo Made = ThalassaRtsQueries::GetDefInfo(Sim, Maker.Produces[Slot]);
			FThalassaRtsCardEntry& Entry = Card.AddDefaulted_GetRef();
			Entry.Slot = Slot;
			Entry.Key = SlotKey(Slot);
			Entry.Action = Maker.bBuilding ? EThalassaRtsCardAction::Train : EThalassaRtsCardAction::Build;
			Entry.DefId = Made.DefId;
			Entry.Name = Made.Name;
			Entry.CostCrystals = Made.CostCrystals;
			Entry.SupplyCost = Made.SupplyCost;
			Entry.BuildSeconds = Made.BuildSeconds;
			Entry.bAffordable = Player.Crystals >= Made.CostCrystals && Player.Gas >= Made.CostGas;
			Entry.bEnabled = !Maker.bBuilding || !Production.bUnderConstruction;
		}
		return Card;
	}

	FThalassaEntityHandle PickTrainer(const thalassa::sim::SimWorld* Sim, const TArray<FThalassaEntityHandle>& Selection,
	                                  int32 DefId)
	{
		FThalassaEntityHandle Best;
		int32 BestQueue = MAX_int32;
		for (const FThalassaEntityHandle& Entity : Selection)
		{
			const FThalassaRtsDefInfo Maker = ThalassaRtsQueries::GetDefInfo(Sim, ThalassaRtsQueries::GetDefId(Sim, Entity));
			const FThalassaProductionStatus Production = ThalassaRtsQueries::GetProductionStatus(Sim, Entity);
			if (!Maker.bBuilding || !Maker.Produces.Contains(DefId) || !Production.bValid || Production.bUnderConstruction)
			{
				continue;
			}
			if (Production.Queue.Num() < BestQueue)
			{
				Best = Entity;
				BestQueue = Production.Queue.Num();
			}
		}
		return Best;
	}

	FThalassaEntityHandle PickBuilder(const thalassa::sim::SimWorld* Sim, const TArray<FThalassaEntityHandle>& Selection,
	                                  int32 DefId, const FVector& Site)
	{
		FThalassaEntityHandle Best;
		double BestDistance = TNumericLimits<double>::Max();
		if (!Sim)
		{
			return Best;
		}
		for (const FThalassaEntityHandle& Entity : Selection)
		{
			const thalassa::core::ecs::Entity E = Entity.ToEntity();
			const FThalassaRtsDefInfo Maker = ThalassaRtsQueries::GetDefInfo(Sim, ThalassaRtsQueries::GetDefId(Sim, Entity));
			if (!Maker.bWorker || !Maker.Produces.Contains(DefId) || !Sim->world().has<comp::Position>(E))
			{
				continue;
			}
			const FVector At = ThalassaConvert::ToUnreal(Sim->world().get<comp::Position>(E).value);
			const double Distance = FVector::DistSquared2D(At, Site);
			if (Distance < BestDistance)
			{
				Best = Entity;
				BestDistance = Distance;
			}
		}
		return Best;
	}
}
