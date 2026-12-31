#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "thalassa/sim/map_def.hpp"

#include "ThalassaMapContent.generated.h"

class UArrowComponent;
class UWorld;

// Match content authored in a level (docs/dota_map.md), the gameplay counterpart of the nav bake
// (ThalassaNavMapBake.h): the level is the source of truth for where buildings, shops, hero starts, lanes and trees
// are, and UThalassaWorldSubsystem::SpawnMapContent turns it into ordinary simulation commands at the start of a
// match (so a recording replays it exactly). Only positions and ids come from the level; every stat comes from the
// match's GameData.
//
// Trees: every instance of every instanced static mesh component on actors tagged TreeTag (default ThalassaTree) is
// one simulation tree (Command::SpawnTree). The same instances draw it: the presenter hides an instance while its tree
// is cut (UThalassaPresenterComponent, tree sync). Keep their collision off (clicks go to the ground) and give them
// the look you like; the simulation reads only their locations.

UENUM(BlueprintType)
enum class EThalassaMapMarkerKind : uint8
{
	Unit,       // a unit from UnitDefId for Team, owned by no player: towers, the ancient (buildings), neutral units
	HeroStart,  // where Team's heroes appear (Dota's fountain)
	Shop,       // a shop: ShopKinds for Team (-1 = every team) within ShopRadiusCm
	Camp,       // a neutral camp: CampDefId's creeps spawn here on the schedule while CampRadiusCm is empty
	Resource,   // a resource field (the Rts rule set, docs/rts.md): ResourceAmount of ResourceKind in a footprint of
	            // ResourceHalfExtentCm (axis-aligned; the marker's rotation is ignored)
	RuneSpot,   // a place where runes of RuneSpotKind appear on the GameData schedule (docs/runes.md)
};

// One piece of map content placed in a level (see the file comment).
UCLASS()
class THALASSABRIDGEUE_API AThalassaMapMarker : public AActor
{
	GENERATED_BODY()

public:
	AThalassaMapMarker();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map")
	EThalassaMapMarkerKind Kind = EThalassaMapMarkerKind::Unit;

	// Unit: the GameData UnitDef (e.g. 120-123 towers, 124 the ancient).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map", meta = (EditCondition = "Kind == EThalassaMapMarkerKind::Unit"))
	int32 UnitDefId = 0;

	// The team the unit / hero start / shop belongs to (shops: -1 = every team).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map")
	int32 Team = 0;

	// Unit (a building): invulnerable while these markers' units stand (Dota's tower tiers: a tier-2 tower lists its
	// tier-1 tower, the ancient both tier-4 towers).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map", meta = (EditCondition = "Kind == EThalassaMapMarkerKind::Unit"))
	TArray<TObjectPtr<AThalassaMapMarker>> ProtectedBy;

	// ProtectedBy rule: off = while ANY of them stands, on = while ALL of them stand (Dota's tier-4 towers: vulnerable
	// once any tier-3 tower falls).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map", meta = (EditCondition = "Kind == EThalassaMapMarkerKind::Unit"))
	bool bProtectedWhileAllStand = false;

	// Shop: bits 1 = the team's base shop, 2 = an NPC shopkeeper (thalassa kShopBase / kShopNpc).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map", meta = (EditCondition = "Kind == EThalassaMapMarkerKind::Shop"))
	int32 ShopKinds = 1;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map", meta = (EditCondition = "Kind == EThalassaMapMarkerKind::Shop"))
	float ShopRadiusCm = 700.0f;

	// Camp: the GameData CampDef (e.g. 401 wasps, 402 small dinosaurs; docs/neutral_creeps.md) and its spawn area: a new
	// set of creeps comes (Dota: at 1:00, then every minute) only while no unit stands within this radius.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map", meta = (EditCondition = "Kind == EThalassaMapMarkerKind::Camp"))
	int32 CampDefId = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map", meta = (EditCondition = "Kind == EThalassaMapMarkerKind::Camp"))
	float CampRadiusCm = 300.0f;

	// Resource: the kind (0 = crystals, 1 = gas), how much the field holds and its footprint's half extents (Unreal
	// units; Y 0 = a circle of radius X). StarCraft 2's mineral field: 2 x 1 m, 1500 (the main base's fields).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map", meta = (EditCondition = "Kind == EThalassaMapMarkerKind::Resource"))
	int32 ResourceKind = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map", meta = (EditCondition = "Kind == EThalassaMapMarkerKind::Resource"))
	int32 ResourceAmount = 1500;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map", meta = (EditCondition = "Kind == EThalassaMapMarkerKind::Resource"))
	FVector2D ResourceHalfExtentCm = FVector2D(100.0, 50.0);

	// RuneSpot: 1 = river (water and power runes), 2 = bounty (thalassa kRuneSpotRiver / kRuneSpotBounty).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map", meta = (EditCondition = "Kind == EThalassaMapMarkerKind::RuneSpot"))
	int32 RuneSpotKind = 1;

private:
	UPROPERTY(VisibleAnywhere, Category = "Thalassa|Map")
	TObjectPtr<USceneComponent> Root;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TObjectPtr<UArrowComponent> Arrow;  // editor-only marker, no asset
#endif
};

// A lane: the waypoints a team's lane creeps walk, from their base to the enemy's (Points are relative to the actor;
// they are edited in the viewport like any vector array with MakeEditWidget). The simulation sends its waves
// (WaveDefId, on the GameData schedule; thalassa/sim/systems/lane_waves.hpp): UThalassaWorldSubsystem::SpawnMapContent
// turns it into Command::AddLanePoint commands.
UCLASS()
class THALASSABRIDGEUE_API AThalassaLanePath : public AActor
{
	GENERATED_BODY()

public:
	AThalassaLanePath();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map")
	int32 Team = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map")
	FName Lane = TEXT("mid");

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map", meta = (MakeEditWidget = "true"))
	TArray<FVector> Points;

	// The GameData WaveDef its waves spawn (501: Dota's early wave, three melee creeps and a ranged one).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Map")
	int32 WaveDefId = 501;

	// Points in world space, on the ground (Z = 0).
	UFUNCTION(BlueprintPure, Category = "Thalassa|Map")
	TArray<FVector> GetWorldPoints() const;

private:
	UPROPERTY(VisibleAnywhere, Category = "Thalassa|Map")
	TObjectPtr<USceneComponent> Root;
};

// What a level holds, in a deterministic order (markers and lanes by actor name, trees by position), so a match
// spawned from it is the same on every run.
struct THALASSABRIDGEUE_API FThalassaMapContent
{
	TArray<const AThalassaMapMarker*> Markers;  // owned by the level (valid while it is loaded)
	TArray<const AThalassaLanePath*> Lanes;
	TArray<FVector> Trees;  // ground points (Z = 0), Unreal units

	[[nodiscard]] bool IsEmpty() const { return Markers.IsEmpty() && Lanes.IsEmpty() && Trees.IsEmpty(); }

	// The first hero start of Team (bOutFound false: none; then the origin).
	FVector GetHeroStart(int32 Team, bool& bOutFound) const;

	// Team's lane called Lane (null: none).
	const AThalassaLanePath* FindLane(int32 Team, FName Lane) const;
};

// Reads World's map markers, lane paths and the instances of TreeTag actors (see the file comment).
THALASSABRIDGEUE_API FThalassaMapContent CollectThalassaMapContent(const UWorld& World, FName TreeTag = TEXT("ThalassaTree"));

// The content as a library map (thalassa/sim/map_def.hpp; docs/map_file.md), in meters on the ground: trees of
// TreeRadiusCm, units with their protections (indices of unit markers; a protector that is not a unit marker is left out
// with a warning), shops, camps, lanes (in Content order: the simulation numbers them per team), hero starts (an Rts
// match's start locations) and resource fields. What
// UThalassaWorldSubsystem::SpawnMapContent spawns and thalassa.map.export writes, so a local match and a server loading
// the exported file start from the same map (same sim::map_hash). OutUnitMarkers (optional): the marker of each unit.
THALASSABRIDGEUE_API thalassa::sim::MapDef ToThalassaMapDef(const FThalassaMapContent& Content, float TreeRadiusCm,
                                                           TArray<const AThalassaMapMarker*>* OutUnitMarkers = nullptr);
