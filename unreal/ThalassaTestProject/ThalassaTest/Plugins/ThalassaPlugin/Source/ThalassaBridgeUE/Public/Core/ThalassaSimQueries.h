#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaEntityHandle.h"
#include "Core/ThalassaPlayerStatus.h"
#include "Core/ThalassaSpellbook.h"

#include "ThalassaSimQueries.generated.h"

namespace thalassa::sim { class SimWorld; class GameData; }
struct FThalassaSimEvent;

// What a unit is in game terms (mirrors thalassa::sim::components::UnitKind).
UENUM(BlueprintType)
enum class EThalassaUnitKind : uint8
{
	Unknown,       // spawned with explicit stats (demos, tests), or not a unit
	Hero,
	LaneCreep,
	NeutralCreep,
	Building,
	Summon,
	Courier,  // a player's flying courier (docs/courier.md)
	RtsUnit,  // a unit of the Rts rule set: a worker or an army unit (docs/rts.md)
};

// How an entity relates to the viewer (IThalassaSimSource::GetViewerPlayerId / GetViewerTeam). Players see Own / Ally /
// Enemy; an observer (viewer player -1: replays) sees ObservedTeam (color by the entity's team index); entities
// without a team are Neutral. One rule for every presentation (unit materials, minimap, ...).
UENUM(BlueprintType)
enum class EThalassaViewerRelation : uint8
{
	Neutral,
	Own,
	Ally,
	Enemy,
	ObservedTeam,
};

// Where an owned entity is and what it is, for overviews (minimap). Cheap: no names, abilities or modifiers.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaUnitMarker
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FThalassaEntityHandle Entity;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FVector Location = FVector::ZeroVector;  // Unreal units
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 OwnerPlayer = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Team = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") EThalassaUnitKind Kind = EThalassaUnitKind::Unknown;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bIsObstacle = false;  // building / placed obstacle
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bIsRune = false;  // docs/runes.md: no owner, no team
};

// What a health bar shows for one entity (UThalassaPresenterComponent's AThalassaHealthBars). Plain data, refilled every
// update: cheap, no names, abilities or modifiers.
struct FThalassaHealthBarData
{
	FThalassaEntityHandle Entity;
	FVector Location = FVector::ZeroVector;  // Unreal units (ground point)
	float HealthFraction = 0.0f;              // 0..1
	float ManaFraction = -1.0f;               // 0..1, -1: the entity has no mana pool
	int32 OwnerPlayer = -1;
	int32 Team = -1;                          // -1: no team (neutral)
	EThalassaUnitKind Kind = EThalassaUnitKind::Unknown;
	bool bIsObstacle = false;
};

// One tree of the match (docs/dota_map.md): where it is and whether it stands (a cut tree waits to grow back).
struct FThalassaTreeState
{
	FThalassaEntityHandle Entity;
	FVector Location = FVector::ZeroVector;  // Unreal units (ground point)
	bool bStanding = false;
};

// One row of the match's GameData unit table (for spawn menus, debug UIs).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaUnitDefInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 DefId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") EThalassaUnitKind Kind = EThalassaUnitKind::Unknown;
};

// Shop kinds (ItemDef::shops / PlayerStatus::shops_in_range bits; thalassa kShopBase / kShopNpc).
namespace ThalassaShops
{
	inline constexpr int32 Base = 1;  // the team's base (fountain) shop
	inline constexpr int32 Npc = 2;   // a neutral shopkeeper on the map (Dota's side / secret shop), open to every team
}

// Why an item command was (or would be) refused (mirrors thalassa::sim::ItemResult; docs/items.md).
UENUM(BlueprintType)
enum class EThalassaItemResult : uint8
{
	Ok,
	NoHero,
	UnknownItem,
	NoShop,  // buying: no shop that sells it in range and the base shop does not sell it; selling: no shop in range
	NotEnoughGold,
	InventoryFull,
	BadSlot,
	EmptySlot,
	InBackpack,
	NotReady,
	NotUsable,
	OnCooldown,
	NotEnoughMana,
	Disabled,
	BadTarget,
	OutOfRange,
	NotVisible,
	StashFull,
};

// One row of the match's GameData item table (the shop window, item tooltips). Fractions as in GameData
// (BonusMagicResist 0.15 = 15 %); regeneration per second.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaItemDefInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 ItemId = 0;  // 0: no such item
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Cost = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Shops = 0;    // ThalassaShops bits: who sells it
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 AbilityId = 0;  // the active (0 = passive only)
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Charges = 0;    // > 0: consumable
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float BonusDamage = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float BonusArmor = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float BonusMagicResist = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float BonusHealth = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float BonusMana = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float HealthRegen = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float ManaRegen = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float MoveSpeedPct = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float AttackSpeedPct = 0.0f;
};

// Whom an ability affects (mirrors thalassa::sim::AbilityAffects).
UENUM(BlueprintType)
enum class EThalassaAbilityAffects : uint8
{
	Enemies,
	Allies,
	Any,
};

// How damage is reduced (mirrors thalassa::sim::components::DamageType): armor, magic resistance, nothing.
UENUM(BlueprintType)
enum class EThalassaDamageType : uint8
{
	Physical,
	Magical,
	Pure,
};

// One row of the match's GameData ability table with its numbers at every level (Dota's ability tooltip: "DAMAGE:
// 60 / 90 / 120 / 150"). The per-level arrays have MaxLevel entries (index 0 = level 1), from the library's
// ability_numbers: the one rule for what a level changes. Distances in Unreal units.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaAbilityDefInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bValid = false;  // false: no such ability
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 AbilityId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") EThalassaAbilityTarget Target = EThalassaAbilityTarget::None;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") EThalassaAbilityAffects Affects = EThalassaAbilityAffects::Enemies;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") EThalassaDamageType DamageType = EThalassaDamageType::Magical;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float CastRange = 0.0f;  // 0: none (no target)
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float Radius = 0.0f;     // 0: one unit
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float CastPointSeconds = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bLeap = false;       // carries the caster to the point
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bDestroysTrees = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 ModifierId = 0;     // applied to each affected unit (0: none)
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FString ModifierName;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bModifierDebuff = true;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 MaxLevel = 0;
	// The hero level each ability level needs (Dota: basics 1 / 3 / 5 / 7, ultimates 6 / 12 / 18).
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<int32> RequiredHeroLevel;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<float> ManaCost;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<float> CooldownSeconds;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<float> Damage;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<float> Heal;
	// The modifier's length per level (its own default when the ability sets none) and stacks.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<float> ModifierSeconds;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<int32> ModifierStacks;
};

// One active status effect on a unit (poison, slow, stun ...).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaModifierInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 ModifierId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float RemainingSeconds = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Stacks = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bDebuff = true;  // harmful (ModifierDef::debuff): a HUD frames it red
};

// Everything a debug panel / unit frame (the HUD's unit panel) shows about one entity. Pools, stats, abilities and
// items come from thalassa::sim::unit_status. Built on demand from the simulation; presentation only, never state.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaEntityInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bValid = false;  // false: dead / unknown entity
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FThalassaEntityHandle Entity;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 DefId = 0;     // 0 = not created from a UnitDef
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FString Name;         // UnitDef name, "projectile", "obstacle" ...
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") EThalassaUnitKind Kind = EThalassaUnitKind::Unknown;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bIsProjectile = false;
	// Projectiles: the unit that fired it (may be dead by now); the presenter draws it with that unit's look's
	// ProjectileClass.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FThalassaEntityHandle ProjectileSource;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bIsObstacle = false;
	// An item lying on the ground (docs/shop.md): GroundItemId is its ItemDef, Name the item's name; its owner's units
	// pick it up (a right click). No unit: the HUD shows no panel for it.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bIsGroundItem = false;
	// A courier: Items are its 6 carried slots (docs/courier.md), never used and giving nothing (the HUD greys them).
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bItemsCarriedOnly = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 GroundItemId = 0;
	// A rune (docs/runes.md): RuneId is its RuneDef, Name the rune's name; any hero takes it (a right click). No unit.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bIsRune = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 RuneId = 0;
	// A resource field (the Rts rule set, docs/rts.md): no unit; ResourceAmount is what it has left.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bIsResourceField = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 ResourceAmount = 0;
	// A building under construction (the Rts rule set): ConstructionProgress 0..1 (1 for every finished building).
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bUnderConstruction = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float ConstructionProgress = 1.0f;
	// A protected building (Dota's tower tiers): takes no damage and cannot be attacked while its protectors stand.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bInvulnerable = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 OwnerPlayer = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Team = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FVector Location = FVector::ZeroVector;  // Unreal units
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float Health = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float MaxHealth = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float HealthRegen = 0.0f;  // per second
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float Mana = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float MaxMana = 0.0f;      // 0: no mana pool
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float ManaRegen = 0.0f;    // per second
	// Heroes only (0 for other units): level, XP bar (Xp - XpLevelStart) / (XpNextLevel - XpLevelStart), skill points.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Level = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Xp = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 XpLevelStart = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 XpNextLevel = 0;  // 0 at max level
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 SkillPoints = 0;
	// Cheats (docs/cheats.md; sandbox / admin): takes no damage / abilities and items cost no mana nor cooldown.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bGodMode = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bFreeSpells = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float AttackDamage = 0.0f;  // derived (modifiers and items applied)
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float Armor = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float MagicResist = 0.0f;   // fraction
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float SpeedScale = 1.0f;    // 0 when stunned / rooted
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float MoveSpeed = 0.0f;     // Unreal units per second, slows applied
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<FThalassaAbilityStatus> Abilities;  // empty: no abilities
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<FThalassaItemStatus> Items;  // 9 slots (6 + backpack 3); empty: no inventory
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<FThalassaModifierInfo> Modifiers;
	// A spellbook hero's book (docs/arcanist_abilities.md); bValid false for every other unit.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FThalassaSpellbookStatus Spellbook;
};

// Read-only queries over a thalassa::sim::SimWorld, shared by every subsystem that owns or mirrors one
// (local match, network client, replay). One implementation instead of one copy per subsystem. Every function
// accepts a null Sim (no match running) and then returns the "nothing" value.
namespace ThalassaSimQueries
{
	THALASSABRIDGEUE_API bool IsAlive(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity);

	// Position plus a facing derived from Velocity; FTransform::Identity for an entity without Position.
	THALASSABRIDGEUE_API FTransform GetTransform(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity);

	// Where Entity is and how it moves this tick (Unreal units, and Unreal units per second; zero velocity when it
	// stands or has no Velocity). False (both zero) for an entity without Position.
	THALASSABRIDGEUE_API bool GetMotion(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity,
	                                    FVector& OutLocation, FVector& OutVelocity);

	// Where a projectile flies: its target's location (Unreal units, on the flat ground). False for anything else, or
	// when the target is gone.
	THALASSABRIDGEUE_API bool GetProjectileTarget(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Projectile,
	                                              FVector& OutTargetLocation);

	THALASSABRIDGEUE_API bool GetHealth(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity,
	                                    float& OutCurrent, float& OutMax);

	// False for entities without Owner + Team (projectiles, plain obstacles).
	THALASSABRIDGEUE_API bool GetOwnership(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity,
	                                       int32& OutOwnerPlayer, int32& OutTeam);

	// 0 if the entity was not created from a UnitDef.
	THALASSABRIDGEUE_API int32 GetDefId(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity);

	// Every living entity with a Position (units, projectiles, buildings, shops), in ECS order. Trees are not in it: a
	// map has thousands and the level draws them (GetTrees, UThalassaPresenterComponent's tree sync).
	THALASSABRIDGEUE_API TArray<FThalassaEntityHandle> GetAllEntities(const thalassa::sim::SimWorld* Sim);

	// --- Dota map (docs/dota_map.md) -----------------------------------------------------------------------------
	// Every tree of the match, standing or cut, in ECS order, into OutTrees (reset first; its allocation is reused).
	THALASSABRIDGEUE_API void GetTrees(const thalassa::sim::SimWorld* Sim, TArray<FThalassaTreeState>& OutTrees);

	// The standing tree whose trunk is nearest to Location (Unreal units, Z ignored), if its outline is within
	// MaxDistance of it (for aiming a tree-target ability at the cursor); invalid if none.
	THALASSABRIDGEUE_API FThalassaEntityHandle FindStandingTree(const thalassa::sim::SimWorld* Sim, const FVector& Location,
	                                                            float MaxDistance);

	// Changes whenever an obstacle appears or disappears (a building falls, a tree is cut or grows back): what drawn
	// obstacles may cache against. 0 without a nav map.
	THALASSABRIDGEUE_API uint64 GetObstacleRevision(const thalassa::sim::SimWorld* Sim);

	// A protected building (takes no damage, cannot be attacked).
	THALASSABRIDGEUE_API bool IsInvulnerable(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity);

	// Whether a team's ancient has fallen; then the winner (-1: none) and the loser.
	THALASSABRIDGEUE_API bool GetMatchResult(const thalassa::sim::SimWorld* Sim, int32& OutWinnerTeam, int32& OutLoserTeam);

	// Lane creep waves (thalassa/sim/systems/lane_waves.hpp): how many lanes the match has and how many waves the busiest
	// one has sent so far (0 / 0 without a match or lanes).
	THALASSABRIDGEUE_API void GetLaneWaves(const thalassa::sim::SimWorld* Sim, int32& OutLanes, int32& OutWavesSent);

	// Entities within Radius (Unreal units) of Center, in the spatial index's deterministic order.
	THALASSABRIDGEUE_API TArray<FThalassaEntityHandle> GetEntitiesInRadius(const thalassa::sim::SimWorld* Sim,
	                                                                       const FVector& Center, float Radius);

	// --- Fog of war (docs/fog_of_war.md) ------------------------------------------------------------------------
	// A view shows the world through one team's eyes (IThalassaSimSource::GetVisionTeam): what that team does not see
	// is not drawn (unit actors, health bars, minimap blips, simulation events). kVisionAll shows everything (an
	// observer with full vision). The simulation's own rules (no attacking what you do not see) do not depend on it.
	inline constexpr int32 kVisionAll = -1;

	// The match has fog of war (a nav map and VisionRules::enabled). False: every entity is visible to every team.
	THALASSABRIDGEUE_API bool IsFogActive(const thalassa::sim::SimWorld* Sim);

	// Simulated match time: ticks run x tick length (the HUD clock). 0 without a simulation.
	THALASSABRIDGEUE_API double GetMatchTimeSeconds(const thalassa::sim::SimWorld* Sim);

	// Night in the match's day / night cycle (vision ranges shrink).
	THALASSABRIDGEUE_API bool IsNight(const thalassa::sim::SimWorld* Sim);

	// Is Entity drawn for a view with VisionTeam's fog? Always with kVisionAll or without fog; otherwise its own
	// team's entities, entities in a cell the team sees (the simulation's Vision, as of the end of the last tick),
	// projectiles of the team, and terrain obstacles (an Obstacle without a Team). Dead / unknown entities: false.
	THALASSABRIDGEUE_API bool IsVisibleToTeam(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity,
	                                          int32 VisionTeam);

	// Is the ground point Location (Unreal units; Z ignored) visible to VisionTeam? Always with kVisionAll or without
	// fog. No simulation: false.
	THALASSABRIDGEUE_API bool IsPointVisibleToTeam(const thalassa::sim::SimWorld* Sim, const FVector& Location,
	                                               int32 VisionTeam);

	// The view after Current when cycling through kVisionAll and every team with vision (ascending), then back to
	// kVisionAll. Without fog there is only kVisionAll.
	THALASSABRIDGEUE_API int32 GetNextVisionTeam(const thalassa::sim::SimWorld* Sim, int32 Current);

	// One status line about the fog view ("fog of war: team 1's view (day)", "... everything", "no fog of war").
	THALASSABRIDGEUE_API FString DescribeVisionView(const thalassa::sim::SimWorld* Sim, int32 VisionTeam);

	// Whether a view with VisionTeam's fog shows Event: always with kVisionAll or without fog; otherwise when an
	// entity it names (source, target, projectile) is drawn by the view (IsDrawn: the presenter's actors as of the
	// last frame, so a unit that died since still counts) or visible to the team now, or when the place it happened
	// is visible to the team now (an attack from the fog that lands in vision). Gold of a player of the team is always
	// shown. Events without a place (ability learned, level up, failed cast) need a seen entity.
	THALASSABRIDGEUE_API bool IsEventVisible(const thalassa::sim::SimWorld* Sim, const FThalassaSimEvent& Event,
	                                         int32 VisionTeam,
	                                         TFunctionRef<bool(const FThalassaEntityHandle&)> IsDrawn);

	// Every living entity with Position + Owner + Team except projectiles (units, owned buildings) that VisionTeam
	// sees (IsVisibleToTeam), in ECS order, into OutMarkers (reset first; its allocation is reused, so a caller
	// keeping the array allocates only when the unit count grows). No simulation: empty.
	THALASSABRIDGEUE_API void GetUnitMarkers(const thalassa::sim::SimWorld* Sim, int32 VisionTeam,
	                                         TArray<FThalassaUnitMarker>& OutMarkers);

	// Every living entity with Position + Health except projectiles that VisionTeam sees (IsVisibleToTeam), in ECS
	// order, into OutBars (reset first; its allocation is reused). No simulation: empty.
	THALASSABRIDGEUE_API void GetHealthBars(const thalassa::sim::SimWorld* Sim, int32 VisionTeam,
	                                        TArray<FThalassaHealthBarData>& OutBars);

	// The relation of an entity owned by OwnerPlayer / Team (Team < 0: no team) to the viewer.
	THALASSABRIDGEUE_API EThalassaViewerRelation GetViewerRelation(int32 OwnerPlayer, int32 Team, int32 ViewerPlayerId,
	                                                               int32 ViewerTeam);

	THALASSABRIDGEUE_API FThalassaEntityInfo GetEntityInfo(const thalassa::sim::SimWorld* Sim,
	                                                       const FThalassaEntityHandle& Entity);

	// HUD view of one player (gold, level, XP, hero, abilities); default values with PlayerId set if unknown.
	THALASSABRIDGEUE_API FThalassaPlayerStatus GetPlayerStatus(const thalassa::sim::SimWorld* Sim, int32 PlayerId);

	// Every player with a wallet, ordered by player id.
	THALASSABRIDGEUE_API TArray<FThalassaPlayerStatus> GetScoreboard(const thalassa::sim::SimWorld* Sim);

	// The match's GameData unit table, ordered by id.
	THALASSABRIDGEUE_API TArray<FThalassaUnitDefInfo> GetUnitDefs(const thalassa::sim::SimWorld* Sim);

	// The heroes players may pick in a lobby (GameData's hero pool, kUnitFlagHeroPool), ordered by id. Data null: the
	// built-in GameData (what a local match plays with).
	THALASSABRIDGEUE_API TArray<FThalassaUnitDefInfo> GetHeroPool(const thalassa::sim::GameData* Data = nullptr);

	// The match's GameData item table, ordered by id.
	THALASSABRIDGEUE_API TArray<FThalassaItemDefInfo> GetItemDefs(const thalassa::sim::SimWorld* Sim);
	// One row of it (ItemId 0: no match or no such item).
	THALASSABRIDGEUE_API FThalassaItemDefInfo GetItemDefInfo(const thalassa::sim::SimWorld* Sim, int32 ItemId);

	// Would Hero buy ItemId now? The simulation's own rule (thalassa::sim::can_buy_item: shops in range, gold, room;
	// a dead hero buys into the stash). bOutToStash: the item would wait in the stash (bought away from a shop that
	// sells it, or with the hero's nine slots full).
	THALASSABRIDGEUE_API EThalassaItemResult CanBuyItem(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Hero,
	                                                     int32 ItemId, bool& bOutToStash);

	// (id, name) of every modifier in the match's GameData, ordered by id.
	THALASSABRIDGEUE_API TArray<FThalassaModifierInfo> GetModifierDefs(const thalassa::sim::SimWorld* Sim);

	// Names from GameData ("" for an unknown id).
	THALASSABRIDGEUE_API FString GetAbilityName(const thalassa::sim::SimWorld* Sim, int32 AbilityId);
	// An ability's row with its numbers per level (bValid false: no match or no such ability).
	THALASSABRIDGEUE_API FThalassaAbilityDefInfo GetAbilityDefInfo(const thalassa::sim::SimWorld* Sim, int32 AbilityId);
	THALASSABRIDGEUE_API FString GetModifierName(const thalassa::sim::SimWorld* Sim, int32 ModifierId);
	THALASSABRIDGEUE_API FString GetItemName(const thalassa::sim::SimWorld* Sim, int32 ItemId);
	THALASSABRIDGEUE_API FString GetRuneName(const thalassa::sim::SimWorld* Sim, int32 RuneId);
	// What a rune gives now, from its GameData row, one line per effect ("+80% move speed for 22 s"); empty: unknown id.
	THALASSABRIDGEUE_API FString DescribeRune(const thalassa::sim::SimWorld* Sim, int32 RuneId);

	// Whether Entity has an active modifier of ModifierId (a buff's aura, a stun's stars).
	THALASSABRIDGEUE_API bool HasModifier(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity,
	                                      int32 ModifierId);

	// One readable line for a simulation event ("footman cast fire bolt", "melee creep died ..."), for event logs.
	THALASSABRIDGEUE_API FString DescribeEvent(const thalassa::sim::SimWorld* Sim, const FThalassaSimEvent& Event);
}
