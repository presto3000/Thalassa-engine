#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "ThalassaTerrain.generated.h"

class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UProceduralMeshComponent;
class UStaticMesh;
class UWorld;

// The ground of a level with high ground, as a height field (docs/dota_map.md "Terrain", docs/fog_of_war.md F1c-2b).
// Samples on a regular grid in Unreal XY; between samples the surface is the two triangles of each quad split along
// the (I, J) -> (I + 1, J + 1) diagonal, exactly what AThalassaTerrain draws, so a point lifted with HeightAt stands on
// the drawn ground. Beyond the grid the edge samples continue. Plain data: the nav bake copies it.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaHeightField
{
	GENERATED_BODY()

	// Sample (I, J) lies at OriginCm + (I, J) * SpacingCm; its height is Heights[J * Columns + I] (world Z, cm).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain")
	FVector2D OriginCm = FVector2D::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain", meta = (ClampMin = "1"))
	float SpacingCm = 50.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain", meta = (ClampMin = "0"))
	int32 Columns = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain", meta = (ClampMin = "0"))
	int32 Rows = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain")
	TArray<float> Heights;

	// Terrain levels for the simulation's vision (thalassa::sim::nav::NavMap levels, high ground): a point's level is
	// round((height - LevelZeroCm) / LevelHeightCm), clamped to 0..255.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain")
	float LevelZeroCm = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain", meta = (ClampMin = "1"))
	float LevelHeightCm = 150.0f;

	// Steeper ground is a cliff: the nav bake blocks its cells (ramps stay below it).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain", meta = (ClampMin = "1", ClampMax = "89"))
	float MaxWalkableSlopeDeg = 40.0f;

	// At least 2 x 2 samples, one height each, a positive spacing and level height.
	bool IsValid() const;
	// The XY box the samples cover (invalid for an invalid field).
	FBox2D GetBounds() const;
	// World Z of the surface under (X, Y); 0 for an invalid field.
	double HeightAt(double X, double Y) const;
	// Rise over run of the surface around (X, Y), from central differences StepCm apart along X and Y.
	double SlopeAt(double X, double Y, double StepCm) const;
	// The terrain level under (X, Y) (see LevelZeroCm).
	int32 LevelAt(double X, double Y) const;
	// The lowest / highest sample (0 / 0 for an invalid field).
	void GetHeightRange(double& OutMin, double& OutMax) const;
};

// One stone step drawn over a ramp (a box): its top at TopCm, DepthCm thick below it, HalfSizeCm along / across YawDeg.
// Steps are part of the drawn ground (AThalassaTerrain::GroundAt): units stand on them; the nav bake ignores them
// (the ramp's smooth slope under them is what is walkable).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaTerrainStep
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain")
	FVector2D CenterCm = FVector2D::ZeroVector;

	// Unreal yaw of the step's X axis (its run: X points down the ramp).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain")
	float YawDeg = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain")
	FVector2D HalfSizeCm = FVector2D(50.0, 50.0);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain")
	float TopCm = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain", meta = (ClampMin = "1"))
	float DepthCm = 50.0f;

	// Whether (X, Y) lies on the step's top.
	bool Covers(double X, double Y) const;
};

// The level's terrain actor: holds the height field (written by the level's generator script) and draws it as a mesh
// (tiles of TileQuads x TileQuads quads, Material, no collision). The simulation stays flat (every position has Z = 0);
// the field is input to the nav bake (Core/ThalassaNavMapBake.h: terrain levels for high ground, cliffs blocked) and to
// the presentation, which lifts what the simulation places onto it (ThalassaTerrain::Lift) and intersects clicks with
// it (ThalassaTerrain::IntersectGround). One per level; a level without one is flat, as before.
UCLASS()
class THALASSABRIDGEUE_API AThalassaTerrain : public AActor
{
	GENERATED_BODY()

public:
	AThalassaTerrain();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain")
	FThalassaHeightField Field;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain")
	TObjectPtr<UMaterialInterface> Material;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain", meta = (ClampMin = "1", ClampMax = "255"))
	int32 TileQuads = 64;

	// Stone steps over the ramps, drawn with StepMesh (a 100 cm cube centered on its pivot, e.g. /Engine/BasicShapes/Cube)
	// and StepMaterial (which must be usable on instanced static meshes).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain")
	TArray<FThalassaTerrainStep> Steps;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain")
	TObjectPtr<UStaticMesh> StepMesh;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Terrain")
	TObjectPtr<UMaterialInterface> StepMaterial;

	// The drawn ground's height under (X, Y): the field, or the top of a step standing over it (the higher one).
	double GroundAt(double X, double Y) const;
	// Lifts a point of the simulation's flat ground onto the drawn ground (Z += GroundAt).
	FVector Lift(const FVector& GroundPoint) const;
	// Where the ray first meets the surface (world point, with Z); false when it points up or misses the height range.
	bool IntersectRay(const FVector& Origin, const FVector& Direction, FVector& OutPoint) const;

	// (Re)builds the drawn mesh from Field. Called by OnConstruction (editor) and PostInitializeComponents (game).
	void RebuildMesh();
	// Number of mesh sections drawn (0 before RebuildMesh or for an invalid field) / of steps drawn.
	int32 GetMeshSectionCount() const;
	int32 GetDrawnStepCount() const;

	// The world's terrain (the first one), or null for a flat level. Cheap: iterates the terrain actors only.
	static AThalassaTerrain* Find(const UWorld* World);

	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void PostInitializeComponents() override;

private:
	// Transient: rebuilt from Field on load, never saved (its sections would store the whole mesh in the level).
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> Mesh;

	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> StepInstances;

	void RebuildSteps();
};

namespace ThalassaTerrain
{
	// GroundPoint (the simulation's flat ground) lifted onto World's terrain; unchanged on a flat level.
	THALASSABRIDGEUE_API FVector Lift(const UWorld* World, const FVector& GroundPoint);
	// The ground point a ray (a cursor) points at on World's terrain, with Z set to 0 (the simulation's ground, like every
	// ground point the controllers hand to commands). False on a flat level or when the ray misses: use the old ways.
	THALASSABRIDGEUE_API bool IntersectGround(const UWorld* World, const FVector& Origin, const FVector& Direction,
	                                          FVector& OutGroundPoint);
}
