#pragma once

#include "CoreMinimal.h"
#include "Math/RandomStream.h"

#include "Presentation/ThalassaUnitActor.h"
#include "Presentation/ThalassaUnitAnimState.h"

#include "ThalassaSkeletalUnitActor.generated.h"

class USkeletalMeshComponent;
class UThalassaUnitAnimSet;

// AThalassaSkeletalUnitActor: a unit drawn by an animated skeletal mesh (heroes, creep models; docs/unit_animation.md).
// The C++ class creates the components and plays AnimSet through UThalassaUnitAnimInstance; the mesh, its transform
// and the AnimSet come from a Blueprint subclass (/ThalassaPlugin/Blueprints/BP_ThalassaSkeletalUnitActor is the
// parent with the selection ring; a hero is a child of it, e.g. /Game/Thalassa/Heroes/Beast06/BP_Hero_Beast06, and is
// mapped to its UnitDef in the presenter's UnitActorClasses). Animation follows the simulation only:
//   - Idle / Run from the simulated velocity, Run's rate from the speed (mesh scale taken into account);
//   - an attack from AttackStarted, played so its impact lands on the simulated attack point; AttackCancelled and
//     walking away blend it out;
//   - a cast: from CastStarted for an ability with a cast point, played so the clip's impact lands when the cast
//     happens (AbilityCast); AbilityFailed (interrupted) blends it out; an instant cast plays on AbilityCast;
//   - a leap (AnimSet::LeapByAbility): Start during the cast point, Loop in the air, End timed to touch down on the
//     simulated landing (AbilityImpact);
//   - a death from UnitDied: held as a corpse for CorpseSeconds (bHideOnDeath is off for this class).
// Time is simulated time (paused match: frozen pose); a corpse, which the presenter no longer moves, ticks itself.
// The inherited BodyMesh (static mesh) stays empty.
UCLASS()
class THALASSABRIDGEUE_API AThalassaSkeletalUnitActor : public AThalassaUnitActor
{
	GENERATED_BODY()

public:
	AThalassaSkeletalUnitActor();

	// The animations of this model (one asset per model, shared by its Blueprints).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Looks")
	TObjectPtr<UThalassaUnitAnimSet> AnimSet;

	[[nodiscard]] USkeletalMeshComponent* GetSkeletalBody() const { return SkeletalBody; }

	// What the animation shows now (read by UThalassaUnitAnimInstance on the game thread).
	[[nodiscard]] const FThalassaUnitAnimState& GetAnimState() const { return AnimState; }

	virtual void Tick(float DeltaSeconds) override;

protected:
	virtual void NativeOnPresented(const FThalassaEntityInfo& Info) override;
	virtual void NativeOnMotion(const FVector& Velocity, double DeltaSeconds) override;
	virtual void NativeOnSimEvent(const FThalassaSimEvent& Event, bool bIsSource, AThalassaUnitActor* Other) override;
	virtual USceneComponent* GetEffectAttachComponent() const override;

private:
	// Starts the state over from AnimSet (standing, no action).
	void ResetAnimation();
	void PlayAttack(float WindupSeconds);
	// A cast with a cast point starts (its animation's impact meets the cast CastPointSeconds from now).
	void PlayCastStart(int32 AbilityId, float CastPointSeconds);
	// A cast happened (AbilityCast): an instant cast's animation, or a leap's take-off.
	void PlayCast(int32 AbilityId, const FVector& Location);
	// While leaping: starts the landing clip so its touchdown meets the landing.
	void UpdateLeap(const FVector& Velocity);
	void PlayDeath();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Thalassa", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<USkeletalMeshComponent> SkeletalBody;

	FThalassaUnitAnimState AnimState;

	// Which attack / death clip plays: presentation only, seeded per entity so a replay looks the same each time.
	FRandomStream Variety;

	// The ability whose cast point is playing (CastStarted seen, AbilityCast not yet); INDEX_NONE if none.
	int32 PendingCastAbility = INDEX_NONE;
	// The leap in the air (its ability; INDEX_NONE if none), where it lands, and whether End has started.
	int32 LeapAbility = INDEX_NONE;
	FVector LeapLanding = FVector::ZeroVector;
	bool bLeapLanding = false;
};
