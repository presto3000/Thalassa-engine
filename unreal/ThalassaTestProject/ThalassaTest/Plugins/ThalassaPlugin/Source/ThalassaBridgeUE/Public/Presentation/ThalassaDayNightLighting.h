#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "ThalassaDayNightLighting.generated.h"

class ADirectionalLight;
class AExponentialHeightFog;
class APostProcessVolume;
class ASkyLight;

// One look of a level's lighting (Dota's day: warm sun, saturated, clear; night: a cold blue moon, darker, hazier).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaLightingPreset
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") float SunIntensity = 5.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") FLinearColor SunColor = FLinearColor::White;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") FRotator SunRotation = FRotator(-52.0, 35.0, 0.0);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") float SkyIntensity = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") FLinearColor SkyColor = FLinearColor::White;
	// Post process: exposure compensation (stops), the whole scene tinted, saturation and contrast (1 = unchanged),
	// vignette.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") float ExposureBias = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") FLinearColor SceneTint = FLinearColor::White;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") float Saturation = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") float Contrast = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") float Vignette = 0.3f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") float FogDensity = 0.02f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") FLinearColor FogColor = FLinearColor(0.45f, 0.55f, 0.7f);

	// A blend: Alpha 0 = A, 1 = B (colors and rotations interpolated component-wise).
	static FThalassaLightingPreset Lerp(const FThalassaLightingPreset& A, const FThalassaLightingPreset& B, float Alpha);
};

UENUM(BlueprintType)
enum class EThalassaLightingPhase : uint8
{
	FromSimulation,  // day or night as the presented match says (VisionRules' day / night cycle)
	Day,
	Night,
};

// Day and night on a level (docs/dota_map.md "Lighting"): blends the level's sun, sky light, height fog and post process
// between Day and Night over TransitionSeconds when the presented simulation's day / night changes (the HUD clock's
// DAY / NIGHT; the fog of war's night ranges). Presentation only. -ThalassaLighting=Day|Night on the command line pins
// a phase (screenshots); without a running match it shows the day.
UCLASS()
class THALASSABRIDGEUE_API AThalassaDayNightLighting : public AActor
{
	GENERATED_BODY()

public:
	AThalassaDayNightLighting();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") TObjectPtr<ADirectionalLight> Sun;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") TObjectPtr<ASkyLight> Sky;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") TObjectPtr<AExponentialHeightFog> Fog;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") TObjectPtr<APostProcessVolume> PostProcess;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") FThalassaLightingPreset Day;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") FThalassaLightingPreset Night;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting", meta = (ClampMin = "0")) float TransitionSeconds = 4.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Lighting") EThalassaLightingPhase Phase = EThalassaLightingPhase::FromSimulation;

	// Moves the blend towards night (bNight) or day by DeltaSeconds and applies it. Tick calls it; public for tests.
	void Update(bool bNight, float DeltaSeconds);
	// 0 = day, 1 = night.
	float GetNightAlpha() const { return NightAlpha; }
	// Sets the lights and the post process to the current blend.
	void Apply() const;

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

private:
	float NightAlpha = 0.0f;
};
