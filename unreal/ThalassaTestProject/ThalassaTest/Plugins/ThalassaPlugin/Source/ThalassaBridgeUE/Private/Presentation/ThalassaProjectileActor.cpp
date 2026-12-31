#include "Presentation/ThalassaProjectileActor.h"

#include "Engine/World.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"

AThalassaProjectileActor::AThalassaProjectileActor()
{
	FlightEffect = CreateDefaultSubobject<UNiagaraComponent>(TEXT("FlightEffect"));
	FlightEffect->SetupAttachment(GetRootComponent());
	FlightEffect->SetRelativeLocation(FVector(0.0f, 0.0f, 100.0f));  // about the height a caster's hand releases it
	FlightEffect->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	FlightEffect->bAutoActivate = true;
}

void AThalassaProjectileActor::NativeOnProjectileHit(const FThalassaSimEvent& Event)
{
	UWorld* World = GetWorld();
	if (!ImpactEffect || !World || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	++PlayedImpacts;
	// The simulation's hit is on the ground plane; the flight effect flies at its own height, the impact matches it.
	const FVector Where = Event.Location + FVector(0.0, 0.0, FlightEffect->GetRelativeLocation().Z) + ImpactOffset;
	UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, ImpactEffect, Where, GetActorRotation(), FVector(ImpactScale),
	                                               /*bAutoDestroy=*/true);
}

float AThalassaProjectileActor::NativeBeginRetire()
{
	FlightEffect->Deactivate();  // stops emitting; what is in the air fades
	return FadeSeconds;
}
