#pragma once

#include "CoreMinimal.h"

#include "ThalassaAbilityEffects.generated.h"

class UNiagaraSystem;

// When an ability effect plays, from the simulation's events (thalassa/sim/abilities.hpp).
UENUM(BlueprintType)
enum class EThalassaAbilityEffectMoment : uint8
{
	CastStart,  // the cast point begins (CastStarted): a wind-up glow
	Cast,       // the cast happens (AbilityCast): the moment the animation's impact lands; a leap takes off
	Landing,    // a delayed effect lands (AbilityImpact): a leap touches down
};

// Where it plays.
UENUM(BlueprintType)
enum class EThalassaAbilityEffectPlace : uint8
{
	Body,       // attached to the caster's look at Bone (or its root without one); follows it
	Ground,     // on the ground under the caster, not attached
	Target,     // at the unit the ability was aimed at (falls back to the event's location)
	EventPoint, // at the event's location: the aimed point, a leap's landing
};

// One visual effect of an ability (docs/beast_abilities.md): a Niagara system, when and where it plays.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaAbilityEffect
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Effects")
	TObjectPtr<UNiagaraSystem> System;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Effects")
	EThalassaAbilityEffectMoment Moment = EThalassaAbilityEffectMoment::Cast;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Effects")
	EThalassaAbilityEffectPlace Place = EThalassaAbilityEffectPlace::Body;

	// Body: the bone or socket of the look's mesh to attach to (e.g. "head" for a roar).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Effects")
	FName Bone;

	// Added to the place (cm): relative to the bone for Body, in world axes otherwise (e.g. chest height at a target).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Effects")
	FVector Offset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Effects", meta = (ClampMin = "0.01"))
	float Scale = 1.0f;

	// A looping effect (a buff's aura) kept while the caster has this modifier (a ModifierDef id); 0 = it plays once.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Effects", meta = (ClampMin = "0"))
	int32 WhileModifier = 0;

	// > 0: a one-shot effect is stopped after this many seconds (it stops emitting; its last particles fade). Fits a
	// looping or long Marketplace system to the moment of an ability (a strike that lasts 1 s, not 5). 0 = it plays
	// until the system ends by itself. Not used with WhileModifier (an aura lasts as long as its modifier).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Effects", meta = (ClampMin = "0"))
	float MaxSeconds = 0.0f;
};

// The effects of one ability (a map value: UPROPERTY maps cannot hold arrays directly).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaAbilityEffects
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Effects")
	TArray<FThalassaAbilityEffect> Effects;
};
