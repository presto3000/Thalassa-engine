#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaEntityHandle.h"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/courier.hpp"
#include "thalassa/sim/player_view.hpp"

#include "ThalassaPlayerStatus.generated.h"

// How an ability (or an item's active) is aimed (mirrors thalassa::sim::AbilityTarget): a HUD button casts None at
// once and starts aiming for the others.
UENUM(BlueprintType)
enum class EThalassaAbilityTarget : uint8
{
	None,   // no aim: on / around the caster
	Unit,   // a unit within cast range
	Point,  // a ground point within cast range
	Tree,   // a standing tree within cast range (Quelling Blade; docs/dota_map.md)
};

// What a player's courier is doing (mirrors thalassa::sim::components::Courier::kIdle ... kReturning; docs/courier.md).
UENUM(BlueprintType)
enum class EThalassaCourierState : uint8
{
	Idle,
	ToStash,    // flying home to take the stash's items
	ToHero,     // flying after the hero to hand them over
	Returning,  // flying home
	Collect,    // flying to the hero to take the items it was given (docs/shop.md)
};
static_assert(thalassa::sim::components::Courier::kReturning == static_cast<std::uint32_t>(EThalassaCourierState::Returning) &&
                  thalassa::sim::components::Courier::kCollect == static_cast<std::uint32_t>(EThalassaCourierState::Collect),
              "courier states out of sync");

// A courier order (thalassa::sim::kCourierDeliver / kCourierReturn; docs/courier.md).
UENUM(BlueprintType)
enum class EThalassaCourierOrder : uint8
{
	Deliver,  // take the stash's items, bring them (and what it carries) to the hero, fly home
	Return,   // fly home
};
static_assert(thalassa::sim::kCourierDeliver == static_cast<std::uint32_t>(EThalassaCourierOrder::Deliver) &&
                  thalassa::sim::kCourierReturn == static_cast<std::uint32_t>(EThalassaCourierOrder::Return),
              "courier orders out of sync");

// One ability slot of a unit, ready for a HUD button (mirrors thalassa::sim::AbilityStatus).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaAbilityStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 AbilityId = 0;  // 0 = empty slot
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FString Name;         // AbilityDef name (filled by ThalassaSimQueries)
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Level = 0;      // learned level, 0 = not learned
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 MaxLevel = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float CooldownRemainingSeconds = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float CooldownSeconds = 0.0f;  // the whole cooldown at this level
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float ManaCost = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") EThalassaAbilityTarget Target = EThalassaAbilityTarget::None;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bLearnable = false;  // a skill point can be spent on it now
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bCastable = false;   // learned, off cooldown, mana, not silenced
};

// One item slot of a hero (thalassa/sim/items.hpp): slots 0-5 the inventory, 6-8 the backpack.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaItemStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 ItemId = 0;  // 0 = empty slot
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FString Name;      // ItemDef name (filled by ThalassaSimQueries)
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Charges = 0;  // consumables: uses left
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float CooldownRemainingSeconds = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float CooldownSeconds = 0.0f;  // the active's whole cooldown
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float ReadyRemainingSeconds = 0.0f;  // backpack -> inventory wait
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float ReadySeconds = 0.0f;  // the whole wait
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 SellValue = 0;  // gold a sale pays now (hero slots: at a shop; stash: anywhere)
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") EThalassaAbilityTarget Target = EThalassaAbilityTarget::None;  // of the active
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bHasActive = false;  // can be used (an AbilityDef), not passive only
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bActive = false;  // in the inventory and ready: bonuses apply
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bUsable = false;  // has an active that can be used now
};

// A player's gold / level / hero / abilities for the HUD and scoreboard (mirrors thalassa::sim::PlayerStatus).
// Built on demand from the simulation; presentation only, never fed back into it.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaPlayerStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 PlayerId = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Team = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bHasWallet = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Gold = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 GoldEarned = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 HeroKills = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Deaths = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 LastHits = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Denies = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FThalassaEntityHandle Hero;  // invalid when none; kept while it waits to respawn
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bHeroAlive = false;  // a hero, on the map
	// The hero is dead and comes back in RespawnSeconds (docs/respawn.md).
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bHeroDead = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float RespawnSeconds = 0.0f;
	// Buyback: its price now, the seconds until the hero may buy back again, and whether an order would go through now.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 BuybackCost = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float BuybackCooldownSeconds = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bCanBuyBack = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Level = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Xp = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 XpLevelStart = 0;  // XP bar: (Xp - Start) / (Next - Start)
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 XpNextLevel = 0;   // 0 at max level
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 SkillPoints = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float Health = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float MaxHealth = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float Mana = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float MaxMana = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<FThalassaAbilityStatus> Abilities;  // always 4 slots
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<FThalassaItemStatus> Items;  // always 9 slots (6 + backpack 3)
	// Shops the hero stands at (bits: 1 = its base shop, 2 = an NPC shopkeeper; thalassa kShopBase / kShopNpc).
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 ShopsInRange = 0;
	// The stash (6 slots: items bought away from a shop, waiting at the base; it sells from anywhere as slot 9 + i) and
	// the courier (docs/courier.md). Stash and courier slots carry only ItemId, Name, Charges and SellValue.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<FThalassaItemStatus> Stash;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FThalassaEntityHandle Courier;  // invalid when none; kept while dead
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") EThalassaCourierState CourierState = EThalassaCourierState::Idle;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bCourierDead = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float CourierRespawnSeconds = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<FThalassaItemStatus> CourierItems;  // 6 slots
};

namespace ThalassaPlayerStatusConvert
{
	inline EThalassaAbilityTarget ConvertTarget(std::uint32_t Target)
	{
		return Target <= static_cast<std::uint32_t>(EThalassaAbilityTarget::Tree)
			? static_cast<EThalassaAbilityTarget>(static_cast<uint8>(Target))
			: EThalassaAbilityTarget::None;
	}

	// Names are not part of the library's statuses: ThalassaSimQueries adds them from GameData.
	inline FThalassaAbilityStatus Convert(const thalassa::sim::AbilityStatus& A)
	{
		FThalassaAbilityStatus Slot;
		Slot.AbilityId = static_cast<int32>(A.ability_id);
		Slot.Level = static_cast<int32>(A.level);
		Slot.MaxLevel = static_cast<int32>(A.max_level);
		Slot.CooldownRemainingSeconds = static_cast<float>(A.cooldown_remaining_seconds);
		Slot.CooldownSeconds = static_cast<float>(A.cooldown_seconds);
		Slot.ManaCost = static_cast<float>(A.mana_cost);
		Slot.Target = ConvertTarget(A.target);
		Slot.bLearnable = A.learnable;
		Slot.bCastable = A.castable;
		return Slot;
	}

	inline FThalassaItemStatus Convert(const thalassa::sim::ItemStatus& I)
	{
		FThalassaItemStatus Slot;
		Slot.ItemId = static_cast<int32>(I.item_id);
		Slot.Charges = static_cast<int32>(I.charges);
		Slot.CooldownRemainingSeconds = static_cast<float>(I.cooldown_remaining_seconds);
		Slot.CooldownSeconds = static_cast<float>(I.cooldown_seconds);
		Slot.ReadyRemainingSeconds = static_cast<float>(I.ready_remaining_seconds);
		Slot.ReadySeconds = static_cast<float>(I.ready_seconds);
		Slot.SellValue = I.sell_value;
		Slot.Target = ConvertTarget(I.target);
		Slot.bHasActive = I.has_active;
		Slot.bActive = I.active;
		Slot.bUsable = I.usable;
		return Slot;
	}

	inline FThalassaPlayerStatus Convert(const thalassa::sim::PlayerStatus& S)
	{
		FThalassaPlayerStatus Out;
		Out.PlayerId = static_cast<int32>(S.player.value());
		Out.Team = S.team;
		Out.bHasWallet = S.has_wallet;
		Out.Gold = S.gold;
		Out.GoldEarned = static_cast<int32>(S.gold_earned);
		Out.HeroKills = static_cast<int32>(S.hero_kills);
		Out.Deaths = static_cast<int32>(S.deaths);
		Out.LastHits = static_cast<int32>(S.last_hits);
		Out.Denies = static_cast<int32>(S.denies);
		Out.Hero = FThalassaEntityHandle(S.hero);
		Out.bHeroAlive = S.hero.is_valid() && !S.hero_dead;
		Out.bHeroDead = S.hero_dead;
		Out.RespawnSeconds = static_cast<float>(S.respawn_seconds);
		Out.BuybackCost = S.buyback_cost;
		Out.BuybackCooldownSeconds = static_cast<float>(S.buyback_cooldown_seconds);
		Out.bCanBuyBack = S.can_buy_back;
		Out.Level = S.level;
		Out.Xp = S.xp;
		Out.XpLevelStart = S.xp_level_start;
		Out.XpNextLevel = S.xp_next_level;
		Out.SkillPoints = S.skill_points;
		Out.Health = static_cast<float>(S.health);
		Out.MaxHealth = static_cast<float>(S.max_health);
		Out.Mana = static_cast<float>(S.mana);
		Out.MaxMana = static_cast<float>(S.max_mana);
		for (const thalassa::sim::AbilityStatus& A : S.abilities)
		{
			Out.Abilities.Add(Convert(A));
		}
		for (const thalassa::sim::ItemStatus& I : S.items)
		{
			Out.Items.Add(Convert(I));
		}
		Out.ShopsInRange = static_cast<int32>(S.shops_in_range);
		for (const thalassa::sim::ItemStatus& I : S.stash)
		{
			Out.Stash.Add(Convert(I));
		}
		Out.Courier = FThalassaEntityHandle(S.courier);
		Out.CourierState = S.courier_state <= static_cast<std::uint32_t>(EThalassaCourierState::Collect)
			? static_cast<EThalassaCourierState>(static_cast<uint8>(S.courier_state))
			: EThalassaCourierState::Idle;
		Out.bCourierDead = S.courier_dead;
		Out.CourierRespawnSeconds = static_cast<float>(S.courier_respawn_seconds);
		for (const thalassa::sim::ItemStatus& I : S.courier_items)
		{
			Out.CourierItems.Add(Convert(I));
		}
		return Out;
	}
}
