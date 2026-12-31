#include "Core/ThalassaSimQueries.h"

#include "Core/ThalassaConversions.h"
#include "Core/ThalassaRtsQueries.h"
#include "Core/ThalassaSimEvents.h"

#include "thalassa/bridge/bridge.hpp"
#include "thalassa/sim/abilities.hpp"
#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/footprint.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/vision.hpp"

namespace
{
	namespace comp = thalassa::sim::components;
	using ThEntity = thalassa::core::ecs::Entity;
	using thalassa::sim::SimWorld;

	FString ToFString(const std::string& S)
	{
		return FString(UTF8_TO_TCHAR(S.c_str()));
	}

	static_assert(static_cast<int32>(EThalassaItemResult::StashFull) == static_cast<int32>(thalassa::sim::ItemResult::StashFull),
	              "EThalassaItemResult out of sync with thalassa::sim::ItemResult");
	static_assert(ThalassaShops::Base == static_cast<int32>(thalassa::sim::kShopBase) &&
	                  ThalassaShops::Npc == static_cast<int32>(thalassa::sim::kShopNpc),
	              "shop kinds out of sync");

	FThalassaItemDefInfo ToItemDefInfo(const thalassa::sim::ItemDef& Def)
	{
		FThalassaItemDefInfo Row;
		Row.ItemId = static_cast<int32>(Def.id);
		Row.Name = ToFString(Def.name);
		Row.Cost = Def.cost;
		Row.Shops = static_cast<int32>(Def.shops);
		Row.AbilityId = static_cast<int32>(Def.ability);
		Row.Charges = static_cast<int32>(Def.charges);
		Row.BonusDamage = static_cast<float>(Def.bonus_damage);
		Row.BonusArmor = static_cast<float>(Def.bonus_armor);
		Row.BonusMagicResist = static_cast<float>(Def.bonus_magic_resist);
		Row.BonusHealth = static_cast<float>(Def.bonus_health);
		Row.BonusMana = static_cast<float>(Def.bonus_mana);
		Row.HealthRegen = static_cast<float>(Def.health_regen);
		Row.ManaRegen = static_cast<float>(Def.mana_regen);
		Row.MoveSpeedPct = static_cast<float>(Def.move_speed_pct);
		Row.AttackSpeedPct = static_cast<float>(Def.attack_speed_pct);
		return Row;
	}

	EThalassaUnitKind ToKind(std::uint32_t Kind)
	{
		return Kind <= static_cast<std::uint32_t>(comp::UnitKind::RtsUnit)
			? static_cast<EThalassaUnitKind>(static_cast<uint8>(Kind))
			: EThalassaUnitKind::Unknown;
	}

	// Ability and item names are not part of the library's statuses (thalassa::sim::PlayerStatus / UnitStatus): add
	// them from GameData.
	void FillItemNames(const thalassa::sim::GameData& Data, TArray<FThalassaItemStatus>& Items)
	{
		for (FThalassaItemStatus& Slot : Items)
		{
			if (const thalassa::sim::ItemDef* Def = Data.item(static_cast<std::uint32_t>(Slot.ItemId)))
			{
				Slot.Name = ToFString(Def->name);
			}
		}
	}

	void FillNames(const thalassa::sim::GameData& Data, TArray<FThalassaAbilityStatus>& Abilities, TArray<FThalassaItemStatus>& Items)
	{
		for (FThalassaAbilityStatus& Slot : Abilities)
		{
			if (const thalassa::sim::AbilityDef* Def = Data.ability(static_cast<std::uint32_t>(Slot.AbilityId)))
			{
				Slot.Name = ToFString(Def->name);
			}
		}
		FillItemNames(Data, Items);
	}

	// A player status' names: abilities and items of the hero, the stash and the courier's items.
	void FillNames(const thalassa::sim::GameData& Data, FThalassaPlayerStatus& Status)
	{
		FillNames(Data, Status.Abilities, Status.Items);
		FillItemNames(Data, Status.Stash);
		FillItemNames(Data, Status.CourierItems);
	}

	// The simulation's vision when VisionTeam's fog hides something (fog active, a real team); null: draw everything.
	const thalassa::sim::Vision* ActiveFogVision(const SimWorld* Sim, int32 VisionTeam)
	{
		return Sim && VisionTeam >= 0 && Sim->vision().active() ? &Sim->vision() : nullptr;
	}

	// IsVisibleToTeam for a living entity under an active fog, without the per-call checks (for loops over the world).
	bool IsSeenThroughFog(const thalassa::core::ecs::World& W, const thalassa::sim::Vision& Vision, int32 Team, ThEntity E)
	{
		if (W.has<comp::Projectile>(E))
		{
			// Projectiles carry their shooter's team in the component; the team sees its own shots everywhere.
			return W.get<comp::Projectile>(E).owner_team == Team ||
				(W.has<comp::Position>(E) && Vision.point_visible(Team, W.get<comp::Position>(E).value));
		}
		if (W.has<comp::Obstacle>(E) && !W.has<comp::Team>(E))
		{
			return true;  // terrain: part of the map, never hidden by the fog
		}
		return Vision.entity_visible(W, Team, E);
	}
}

namespace ThalassaSimQueries
{
	bool IsAlive(const SimWorld* Sim, const FThalassaEntityHandle& Entity)
	{
		return Sim && Sim->world().is_alive(Entity.ToEntity());
	}

	FTransform GetTransform(const SimWorld* Sim, const FThalassaEntityHandle& Entity)
	{
		const ThEntity Raw = Entity.ToEntity();
		if (!Sim || !Sim->world().is_alive(Raw) || !Sim->world().has<comp::Position>(Raw))
		{
			return FTransform::Identity;
		}
		double YawDegrees = 0.0;
		if (Sim->world().has<comp::Velocity>(Raw))
		{
			YawDegrees = thalassa::bridge::facing_yaw_degrees(Sim->world().get<comp::Velocity>(Raw).value);
		}
		FTransform Transform;
		Transform.SetLocation(ThalassaConvert::ToUnreal(Sim->world().get<comp::Position>(Raw).value));
		Transform.SetRotation(FQuat(FRotator(0.0, YawDegrees, 0.0)));
		return Transform;
	}

	bool GetMotion(const SimWorld* Sim, const FThalassaEntityHandle& Entity, FVector& OutLocation, FVector& OutVelocity)
	{
		OutLocation = FVector::ZeroVector;
		OutVelocity = FVector::ZeroVector;
		const ThEntity Raw = Entity.ToEntity();
		if (!Sim || !Sim->world().is_alive(Raw) || !Sim->world().has<comp::Position>(Raw))
		{
			return false;
		}
		OutLocation = ThalassaConvert::ToUnreal(Sim->world().get<comp::Position>(Raw).value);
		if (Sim->world().has<comp::Velocity>(Raw))
		{
			OutVelocity = ThalassaConvert::ToUnreal(Sim->world().get<comp::Velocity>(Raw).value);  // linear: same conversion
		}
		return true;
	}

	bool GetProjectileTarget(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Projectile, FVector& OutTargetLocation)
	{
		const ThEntity Raw = Projectile.ToEntity();
		if (!Sim || !Sim->world().is_alive(Raw) || !Sim->world().has<comp::Projectile>(Raw))
		{
			return false;
		}
		const ThEntity Target = Sim->world().get<comp::Projectile>(Raw).target;
		if (!Sim->world().is_alive(Target) || !Sim->world().has<comp::Position>(Target))
		{
			return false;
		}
		OutTargetLocation = ThalassaConvert::ToUnreal(Sim->world().get<comp::Position>(Target).value);
		return true;
	}

	bool GetHealth(const SimWorld* Sim, const FThalassaEntityHandle& Entity, float& OutCurrent, float& OutMax)
	{
		OutCurrent = -1.0f;
		OutMax = -1.0f;
		const ThEntity Raw = Entity.ToEntity();
		if (!Sim || !Sim->world().is_alive(Raw) || !Sim->world().has<comp::Health>(Raw))
		{
			return false;
		}
		const comp::Health& Health = Sim->world().get<comp::Health>(Raw);
		OutCurrent = static_cast<float>(Health.current);
		OutMax = static_cast<float>(Health.max);
		return true;
	}

	bool GetOwnership(const SimWorld* Sim, const FThalassaEntityHandle& Entity, int32& OutOwnerPlayer, int32& OutTeam)
	{
		OutOwnerPlayer = -1;
		OutTeam = -1;
		const ThEntity Raw = Entity.ToEntity();
		if (!Sim || !Sim->world().is_alive(Raw) || !Sim->world().has<comp::Owner>(Raw) || !Sim->world().has<comp::Team>(Raw))
		{
			return false;
		}
		OutOwnerPlayer = static_cast<int32>(Sim->world().get<comp::Owner>(Raw).player.value());
		OutTeam = static_cast<int32>(Sim->world().get<comp::Team>(Raw).id);
		return true;
	}

	int32 GetDefId(const SimWorld* Sim, const FThalassaEntityHandle& Entity)
	{
		const ThEntity Raw = Entity.ToEntity();
		if (!Sim || !Sim->world().is_alive(Raw) || !Sim->world().has<comp::UnitInfo>(Raw))
		{
			return 0;
		}
		return static_cast<int32>(Sim->world().get<comp::UnitInfo>(Raw).def_id);
	}

	TArray<FThalassaEntityHandle> GetAllEntities(const SimWorld* Sim)
	{
		TArray<FThalassaEntityHandle> Result;
		if (Sim)
		{
			const thalassa::core::ecs::World& W = Sim->world();
			const auto* Trees = W.find_pool<comp::Tree>();
			W.each<comp::Position>([&Result, Trees](ThEntity E, const comp::Position&)
			{
				if (!Trees || !Trees->has(E))
				{
					Result.Add(FThalassaEntityHandle(E));
				}
			});
		}
		return Result;
	}

	void GetTrees(const SimWorld* Sim, TArray<FThalassaTreeState>& OutTrees)
	{
		OutTrees.Reset();
		if (!Sim)
		{
			return;
		}
		const thalassa::core::ecs::World& W = Sim->world();
		W.each<comp::Tree, comp::Position>([&W, &OutTrees](ThEntity E, const comp::Tree&, const comp::Position& P)
		{
			FThalassaTreeState& Tree = OutTrees.AddDefaulted_GetRef();
			Tree.Entity = FThalassaEntityHandle(E);
			Tree.Location = ThalassaConvert::ToUnreal(P.value);
			Tree.bStanding = W.has<comp::Obstacle>(E);
		});
	}

	FThalassaEntityHandle FindStandingTree(const SimWorld* Sim, const FVector& Location, float MaxDistance)
	{
		if (!Sim)
		{
			return FThalassaEntityHandle();
		}
		const thalassa::core::ecs::World& W = Sim->world();
		const thalassa::core::math::Vec3 At = ThalassaConvert::ToSim(FVector(Location.X, Location.Y, 0.0));
		const double Reach = thalassa::bridge::unreal_units_to_meters(static_cast<double>(MaxDistance));
		ThEntity Best{};
		double BestDistance = Reach;
		W.each<comp::Tree, comp::Obstacle>([&](ThEntity E, const comp::Tree&, const comp::Obstacle& Footprint)
		{
			const thalassa::core::math::Vec3 Center = W.get<comp::Position>(E).value;
			const double Distance = thalassa::sim::distance_to_footprint(Center, Footprint, At);
			if (Distance <= BestDistance)
			{
				BestDistance = Distance;
				Best = E;
			}
		});
		return Best.is_valid() ? FThalassaEntityHandle(Best) : FThalassaEntityHandle();
	}

	uint64 GetObstacleRevision(const SimWorld* Sim)
	{
		const thalassa::sim::nav::NavWorld* Nav = Sim ? Sim->nav_world() : nullptr;
		return Nav ? static_cast<uint64>(Nav->revision()) : 0;
	}

	bool IsInvulnerable(const SimWorld* Sim, const FThalassaEntityHandle& Entity)
	{
		return IsAlive(Sim, Entity) && thalassa::sim::is_invulnerable(Sim->world(), Entity.ToEntity());
	}

	bool GetMatchResult(const SimWorld* Sim, int32& OutWinnerTeam, int32& OutLoserTeam)
	{
		OutWinnerTeam = -1;
		OutLoserTeam = -1;
		const std::optional<comp::MatchResult> Result = Sim ? thalassa::sim::match_result(Sim->world()) : std::nullopt;
		if (!Result)
		{
			return false;
		}
		OutWinnerTeam = Result->winner_team;
		OutLoserTeam = Result->loser_team;
		return true;
	}

	void GetLaneWaves(const SimWorld* Sim, int32& OutLanes, int32& OutWavesSent)
	{
		OutLanes = 0;
		OutWavesSent = 0;
		if (!Sim)
		{
			return;
		}
		Sim->world().each<comp::LaneSpawner>([&](thalassa::core::ecs::Entity, const comp::LaneSpawner& Lane)
		{
			++OutLanes;
			OutWavesSent = FMath::Max(OutWavesSent, static_cast<int32>(Lane.waves_sent));
		});
	}

	void GetUnitMarkers(const SimWorld* Sim, int32 VisionTeam, TArray<FThalassaUnitMarker>& OutMarkers)
	{
		OutMarkers.Reset();
		if (!Sim)
		{
			return;
		}
		const thalassa::core::ecs::World& W = Sim->world();
		const thalassa::sim::Vision* Fog = ActiveFogVision(Sim, VisionTeam);
		W.each<comp::Team>([&W, &OutMarkers, Fog, VisionTeam](ThEntity E, const comp::Team& Team)
		{
			if (!W.has<comp::Position>(E) || !W.has<comp::Owner>(E) || W.has<comp::Projectile>(E) ||
			    (Fog && !IsSeenThroughFog(W, *Fog, VisionTeam, E)))
			{
				return;
			}
			FThalassaUnitMarker& Marker = OutMarkers.AddDefaulted_GetRef();
			Marker.Entity = FThalassaEntityHandle(E);
			Marker.Location = ThalassaConvert::ToUnreal(W.get<comp::Position>(E).value);
			Marker.OwnerPlayer = static_cast<int32>(W.get<comp::Owner>(E).player.value());
			Marker.Team = static_cast<int32>(Team.id);
			Marker.Kind = W.has<comp::UnitInfo>(E) ? ToKind(W.get<comp::UnitInfo>(E).kind) : EThalassaUnitKind::Unknown;
			Marker.bIsObstacle = W.has<comp::Obstacle>(E);
		});
		// Runes: no units, but Dota shows them on the minimap while their place is seen.
		W.each<comp::Rune>([&W, &OutMarkers, Fog, VisionTeam](ThEntity E, const comp::Rune&)
		{
			if (!W.has<comp::Position>(E) || (Fog && !IsSeenThroughFog(W, *Fog, VisionTeam, E)))
			{
				return;
			}
			FThalassaUnitMarker& Marker = OutMarkers.AddDefaulted_GetRef();
			Marker.Entity = FThalassaEntityHandle(E);
			Marker.Location = ThalassaConvert::ToUnreal(W.get<comp::Position>(E).value);
			Marker.OwnerPlayer = -1;
			Marker.Team = -1;
			Marker.bIsRune = true;
		});
	}

	void GetHealthBars(const SimWorld* Sim, int32 VisionTeam, TArray<FThalassaHealthBarData>& OutBars)
	{
		OutBars.Reset();
		if (!Sim)
		{
			return;
		}
		const thalassa::core::ecs::World& W = Sim->world();
		const thalassa::sim::Vision* Fog = ActiveFogVision(Sim, VisionTeam);
		W.each<comp::Health>([&W, &OutBars, Fog, VisionTeam](ThEntity E, const comp::Health& Health)
		{
			if (!W.has<comp::Position>(E) || W.has<comp::Projectile>(E) || (Fog && !IsSeenThroughFog(W, *Fog, VisionTeam, E)))
			{
				return;
			}
			FThalassaHealthBarData& Bar = OutBars.AddDefaulted_GetRef();
			Bar.Entity = FThalassaEntityHandle(E);
			Bar.Location = ThalassaConvert::ToUnreal(W.get<comp::Position>(E).value);
			Bar.HealthFraction = Health.max > 0.0 ? static_cast<float>(FMath::Clamp(Health.current / Health.max, 0.0, 1.0)) : 0.0f;
			if (W.has<comp::Mana>(E))
			{
				const comp::Mana& Mana = W.get<comp::Mana>(E);
				Bar.ManaFraction = Mana.max > 0.0 ? static_cast<float>(FMath::Clamp(Mana.current / Mana.max, 0.0, 1.0)) : -1.0f;
			}
			Bar.OwnerPlayer = W.has<comp::Owner>(E) ? static_cast<int32>(W.get<comp::Owner>(E).player.value()) : -1;
			Bar.Team = W.has<comp::Team>(E) ? static_cast<int32>(W.get<comp::Team>(E).id) : -1;
			Bar.Kind = W.has<comp::UnitInfo>(E) ? ToKind(W.get<comp::UnitInfo>(E).kind) : EThalassaUnitKind::Unknown;
			Bar.bIsObstacle = W.has<comp::Obstacle>(E);
		});
	}

	bool IsFogActive(const SimWorld* Sim)
	{
		return Sim && Sim->vision().active();
	}

	double GetMatchTimeSeconds(const SimWorld* Sim)
	{
		return Sim ? static_cast<double>(Sim->ticks_simulated()) * Sim->tick_duration_seconds() : 0.0;
	}

	bool IsNight(const SimWorld* Sim)
	{
		return Sim && Sim->vision().night();
	}

	bool IsVisibleToTeam(const SimWorld* Sim, const FThalassaEntityHandle& Entity, int32 VisionTeam)
	{
		const ThEntity Raw = Entity.ToEntity();
		if (!Sim || !Sim->world().is_alive(Raw))
		{
			return false;
		}
		const thalassa::sim::Vision* Fog = ActiveFogVision(Sim, VisionTeam);
		return !Fog || IsSeenThroughFog(Sim->world(), *Fog, VisionTeam, Raw);
	}

	bool IsPointVisibleToTeam(const SimWorld* Sim, const FVector& Location, int32 VisionTeam)
	{
		if (!Sim)
		{
			return false;
		}
		const thalassa::sim::Vision* Fog = ActiveFogVision(Sim, VisionTeam);
		return !Fog || Fog->point_visible(VisionTeam, ThalassaConvert::ToSim(Location));
	}

	int32 GetNextVisionTeam(const SimWorld* Sim, int32 Current)
	{
		if (!IsFogActive(Sim))
		{
			return kVisionAll;
		}
		for (const std::int32_t Team : Sim->vision().teams())  // ascending
		{
			if (Team > Current)
			{
				return Team;
			}
		}
		return kVisionAll;
	}

	FString DescribeVisionView(const SimWorld* Sim, int32 VisionTeam)
	{
		if (!IsFogActive(Sim))
		{
			return TEXT("no fog of war (the match has no nav map)");
		}
		const TCHAR* const Time = IsNight(Sim) ? TEXT("night") : TEXT("day");
		return VisionTeam >= 0 ? FString::Printf(TEXT("fog of war: team %d's view (%s)"), VisionTeam, Time)
		                       : FString::Printf(TEXT("fog of war: everything shown (%s)"), Time);
	}

	bool IsEventVisible(const SimWorld* Sim, const FThalassaSimEvent& Event, int32 VisionTeam,
	                    TFunctionRef<bool(const FThalassaEntityHandle&)> IsDrawn)
	{
		const thalassa::sim::Vision* Fog = ActiveFogVision(Sim, VisionTeam);
		if (!Fog || Event.Type == EThalassaSimEventType::MatchEnded || Event.Type == EThalassaSimEventType::FirstBlood ||
		    Event.Type == EThalassaSimEventType::HeroKilled || Event.Type == EThalassaSimEventType::StreakEnded ||
		    Event.Type == EThalassaSimEventType::HeroDied)
		{
			return true;  // no fog, or an announcement for everyone (the end of the match, the kill announcer and feed)
		}
		for (const FThalassaEntityHandle* Named : {&Event.Source, &Event.Target, &Event.Projectile})
		{
			if (Named->IsValid() && (IsDrawn(*Named) || IsVisibleToTeam(Sim, *Named, VisionTeam)))
			{
				return true;
			}
		}
		switch (Event.Type)
		{
		case EThalassaSimEventType::AbilityLearned:
		case EThalassaSimEventType::LevelUp:
		case EThalassaSimEventType::AbilityFailed:
		case EThalassaSimEventType::ItemBought:
		case EThalassaSimEventType::ItemSold:
		case EThalassaSimEventType::ItemFailed:
		case EThalassaSimEventType::ItemGiven:
			return false;  // no place: only through a drawn entity
		case EThalassaSimEventType::GoldEarned:
		{
			// The team's own income (a team share of a kill in the fog included).
			const auto Player = static_cast<std::uint32_t>(Event.Value2);
			bool bOwnTeam = false;
			Sim->world().each<comp::Wallet>([Player, VisionTeam, &bOwnTeam](ThEntity, const comp::Wallet& Wallet)
			{
				bOwnTeam |= Wallet.player == Player && Wallet.team == VisionTeam;
			});
			if (bOwnTeam)
			{
				return true;
			}
			break;
		}
		default:
			break;
		}
		return Fog->point_visible(VisionTeam, ThalassaConvert::ToSim(Event.Location));
	}

	EThalassaViewerRelation GetViewerRelation(int32 OwnerPlayer, int32 Team, int32 ViewerPlayerId, int32 ViewerTeam)
	{
		if (Team < 0)
		{
			return EThalassaViewerRelation::Neutral;
		}
		if (ViewerPlayerId < 0)
		{
			return EThalassaViewerRelation::ObservedTeam;
		}
		if (OwnerPlayer == ViewerPlayerId)
		{
			return EThalassaViewerRelation::Own;
		}
		return Team == ViewerTeam ? EThalassaViewerRelation::Ally : EThalassaViewerRelation::Enemy;
	}

	TArray<FThalassaEntityHandle> GetEntitiesInRadius(const SimWorld* Sim, const FVector& Center, float Radius)
	{
		TArray<FThalassaEntityHandle> Result;
		if (!Sim)
		{
			return Result;
		}
		const thalassa::core::math::Vec3 SimCenter = ThalassaConvert::ToSim(Center);
		std::vector<ThEntity> Found;
		Sim->spatial_index().query_radius(SimCenter, thalassa::bridge::unreal_units_to_meters(Radius), Found);
		Result.Reserve(static_cast<int32>(Found.size()));
		for (const ThEntity& E : Found)
		{
			Result.Add(FThalassaEntityHandle(E));
		}
		return Result;
	}

	FThalassaEntityInfo GetEntityInfo(const SimWorld* Sim, const FThalassaEntityHandle& Entity)
	{
		FThalassaEntityInfo Info;
		Info.Entity = Entity;
		const ThEntity Raw = Entity.ToEntity();
		if (!Sim || !Sim->world().is_alive(Raw))
		{
			return Info;
		}
		const thalassa::core::ecs::World& W = Sim->world();
		const thalassa::sim::GameData& Data = *Sim->game_data();
		const thalassa::core::Scalar Dt = Sim->tick_duration_seconds();
		Info.bValid = true;

		if (W.has<comp::Position>(Raw))
		{
			Info.Location = ThalassaConvert::ToUnreal(W.get<comp::Position>(Raw).value);
		}
		(void)GetOwnership(Sim, Entity, Info.OwnerPlayer, Info.Team);
		Info.bIsProjectile = W.has<comp::Projectile>(Raw);
		if (Info.bIsProjectile)
		{
			Info.ProjectileSource = FThalassaEntityHandle(W.get<comp::Projectile>(Raw).source);
		}
		Info.bIsObstacle = W.has<comp::Obstacle>(Raw);
		if (W.has<comp::GroundItem>(Raw))
		{
			const comp::GroundItem& Lying = W.get<comp::GroundItem>(Raw);
			Info.bIsGroundItem = true;
			Info.GroundItemId = static_cast<int32>(Lying.item.item);
			Info.OwnerPlayer = static_cast<int32>(Lying.owner.value());
			Info.Team = Lying.team;
			if (const thalassa::sim::ItemDef* ItemRow = Data.item(Lying.item.item))
			{
				Info.Name = ToFString(ItemRow->name);
			}
		}
		if (W.has<comp::Rune>(Raw))
		{
			Info.bIsRune = true;
			Info.RuneId = static_cast<int32>(W.get<comp::Rune>(Raw).def);
			Info.Name = GetRuneName(Sim, Info.RuneId);
		}
		if (W.has<comp::ResourceField>(Raw))
		{
			Info.bIsResourceField = true;
			Info.ResourceAmount = W.get<comp::ResourceField>(Raw).amount;
			Info.Name = W.get<comp::ResourceField>(Raw).kind == 0 ? TEXT("crystal field") : TEXT("gas field");
		}
		if (W.has<comp::Construction>(Raw))
		{
			const comp::Construction& Construction = W.get<comp::Construction>(Raw);
			Info.bUnderConstruction = true;
			Info.ConstructionProgress = static_cast<float>(Construction.ticks_done) /
			                            static_cast<float>(FMath::Max<std::uint32_t>(1u, Construction.ticks_total));
		}
		Info.bInvulnerable = thalassa::sim::is_invulnerable(W, Raw);
		if (W.has<comp::UnitInfo>(Raw))
		{
			const comp::UnitInfo& Unit = W.get<comp::UnitInfo>(Raw);
			Info.DefId = static_cast<int32>(Unit.def_id);
			Info.Kind = ToKind(Unit.kind);
			if (const thalassa::sim::UnitDef* Def = Data.unit(Unit.def_id))
			{
				Info.Name = ToFString(Def->name);
			}
		}
		if (Info.Name.IsEmpty())
		{
			Info.Name = Info.bIsProjectile ? TEXT("projectile")
				: W.has<comp::Tree>(Raw) ? TEXT("tree")
				: Info.bIsObstacle ? TEXT("obstacle")
				: W.has<comp::Shop>(Raw) ? TEXT("shop")
				: TEXT("unit");
		}

		// Pools, stats, abilities and items: the library's unit panel (one rule set with the player view).
		const thalassa::sim::UnitStatus Unit = thalassa::sim::unit_status(W, Data, Raw, Dt);
		Info.Health = static_cast<float>(Unit.health);
		Info.MaxHealth = static_cast<float>(Unit.max_health);
		Info.HealthRegen = static_cast<float>(Unit.health_regen);
		Info.Mana = static_cast<float>(Unit.mana);
		Info.MaxMana = static_cast<float>(Unit.max_mana);
		Info.ManaRegen = static_cast<float>(Unit.mana_regen);
		Info.Level = Unit.level;
		Info.Xp = Unit.xp;
		Info.XpLevelStart = Unit.xp_level_start;
		Info.XpNextLevel = Unit.xp_next_level;
		Info.SkillPoints = Unit.skill_points;
		Info.bGodMode = (Unit.cheats & comp::kCheatGodMode) != 0;
		Info.bFreeSpells = (Unit.cheats & comp::kCheatFreeSpells) != 0;
		Info.AttackDamage = static_cast<float>(Unit.attack_damage);
		Info.Armor = static_cast<float>(Unit.armor);
		Info.MagicResist = static_cast<float>(Unit.magic_resist);
		Info.SpeedScale = static_cast<float>(Unit.speed_scale);
		Info.MoveSpeed = static_cast<float>(thalassa::bridge::meters_to_unreal_units(Unit.move_speed));
		if (Unit.has_abilities)
		{
			for (const thalassa::sim::AbilityStatus& A : Unit.abilities)
			{
				Info.Abilities.Add(ThalassaPlayerStatusConvert::Convert(A));
			}
		}
		Info.bItemsCarriedOnly = Unit.items_carried_only;
		if (Unit.has_inventory)
		{
			for (const thalassa::sim::ItemStatus& I : Unit.items)
			{
				Info.Items.Add(ThalassaPlayerStatusConvert::Convert(I));
			}
		}
		FillNames(Data, Info.Abilities, Info.Items);
		Info.Spellbook = ThalassaSpellbook::Convert(Unit.spellbook);
		for (FThalassaSpellbookSpell& Spell : Info.Spellbook.Spells)
		{
			if (const thalassa::sim::AbilityDef* Def = Data.ability(static_cast<std::uint32_t>(Spell.AbilityId)))
			{
				Spell.Name = ToFString(Def->name);
			}
		}

		// Modifiers are their own entities pointing at their target.
		W.each<comp::Modifier>([&](ThEntity, const comp::Modifier& Mod)
		{
			if (Mod.target != Raw)
			{
				return;
			}
			FThalassaModifierInfo M;
			M.ModifierId = static_cast<int32>(Mod.def);
			M.Stacks = Mod.stacks;
			M.RemainingSeconds = static_cast<float>(static_cast<double>(Mod.ticks_left) * Dt);
			if (const thalassa::sim::ModifierDef* Def = Data.modifiers().find(Mod.def))
			{
				M.Name = ToFString(Def->name);
				M.bDebuff = Def->debuff;
			}
			Info.Modifiers.Add(M);
		});
		return Info;
	}

	FThalassaPlayerStatus GetPlayerStatus(const SimWorld* Sim, int32 PlayerId)
	{
		if (!Sim || PlayerId < 0)
		{
			FThalassaPlayerStatus Empty;
			Empty.PlayerId = PlayerId;
			return Empty;
		}
		FThalassaPlayerStatus Out = ThalassaPlayerStatusConvert::Convert(thalassa::sim::player_status(
			Sim->world(), *Sim->game_data(), thalassa::core::PlayerId{static_cast<std::uint32_t>(PlayerId)},
			Sim->tick_duration_seconds()));
		FillNames(*Sim->game_data(), Out);
		return Out;
	}

	TArray<FThalassaPlayerStatus> GetScoreboard(const SimWorld* Sim)
	{
		TArray<FThalassaPlayerStatus> Result;
		if (!Sim)
		{
			return Result;
		}
		for (const thalassa::sim::PlayerStatus& S :
		     thalassa::sim::all_player_status(Sim->world(), *Sim->game_data(), Sim->tick_duration_seconds()))
		{
			FThalassaPlayerStatus& Out = Result.Add_GetRef(ThalassaPlayerStatusConvert::Convert(S));
			FillNames(*Sim->game_data(), Out);
		}
		return Result;
	}

	TArray<FThalassaUnitDefInfo> GetUnitDefs(const SimWorld* Sim)
	{
		TArray<FThalassaUnitDefInfo> Result;
		if (!Sim)
		{
			return Result;
		}
		for (const auto& [Id, Def] : Sim->game_data()->units())  // std::map: ordered by id
		{
			FThalassaUnitDefInfo Row;
			Row.DefId = static_cast<int32>(Id);
			Row.Name = ToFString(Def.name);
			Row.Kind = ToKind(Def.kind);
			Result.Add(Row);
		}
		return Result;
	}

	TArray<FThalassaUnitDefInfo> GetHeroPool(const thalassa::sim::GameData* Data)
	{
		const thalassa::sim::GameData& Source = Data ? *Data : *thalassa::sim::GameData::builtin();
		TArray<FThalassaUnitDefInfo> Result;
		for (const std::uint32_t Id : thalassa::sim::hero_pool(Source))  // ascending ids
		{
			const thalassa::sim::UnitDef& Def = *Source.unit(Id);
			FThalassaUnitDefInfo Row;
			Row.DefId = static_cast<int32>(Id);
			Row.Name = ToFString(Def.name);
			Row.Kind = ToKind(Def.kind);
			Result.Add(Row);
		}
		return Result;
	}

	TArray<FThalassaItemDefInfo> GetItemDefs(const SimWorld* Sim)
	{
		TArray<FThalassaItemDefInfo> Result;
		if (!Sim)
		{
			return Result;
		}
		for (const auto& [Id, Def] : Sim->game_data()->items())  // std::map: ordered by id
		{
			Result.Add(ToItemDefInfo(Def));
		}
		return Result;
	}

	FThalassaItemDefInfo GetItemDefInfo(const SimWorld* Sim, int32 ItemId)
	{
		const thalassa::sim::ItemDef* Def =
			Sim && ItemId > 0 ? Sim->game_data()->item(static_cast<std::uint32_t>(ItemId)) : nullptr;
		return Def ? ToItemDefInfo(*Def) : FThalassaItemDefInfo();
	}

	EThalassaItemResult CanBuyItem(const SimWorld* Sim, const FThalassaEntityHandle& Hero, int32 ItemId, bool& bOutToStash)
	{
		bOutToStash = false;
		if (!Sim)
		{
			return EThalassaItemResult::NoHero;
		}
		if (ItemId <= 0)
		{
			return EThalassaItemResult::UnknownItem;
		}
		std::uint32_t Slot = 0;
		const thalassa::sim::ItemResult Result = thalassa::sim::can_buy_item(
			Sim->world(), *Sim->game_data(), Hero.ToEntity(), static_cast<std::uint32_t>(ItemId), &Slot);
		bOutToStash = Result == thalassa::sim::ItemResult::Ok && Slot >= thalassa::sim::kStashSlotBase;
		return static_cast<EThalassaItemResult>(static_cast<uint8>(Result));
	}

	TArray<FThalassaModifierInfo> GetModifierDefs(const SimWorld* Sim)
	{
		TArray<FThalassaModifierInfo> Result;
		if (!Sim)
		{
			return Result;
		}
		for (const auto& [Id, Def] : Sim->game_data()->modifiers().all())
		{
			FThalassaModifierInfo Row;
			Row.ModifierId = static_cast<int32>(Id);
			Row.Name = ToFString(Def.name);
			Row.RemainingSeconds = static_cast<float>(Def.duration_seconds);
			Row.bDebuff = Def.debuff;
			Result.Add(Row);
		}
		return Result;
	}

	FString GetAbilityName(const SimWorld* Sim, int32 AbilityId)
	{
		const thalassa::sim::AbilityDef* Def = Sim ? Sim->game_data()->ability(static_cast<std::uint32_t>(AbilityId)) : nullptr;
		return Def ? ToFString(Def->name) : FString();
	}

	FThalassaAbilityDefInfo GetAbilityDefInfo(const SimWorld* Sim, int32 AbilityId)
	{
		FThalassaAbilityDefInfo Info;
		Info.AbilityId = AbilityId;
		const thalassa::sim::GameData* Data = Sim ? Sim->game_data().get() : nullptr;
		const thalassa::sim::AbilityDef* Def = Data ? Data->ability(static_cast<std::uint32_t>(AbilityId)) : nullptr;
		if (!Def)
		{
			return Info;
		}
		const auto Cm = [](thalassa::core::Scalar Meters)
		{
			return static_cast<float>(Meters * thalassa::bridge::kCentimetersPerMeter);
		};
		Info.bValid = true;
		Info.Name = ToFString(Def->name);
		Info.Target = Def->target <= static_cast<std::uint32_t>(thalassa::sim::AbilityTarget::Tree)
			? static_cast<EThalassaAbilityTarget>(static_cast<uint8>(Def->target)) : EThalassaAbilityTarget::None;
		Info.Affects = Def->affects <= static_cast<std::uint32_t>(thalassa::sim::AbilityAffects::Any)
			? static_cast<EThalassaAbilityAffects>(static_cast<uint8>(Def->affects)) : EThalassaAbilityAffects::Enemies;
		Info.DamageType = Def->damage_type <= static_cast<std::uint32_t>(comp::DamageType::Pure)
			? static_cast<EThalassaDamageType>(static_cast<uint8>(Def->damage_type)) : EThalassaDamageType::Magical;
		Info.CastRange = Def->target == static_cast<std::uint32_t>(thalassa::sim::AbilityTarget::None) ? 0.0f : Cm(Def->cast_range);
		Info.Radius = Cm(Def->radius);
		Info.CastPointSeconds = static_cast<float>(Def->cast_point_seconds);
		Info.bLeap = Def->leap_speed > 0.0;
		Info.bDestroysTrees = (Def->flags & thalassa::sim::kAbilityDestroysTrees) != 0;
		const thalassa::sim::ModifierDef* Modifier = Def->modifier != 0 ? Data->modifiers().find(Def->modifier) : nullptr;
		if (Modifier)
		{
			Info.ModifierId = static_cast<int32>(Def->modifier);
			Info.ModifierName = ToFString(Modifier->name);
			Info.bModifierDebuff = Modifier->debuff;
		}
		Info.MaxLevel = static_cast<int32>(Def->max_level);
		for (std::uint32_t Level = 1; Level <= Def->max_level; ++Level)
		{
			const thalassa::sim::AbilityNumbers N = thalassa::sim::ability_numbers(*Def, Level);
			Info.RequiredHeroLevel.Add(static_cast<int32>(thalassa::sim::required_hero_level(*Def, Level)));
			Info.ManaCost.Add(static_cast<float>(N.mana_cost));
			Info.CooldownSeconds.Add(static_cast<float>(N.cooldown_seconds));
			Info.Damage.Add(static_cast<float>(N.damage));
			Info.Heal.Add(static_cast<float>(N.heal));
			Info.ModifierSeconds.Add(Modifier ? static_cast<float>(N.modifier_seconds > 0.0 ? N.modifier_seconds
			                                                                                  : Modifier->duration_seconds)
			                                  : 0.0f);
			Info.ModifierStacks.Add(Modifier ? static_cast<int32>(N.modifier_stacks) : 0);
		}
		return Info;
	}

	FString GetModifierName(const SimWorld* Sim, int32 ModifierId)
	{
		const thalassa::sim::ModifierDef* Def =
			Sim ? Sim->game_data()->modifiers().find(static_cast<std::uint32_t>(ModifierId)) : nullptr;
		return Def ? ToFString(Def->name) : FString();
	}

	bool HasModifier(const SimWorld* Sim, const FThalassaEntityHandle& Entity, int32 ModifierId)
	{
		const ThEntity Raw = Entity.ToEntity();
		if (!Sim || ModifierId <= 0 || !Sim->world().is_alive(Raw))
		{
			return false;
		}
		bool bFound = false;
		Sim->world().each<comp::Modifier>([&](ThEntity, const comp::Modifier& Mod)
		{
			bFound = bFound || (Mod.target == Raw && Mod.def == static_cast<std::uint32_t>(ModifierId));
		});
		return bFound;
	}

	FString GetItemName(const SimWorld* Sim, int32 ItemId)
	{
		const thalassa::sim::ItemDef* Def = Sim ? Sim->game_data()->item(static_cast<std::uint32_t>(ItemId)) : nullptr;
		return Def ? ToFString(Def->name) : FString();
	}

	FString GetRuneName(const SimWorld* Sim, int32 RuneId)
	{
		const thalassa::sim::RuneDef* Def = Sim ? Sim->game_data()->rune(static_cast<std::uint32_t>(RuneId)) : nullptr;
		return Def ? ToFString(Def->name) : FString();
	}

	FString DescribeRune(const SimWorld* Sim, int32 RuneId)
	{
		const thalassa::sim::RuneDef* Def = Sim ? Sim->game_data()->rune(static_cast<std::uint32_t>(RuneId)) : nullptr;
		if (!Def)
		{
			return FString();
		}
		TArray<FString> Lines;
		if (const thalassa::sim::ModifierDef* Mod = Sim->game_data()->modifiers().find(Def->modifier))
		{
			const double Seconds = Def->modifier_seconds > 0.0 ? Def->modifier_seconds : Mod->duration_seconds;
			const auto Percent = [&Lines, Seconds](double Fraction, const TCHAR* What)
			{
				if (Fraction != 0.0)
				{
					Lines.Add(FString::Printf(TEXT("%+d%% %s for %.0f s"), FMath::RoundToInt32(Fraction * 100.0), What, Seconds));
				}
			};
			Percent(Mod->move_speed_pct, TEXT("move speed"));
			Percent(Mod->attack_damage_pct, TEXT("base damage"));
			Percent(Mod->attack_speed_pct, TEXT("attack speed"));
			Percent(Mod->mana_cost_pct, TEXT("mana costs"));
			Percent(Mod->cooldown_pct, TEXT("cooldowns"));
			Percent(Mod->health_regen_pct, TEXT("health per second"));
			Percent(Mod->mana_regen_pct, TEXT("mana per second"));
			if (Mod->breaks_on_damage)
			{
				Lines.Add(TEXT("Ends when an enemy hero or tower damages you"));
			}
		}
		if (Def->heal > 0.0)
		{
			Lines.Add(FString::Printf(TEXT("Restores %.0f health"), Def->heal));
		}
		if (Def->mana > 0.0)
		{
			Lines.Add(FString::Printf(TEXT("Restores %.0f mana"), Def->mana));
		}
		if (Def->team_gold > 0)
		{
			const double Minutes = static_cast<double>(Sim->ticks_simulated()) * Sim->tick_duration_seconds() / 60.0;
			Lines.Add(FString::Printf(TEXT("%d gold to every player of your team"),
			                          Def->team_gold + FMath::FloorToInt32(Def->team_gold_per_minute * Minutes)));
		}
		return FString::Join(Lines, TEXT("\n"));
	}

	FString DescribeEvent(const SimWorld* Sim, const FThalassaSimEvent& Event)
	{
		auto NameOf = [Sim](const FThalassaEntityHandle& H) -> FString
		{
			if (!H.IsValid())
			{
				return TEXT("-");
			}
			const FThalassaEntityInfo Info = GetEntityInfo(Sim, H);
			return Info.bValid ? FString::Printf(TEXT("%s#%d"), *Info.Name, H.Index) : FString::Printf(TEXT("#%d"), H.Index);
		};
		static const TCHAR* const CastResults[] = {TEXT("ok"), TEXT("no caster"), TEXT("bad slot"), TEXT("disabled"),
		                                           TEXT("on cooldown"), TEXT("not enough mana"), TEXT("bad target"),
		                                           TEXT("out of range"), TEXT("not learned"), TEXT("not visible"),
		                                           TEXT("interrupted")};
		static_assert(UE_ARRAY_COUNT(CastResults) == static_cast<int32>(thalassa::sim::CastResult::Interrupted) + 1,
		              "CastResult names out of sync");
		static const TCHAR* const ItemResults[] = {
			TEXT("ok"), TEXT("no hero"), TEXT("unknown item"), TEXT("no shop in range"), TEXT("not enough gold"),
			TEXT("inventory full"), TEXT("bad slot"), TEXT("empty slot"), TEXT("in the backpack"), TEXT("not ready"),
			TEXT("not usable"), TEXT("on cooldown"), TEXT("not enough mana"), TEXT("disabled"), TEXT("bad target"),
			TEXT("out of range"), TEXT("not visible"), TEXT("stash full")};
		static_assert(UE_ARRAY_COUNT(ItemResults) == static_cast<int32>(thalassa::sim::ItemResult::StashFull) + 1,
		              "ItemResult names out of sync");
		static const TCHAR* const CourierResults[] = {TEXT("ok"), TEXT("no courier"), TEXT("bad order"),
		                                              TEXT("nothing to deliver"), TEXT("no hero")};
		static_assert(UE_ARRAY_COUNT(CourierResults) == static_cast<int32>(thalassa::sim::CourierResult::NoHero) + 1,
		              "CourierResult names out of sync");
		const int32 Code = static_cast<int32>(Event.Value);
		switch (Event.Type)
		{
		case EThalassaSimEventType::AttackStarted: return FString::Printf(TEXT("%s attacks %s"), *NameOf(Event.Source), *NameOf(Event.Target));
		case EThalassaSimEventType::AttackCancelled: return FString::Printf(TEXT("%s attack cancelled"), *NameOf(Event.Source));
		case EThalassaSimEventType::MeleeHit: return FString::Printf(TEXT("%s hits %s for %.0f"), *NameOf(Event.Source), *NameOf(Event.Target), Event.Value);
		case EThalassaSimEventType::ProjectileLaunched: return FString::Printf(TEXT("%s shoots at %s"), *NameOf(Event.Source), *NameOf(Event.Target));
		case EThalassaSimEventType::ProjectileHit: return FString::Printf(TEXT("projectile hits %s for %.0f"), *NameOf(Event.Target), Event.Value);
		case EThalassaSimEventType::UnitDied: return FString::Printf(TEXT("#%d died (killer %s%s)"), Event.Target.Index, *NameOf(Event.Source), Event.Value > 0.5f ? TEXT(", DENY") : TEXT(""));
		case EThalassaSimEventType::BuildingPlaced: return FString::Printf(TEXT("building placed (kind %d)"), Code);
		case EThalassaSimEventType::BuildingRejected: return FString::Printf(TEXT("building rejected (code %d)"), Code);
		case EThalassaSimEventType::AbilityCast: return FString::Printf(TEXT("%s casts %s"), *NameOf(Event.Source), *GetAbilityName(Sim, Code));
		case EThalassaSimEventType::GoldEarned: return FString::Printf(TEXT("player %d +%.0f gold"), static_cast<int32>(Event.Value2), Event.Value);
		case EThalassaSimEventType::AbilityLearned: return FString::Printf(TEXT("%s learned %s (level %d)"), *NameOf(Event.Source), *GetAbilityName(Sim, Code), static_cast<int32>(Event.Value2));
		case EThalassaSimEventType::XpGained: return FString::Printf(TEXT("%s +%.0f XP"), *NameOf(Event.Target), Event.Value);
		case EThalassaSimEventType::LevelUp: return FString::Printf(TEXT("%s reached level %d"), *NameOf(Event.Target), Code);
		case EThalassaSimEventType::AbilityFailed:
			return FString::Printf(TEXT("%s cast FAILED: %s (slot %d)"), *NameOf(Event.Source),
			                       (Code >= 0 && Code < static_cast<int32>(UE_ARRAY_COUNT(CastResults))) ? CastResults[Code] : TEXT("?"),
			                       static_cast<int32>(Event.Value2));
		case EThalassaSimEventType::CastStarted: return FString::Printf(TEXT("%s begins %s (%.2f s)"), *NameOf(Event.Source), *GetAbilityName(Sim, Code), Event.Value2);
		case EThalassaSimEventType::AbilityImpact: return FString::Printf(TEXT("%s's %s lands"), *NameOf(Event.Source), *GetAbilityName(Sim, Code));
		case EThalassaSimEventType::ItemBought: return FString::Printf(TEXT("%s bought %s (slot %d)"), *NameOf(Event.Source), *GetItemName(Sim, Code), static_cast<int32>(Event.Value2));
		case EThalassaSimEventType::ItemSold: return FString::Printf(TEXT("%s sold %s for %d gold"), *NameOf(Event.Source), *GetItemName(Sim, Code), static_cast<int32>(Event.Value2));
		case EThalassaSimEventType::ItemUsed: return FString::Printf(TEXT("%s used %s"), *NameOf(Event.Source), *GetItemName(Sim, Code));
		case EThalassaSimEventType::ItemDropped: return FString::Printf(TEXT("%s dropped %s"), *NameOf(Event.Source), *GetItemName(Sim, Code));
		case EThalassaSimEventType::ItemGiven: return FString::Printf(TEXT("%s gave %s to %s"), *NameOf(Event.Source), *GetItemName(Sim, Code), *NameOf(Event.Target));
		case EThalassaSimEventType::ItemPickedUp: return FString::Printf(TEXT("%s picked up %s"), *NameOf(Event.Source), *GetItemName(Sim, Code));
		case EThalassaSimEventType::ItemFailed:
			return FString::Printf(TEXT("%s item FAILED: %s (%d)"), *NameOf(Event.Source),
			                       (Code >= 0 && Code < static_cast<int32>(UE_ARRAY_COUNT(ItemResults))) ? ItemResults[Code] : TEXT("?"),
			                       static_cast<int32>(Event.Value2));
		case EThalassaSimEventType::TreeCut: return FString::Printf(TEXT("tree #%d cut"), Event.Target.Index);
		case EThalassaSimEventType::TreeRegrown: return FString::Printf(TEXT("tree #%d grew back"), Event.Target.Index);
		case EThalassaSimEventType::MatchEnded:
			return Code >= 0 ? FString::Printf(TEXT("MATCH OVER: team %d wins"), Code)
			                 : FString::Printf(TEXT("MATCH OVER: team %d lost"), static_cast<int32>(Event.Value2));
		case EThalassaSimEventType::HeroDied: return FString::Printf(TEXT("%s respawns in %.0f s"), *NameOf(Event.Target), Event.Value);
		case EThalassaSimEventType::HeroRespawned: return FString::Printf(TEXT("%s respawned"), *NameOf(Event.Target));
		case EThalassaSimEventType::FirstBlood: return FString::Printf(TEXT("FIRST BLOOD: %s killed %s"), *NameOf(Event.Source), *NameOf(Event.Target));
		case EThalassaSimEventType::HeroKilled:
			return FString::Printf(TEXT("%s killed %s (streak %d, multi-kill %d)"), *NameOf(Event.Source), *NameOf(Event.Target),
			                       Code, static_cast<int32>(Event.Value2));
		case EThalassaSimEventType::StreakEnded: return FString::Printf(TEXT("%s ended %s's streak of %d"), *NameOf(Event.Source), *NameOf(Event.Target), Code);
		case EThalassaSimEventType::ItemsDelivered: return FString::Printf(TEXT("%s delivered %d items to %s"), *NameOf(Event.Source), Code, *NameOf(Event.Target));
		case EThalassaSimEventType::CourierFailed:
			return FString::Printf(TEXT("%s order FAILED: %s"), *NameOf(Event.Source),
			                       (Code >= 0 && Code < static_cast<int32>(UE_ARRAY_COUNT(CourierResults))) ? CourierResults[Code] : TEXT("?"));
		case EThalassaSimEventType::CourierDied: return FString::Printf(TEXT("%s killed by %s, back in %.0f s"), *NameOf(Event.Target), *NameOf(Event.Source), Event.Value);
		case EThalassaSimEventType::CourierRespawned: return FString::Printf(TEXT("%s is back"), *NameOf(Event.Target));
		case EThalassaSimEventType::ResourcesDelivered:
			return FString::Printf(TEXT("%s delivered %d %s"), *NameOf(Event.Source), Code, Event.Value2 == 0.0f ? TEXT("crystals") : TEXT("gas"));
		case EThalassaSimEventType::ResourceDepleted: return FString::Printf(TEXT("resource field #%d ran out"), Event.Target.Index);
		case EThalassaSimEventType::UnitTrained: return FString::Printf(TEXT("%s trained %s"), *NameOf(Event.Source), *NameOf(Event.Target));
		case EThalassaSimEventType::ConstructionStarted:
			return FString::Printf(TEXT("%s started %s"), *NameOf(Event.Source), *NameOf(Event.Target));
		case EThalassaSimEventType::ConstructionCompleted: return FString::Printf(TEXT("%s finished"), *NameOf(Event.Target));
		case EThalassaSimEventType::ConstructionCancelled: return FString::Printf(TEXT("building #%d cancelled"), Event.Target.Index);
		case EThalassaSimEventType::RtsOrderFailed:
			return FString::Printf(TEXT("%s order FAILED: %s"), *NameOf(Event.Source),
			                       *ThalassaRtsQueries::DescribeResult(static_cast<EThalassaRtsResult>(
				                       FMath::Clamp(Code, 0, static_cast<int32>(EThalassaRtsResult::Unreachable)))).ToString());
		case EThalassaSimEventType::AttackMissed: return FString::Printf(TEXT("%s misses %s (uphill)"), *NameOf(Event.Source), *NameOf(Event.Target));
		case EThalassaSimEventType::LoadoutChanged: return FString::Printf(TEXT("%s changed its spells (loadout %04x)"), *NameOf(Event.Source), static_cast<uint32>(Event.Value));
		case EThalassaSimEventType::LoadoutQueued: return FString::Printf(TEXT("%s will change its spells in its base (loadout %04x)"), *NameOf(Event.Source), static_cast<uint32>(Event.Value));
		case EThalassaSimEventType::LoadoutFailed: return FString::Printf(TEXT("%s cannot take loadout %04x (code %d)"), *NameOf(Event.Source), static_cast<uint32>(Event.Value2), Code);
		case EThalassaSimEventType::RuneSpawned: return FString::Printf(TEXT("%s rune appeared"), *GetRuneName(Sim, Code));
		case EThalassaSimEventType::RuneTaken: return FString::Printf(TEXT("%s took the %s rune"), *NameOf(Event.Source), *GetRuneName(Sim, Code));
		case EThalassaSimEventType::HeroBoughtBack: return FString::Printf(TEXT("%s bought back for %.0f gold"), *NameOf(Event.Target), Event.Value);
		case EThalassaSimEventType::BuybackFailed: return FString::Printf(TEXT("%s cannot buy back for %.0f gold (code %d)"), *NameOf(Event.Source), Event.Value2, Code);
		}
		return TEXT("?");
	}
}
