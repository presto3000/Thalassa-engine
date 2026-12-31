#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"

#include "ThalassaUnitAnimSet.generated.h"

class UAnimSequence;

// One animation and the moment in it where its effect lands (an attack's hit, a spell's release).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaAnimClip
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Animation")
	TObjectPtr<UAnimSequence> Sequence;

	// Seconds into Sequence (at play rate 1) where the hit lands. An attack is played at the rate that puts this
	// moment on the simulated attack point (Dota: faster attacks play faster); 0 = always at rate 1.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Animation", meta = (ClampMin = "0"))
	float ImpactSeconds = 0.0f;
};

// The three clips of a leap ability (AbilityDef::leap_speed, e.g. the Beast's Pounce): Start winds up during the cast
// point and leaves the ground at its ImpactSeconds (played so that moment is the take-off); Loop plays in the air;
// End is started ImpactSeconds before the landing, so its touchdown frame meets the simulated landing.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaLeapAnims
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Animation")
	FThalassaAnimClip Start;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Animation")
	TObjectPtr<UAnimSequence> Loop;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Animation")
	FThalassaAnimClip End;
};

// UThalassaUnitAnimSet: the animations of one skeletal unit look (a hero, a creep model) as data, played by
// AThalassaSkeletalUnitActor through UThalassaUnitAnimInstance (docs/unit_animation.md). One asset per model, shared by
// every Blueprint that uses the model; adding a hero adds an asset, not code or an Animation Blueprint. The sequences
// must use the skeleton of the actor's mesh and be in place (the simulation moves the unit, not root motion).
UCLASS(BlueprintType)
class THALASSABRIDGEUE_API UThalassaUnitAnimSet : public UDataAsset
{
	GENERATED_BODY()

public:
	// Standing still (looped).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Locomotion")
	TObjectPtr<UAnimSequence> Idle;

	// Moving (looped), played faster or slower with the unit's speed.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Locomotion")
	TObjectPtr<UAnimSequence> Run;

	// Ground speed (cm/s, at mesh scale 1) that Run shows at play rate 1: how fast a planted foot moves backwards.
	// Run plays at (speed / (RunSpeed x mesh scale)), clamped below, so the feet do not slide.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Locomotion", meta = (ClampMin = "1"))
	float RunSpeed = 450.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Locomotion", meta = (ClampMin = "0.01"))
	float MinRunPlayRate = 0.5f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Locomotion", meta = (ClampMin = "0.01"))
	float MaxRunPlayRate = 2.0f;

	// Below this ground speed (cm/s, mesh space) the unit counts as standing (crowd nudges do not start Run).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Locomotion", meta = (ClampMin = "0"))
	float MovingSpeed = 30.0f;

	// Seconds to blend between Idle and Run.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Locomotion", meta = (ClampMin = "0"))
	float LocomotionBlendSeconds = 0.15f;

	// Basic attacks; each attack plays one, picked at random (presentation only, not simulation randomness).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Actions")
	TArray<FThalassaAnimClip> Attacks;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Actions", meta = (ClampMin = "0.01"))
	float MinAttackPlayRate = 0.5f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Actions", meta = (ClampMin = "0.01"))
	float MaxAttackPlayRate = 3.0f;

	// Casting an ability without an entry in CastByAbility. A cast with a cast point plays its clip so the clip's
	// impact lands when the cast happens (like attacks; rate within Min / MaxCastPlayRate); an instant cast plays it
	// at rate 1.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Actions")
	FThalassaAnimClip DefaultCast;

	// Per ability id (GameData AbilityDef::id): its own cast animation.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Actions")
	TMap<int32, FThalassaAnimClip> CastByAbility;

	// Per leap ability id: its take-off, flight and landing clips (instead of a cast clip).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Actions")
	TMap<int32, FThalassaLeapAnims> LeapByAbility;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Actions", meta = (ClampMin = "0.01"))
	float MinCastPlayRate = 0.5f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Actions", meta = (ClampMin = "0.01"))
	float MaxCastPlayRate = 3.0f;

	// Dying; one is picked at random and its last pose is held.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Actions")
	TArray<TObjectPtr<UAnimSequence>> Deaths;

	// Seconds an action (attack, cast, death) blends in from locomotion, and back out at its end.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Actions", meta = (ClampMin = "0"))
	float ActionBlendInSeconds = 0.08f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Actions", meta = (ClampMin = "0"))
	float ActionBlendOutSeconds = 0.2f;

	// The cast animation of AbilityId (CastByAbility, else DefaultCast); null if neither has a sequence.
	const FThalassaAnimClip* FindCast(int32 AbilityId) const;

	// The leap clips of AbilityId; null unless it has a LeapByAbility entry with every sequence set.
	const FThalassaLeapAnims* FindLeap(int32 AbilityId) const;

	// The play rate that lands Clip's impact on the attack point WindupSeconds after the start, within
	// [MinRate, MaxRate]; 1 without an impact time or windup.
	static float ImpactPlayRate(const FThalassaAnimClip& Clip, float WindupSeconds, float MinRate, float MaxRate);
};
