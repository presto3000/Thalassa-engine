#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaEntityHandle.h"
#include "thalassa/bridge/bridge.hpp"
#include "thalassa/sim/events.hpp"

#include "ThalassaSimEvents.generated.h"

// How a hero's basic attack is delivered (mirrors thalassa AttackProfile).
UENUM(BlueprintType)
enum class EThalassaAttackKind : uint8
{
	Melee,   // damage applied directly at the end of the windup, no projectile
	Ranged,  // a projectile is launched at the end of the windup
};

UENUM(BlueprintType)
enum class EThalassaSimEventType : uint8
{
	AttackStarted,       // play the attack animation (Value = windup seconds, Value2 = whole swing seconds)
	AttackCancelled,     // stop/blend out the attack animation
	MeleeHit,            // melee release: damage applied (Source hits Target)
	ProjectileLaunched,  // ranged release: Projectile = the new projectile entity
	ProjectileHit,       // Projectile hit Target
	UnitDied,            // Target died at Location (Source = killer, Value = 1 for a deny)
	BuildingPlaced,      // Target = new building, Location = center, Value = Obstacle kind
	BuildingRejected,    // Location = requested center, Value = placement result code
	AbilityCast,         // Source cast ability id Value at Location (Target if aimed at a unit); a leap takes off to Location
	GoldEarned,          // Value gold for player Value2 (Location = where the victim died): floating "+34"
	AbilityLearned,      // Source learned ability id Value, now level Value2
	XpGained,            // Target hero got Value XP
	LevelUp,             // Target hero reached level Value
	AbilityFailed,       // Source's cast was refused or interrupted: Value = CastResult code, Value2 = slot
	ItemBought,          // Source hero bought item id Value into slot Value2
	ItemSold,            // Source hero sold item id Value for Value2 gold
	ItemUsed,            // Source used item id Value (slot Value2) at Location (Target if aimed at a unit)
	ItemFailed,          // Source's item command was refused: Value = ItemResult code, Value2 = item id (buy) or slot
	CastStarted,         // Source began the cast point of ability id Value, Value2 seconds long (Target / Location: the aim)
	AbilityImpact,       // Source's delayed ability id Value landed at Location (a leap's landing)
	TreeCut,             // the tree Target was cut at Location (docs/dota_map.md)
	TreeRegrown,         // the cut tree Target grew back at Location
	MatchEnded,          // a team's ancient fell: Value = winner team (-1: none), Value2 = loser team
	HeroDied,            // the hero Target left the map until it respawns in Value seconds (Location: where it died;
	                     //   Source = its killer, Value2 = 1 for a deny)
	HeroRespawned,       // the dead hero Target came back at Location (docs/respawn.md)
	FirstBlood,          // the match's first hero kill: Source killed the hero Target (docs/kill_streaks.md)
	HeroKilled,          // Source's player killed the hero Target: Value = its kill streak, Value2 = its multi-kill count
	StreakEnded,         // the hero Target died on a kill streak of Value kills (Source = killer)
	ItemsDelivered,      // the courier Source handed Value items to the hero Target (docs/courier.md)
	CourierFailed,       // the courier Source's order Value2 was refused: Value = CourierResult code
	CourierDied,         // the courier Target left the map until it respawns in Value seconds (Source = its killer)
	CourierRespawned,    // the dead courier Target came back home at Location
	ItemDropped,         // the hero Source dropped item Value at Location: Target = the item on the ground (docs/shop.md)
	ItemGiven,           // the hero Source gave item Value to Target (its courier / another hero of the player)
	ItemPickedUp,        // the hero Source picked up item Value at Location into slot Value2
	// The Rts rule set (docs/rts.md).
	ResourcesDelivered,     // the worker Source delivered Value of resource kind Value2 to the drop-off Target
	ResourceDepleted,       // the resource field Target ran out at Location (it is gone)
	UnitTrained,            // the building Source finished the unit Target (UnitDef Value) at Location
	ConstructionStarted,    // the worker Source started the building Target (UnitDef Value) at Location
	ConstructionCompleted,  // the building Target (UnitDef Value) was finished
	ConstructionCancelled,  // the building Target (UnitDef Value) under construction was cancelled (it is gone)
	RtsOrderFailed,         // Source's Rts command was refused: Value = EThalassaRtsResult code, Value2 = UnitDef id or slot
	AttackMissed,           // Source's attack on Target missed (uphill, high ground; Projectile: the shot), at Location
	// Spellbooks (docs/arcanist_abilities.md).
	LoadoutChanged,         // the spellbook hero Source's slots took the loadout Value (packed: a book index per slot)
	LoadoutQueued,          // the spellbook hero Source chose loadout Value away from its base: it waits for the base
	LoadoutFailed,          // Source's loadout Value2 was refused: Value = thalassa::sim::LoadoutResult code
	// Runes (docs/runes.md).
	RuneSpawned,            // the rune Target (RuneDef Value) appeared at Location
	RuneTaken,              // the hero Source took rune Value at Location; Value2 = gold each player of its team got
	// Buyback (docs/respawn.md).
	HeroBoughtBack,         // the dead hero Target paid Value gold to come back now, at Location (its HeroRespawned comes first)
	BuybackFailed,          // Source's buyback was refused: Value = thalassa::sim::BuybackResult code, Value2 = its cost
};

// The values above mirror thalassa::sim::SimEvent::Type by position; keep both lists in the same order.
static_assert(static_cast<uint8>(thalassa::sim::SimEvent::Type::UnitDied) == 5, "event enums out of sync");
static_assert(static_cast<uint8>(thalassa::sim::SimEvent::Type::AbilityFailed) == 13, "event enums out of sync");
static_assert(static_cast<uint8>(thalassa::sim::SimEvent::Type::ItemFailed) == 17, "event enums out of sync");
static_assert(static_cast<uint8>(thalassa::sim::SimEvent::Type::AbilityImpact) == 19, "event enums out of sync");
static_assert(static_cast<uint8>(thalassa::sim::SimEvent::Type::MatchEnded) == 22, "event enums out of sync");
static_assert(static_cast<uint8>(thalassa::sim::SimEvent::Type::HeroRespawned) == 24, "event enums out of sync");
static_assert(static_cast<uint8>(thalassa::sim::SimEvent::Type::StreakEnded) == 27, "event enums out of sync");
static_assert(static_cast<uint8>(thalassa::sim::SimEvent::Type::CourierRespawned) == 31, "event enums out of sync");
static_assert(static_cast<uint8>(thalassa::sim::SimEvent::Type::ItemPickedUp) == 34, "event enums out of sync");
static_assert(static_cast<uint8>(thalassa::sim::SimEvent::Type::RtsOrderFailed) == 41, "event enums out of sync");
static_assert(static_cast<uint8>(EThalassaSimEventType::RtsOrderFailed) == 41, "event enums out of sync");
static_assert(static_cast<uint8>(thalassa::sim::SimEvent::Type::AttackMissed) == 42, "event enums out of sync");
static_assert(static_cast<uint8>(EThalassaSimEventType::AttackMissed) == 42, "event enums out of sync");
static_assert(static_cast<uint8>(thalassa::sim::SimEvent::Type::LoadoutFailed) == 45, "event enums out of sync");
static_assert(static_cast<uint8>(EThalassaSimEventType::LoadoutFailed) == 45, "event enums out of sync");
static_assert(static_cast<uint8>(thalassa::sim::SimEvent::Type::RuneTaken) == 47, "event enums out of sync");
static_assert(static_cast<uint8>(EThalassaSimEventType::RuneTaken) == 47, "event enums out of sync");
static_assert(static_cast<uint8>(thalassa::sim::SimEvent::Type::BuybackFailed) == 49, "event enums out of sync");
static_assert(static_cast<uint8>(EThalassaSimEventType::BuybackFailed) == 49, "event enums out of sync");

// One "something visible happened" notification from the simulation. Purely
// for presentation (animations, VFX, sounds, damage numbers); gameplay never
// reads it back. See thalassa/sim/events.hpp.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaSimEvent
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") EThalassaSimEventType Type = EThalassaSimEventType::AttackStarted;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int64 Tick = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FThalassaEntityHandle Source;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FThalassaEntityHandle Target;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FThalassaEntityHandle Projectile;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FVector Location = FVector::ZeroVector;  // Unreal units
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float Value = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float Value2 = 0.0f;
};

namespace ThalassaSimEvents
{
	// Converts a simulation event (meters, right-handed) to the Unreal-facing struct.
	inline FThalassaSimEvent Convert(const thalassa::sim::SimEvent& E)
	{
		FThalassaSimEvent Out;
		Out.Type = static_cast<EThalassaSimEventType>(static_cast<uint8>(E.type));
		Out.Tick = static_cast<int64>(E.tick);
		Out.Source = FThalassaEntityHandle(E.source);
		Out.Target = FThalassaEntityHandle(E.target);
		Out.Projectile = FThalassaEntityHandle(E.projectile);
		const thalassa::bridge::UnrealVector P = thalassa::bridge::to_unreal(E.position);
		Out.Location = FVector(P.x, P.y, P.z);
		Out.Value = static_cast<float>(E.value);
		Out.Value2 = static_cast<float>(E.value2);
		return Out;
	}

	inline TArray<FThalassaSimEvent> Convert(const std::vector<thalassa::sim::SimEvent>& In)
	{
		TArray<FThalassaSimEvent> Out;
		Out.Reserve(static_cast<int32>(In.size()));
		for (const thalassa::sim::SimEvent& E : In)
		{
			Out.Add(Convert(E));
		}
		return Out;
	}
}
