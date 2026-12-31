#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InstanceDataTypes.h"

#include "Core/ThalassaSimQueries.h"
#include "Presentation/ThalassaRelationColors.h"

#include "ThalassaHealthBars.generated.h"

class IThalassaDrawnLocations;
class IThalassaSimSource;
class UInstancedStaticMeshComponent;
namespace thalassa::sim { class SimWorld; }

// The size and place of one unit kind's bars.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaHealthBarShape
{
	GENERATED_BODY()

	// Width and height in Unreal units at AThalassaHealthBars::ConstantScreenSizeDistance from the camera.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Health bars")
	FVector2D Size = FVector2D(260.0, 28.0);

	// Height of the bar's lower edge above the unit's ground point (Unreal units): the bar grows upwards from it, so
	// at any zoom it stays clear of the unit's head.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Health bars")
	float HeightAboveGround = 180.0f;
};

// AThalassaHealthBars: every health bar of the drawn simulation as world geometry: ONE instanced static mesh, one
// instance per entity with health, facing the camera, above the unit (docs/health_bars.md). UThalassaPresenterComponent
// spawns it (HealthBarsClass, set in Config/DefaultGame.ini: /ThalassaPlugin/Blueprints/BP_ThalassaHealthBars) and
// calls UpdateBars every frame.
//
// The look is data: the Blueprint sets the mesh (a 100 x 100 plane facing +Z) and a material that reads the
// per-instance custom data, kCustomDataFloats floats per bar: [0] health 0..1, [1] the end of the recently lost health
// (white, from [0] to [1]), [2] mana 0..1 or -1 (no mana pool), [3..5] the bar's color (relation to the viewer, RGB
// linear). The generated M_ThalassaHealthBar draws them like Dota: a dark frame, the health fill in that color, the
// lost health in white, a blue mana bar under it, each shaded light at the top and darker at the bottom.
//
// Always visible, like Dota's bars (which are UI): the bars are placed in the world but drawn as an overlay. The
// material is translucent with the depth test off, in the "After Motion Blur" translucency pass: walls, trees and
// other units never hide a bar, and the pass is composited after temporal anti-aliasing (TSR), so TSR cannot smear
// moving bars and they need no motion vectors. A material for this actor must keep those three settings. Where bars
// overlap, they are drawn in instance order (not sorted by distance).
//
// Lost health (Dota's white chunk): when a bar's health drops, the part lost stays white for LostHealthHoldSeconds,
// then shrinks at LostHealthShrinkPerSecond; healing removes it. It is animated every frame while visible (only the
// one custom data value of the bars concerned). Creeps' bars (lane and neutral) show none unless bCreepLostHealth.
//
// Performance (the reason it is not a widget per unit; measured with 300 units in docs/health_bars.md):
//   - one draw call for all bars, no per-unit components or widgets, no Slate;
//   - instances are rewritten only when something a bar shows changed: the simulation advanced, a unit moved on
//     screen (units are drawn between ticks, docs/unit_motion.md: every frame while any unit walks), the camera
//     moved; from arrays kept between updates (no allocation once the bar count stops growing);
//   - each bar keeps its instance (id per entity): the render state is never rebuilt (instances are added, moved and
//     removed in place);
//   - one lean ECS pass for the data (ThalassaSimQueries::GetHealthBars);
//   - `stat Thalassa` shows "Health bars update".
// Presentation only: reads the simulation, never changes it.
UCLASS(Blueprintable)
class THALASSABRIDGEUE_API AThalassaHealthBars : public AActor
{
	GENERATED_BODY()

public:
	AThalassaHealthBars();

	// Floats of per-instance custom data per bar (see above).
	static constexpr int32 kCustomDataFloats = 6;

	// Bar colors per relation to the viewer (Dota: own and allied units green, enemies red).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Health bars")
	FThalassaRelationColors Colors;

	// Bars keep their size on screen like Dota's: the sizes below are for a bar this far from the camera (Unreal
	// units; AThalassaCameraPawn's default zoom), nearer bars shrink and farther ones grow. 0: fixed world sizes.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Health bars", meta = (ClampMin = "0"))
	float ConstantScreenSizeDistance = 3200.0f;

	// Bars per unit kind (widths about 105 / 70 / 170 / 185 pixels on a 1600-pixel wide 90 degree view): other units
	// (summons, units without a UnitDef), creeps (lane and neutral: narrower, like Dota's), heroes (the current models
	// are 1.8-1.9 m tall), buildings.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Health bars")
	FThalassaHealthBarShape UnitBar = {FVector2D(260.0, 28.0), 180.0f};
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Health bars")
	FThalassaHealthBarShape CreepBar = {FVector2D(170.0, 24.0), 160.0f};
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Health bars")
	FThalassaHealthBarShape HeroBar = {FVector2D(420.0, 46.0), 225.0f};
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Health bars")
	FThalassaHealthBarShape BuildingBar = {FVector2D(460.0, 40.0), 200.0f};

	// The shape of a bar of this kind (obstacles count as buildings).
	[[nodiscard]] const FThalassaHealthBarShape& ShapeFor(EThalassaUnitKind Kind, bool bIsObstacle) const;

	// Lost health stays white this long after a hit, then shrinks at LostHealthShrinkPerSecond (bar fractions / s).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Health bars", meta = (ClampMin = "0"))
	float LostHealthHoldSeconds = 0.4f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Health bars", meta = (ClampMin = "0.01"))
	float LostHealthShrinkPerSecond = 0.6f;
	// Whether creeps' bars (lane and neutral creeps) show the lost health too (off: their bars just drop).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Health bars")
	bool bCreepLostHealth = false;

	// Side of the bar mesh in Unreal units (the engine plane: 100).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Health bars", meta = (ClampMin = "1"))
	float MeshSize = 100.0f;

	// Rewrites the bars from Source for a camera at CameraLocation / CameraRotation, if the simulation advanced, the
	// source, the viewer or the fog view (IThalassaSimSource::GetVisionTeam: unseen entities get no bar) changed, a
	// drawn unit moved or the camera moved; true if it did. Call it every frame with the real time (NowSeconds): it
	// also animates the lost health. Drawn: where the units are drawn (the presenter), so each bar stays on its unit;
	// an entity it does not draw, or a null Drawn, gets its bar at the simulated location.
	bool UpdateBars(const IThalassaSimSource* Source, const FVector& CameraLocation, const FRotator& CameraRotation,
	                double NowSeconds, const IThalassaDrawnLocations* Drawn = nullptr);

	// The white end of Entity's bar (health fraction where the lost health ends) as drawn now; -1 without a bar.
	[[nodiscard]] float GetLostHealthEnd(const FThalassaEntityHandle& Entity) const;

	// Number of bars drawn.
	[[nodiscard]] int32 GetBarCount() const;
	[[nodiscard]] UInstancedStaticMeshComponent* GetBarsComponent() const { return Bars; }

private:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Thalassa|Health bars", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UInstancedStaticMeshComponent> Bars;

	// One instance per entity (key: entity index and generation).
	struct FBarInstance
	{
		FPrimitiveInstanceId Id;
		uint32 UpdateStamp = 0;   // the rewrite that last saw this entity
		float Health = 0.0f;      // health fraction
		float LostFrom = 0.0f;    // the white end when the last hit landed
		float LostEnd = 0.0f;     // the white end drawn now (>= Health)
		double LostSince = 0.0;   // when the last hit landed (real time)
	};
	// The white end of Bar at NowSeconds (hold, then shrink towards its health).
	float LostHealthAt(const FBarInstance& Bar, double NowSeconds) const;
	// Moves every shrinking white end to NowSeconds; clears bLostHealthAnimating when none is left.
	void AnimateLostHealth(double NowSeconds);

	// Kept between updates (no per-update allocations once the count stops growing).
	TArray<FThalassaHealthBarData> BarData;
	TMap<uint64, FBarInstance> Instances;
	TArray<FPrimitiveInstanceId> GoneIds;
	uint32 UpdateStamp = 0;
	bool bLostHealthAnimating = false;  // some bar shows lost health

	bool bUpdated = false;
	const void* LastSim = nullptr;  // identity only, never dereferenced
	uint64 LastSimTick = 0;
	const void* LastDrawn = nullptr;  // identity only
	uint64 LastDrawnVersion = 0;
	int32 LastViewerPlayer = -1;
	int32 LastViewerTeam = -1;
	int32 LastVisionTeam = -1;
	FRotator LastCameraRotation = FRotator::ZeroRotator;
	FVector LastCameraLocation = FVector::ZeroVector;
};
