#include "Presentation/ThalassaDayNightLighting.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include "Core/ThalassaSimQueries.h"
#include "Core/ThalassaSimSource.h"

FThalassaLightingPreset FThalassaLightingPreset::Lerp(const FThalassaLightingPreset& A, const FThalassaLightingPreset& B, float Alpha)
{
	const float T = FMath::Clamp(Alpha, 0.0f, 1.0f);
	FThalassaLightingPreset Out;
	Out.SunIntensity = FMath::Lerp(A.SunIntensity, B.SunIntensity, T);
	Out.SunColor = FMath::Lerp(A.SunColor, B.SunColor, T);
	Out.SunRotation = FMath::Lerp(A.SunRotation, B.SunRotation, T);
	Out.SkyIntensity = FMath::Lerp(A.SkyIntensity, B.SkyIntensity, T);
	Out.SkyColor = FMath::Lerp(A.SkyColor, B.SkyColor, T);
	Out.ExposureBias = FMath::Lerp(A.ExposureBias, B.ExposureBias, T);
	Out.SceneTint = FMath::Lerp(A.SceneTint, B.SceneTint, T);
	Out.Saturation = FMath::Lerp(A.Saturation, B.Saturation, T);
	Out.Contrast = FMath::Lerp(A.Contrast, B.Contrast, T);
	Out.Vignette = FMath::Lerp(A.Vignette, B.Vignette, T);
	Out.FogDensity = FMath::Lerp(A.FogDensity, B.FogDensity, T);
	Out.FogColor = FMath::Lerp(A.FogColor, B.FogColor, T);
	return Out;
}

AThalassaDayNightLighting::AThalassaDayNightLighting()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;  // after the simulation's ticks of this frame
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

	// Dota's day: a warm sun, clear and saturated, shadows with some depth. Owner's reviews: the old lights (sun 7, sky
	// 1.4, no grading) looked overexposed, sun 4.5 / sky 0.85 / exposure -0.8 too dark; the look comes from the warm
	// color, saturation and contrast, not from less light.
	Day.SunIntensity = 6.5f;
	Day.SunColor = FLinearColor(1.0f, 0.92f, 0.8f);
	Day.SunRotation = FRotator(-50.0, 35.0, 0.0);
	Day.SkyIntensity = 1.15f;
	Day.SkyColor = FLinearColor(0.85f, 0.92f, 1.0f);
	Day.ExposureBias = 0.0f;
	Day.Saturation = 1.15f;
	Day.Contrast = 1.12f;
	Day.Vignette = 0.35f;
	Day.FogDensity = 0.01f;
	Day.FogColor = FLinearColor(0.55f, 0.62f, 0.7f);
	// Dota's night: a cold blue moon from another side, darker, desaturated and a little hazy (the fog of war darkens
	// what nobody sees on top of it, so the night itself stays readable).
	Night.SunIntensity = 2.6f;
	Night.SunColor = FLinearColor(0.55f, 0.66f, 1.0f);
	Night.SunRotation = FRotator(-62.0, -40.0, 0.0);
	Night.SkyIntensity = 0.7f;
	Night.SkyColor = FLinearColor(0.48f, 0.58f, 0.95f);
	Night.ExposureBias = -0.6f;
	Night.SceneTint = FLinearColor(0.78f, 0.86f, 1.0f);
	Night.Saturation = 0.85f;
	Night.Contrast = 1.05f;
	Night.Vignette = 0.5f;
	Night.FogDensity = 0.02f;
	Night.FogColor = FLinearColor(0.14f, 0.2f, 0.36f);
}

void AThalassaDayNightLighting::BeginPlay()
{
	Super::BeginPlay();
	FString Pinned;
	if (FParse::Value(FCommandLine::Get(), TEXT("-ThalassaLighting="), Pinned))
	{
		Phase = Pinned.Equals(TEXT("Night"), ESearchCase::IgnoreCase) ? EThalassaLightingPhase::Night : EThalassaLightingPhase::Day;
	}
	NightAlpha = Phase == EThalassaLightingPhase::Night ? 1.0f : 0.0f;
	Apply();
}

void AThalassaDayNightLighting::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	bool bNight = Phase == EThalassaLightingPhase::Night;
	if (Phase == EThalassaLightingPhase::FromSimulation)
	{
		const IThalassaSimSource* Source = ThalassaSimSource::FindActive(GetWorld());
		bNight = Source && ThalassaSimQueries::IsNight(Source->GetPresentedSim());
	}
	Update(bNight, DeltaSeconds);
}

void AThalassaDayNightLighting::Update(bool bNight, float DeltaSeconds)
{
	const float Target = bNight ? 1.0f : 0.0f;
	const float Before = NightAlpha;
	NightAlpha = TransitionSeconds > 0.0f ? FMath::FInterpConstantTo(NightAlpha, Target, DeltaSeconds, 1.0f / TransitionSeconds) : Target;
	if (NightAlpha != Before || DeltaSeconds <= 0.0f)
	{
		Apply();
	}
}

void AThalassaDayNightLighting::Apply() const
{
	// Smooth in and out of the change (the blend itself moves at a constant rate).
	const float Eased = FMath::SmoothStep(0.0f, 1.0f, NightAlpha);
	const FThalassaLightingPreset Look = FThalassaLightingPreset::Lerp(Day, Night, Eased);
	if (Sun)
	{
		if (UDirectionalLightComponent* Light = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
		{
			Light->SetIntensity(Look.SunIntensity);
			Light->SetLightColor(Look.SunColor);
			Light->SetWorldRotation(Look.SunRotation);
		}
	}
	if (Sky)
	{
		if (USkyLightComponent* Light = Sky->GetLightComponent())
		{
			Light->SetIntensity(Look.SkyIntensity);
			Light->SetLightColor(Look.SkyColor);
		}
	}
	if (Fog)
	{
		if (UExponentialHeightFogComponent* Component = Fog->GetComponent())
		{
			Component->SetFogDensity(Look.FogDensity);
			Component->SetFogInscatteringColor(Look.FogColor);
		}
	}
	if (PostProcess)
	{
		FPostProcessSettings& Settings = PostProcess->Settings;
		Settings.bOverride_AutoExposureBias = true;
		Settings.AutoExposureBias = Look.ExposureBias;
		Settings.bOverride_SceneColorTint = true;
		Settings.SceneColorTint = Look.SceneTint;
		Settings.bOverride_ColorSaturation = true;
		Settings.ColorSaturation = FVector4(Look.Saturation, Look.Saturation, Look.Saturation, 1.0);
		Settings.bOverride_ColorContrast = true;
		Settings.ColorContrast = FVector4(Look.Contrast, Look.Contrast, Look.Contrast, 1.0);
		Settings.bOverride_VignetteIntensity = true;
		Settings.VignetteIntensity = Look.Vignette;
	}
}
