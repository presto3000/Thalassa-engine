#include "Presentation/ThalassaGroundMarkers.h"

#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"

UNiagaraComponent* FThalassaGroundMarkers::Play(UObject* WorldContext, UNiagaraSystem* System, const FVector& Location,
                                                int32 MaxPlaying)
{
	if (!System || !WorldContext)
	{
		return nullptr;
	}
	Prune();
	while (Playing.Num() >= FMath::Max(1, MaxPlaying))
	{
		if (UNiagaraComponent* Oldest = Playing[0].Get())
		{
			Oldest->DeactivateImmediate();  // finishes, then destroys itself (auto destroy)
		}
		Playing.RemoveAt(0);
	}
	FFXSystemSpawnParameters Spawn;
	Spawn.WorldContextObject = WorldContext;
	Spawn.SystemTemplate = System;
	Spawn.Location = Location;
	Spawn.bAutoDestroy = true;
	Spawn.bAutoActivate = true;
	Spawn.PoolingMethod = EPSCPoolMethod::None;  // a pooled component could be reused under our weak handle
	Spawn.bPreCullCheck = false;                 // the player asked for it: never culled
	Spawn.bIsPlayerEffect = true;
	UNiagaraComponent* Marker = UNiagaraFunctionLibrary::SpawnSystemAtLocationWithParams(Spawn);
	if (Marker)
	{
		Playing.Add(Marker);
	}
	return Marker;
}

int32 FThalassaGroundMarkers::Num() const
{
	int32 Count = 0;
	for (const TWeakObjectPtr<UNiagaraComponent>& Marker : Playing)
	{
		Count += Marker.IsValid() ? 1 : 0;
	}
	return Count;
}

void FThalassaGroundMarkers::Prune()
{
	Playing.RemoveAll([](const TWeakObjectPtr<UNiagaraComponent>& Marker) { return !Marker.IsValid(); });
}
