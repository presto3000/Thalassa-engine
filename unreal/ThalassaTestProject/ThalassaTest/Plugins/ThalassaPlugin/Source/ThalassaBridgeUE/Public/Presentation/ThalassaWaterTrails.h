#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "UObject/ObjectKey.h"

#include "Core/ThalassaSimQueries.h"

#include "ThalassaWaterTrails.generated.h"

class AThalassaUnitActor;
class UTexture2D;
class UTextureRenderTarget2D;

// Wakes on water (docs/dota_map.md, "Water trails"): where the units the view sees walk, a soft trail is stamped into
// TrailTarget, a render target over the world box centered on the actor (SizeCm), and fades with FadeSeconds. A water
// material samples TrailTarget over the same box (the Dota map's M_ThalassaRiver: foam and a ripple along the trail),
// so the trail shows only on water although every walking unit stamps it. Presentation only: the simulation never
// reads it; units in the fog leave nothing (the presenter's visible actors only).
//
// Target layout: U along world X, V along world Y (WorldToTarget). Per frame: one translucent black quad over the
// target (the fade), then one additive StampTexture quad every StampSpacingScale x radius along each moved unit's path
// (framerate-independent). Nothing runs without rendering (dedicated server, -nullrhi).
UCLASS(NotBlueprintable)
class THALASSABRIDGEUE_API AThalassaWaterTrails : public AActor
{
	GENERATED_BODY()

public:
	AThalassaWaterTrails();

	// The trails (a float target, e.g. R16f: an 8-bit one stops fading at small values). Also set on the water material.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Water Trails")
	TObjectPtr<UTextureRenderTarget2D> TrailTarget;

	// One stamp: a soft round falloff, white in the middle, black at the edge.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Water Trails")
	TObjectPtr<UTexture2D> StampTexture;

	// World extent TrailTarget covers (Unreal cm), centered on the actor: X along world X, Y along world Y.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Water Trails", meta = (ClampMin = "1"))
	FVector2D SizeCm = FVector2D(10000.0, 10000.0);

	// Time constant of the fade: a trail keeps 37 % after this long, 5 % after three times as long.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Water Trails", meta = (ClampMin = "0.05"))
	float FadeSeconds = 1.6f;

	// A stamp's radius = the unit's selection radius x this, clamped to [MinStampRadiusCm, MaxStampRadiusCm].
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Water Trails", meta = (ClampMin = "0.1"))
	float StampRadiusScale = 1.3f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Water Trails", meta = (ClampMin = "1"))
	float MinStampRadiusCm = 45.0f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Water Trails", meta = (ClampMin = "1"))
	float MaxStampRadiusCm = 160.0f;

	// Distance between two stamps along a path, x the stamp's radius.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Water Trails", meta = (ClampMin = "0.05"))
	float StampSpacingScale = 0.4f;

	// Value one stamp adds in its middle (stamps overlap: the material saturates the sum).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Water Trails", meta = (ClampMin = "0"))
	float StampStrength = 0.3f;

	// A drawn move longer than this in one frame is a jump (blink, respawn, replay seek): no trail across it.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Water Trails", meta = (ClampMin = "1"))
	float MaxStepCm = 400.0f;

	// The unit kinds that leave trails (never projectiles or buildings).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Water Trails")
	TArray<EThalassaUnitKind> TrailKinds = {EThalassaUnitKind::Hero, EThalassaUnitKind::LaneCreep,
	                                        EThalassaUnitKind::NeutralCreep, EThalassaUnitKind::Summon};

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

	// The world XY box TrailTarget covers. Invalid with a non-positive size.
	[[nodiscard]] FBox2D GetWorldBox() const;

	// A world XY point in TrailTarget pixels (Box: GetWorldBox, TargetSize: the target's pixel size).
	static FVector2D WorldToTarget(const FBox2D& Box, const FVector2D& TargetSize, const FVector2D& World);
	// The share of a trail the fade removes over DeltaSeconds (1 - e^(-DeltaSeconds / FadeSeconds)).
	static float FadeAlpha(float DeltaSeconds, float FadeSeconds);
	// Stamp centers on From -> To every Spacing, the first one Spacing - Carry after From (Carry: the path walked since
	// the last stamp). Appends them to OutCenters and returns the new carry.
	static double PlaceStamps(const FVector2D& From, const FVector2D& To, double Spacing, double Carry,
	                          TArray<FVector2D>& OutCenters);

private:
	struct FTrailState
	{
		FVector2D Last = FVector2D::ZeroVector;
		double Carry = 0.0;
		uint64 SeenFrame = 0;
	};

	// This frame's stamps (StampCenters in world XY, StampRadii in cm) from the presenter's visible actors.
	void CollectStamps();
	void DrawFrame(float DeltaSeconds);

	TMap<TObjectKey<AThalassaUnitActor>, FTrailState> States;
	TArray<FVector2D> StampCenters;  // reused every frame
	TArray<float> StampRadii;
	uint64 Frame = 0;
};
