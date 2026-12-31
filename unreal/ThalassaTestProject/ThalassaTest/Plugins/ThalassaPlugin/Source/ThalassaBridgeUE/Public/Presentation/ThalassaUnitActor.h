#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "Core/ThalassaEntityHandle.h"
#include "Core/ThalassaSimEvents.h"
#include "Core/ThalassaSimQueries.h"
#include "Presentation/ThalassaAbilityEffects.h"

#include "ThalassaUnitActor.generated.h"

class UMaterialInterface;
class UMeshComponent;
class UNiagaraComponent;
class UStaticMeshComponent;
class UTexture2D;
class UThalassaMinimapIconComponent;

// One material per relation between an entity and the viewer (IThalassaSimSource::GetViewerPlayerId / GetViewerTeam).
// Players see Own / Ally / Enemy; observers (replays, viewer -1) see Teams[team index]; entities without a team, and
// teams without an entry, get Neutral. Used for the body and the selection ring of AThalassaUnitActor.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaRelationMaterials
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Looks")
	TObjectPtr<UMaterialInterface> Own;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Looks")
	TObjectPtr<UMaterialInterface> Ally;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Looks")
	TObjectPtr<UMaterialInterface> Enemy;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Looks")
	TArray<TObjectPtr<UMaterialInterface>> Teams;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Looks")
	TObjectPtr<UMaterialInterface> Neutral;

	UMaterialInterface* Choose(const FThalassaEntityInfo& Info, int32 ViewerPlayerId, int32 ViewerTeam) const;
};

// AThalassaUnitActor: the visual representation of one Thalassa entity (unit, projectile, building).
// Spawned, moved and retired by UThalassaPresenterComponent; selected by the player controllers. Carries the
// EntityHandle it represents and nothing simulation-relevant of its own: position, health etc. come from the
// simulation every frame ("Unreal only renders"). The C++ class references no assets: meshes, materials and
// animations are set in Blueprint subclasses. The default look is /ThalassaPlugin/Blueprints/BP_ThalassaUnitActor
// (cube body with MI_Thalassa_* materials, Dota-style selection ring on a plane with MI_ThalassaSelection_*; generated
// by Scripts/create_thalassa_assets.py and made the presenter's default in Config/DefaultGame.ini). A UnitDef gets its
// own look through the presenter's UnitActorClasses (config); animated models subclass AThalassaSkeletalUnitActor.
UCLASS()
class THALASSABRIDGEUE_API AThalassaUnitActor : public AActor
{
	GENERATED_BODY()

public:
	AThalassaUnitActor();

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa")
	FThalassaEntityHandle EntityHandle;

	// Called once by the presenter right after spawning: binds the actor to its entity, shapes it from what the
	// presenter knows (projectiles small, heroes taller), puts ChooseBodyMaterial(...) on the body and
	// ChooseSelectionMaterial(...) on the selection ring, and fires OnPresented. ViewerPlayerId / ViewerTeam:
	// IThalassaSimSource::GetViewerPlayerId / GetViewerTeam. A null choice keeps the component's own material.
	void InitializeFromInfo(const FThalassaEntityInfo& Info, int32 ViewerPlayerId, int32 ViewerTeam);

	// Looks, set in the Blueprint subclass.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Looks")
	FThalassaRelationMaterials BodyMaterials;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Looks")
	TObjectPtr<UMaterialInterface> ProjectileMaterial;  // body of projectiles (they have no relation)

	// The look of the projectiles this unit fires (its ranged attack; e.g. a Wizard's magic bolt, an
	// AThalassaProjectileActor Blueprint). Read from the class defaults of the shooter's look when its projectile
	// appears; null: the presenter's default look (UnitActorClass, a small cube with ProjectileMaterial).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Looks")
	TSubclassOf<AThalassaUnitActor> ProjectileClass;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Looks")
	FThalassaRelationMaterials SelectionMaterials;  // your team green (own and allied), enemy red, neutral yellow

	// The unit's head cut out on a transparent background, like Dota's minimap hero icons: the minimap's hero icon
	// widget draws it over its relation-colored disc (docs/minimap.md). Heroes: rendered from the model by
	// Scripts/create_thalassa_portraits.py. Unset: the plain icon.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Looks")
	TObjectPtr<UTexture2D> Portrait;

	// The body / selection ring material for this actor's entity as seen by ViewerPlayerId / ViewerTeam.
	UFUNCTION(BlueprintPure, Category = "Thalassa|Looks")
	UMaterialInterface* ChooseBodyMaterial(const FThalassaEntityInfo& Info, int32 ViewerPlayerId, int32 ViewerTeam) const;
	UFUNCTION(BlueprintPure, Category = "Thalassa|Looks")
	UMaterialInterface* ChooseSelectionMaterial(const FThalassaEntityInfo& Info, int32 ViewerPlayerId, int32 ViewerTeam) const;

	// The UnitDef this actor draws (0 = none: explicit-stat unit, projectile, obstacle).
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa")
	int32 UnitDefId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa")
	bool bIsProjectile = false;
	// An item lying on the ground (docs/shop.md): a right click picks it up; hovering shows its tooltip. Its look is the
	// presenter's GroundItemActorClass.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa")
	bool bIsGroundItem = false;
	// A rune (docs/runes.md): a right click takes it, hovering shows its tooltip. Its look is RuneActorClass.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa")
	bool bIsRune = false;
	// Taken by a right click instead of attacked or followed.
	bool IsPickup() const { return bIsGroundItem || bIsRune; }

	// What the entity is (hero, creep, building ...), from its UnitDef; heroes lead a selected group.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa")
	EThalassaUnitKind UnitKind = EThalassaUnitKind::Unknown;

	// Called once after spawning, with the entity's info: pick a mesh, scale, name plate ... in a Blueprint.
	UFUNCTION(BlueprintImplementableEvent, Category = "Thalassa|Events")
	void OnPresented(const FThalassaEntityInfo& Info);

	// How fast the drawn unit turns to face where it walks (degrees per second of simulated time; 0 = at once). Looks
	// only: the simulation has no facing yet (docs/unit_motion.md). Projectiles always face their flight at once.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Looks", meta = (ClampMin = "0"))
	float TurnRateDegreesPerSecond = 900.0f;

	// Called by the presenter every frame the entity is seen: puts the actor at Location and turns it by at most
	// TurnRateDegreesPerSecond * DeltaSeconds towards where it walks (Velocity: the simulated velocity, cm/s) or, while
	// it stands, towards what it last attacked / cast at (docs/unit_motion.md); otherwise it keeps its facing. bSnap
	// turns at once (first sight, teleport). DeltaSeconds = simulated seconds drawn since the last frame.
	void PresentMotion(const FVector& Location, const FVector& Velocity, double DeltaSeconds, bool bSnap);

	// Hide the actor when its entity is gone (default). Turn off if a death animation / ragdoll should stay visible:
	// after a UnitDied the view saw, the actor then stays for CorpseSeconds (ShowsCorpse). An entity that leaves
	// without dying (replay seek, network correction) is always hidden.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa")
	bool bHideOnDeath = true;

	// Seconds a dead unit's actor stays in the world when bHideOnDeath is off (its death animation, the corpse).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa", meta = (ClampMin = "0", EditCondition = "!bHideOnDeath"))
	float CorpseSeconds = 5.0f;

	// The actor received its UnitDied and keeps a corpse (bHideOnDeath off): the presenter leaves it visible when the
	// entity is gone and retires it after CorpseSeconds.
	UFUNCTION(BlueprintPure, Category = "Thalassa")
	bool ShowsCorpse() const { return bDied && !bHideOnDeath; }

	// Called by the presenter when the entity is gone and the actor keeps no corpse. Returns how many more seconds
	// the actor stays (e.g. a projectile's trail fading out); 0: it is destroyed at once. The presenter no longer
	// moves it.
	float BeginRetire() { return NativeBeginRetire(); }

	// Called by the presenter for a ProjectileHit event the view shows, on the actor of the projectile itself
	// (Event.Projectile; Event.Location is where it hit). Plays the projectile look's impact.
	void PresentProjectileHit(const FThalassaSimEvent& Event) { NativeOnProjectileHit(Event); }

	// Presentation hooks: override in a Blueprint subclass to play animations / VFX / sounds. Called by
	// DispatchSimEvent from the game modes' event loops; they never feed anything back into the simulation.
	UFUNCTION(BlueprintImplementableEvent, Category = "Thalassa|Events")
	void OnAttackStarted(AThalassaUnitActor* AttackTarget, float WindupSeconds, float SwingSeconds);
	UFUNCTION(BlueprintImplementableEvent, Category = "Thalassa|Events")
	void OnAttackCancelled();
	UFUNCTION(BlueprintImplementableEvent, Category = "Thalassa|Events")
	void OnMeleeHit(AThalassaUnitActor* HitTarget, float Damage);
	UFUNCTION(BlueprintImplementableEvent, Category = "Thalassa|Events")
	void OnProjectileLaunched(AThalassaUnitActor* ShotTarget, float Damage);
	UFUNCTION(BlueprintImplementableEvent, Category = "Thalassa|Events")
	void OnHitByProjectile(float Damage);
	UFUNCTION(BlueprintImplementableEvent, Category = "Thalassa|Events")
	void OnDied(AThalassaUnitActor* Killer, bool bDenied);
	UFUNCTION(BlueprintImplementableEvent, Category = "Thalassa|Events")
	void OnAbilityCast(int32 AbilityId, AThalassaUnitActor* AimedAt, FVector AimPoint);
	UFUNCTION(BlueprintImplementableEvent, Category = "Thalassa|Events")
	void OnLevelUp(int32 NewLevel);

	// Routes one simulation event to the actors involved (either may be null: not spawned yet / already retired).
	// Event kinds without an actor hook (gold, XP popups, building events ...) are ignored here: handle them in
	// the HUD from the same event stream.
	static void DispatchSimEvent(const FThalassaSimEvent& Event, AThalassaUnitActor* SourceActor,
	                             AThalassaUnitActor* TargetActor);

	void SetSelected(bool bInSelected);
	[[nodiscard]] bool IsSelected() const { return bSelected; }

	// The hover outline (AThalassaUnitOutline, docs/selection.md "Hover outline"): every mesh of the look (body, skeletal
	// mesh, building parts; not the selection ring) draws into the custom depth / stencil buffer with StencilValue
	// while outlined.
	void SetOutlined(bool bInOutlined, int32 StencilValue);
	[[nodiscard]] bool IsOutlined() const { return bOutlined; }
	// The world bounds of the meshes SetOutlined marks (invalid if the look has none): what the outline glows around.
	[[nodiscard]] FBox GetOutlineBounds() const;

	// Ground radius (Unreal units) a drag box must touch to select this unit: the selection ring's half width, so the
	// box picks what the player sees (Framework/ThalassaSelection.h). FallbackSelectionRadius without a ring mesh.
	[[nodiscard]] double GetSelectionRadius() const;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa", meta = (ClampMin = "0"))
	float FallbackSelectionRadius = 50.0f;

	// The selection ring component (its mesh, size and height come from the look's Blueprint).
	[[nodiscard]] const UStaticMeshComponent* GetSelectionRing() const { return SelectionRing; }

	// Fog of war (set by the presenter when the view's team stops / starts seeing the entity): a fogged actor is
	// hidden, ignores click traces, is not moved and gets no event hooks. Fires OnFogChanged when it changes.
	void SetFogged(bool bInFogged);
	UFUNCTION(BlueprintPure, Category = "Thalassa")
	bool IsFogged() const { return bFogged; }

	// The entity went into the fog of the viewed team (bFogged) or came out of it. Stop looping sounds / effects
	// here; the actor is already hidden (or shown again).
	UFUNCTION(BlueprintImplementableEvent, Category = "Thalassa|Events")
	void OnFogChanged(bool bInFogged);

	virtual void PostInitializeComponents() override;

	// Visual effects per ability id (GameData AbilityDef::id), played from the simulation's cast events
	// (docs/beast_abilities.md). Set in the look's Blueprint (heroes: Scripts/create_thalassa_heroes.py).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Effects")
	TMap<int32, FThalassaAbilityEffects> AbilityEffects;

	// The ability effects playing now that last while a modifier does (auras), and how many effects this actor was
	// asked to play so far (also counted when nothing can render, e.g. -nullrhi); for tests and debugging.
	[[nodiscard]] int32 GetActiveAuraCount() const { return Auras.Num(); }
	[[nodiscard]] int32 GetPlayedEffectCount() const { return PlayedEffects; }
	// The wind-up effects (EThalassaAbilityEffectMoment::CastStart) this actor still holds: they end with their cast
	// point (the cast, an interruption, a new cast or death), never outlive it.
	[[nodiscard]] int32 GetActiveWindUpEffectCount() const;

	// This actor's own minimap look (a UThalassaMinimapIconComponent added in the Blueprint), found once when the
	// components are initialized; null: the minimap uses its default icon for the unit kind.
	[[nodiscard]] const UThalassaMinimapIconComponent* GetMinimapIcon() const { return MinimapIcon; }
	[[nodiscard]] UStaticMeshComponent* GetBodyMesh() const { return BodyMesh; }

protected:
	// Native counterparts of the Blueprint hooks, for C++ subclasses (e.g. AThalassaSkeletalUnitActor drives its
	// animation from them); called before the Blueprint events. Default: nothing.
	// Once from InitializeFromInfo, before OnPresented.
	virtual void NativeOnPresented(const FThalassaEntityInfo& Info) {}
	// Every frame PresentMotion runs, after the actor moved: the simulated velocity (cm/s) and the simulated seconds
	// drawn since the last frame (0 after a jump or while paused).
	virtual void NativeOnMotion(const FVector& Velocity, double DeltaSeconds) {}
	// Every event DispatchSimEvent routes to this actor: bIsSource = this actor is the event's Source (attacker,
	// caster, killer), else its Target (victim, the unit that levelled up); Other = the other actor, may be null.
	virtual void NativeOnSimEvent(const FThalassaSimEvent& Event, bool bIsSource, AThalassaUnitActor* Other) {}
	// BeginRetire / PresentProjectileHit (see there). Default: destroyed at once / nothing.
	virtual float NativeBeginRetire() { return 0.0f; }
	virtual void NativeOnProjectileHit(const FThalassaSimEvent& Event) {}

	// What Body effects attach to: the look's visible mesh (a skeletal look: its skeletal mesh, for bones).
	virtual USceneComponent* GetEffectAttachComponent() const;

private:
	// What the unit turns to while it stands: the actor it attacks / casts at, else a cast's aim point.
	void FaceWhileStanding(const AThalassaUnitActor* Target, const FVector& Point);

	// Plays the AbilityEffects of AbilityId for Moment (Event: where; Target: the aimed unit's actor, may be null).
	void PlayAbilityEffects(int32 AbilityId, EThalassaAbilityEffectMoment Moment, const FThalassaSimEvent& Event,
	                        const AThalassaUnitActor* Target);
	// Ends the auras whose modifier the entity no longer has (a timer while any aura plays).
	void PruneAuras();
	// Removes the wind-up effects at once (the cast point ended: cast, interrupted, replaced, or the unit died).
	void StopWindUpEffects();

	// A looping effect kept while the entity has Modifier.
	struct FAura
	{
		TWeakObjectPtr<UNiagaraComponent> Component;
		int32 Modifier = 0;
	};
	TArray<FAura> Auras;
	FTimerHandle AuraTimer;
	TArray<TWeakObjectPtr<UNiagaraComponent>> WindUpEffects;
	int32 PlayedEffects = 0;

	// Mesh and material come from the Blueprint subclass (BP_ThalassaUnitActor: cube).
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Thalassa", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UStaticMeshComponent> BodyMesh;

	// The selection indicator on the ground, shown only while selected; mesh, size and material come from the
	// Blueprint subclass (BP_ThalassaUnitActor: engine plane with the M_ThalassaSelectionRing gradient ring).
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Thalassa", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UStaticMeshComponent> SelectionRing;

	UPROPERTY(Transient)
	TObjectPtr<UThalassaMinimapIconComponent> MinimapIcon;

	TWeakObjectPtr<const AThalassaUnitActor> FacingActor;
	FVector FacingPoint = FVector::ZeroVector;
	bool bHasFacingPoint = false;

	// Calls Visit for every mesh of the look the outline marks (all mesh components but the selection ring).
	void ForEachOutlineMesh(TFunctionRef<void(UMeshComponent&)> Visit) const;

	bool bSelected = false;
	bool bOutlined = false;
	bool bFogged = false;
	bool bDied = false;  // UnitDied was dispatched to this actor
};
