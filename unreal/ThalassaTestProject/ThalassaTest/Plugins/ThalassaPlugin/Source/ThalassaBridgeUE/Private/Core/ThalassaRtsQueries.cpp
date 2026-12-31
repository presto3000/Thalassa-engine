#include "Core/ThalassaRtsQueries.h"

#include "Core/ThalassaConversions.h"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/rts/rts.hpp"
#include "thalassa/sim/sim_world.hpp"

#define LOCTEXT_NAMESPACE "ThalassaRts"

namespace
{
	namespace comp = thalassa::sim::components;
	using thalassa::sim::SimWorld;
	using ThEntity = thalassa::core::ecs::Entity;

	static_assert(static_cast<uint8>(EThalassaRuleSet::Rts) == static_cast<uint8>(thalassa::sim::RuleSet::Rts),
	              "rule set enums out of sync");
	static_assert(static_cast<uint8>(EThalassaRtsResult::Unreachable) ==
	                  static_cast<uint8>(thalassa::sim::rts::RtsResult::Unreachable),
	              "Rts result enums out of sync");

	const thalassa::sim::UnitDef* DefOf(const SimWorld& Sim, ThEntity E)
	{
		const thalassa::core::ecs::World& W = Sim.world();
		return W.is_alive(E) && W.has<comp::UnitInfo>(E) ? Sim.game_data()->unit(W.get<comp::UnitInfo>(E).def_id) : nullptr;
	}

	thalassa::core::PlayerId PlayerOf(int32 PlayerId)
	{
		return thalassa::core::PlayerId{static_cast<std::uint32_t>(PlayerId)};
	}
}

namespace ThalassaRtsQueries
{
	EThalassaRuleSet GetRuleSet(const SimWorld* Sim)
	{
		return Sim && Sim->game_data()->rule_set() == thalassa::sim::RuleSet::Rts ? EThalassaRuleSet::Rts : EThalassaRuleSet::Moba;
	}

	FThalassaRtsPlayerStatus GetPlayerStatus(const SimWorld* Sim, int32 PlayerId)
	{
		FThalassaRtsPlayerStatus Status;
		Status.PlayerId = PlayerId;
		if (!Sim || PlayerId < 0)
		{
			return Status;
		}
		const thalassa::core::ecs::World& W = Sim->world();
		const ThEntity Player = thalassa::sim::rts::find_player(W, PlayerOf(PlayerId));
		if (!Player.is_valid())
		{
			return Status;
		}
		const comp::PlayerResources& Held = W.get<comp::PlayerResources>(Player);
		const thalassa::sim::rts::Supply Supply = thalassa::sim::rts::supply(W, *Sim->game_data(), PlayerOf(PlayerId));
		Status.bValid = true;
		Status.Team = Held.team;
		Status.Crystals = Held.amount[0];
		Status.Gas = Held.amount[1];
		Status.GatheredCrystals = static_cast<int32>(Held.gathered[0]);
		Status.SupplyUsed = static_cast<int32>(Supply.used);
		Status.SupplyCap = static_cast<int32>(Supply.cap);
		Status.MaxSupply = static_cast<int32>(Sim->game_data()->rts().max_supply);
		return Status;
	}

	FThalassaRtsDefInfo GetDefInfo(const SimWorld* Sim, int32 DefId)
	{
		FThalassaRtsDefInfo Info;
		const thalassa::sim::UnitDef* Def = Sim && DefId > 0 ? Sim->game_data()->unit(static_cast<std::uint32_t>(DefId)) : nullptr;
		if (!Def)
		{
			return Info;
		}
		Info.DefId = DefId;
		Info.Name = FString(UTF8_TO_TCHAR(Def->name.c_str()));
		Info.bBuilding = Def->footprint_half_x > 0.0;
		Info.bWorker = (Def->flags & thalassa::sim::kUnitFlagWorker) != 0;
		Info.bDropOff = (Def->flags & thalassa::sim::kUnitFlagDropOff) != 0;
		Info.CostCrystals = Def->cost[0];
		Info.CostGas = Def->cost[1];
		Info.BuildSeconds = static_cast<float>(Def->build_seconds);
		Info.SupplyCost = static_cast<int32>(Def->supply_cost);
		Info.SupplyProvided = static_cast<int32>(Def->supply_provided);
		for (const std::uint32_t Made : Def->produces)
		{
			if (Made != 0)
			{
				Info.Produces.Add(static_cast<int32>(Made));
			}
		}
		if (Info.bBuilding)
		{
			const double HalfY = Def->footprint_half_y > 0.0 ? Def->footprint_half_y : Def->footprint_half_x;
			Info.FootprintHalfExtent = FVector2D(thalassa::bridge::meters_to_unreal_units(Def->footprint_half_x),
			                                     thalassa::bridge::meters_to_unreal_units(HalfY));
		}
		return Info;
	}

	int32 GetDefId(const SimWorld* Sim, const FThalassaEntityHandle& Entity)
	{
		const thalassa::sim::UnitDef* Def = Sim ? DefOf(*Sim, Entity.ToEntity()) : nullptr;
		return Def ? static_cast<int32>(Def->id) : 0;
	}

	FThalassaProductionStatus GetProductionStatus(const SimWorld* Sim, const FThalassaEntityHandle& Building)
	{
		FThalassaProductionStatus Status;
		const ThEntity E = Building.ToEntity();
		if (!Sim || !Sim->world().is_alive(E) || !Sim->world().has<comp::Building>(E))
		{
			return Status;
		}
		const thalassa::core::ecs::World& W = Sim->world();
		const thalassa::sim::GameData& Data = *Sim->game_data();
		Status.bValid = true;
		if (W.has<comp::Construction>(E))
		{
			const comp::Construction& Construction = W.get<comp::Construction>(E);
			Status.bUnderConstruction = true;
			Status.ConstructionProgress = static_cast<float>(Construction.ticks_done) /
			                              static_cast<float>(FMath::Max<std::uint32_t>(1u, Construction.ticks_total));
		}
		if (!W.has<comp::Production>(E))
		{
			return Status;
		}
		const comp::Production& Production = W.get<comp::Production>(E);
		for (std::uint32_t i = 0; i < Production.count; ++i)
		{
			Status.Queue.Add(static_cast<int32>(Production.queue[i]));
		}
		if (Production.count > 0)
		{
			const thalassa::sim::UnitDef* Made = Data.unit(Production.queue[0]);
			const double Total = Made ? FMath::Max(1.0, Made->build_seconds / Sim->tick_duration_seconds()) : 1.0;
			Status.bWaitingForSupply = Production.started == 0;
			Status.Progress = Production.started != 0
				? FMath::Clamp(static_cast<float>(1.0 - static_cast<double>(Production.ticks_left) / Total), 0.0f, 1.0f)
				: 0.0f;
		}
		Status.bHasRally = Production.has_rally != 0;
		Status.RallyPoint = ThalassaConvert::ToUnreal(Production.rally);
		return Status;
	}

	bool IsResourceField(const SimWorld* Sim, const FThalassaEntityHandle& Entity)
	{
		return Sim && Sim->world().is_alive(Entity.ToEntity()) && Sim->world().has<comp::ResourceField>(Entity.ToEntity());
	}

	int32 GetResourceAmount(const SimWorld* Sim, const FThalassaEntityHandle& Entity)
	{
		return IsResourceField(Sim, Entity) ? Sim->world().get<comp::ResourceField>(Entity.ToEntity()).amount : 0;
	}

	bool IsWorker(const SimWorld* Sim, const FThalassaEntityHandle& Entity)
	{
		const thalassa::sim::UnitDef* Def = Sim ? DefOf(*Sim, Entity.ToEntity()) : nullptr;
		return Def && (Def->flags & thalassa::sim::kUnitFlagWorker) != 0;
	}

	bool IsDropOffOf(const SimWorld* Sim, const FThalassaEntityHandle& Entity, int32 PlayerId)
	{
		return Sim && PlayerId >= 0 && thalassa::sim::rts::is_drop_off(Sim->world(), Entity.ToEntity(), PlayerOf(PlayerId));
	}

	bool CarriesLoad(const SimWorld* Sim, const FThalassaEntityHandle& Worker)
	{
		return Sim && Sim->world().is_alive(Worker.ToEntity()) && Sim->world().has<comp::Cargo>(Worker.ToEntity());
	}

	EThalassaRtsResult CheckBuildSite(const SimWorld* Sim, int32 DefId, const FVector& Center, bool bUnitsBlock)
	{
		const thalassa::sim::UnitDef* Def = Sim && DefId > 0 ? Sim->game_data()->unit(static_cast<std::uint32_t>(DefId)) : nullptr;
		if (!Def)
		{
			return EThalassaRtsResult::CannotProduce;
		}
		const thalassa::sim::rts::RtsResult Result = thalassa::sim::rts::check_build_site(
			Sim->world(), Sim->nav_map().get(), Sim->placement_rules(), *Def, ThalassaConvert::ToSim(FVector(Center.X, Center.Y, 0.0)),
			bUnitsBlock);
		return static_cast<EThalassaRtsResult>(static_cast<uint8>(Result));
	}

	FVector SnapBuildSite(const FVector& Location, const FVector2D& HalfExtent, float GridCm)
	{
		// The outline's lower corner on the grid: a 5 x 5 m building centers on half meters, a 2 x 2 m one on meters.
		const double Grid = FMath::Max(1.0, static_cast<double>(GridCm));
		const auto Snap = [Grid](double Center, double Half) { return FMath::RoundToDouble((Center - Half) / Grid) * Grid + Half; };
		return FVector(Snap(Location.X, HalfExtent.X), Snap(Location.Y, HalfExtent.Y), 0.0);
	}

	FText DescribeResult(EThalassaRtsResult Result)
	{
		switch (Result)
		{
		case EThalassaRtsResult::Ok: return FText::GetEmpty();
		case EThalassaRtsResult::NotOwned: return LOCTEXT("NotOwned", "That is not yours.");
		case EThalassaRtsResult::NotAWorker: return LOCTEXT("NotAWorker", "Only workers can do that.");
		case EThalassaRtsResult::BadTarget: return LOCTEXT("BadTarget", "Invalid target.");
		case EThalassaRtsResult::CannotProduce: return LOCTEXT("CannotProduce", "It cannot make that.");
		case EThalassaRtsResult::UnderConstruction: return LOCTEXT("UnderConstruction", "The building is not finished.");
		case EThalassaRtsResult::QueueFull: return LOCTEXT("QueueFull", "The queue is full.");
		case EThalassaRtsResult::NotEnoughResources: return LOCTEXT("NotEnoughResources", "Not enough crystals.");
		case EThalassaRtsResult::NotEnoughSupply: return LOCTEXT("NotEnoughSupply", "Not enough supply. Build more habitats.");
		case EThalassaRtsResult::Blocked: return LOCTEXT("Blocked", "Cannot build there.");
		case EThalassaRtsResult::BadSlot: return LOCTEXT("BadSlot", "Nothing to cancel.");
		case EThalassaRtsResult::Unreachable: return LOCTEXT("Unreachable", "Cannot get there.");
		}
		return FText::GetEmpty();
	}
}

#undef LOCTEXT_NAMESPACE
