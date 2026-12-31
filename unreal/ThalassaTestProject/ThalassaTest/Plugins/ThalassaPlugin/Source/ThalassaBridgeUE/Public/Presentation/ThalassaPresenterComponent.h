#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"

#include "Core/ThalassaEntityHandle.h"
#include "Core/ThalassaSimEvents.h"
#include "Presentation/ThalassaDrawnLocations.h"
#include "Presentation/ThalassaTreeSync.h"

#include "ThalassaPresenterComponent.generated.h"

class AThalassaFogOfWar;
class AThalassaHealthBars;
class AThalassaTerrain;
class AThalassaUnitActor;
class IThalassaSimSource;
struct FThalassaEntityInfo;
namespace thalassa::sim { class SimWorld; }

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FThalassaSimEventSignature, const FThalassaSimEvent&, Event);

// The look of one UnitDef: the actor class drawing its units (a hero Blueprint with mesh and animations).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaUnitActorClass
{
	GENERATED_BODY()

	// GameData UnitDef::id.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Presentation")
	int32 UnitDefId = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Presentation")
	TSoftClassPtr<AThalassaUnitActor> ActorClass;
};

// UThalassaPresenterComponent: draws whatever Thalassa simulation is active in the world (local match, network
// client, replay; see IThalassaSimSource). Every frame it
//   1. drains the source's simulation events, routes them to the unit actors' Blueprint hooks
//      (AThalassaUnitActor::DispatchSimEvent) and re-broadcasts them on OnSimEvent (HUDs, logs, sounds);
//   2. keeps exactly one AThalassaUnitActor per entity of the drawn world: spawns actors for new entities
//      (class chosen per UnitDef id), moves them, and hides / retires actors whose entity is gone;
//   3. draws every health bar as world geometry (one AThalassaHealthBars actor: one instanced mesh for all bars);
//   4. draws the fog of war in the world (one AThalassaFogOfWar actor: a texture and a post-process material; the
//      minimap draws the same texture).
// Fog of war (docs/fog_of_war.md): the source's GetVisionTeam decides what is drawn. An entity that team does not see
// gets no actor until first seen, and a seen one that goes into the fog is hidden where it was last seen
// (AThalassaUnitActor::SetFogged); its health bar is not drawn; only events the team could see are dispatched and
// broadcast (ThalassaSimQueries::IsEventVisible).
// Motion (docs/unit_motion.md): the simulation steps at 60 Hz, frames come at any rate. Each actor is drawn between
// its entity's location at the previous tick and at the presented one, IThalassaSimSource::GetTickAlpha of the way
// (fixed-step interpolation: smooth at any frame rate, one tick behind), and turns towards where it walks at its
// TurnRateDegreesPerSecond. A jump the drawing cannot follow (new match, replay seek, first sight, out of the fog)
// is drawn at once. Health bars follow the drawn locations (IThalassaDrawnLocations).
// It never writes to the simulation. Add it to any game mode (AThalassaGameModeBase has one) instead of writing
// another per-mode sync loop.
UCLASS(Config = Game, ClassGroup = (Thalassa), meta = (BlueprintSpawnableComponent))
class THALASSABRIDGEUE_API UThalassaPresenterComponent : public UActorComponent, public IThalassaDrawnLocations
{
	GENERATED_BODY()

public:
	UThalassaPresenterComponent();

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// Actor spawned for an entity without a more specific class below. The project's default comes from config
	// ([/Script/ThalassaBridgeUE.ThalassaPresenterComponent] UnitActorClass in DefaultGame.ini; the test project uses
	// /ThalassaPlugin/Blueprints/BP_ThalassaUnitActor). Unset or not loadable: plain AThalassaUnitActor, which has
	// no mesh (warned once).
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Presentation")
	TSoftClassPtr<AThalassaUnitActor> UnitActorClass;

	// The health bars of every unit (one instanced mesh; docs/health_bars.md). The project's default comes from config
	// ([/Script/ThalassaBridgeUE.ThalassaPresenterComponent] HealthBarsClass in DefaultGame.ini; the test project uses
	// /ThalassaPlugin/Blueprints/BP_ThalassaHealthBars). Unset: no health bars.
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Presentation")
	TSoftClassPtr<AThalassaHealthBars> HealthBarsClass;

	// The health bars actor (null before the first update or without HealthBarsClass).
	UFUNCTION(BlueprintPure, Category = "Thalassa|Presentation")
	AThalassaHealthBars* GetHealthBars() const { return HealthBars; }

	// The fog of war drawn in the world and on the minimap (docs/fog_of_war.md). The project's default comes from config
	// ([/Script/ThalassaBridgeUE.ThalassaPresenterComponent] FogOfWarClass in DefaultGame.ini; the test project uses
	// /ThalassaPlugin/Blueprints/BP_ThalassaFogOfWar). Unset: units in the fog are still hidden, but the fog itself is
	// not drawn.
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Presentation")
	TSoftClassPtr<AThalassaFogOfWar> FogOfWarClass;

	// The fog of war actor (null before the first update or without FogOfWarClass).
	UFUNCTION(BlueprintPure, Category = "Thalassa|Presentation")
	AThalassaFogOfWar* GetFogOfWar() const { return FogOfWar; }

	// The look of each UnitDef that has its own (heroes ...); other entities use UnitActorClass. Configuration, one line
	// per UnitDef ([/Script/ThalassaBridgeUE.ThalassaPresenterComponent] +UnitActorClasses=(UnitDefId=101,
	// ActorClass="/Game/..._C") in DefaultGame.ini; docs/unit_animation.md), so every game mode draws a hero the same
	// way. Soft references: a class is loaded when the first unit of its UnitDef appears, then kept. A class that
	// does not load falls back to UnitActorClass (warned once). The first entry of a UnitDef wins.
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Presentation")
	TArray<FThalassaUnitActorClass> UnitActorClasses;

	// The look of every item lying on the ground (docs/shop.md). The project's default comes from config
	// ([/Script/ThalassaBridgeUE.ThalassaPresenterComponent] GroundItemActorClass in DefaultGame.ini; the test project
	// uses /Game/Thalassa/Items/BP_ThalassaGroundItem, a chest made by Scripts/create_thalassa_items.py). Unset or not
	// loadable: UnitActorClass (warned once).
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Presentation")
	TSoftClassPtr<AThalassaUnitActor> GroundItemActorClass;

	// The look of runes (docs/runes.md): [/Script/ThalassaBridgeUE.ThalassaPresenterComponent] RuneActorClass in
	// DefaultGame.ini (the test project uses /Game/Thalassa/Items/BP_ThalassaRune, an AThalassaRuneActor made by
	// Scripts/create_thalassa_runes.py). Unset or not loadable: UnitActorClass.
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Presentation")
	TSoftClassPtr<AThalassaUnitActor> RuneActorClass;

	// The look of resource fields (the Rts rule set's crystal fields, docs/rts.md): [/Script/ThalassaBridgeUE.
	// ThalassaPresenterComponent] ResourceFieldActorClass in DefaultGame.ini (the test project uses
	// /Game/Thalassa/Rts/BP_ThalassaCrystalField, made by Scripts/create_thalassa_rts.py). Unset or not loadable:
	// UnitActorClass.
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Presentation")
	TSoftClassPtr<AThalassaUnitActor> ResourceFieldActorClass;

	// The class drawing runes (RuneActorClass, else UnitActorClass; never null).
	TSubclassOf<AThalassaUnitActor> ResolveRuneClass();

	// The class drawing resource fields (ResourceFieldActorClass, else UnitActorClass; never null).
	TSubclassOf<AThalassaUnitActor> ResolveResourceFieldClass();

	// The class drawing items on the ground (GroundItemActorClass, else UnitActorClass; never null).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Presentation")
	TSubclassOf<AThalassaUnitActor> ResolveGroundItemClass();

	// The class drawing units of UnitDefId (UnitActorClasses, else UnitActorClass; never null). Loads it if needed.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Presentation")
	TSubclassOf<AThalassaUnitActor> ResolveActorClass(int32 UnitDefId);

	// How fast a drawn unit's height follows the drawn ground (FMath::FInterpTo speed; stairs, slopes). 0: at once.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Presentation")
	float GroundFollowSpeed = 22.0f;

	// Seconds an actor is kept (hidden) after its entity left the drawn world, so a late authoritative event
	// (network: UnitDied arrives from the confirmed world after prediction removed the unit) still reaches it.
	// 0 = retire on the same frame (local match, replay).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Presentation")
	float GoneGraceSeconds = 0.0f;

	// Every simulation event, after it was routed to the actors.
	UPROPERTY(BlueprintAssignable, Category = "Thalassa|Presentation")
	FThalassaSimEventSignature OnSimEvent;

	// The presenter of World: the one on its game mode (AThalassaGameModeBase has one). Null if there is none.
	static UThalassaPresenterComponent* FindInWorld(const UWorld* World);

	// The actor drawing Entity (null if none). It may be hidden in the fog (AThalassaUnitActor::IsFogged).
	UFUNCTION(BlueprintPure, Category = "Thalassa|Presentation")
	AThalassaUnitActor* FindActor(FThalassaEntityHandle Entity) const;

	// Every actor currently drawing a living entity the view sees (not fogged).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Presentation")
	TArray<AThalassaUnitActor*> GetVisibleActors() const;
	// The same without building an array (per-frame users: AThalassaWaterTrails).
	void ForEachVisibleActor(TFunctionRef<void(AThalassaUnitActor&)> Visit) const;

	// Destroys every actor (e.g. before restarting a scenario); they are re-created from the next frame on.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Presentation")
	void ClearActors();

	// Runs one presentation update against Source now (TickComponent does this with the active source).
	void Present(IThalassaSimSource& Source);

	// IThalassaDrawnLocations: where the actors are drawn this frame (FindDrawnActor's location).
	virtual bool FindDrawnLocation(const FThalassaEntityHandle& Entity, FVector& OutLocation) const override;
	virtual uint64 GetDrawnLocationsVersion() const override { return DrawnVersion; }

	// More ticks than this between two frames is a jump (replay seek, long hitch): drawn at once, not interpolated.
	static constexpr uint64 kMaxInterpolatedTicks = 30;

private:
	struct FVisual
	{
		TWeakObjectPtr<AThalassaUnitActor> Actor;
		bool bGone = false;
		double GoneAtSeconds = 0.0;
		// The entity's simulated location at SampledTick - 1 and at SampledTick (bSampled: since it was last seen).
		FVector Previous = FVector::ZeroVector;
		FVector Current = FVector::ZeroVector;
		uint64 SampledTick = 0;
		bool bSampled = false;
		// A projectile on a level with high ground: where it was first drawn (flat ground) and the terrain's height
		// there; its height then goes over to the target's ground height by the share of the way it has flown.
		bool bLaunchKnown = false;
		FVector LaunchGround = FVector::ZeroVector;
		double LaunchHeight = 0.0;
		// Anything else on a level with high ground: the drawn height, easing towards the drawn ground (a step up a
		// stair is climbed in a few frames instead of jumped).
		bool bGroundKnown = false;
		double GroundHeight = 0.0;
	};

	// The drawn moment of one frame: GetTickAlpha of the way from the tick before Tick to Tick.
	struct FMotionFrame
	{
		uint64 Tick = 0;
		double Alpha = 1.0;
		double TickSeconds = 0.0;
		double DeltaSeconds = 0.0;  // simulated time drawn since the last frame (turning); 0 after a jump
		bool bContinuous = false;   // same world as the last frame, at most kMaxInterpolatedTicks later
		const AThalassaTerrain* Terrain = nullptr;  // the level's ground: actors are lifted onto it (null: flat)
	};

	static uint64 KeyOf(const FThalassaEntityHandle& H)
	{
		return (static_cast<uint64>(static_cast<uint32>(H.Generation)) << 32) | static_cast<uint64>(static_cast<uint32>(H.Index));
	}

	void DispatchEvents(IThalassaSimSource& Source);
	// FindActor, unless the actor is hidden in the fog.
	AThalassaUnitActor* FindDrawnActor(const FThalassaEntityHandle& Entity) const;
	// Spawn the health bars / fog of war actor on first use and refresh it (Source null: no simulation, nothing drawn).
	void UpdateHealthBars(const IThalassaSimSource* Source);
	void UpdateFogOfWar(const IThalassaSimSource* Source);
	// Spawns the transient actor of a configured soft class once; null (warned once, bUnavailable set) if it is unset
	// or not loadable.
	AActor* SpawnConfiguredActor(const TSoftClassPtr<AActor>& Class, const TCHAR* What, bool& bUnavailable);
	void SyncActors(IThalassaSimSource& Source);
	FMotionFrame BeginMotionFrame(const IThalassaSimSource& Source);
	// Records the entity's simulated location of this frame in Visual and draws Actor between its last two ticks.
	void PresentMotion(FVisual& Visual, AThalassaUnitActor& Actor, const thalassa::sim::SimWorld* Sim,
	                   const FThalassaEntityHandle& Entity, const FMotionFrame& Frame);
	AThalassaUnitActor* SpawnActorFor(IThalassaSimSource& Source, const FThalassaEntityHandle& Entity);
	// The class drawing a projectile: the ProjectileClass of its shooter's look, else UnitActorClass.
	TSubclassOf<AThalassaUnitActor> ResolveProjectileClass(const thalassa::sim::SimWorld* Sim, const FThalassaEntityInfo& Info);
	TSubclassOf<AThalassaUnitActor> ResolveDefaultActorClass();
	void RetireVisual(uint64 Key);

	TMap<uint64, FVisual> Visuals;
	bool bWarnedNoActorClass = false;

	// ResolveActorClass's answers per UnitDef id, kept loaded (a Blueprint class is not reloaded after its units die).
	UPROPERTY(Transient)
	TMap<int32, TSubclassOf<AThalassaUnitActor>> ResolvedActorClasses;
	UPROPERTY(Transient)
	TSubclassOf<AThalassaUnitActor> ResolvedGroundItemClass;
	UPROPERTY(Transient)
	TSubclassOf<AThalassaUnitActor> ResolvedRuneClass;
	UPROPERTY(Transient)
	TSubclassOf<AThalassaUnitActor> ResolvedResourceFieldClass;

	// The last frame's drawn moment (BeginMotionFrame), and a counter bumped whenever an actor moved.
	const void* LastMotionSim = nullptr;  // identity only, never dereferenced
	uint64 LastMotionTick = 0;
	double LastDrawnSeconds = 0.0;
	uint64 DrawnVersion = 0;

	UPROPERTY(Transient)
	TObjectPtr<AThalassaHealthBars> HealthBars;
	bool bHealthBarsUnavailable = false;  // HealthBarsClass unset or not loadable (warned once)

	UPROPERTY(Transient)
	TObjectPtr<AThalassaFogOfWar> FogOfWar;
	bool bFogOfWarUnavailable = false;  // FogOfWarClass unset or not loadable (warned once)

	// The level's tree instances drawn as the simulation's trees (docs/dota_map.md): cut trees hidden.
	FThalassaTreeSync TreeSync;

public:
	[[nodiscard]] const FThalassaTreeSync& GetTreeSync() const { return TreeSync; }
};
