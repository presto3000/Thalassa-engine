#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UNiagaraComponent;
class UNiagaraSystem;
class UObject;

// One kind of one-shot Niagara marker on the ground that the local player caused: the ping marker, the move /
// attack-move order markers (AThalassaPlayerControllerBase, docs/minimap.md "Pings", docs/selection.md "Order
// markers"). At most MaxPlaying of them play at once; a new one ends the oldest, so click spam never piles up effects.
// The components destroy themselves when they finish (auto destroy); this keeps weak handles only, so it is not a
// UObject and needs no GC reference.
class THALASSABRIDGEUE_API FThalassaGroundMarkers
{
public:
	// Plays System once at Location (never pooled, never culled: the player asked for it). Null when System is null or
	// nothing was spawned (Niagara spawns nothing where nothing can render: -nullrhi, dedicated server).
	UNiagaraComponent* Play(UObject* WorldContext, UNiagaraSystem* System, const FVector& Location, int32 MaxPlaying);

	// The markers playing now.
	[[nodiscard]] int32 Num() const;

private:
	// Drops the markers that finished (destroyed themselves).
	void Prune();

	// Oldest first.
	TArray<TWeakObjectPtr<UNiagaraComponent>> Playing;
};
