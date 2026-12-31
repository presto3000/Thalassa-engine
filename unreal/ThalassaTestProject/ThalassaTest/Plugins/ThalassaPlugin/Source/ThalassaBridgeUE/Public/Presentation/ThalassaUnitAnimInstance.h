#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"

#include "ThalassaUnitAnimInstance.generated.h"

// UThalassaUnitAnimInstance: the animation of every AThalassaSkeletalUnitActor, in C++ instead of an Animation
// Blueprint per model (docs/unit_animation.md). It draws the pose its actor's FThalassaUnitAnimState describes: on the
// game thread it copies the state's weighted layers, on an animation worker thread it samples and blends them. The
// actor decides everything (what plays, how fast, simulated time); one class serves every hero and creep model.
// Not Blueprintable: its native evaluation would bypass an Animation Blueprint's graph. A model that needs its own
// graph uses an Animation Blueprint of its own and reads the actor's state (AThalassaSkeletalUnitActor::GetAnimState).
UCLASS(Transient, NotBlueprintable)
class THALASSABRIDGEUE_API UThalassaUnitAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
};
