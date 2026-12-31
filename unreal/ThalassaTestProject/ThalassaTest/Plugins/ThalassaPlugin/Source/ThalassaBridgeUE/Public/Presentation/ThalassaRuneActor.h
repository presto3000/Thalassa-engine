#pragma once

#include "CoreMinimal.h"

#include "Presentation/ThalassaUnitActor.h"

#include "ThalassaRuneActor.generated.h"

// AThalassaRuneActor: the look of one rune on the map (docs/runes.md; the presenter's RuneActorClass). One mesh for all
// runes, told apart by color, as in Dota: the RuneColors entry of its RuneDef goes to the body material's Color parameter
// and to its minimap icon. The body turns and floats up and down. Mesh and material are set in the Blueprint subclass
// (Scripts/create_thalassa_runes.py). Cosmetic only.
UCLASS()
class THALASSABRIDGEUE_API AThalassaRuneActor : public AThalassaUnitActor
{
	GENERATED_BODY()

public:
	AThalassaRuneActor();

	// RuneDef id -> color (Dota's: haste red, double damage blue, regeneration green, arcane pink, bounty gold, water cyan).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Looks")
	TMap<int32, FLinearColor> RuneColors;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Looks")
	FName ColorParameter = TEXT("Color");

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Looks")
	float TurnDegreesPerSecond = 60.0f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Looks", meta = (ClampMin = "0"))
	float FloatHeightCm = 12.0f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Looks", meta = (ClampMin = "0.1"))
	float FloatSeconds = 2.0f;  // one full up and down

	virtual void Tick(float DeltaSeconds) override;

	int32 GetRuneId() const { return RuneId; }

protected:
	virtual void NativeOnPresented(const FThalassaEntityInfo& Info) override;

private:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Thalassa", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UThalassaMinimapIconComponent> RuneIcon;

	int32 RuneId = 0;
	FVector RestLocation = FVector::ZeroVector;  // the body's, from the Blueprint
	float Age = 0.0f;
};
