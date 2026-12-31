#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "ThalassaMinimapBackground.generated.h"

class UTexture2D;

// A level's painted minimap (docs/minimap.md): an image of the map drawn under the minimap's blocked cells, fog and
// icons instead of the plain walkable color, so what the nav map cannot tell (a river, lanes, bases, the jungle floor)
// shows on the minimap. Presentation only: the simulation never reads it.
//
// The image covers the world box centered on the actor's location, SizeCm wide (X) and tall (Y), in minimap
// orientation: its top row is the largest world X (north, up on the screen), its left column the smallest world Y.
// Place one per level (the first found is used); the Dota map's is painted by create_thalassa_dota_map.py from the
// same layout as its ground.
UCLASS(NotBlueprintable)
class THALASSABRIDGEUE_API AThalassaMinimapBackground : public AActor
{
	GENERATED_BODY()

public:
	AThalassaMinimapBackground();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Minimap")
	TObjectPtr<UTexture2D> Image;

	// World extent the image covers (Unreal cm): X along world X, Y along world Y.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Minimap", meta = (ClampMin = "1"))
	FVector2D SizeCm = FVector2D(10000.0, 10000.0);

	// The world XY box the image covers. Invalid without an image or with a non-positive size.
	[[nodiscard]] FBox2D GetWorldBox() const;

	// The first background with an image in World, or null.
	static const AThalassaMinimapBackground* FindInWorld(const UWorld* World);
};
