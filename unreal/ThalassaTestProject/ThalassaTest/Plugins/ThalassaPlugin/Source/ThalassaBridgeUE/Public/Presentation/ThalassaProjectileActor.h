#pragma once

#include "CoreMinimal.h"

#include "Presentation/ThalassaUnitActor.h"

#include "ThalassaProjectileActor.generated.h"

class UNiagaraComponent;
class UNiagaraSystem;

// AThalassaProjectileActor: the look of one projectile drawn as an effect (a magic bolt) instead of a mesh. A hero's
// look names it in its ProjectileClass (docs/wizard_abilities.md), so the projectiles that hero fires use it. The
// presenter moves it like any other entity actor; on ProjectileHit it plays ImpactEffect where the projectile hit,
// and when the entity is gone its flight effect stops emitting and the actor stays FadeSeconds so the trail fades
// instead of vanishing. Components only: FlightEffect's system and the impact are set in a Blueprint subclass
// (Scripts/create_thalassa_heroes.py), the inherited body mesh stays empty.
UCLASS()
class THALASSABRIDGEUE_API AThalassaProjectileActor : public AThalassaUnitActor
{
	GENERATED_BODY()

public:
	AThalassaProjectileActor();

	// Played at the hit (world location of the ProjectileHit event, plus ImpactOffset), once.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Effects")
	TObjectPtr<UNiagaraSystem> ImpactEffect;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Effects")
	FVector ImpactOffset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Effects", meta = (ClampMin = "0.01"))
	float ImpactScale = 1.0f;

	// Seconds the actor stays after its projectile is gone, while the flight effect's last particles fade.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Effects", meta = (ClampMin = "0"))
	float FadeSeconds = 0.5f;

	UNiagaraComponent* GetFlightEffect() const { return FlightEffect; }
	// How many impacts this actor played (also counted when nothing can render, e.g. -nullrhi); for tests.
	int32 GetPlayedImpactCount() const { return PlayedImpacts; }

protected:
	virtual void NativeOnProjectileHit(const FThalassaSimEvent& Event) override;
	virtual float NativeBeginRetire() override;

private:
	// The bolt in flight (looping), attached to the root at the height the projectile flies; the system is set in
	// the Blueprint.
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Thalassa", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UNiagaraComponent> FlightEffect;

	int32 PlayedImpacts = 0;
};
