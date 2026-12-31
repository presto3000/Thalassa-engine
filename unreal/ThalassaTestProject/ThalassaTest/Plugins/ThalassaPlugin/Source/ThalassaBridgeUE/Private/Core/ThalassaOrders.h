#pragma once

#include <optional>
#include <vector>

#include "CoreMinimal.h"

#include "Core/ThalassaConversions.h"
#include "Core/ThalassaEntityHandle.h"
#include "Core/ThalassaPlayerStatus.h"
#include "thalassa/bridge/coordinate_conversion.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/group_move.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/spellbook.hpp"

// A player's orders as Thalassa commands: Unreal arguments (cm, handles, int32) in, sim::Command out. The one place
// that makes them, for the controllers, the local match (UThalassaWorldSubsystem) and the network client
// (UThalassaNetClientSubsystem). Nothing = the arguments can not be an order (a negative slot, id 0); whether an order
// is legal is the simulation's decision.
namespace ThalassaOrders
{
	using FOrder = std::optional<thalassa::sim::Command>;
	using FCommand = thalassa::sim::Command;

	inline FOrder Move(const FThalassaEntityHandle& Unit, const FVector& Destination, float SpeedCm, bool bAttackMove = false)
	{
		const thalassa::core::Scalar Speed = thalassa::bridge::unreal_units_to_meters(SpeedCm);
		return bAttackMove ? FCommand::attack_move_to(Unit.ToEntity(), ThalassaConvert::ToSim(Destination), Speed)
		                   : FCommand::move_to(Unit.ToEntity(), ThalassaConvert::ToSim(Destination), Speed);
	}

	// One order per unit: the group spreads around Center (sim::plan_group_move).
	inline std::vector<FCommand> GroupMove(const thalassa::sim::SimWorld& Sim, const TArray<FThalassaEntityHandle>& Units,
	                                       const FVector& Center, float SpeedCm, float SpacingCm, bool bAttackMove)
	{
		std::vector<thalassa::core::ecs::Entity> Entities;
		Entities.reserve(static_cast<size_t>(Units.Num()));
		for (const FThalassaEntityHandle& Unit : Units)
		{
			Entities.push_back(Unit.ToEntity());
		}
		return thalassa::sim::plan_group_move(Sim.world(), Entities, ThalassaConvert::ToSim(Center),
		                                      thalassa::bridge::unreal_units_to_meters(SpeedCm),
		                                      thalassa::bridge::unreal_units_to_meters(SpacingCm), bAttackMove);
	}

	inline FOrder Attack(const FThalassaEntityHandle& Unit, const FThalassaEntityHandle& Target, float SpeedCm)
	{
		return FCommand::attack_target(Unit.ToEntity(), Target.ToEntity(), thalassa::bridge::unreal_units_to_meters(SpeedCm));
	}

	inline FOrder Cast(const FThalassaEntityHandle& Caster, int32 Slot, const FThalassaEntityHandle& Target, const FVector& Point)
	{
		return Slot < 0 ? FOrder() : FCommand::cast_ability(Caster.ToEntity(), static_cast<std::uint32_t>(Slot), Target.ToEntity(),
		                                                    ThalassaConvert::ToSim(Point));
	}

	inline FOrder Learn(const FThalassaEntityHandle& Hero, int32 Slot)
	{
		return Slot < 0 ? FOrder() : FCommand::learn_ability(Hero.ToEntity(), static_cast<std::uint32_t>(Slot));
	}

	inline FOrder SetLoadout(const FThalassaEntityHandle& Hero, int32 PackedLoadout)
	{
		return PackedLoadout < 0 || !thalassa::sim::loadout_in_range(static_cast<std::uint32_t>(PackedLoadout))
		           ? FOrder()
		           : FCommand::set_loadout(Hero.ToEntity(), static_cast<std::uint32_t>(PackedLoadout));
	}

	inline FOrder BuyBack(const FThalassaEntityHandle& Hero)
	{
		return Hero.IsValid() ? FOrder(FCommand::buy_back(Hero.ToEntity())) : FOrder();
	}

	inline FOrder BuyItem(const FThalassaEntityHandle& Hero, int32 ItemId)
	{
		return ItemId <= 0 ? FOrder() : FCommand::buy_item(Hero.ToEntity(), static_cast<std::uint32_t>(ItemId));
	}

	inline FOrder SellItem(const FThalassaEntityHandle& Hero, int32 Slot)
	{
		return Slot < 0 ? FOrder() : FCommand::sell_item(Hero.ToEntity(), static_cast<std::uint32_t>(Slot));
	}

	inline FOrder MoveItem(const FThalassaEntityHandle& Hero, int32 FromSlot, int32 ToSlot)
	{
		return FromSlot < 0 || ToSlot < 0 || FromSlot >= 256 || ToSlot >= 256
		           ? FOrder()
		           : FCommand::move_item(Hero.ToEntity(), static_cast<std::uint32_t>(FromSlot), static_cast<std::uint32_t>(ToSlot));
	}

	inline FOrder UseItem(const FThalassaEntityHandle& Hero, int32 Slot, const FThalassaEntityHandle& Target, const FVector& Point)
	{
		return Slot < 0 ? FOrder() : FCommand::use_item(Hero.ToEntity(), static_cast<std::uint32_t>(Slot), Target.ToEntity(),
		                                                ThalassaConvert::ToSim(Point));
	}

	inline FOrder DropItem(const FThalassaEntityHandle& Hero, int32 Slot, const FVector& Location)
	{
		return Slot < 0 ? FOrder() : FCommand::drop_item(Hero.ToEntity(), static_cast<std::uint32_t>(Slot), ThalassaConvert::ToSim(Location));
	}

	inline FOrder GiveItem(const FThalassaEntityHandle& Hero, int32 Slot, const FThalassaEntityHandle& Receiver)
	{
		return Slot < 0 ? FOrder() : FCommand::give_item(Hero.ToEntity(), static_cast<std::uint32_t>(Slot), Receiver.ToEntity());
	}

	inline FOrder PickUpItem(const FThalassaEntityHandle& Hero, const FThalassaEntityHandle& GroundItem)
	{
		return FCommand::pick_up_item(Hero.ToEntity(), GroundItem.ToEntity());
	}

	inline FOrder Courier(const FThalassaEntityHandle& Unit, EThalassaCourierOrder Order)
	{
		return FCommand::courier_order(Unit.ToEntity(), static_cast<std::uint32_t>(Order));
	}
}
