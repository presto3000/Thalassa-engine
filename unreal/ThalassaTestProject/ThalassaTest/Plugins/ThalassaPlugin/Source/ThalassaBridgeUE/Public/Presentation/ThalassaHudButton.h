#pragma once

#include "CoreMinimal.h"
#include "Components/Button.h"

#include "ThalassaHudButton.generated.h"

// A HUD text button (the courier strip's, docs/courier.md) that never takes keyboard focus: after a click the game's
// keys (Q W E R, F4 ...) still reach the player controller. UButton is focusable unless told so before its Slate
// widget is made, which only a subclass can do (InitIsFocusable is protected).
UCLASS()
class THALASSABRIDGEUE_API UThalassaHudButton : public UButton
{
	GENERATED_BODY()

public:
	explicit UThalassaHudButton(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
	{
		InitIsFocusable(false);
	}
};
