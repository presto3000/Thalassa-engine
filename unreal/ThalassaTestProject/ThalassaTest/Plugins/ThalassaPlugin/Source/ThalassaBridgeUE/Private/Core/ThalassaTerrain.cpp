#include "Core/ThalassaTerrain.h"

#include <cmath>

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"

#include "Core/ThalassaLog.h"

// --- FThalassaHeightField ---------------------------------------------------------------------------------------------

bool FThalassaHeightField::IsValid() const
{
	return Columns >= 2 && Rows >= 2 && Heights.Num() == Columns * Rows && SpacingCm > 0.0f && LevelHeightCm > 0.0f &&
	       std::isfinite(OriginCm.X) && std::isfinite(OriginCm.Y);
}

FBox2D FThalassaHeightField::GetBounds() const
{
	if (!IsValid())
	{
		return FBox2D(ForceInit);
	}
	const double Spacing = static_cast<double>(SpacingCm);
	return FBox2D(OriginCm, OriginCm + FVector2D(static_cast<double>(Columns - 1) * Spacing, static_cast<double>(Rows - 1) * Spacing));
}

double FThalassaHeightField::HeightAt(double X, double Y) const
{
	if (!IsValid())
	{
		return 0.0;
	}
	const double Spacing = static_cast<double>(SpacingCm);
	const double FX = FMath::Clamp((X - OriginCm.X) / Spacing, 0.0, static_cast<double>(Columns - 1));
	const double FY = FMath::Clamp((Y - OriginCm.Y) / Spacing, 0.0, static_cast<double>(Rows - 1));
	const int32 I = FMath::Min(static_cast<int32>(FX), Columns - 2);
	const int32 J = FMath::Min(static_cast<int32>(FY), Rows - 2);
	const double TX = FX - static_cast<double>(I);
	const double TY = FY - static_cast<double>(J);
	const auto H = [this](int32 SI, int32 SJ) { return static_cast<double>(Heights[SJ * Columns + SI]); };
	const double H00 = H(I, J);
	const double H11 = H(I + 1, J + 1);
	// The quad's two triangles, split along (I, J) -> (I + 1, J + 1) like the drawn mesh.
	if (TX >= TY)
	{
		const double H10 = H(I + 1, J);
		return H00 + TX * (H10 - H00) + TY * (H11 - H10);
	}
	const double H01 = H(I, J + 1);
	return H00 + TY * (H01 - H00) + TX * (H11 - H01);
}

double FThalassaHeightField::SlopeAt(double X, double Y, double StepCm) const
{
	if (!IsValid() || !(StepCm > 0.0))
	{
		return 0.0;
	}
	const double Half = StepCm * 0.5;
	const double GX = (HeightAt(X + Half, Y) - HeightAt(X - Half, Y)) / StepCm;
	const double GY = (HeightAt(X, Y + Half) - HeightAt(X, Y - Half)) / StepCm;
	return std::sqrt(GX * GX + GY * GY);
}

int32 FThalassaHeightField::LevelAt(double X, double Y) const
{
	if (!IsValid())
	{
		return 0;
	}
	const double Level = std::round((HeightAt(X, Y) - static_cast<double>(LevelZeroCm)) / static_cast<double>(LevelHeightCm));
	return static_cast<int32>(FMath::Clamp(Level, 0.0, 255.0));
}

void FThalassaHeightField::GetHeightRange(double& OutMin, double& OutMax) const
{
	OutMin = 0.0;
	OutMax = 0.0;
	if (!IsValid())
	{
		return;
	}
	OutMin = OutMax = static_cast<double>(Heights[0]);
	for (const float Height : Heights)
	{
		OutMin = FMath::Min(OutMin, static_cast<double>(Height));
		OutMax = FMath::Max(OutMax, static_cast<double>(Height));
	}
}

// --- FThalassaTerrainStep ---------------------------------------------------------------------------------------------

bool FThalassaTerrainStep::Covers(double X, double Y) const
{
	const double Yaw = FMath::DegreesToRadians(static_cast<double>(YawDeg));
	const double DX = X - CenterCm.X;
	const double DY = Y - CenterCm.Y;
	const double Along = DX * std::cos(Yaw) + DY * std::sin(Yaw);
	const double Across = -DX * std::sin(Yaw) + DY * std::cos(Yaw);
	return std::abs(Along) <= HalfSizeCm.X && std::abs(Across) <= HalfSizeCm.Y;
}

// --- AThalassaTerrain -------------------------------------------------------------------------------------------------

AThalassaTerrain::AThalassaTerrain()
{
	PrimaryActorTick.bCanEverTick = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent->SetMobility(EComponentMobility::Static);
}

double AThalassaTerrain::GroundAt(double X, double Y) const
{
	double Height = Field.HeightAt(X, Y);
	for (const FThalassaTerrainStep& Step : Steps)
	{
		if (Step.TopCm > Height && Step.Covers(X, Y))
		{
			Height = Step.TopCm;
		}
	}
	return Height;
}

FVector AThalassaTerrain::Lift(const FVector& GroundPoint) const
{
	return FVector(GroundPoint.X, GroundPoint.Y, GroundPoint.Z + GroundAt(GroundPoint.X, GroundPoint.Y));
}

bool AThalassaTerrain::IntersectRay(const FVector& Origin, const FVector& Direction, FVector& OutPoint) const
{
	const FVector Dir = Direction.GetSafeNormal();
	if (!Field.IsValid() || !(Dir.Z < -1.0e-6))
	{
		return false;
	}
	double MinHeight = 0.0;
	double MaxHeight = 0.0;
	Field.GetHeightRange(MinHeight, MaxHeight);
	// The part of the ray inside the height range, marched in steps of half a sample's spacing (measured along the
	// ground), then the crossing refined by bisection. The surface is continuous, so a sign change brackets a hit; a
	// ridge thinner than the step could be skipped (cliffs here are several samples wide).
	const double Enter = FMath::Max((MaxHeight + 1.0 - Origin.Z) / Dir.Z, 0.0);
	const double Leave = (MinHeight - 1.0 - Origin.Z) / Dir.Z;
	if (Leave < Enter)
	{
		return false;
	}
	const auto Gap = [&](double T)
	{
		const FVector P = Origin + Dir * T;
		return P.Z - Field.HeightAt(P.X, P.Y);
	};
	if (Gap(Enter) <= 0.0)
	{
		OutPoint = Origin + Dir * Enter;  // starts under the surface (a camera inside a cliff)
		return true;
	}
	const double Horizontal = FMath::Max(FVector2D(Dir.X, Dir.Y).Size(), 0.05);
	const double Step = static_cast<double>(Field.SpacingCm) * 0.5 / Horizontal;
	for (double Low = Enter;;)
	{
		const double High = FMath::Min(Low + Step, Leave);
		if (Gap(High) <= 0.0)
		{
			double A = Low;
			double B = High;
			for (int32 Iteration = 0; Iteration < 32; ++Iteration)
			{
				const double Mid = 0.5 * (A + B);
				(Gap(Mid) > 0.0 ? A : B) = Mid;
			}
			OutPoint = Origin + Dir * B;
			return true;
		}
		if (High >= Leave)
		{
			return false;
		}
		Low = High;
	}
}

void AThalassaTerrain::RebuildMesh()
{
	if (!Mesh)
	{
		Mesh = NewObject<UProceduralMeshComponent>(this, TEXT("TerrainMesh"), RF_Transient);
		Mesh->SetupAttachment(RootComponent);
		// The vertices are world positions, wherever the actor stands.
		Mesh->SetUsingAbsoluteLocation(true);
		Mesh->SetUsingAbsoluteRotation(true);
		Mesh->SetUsingAbsoluteScale(true);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->bUseAsyncCooking = false;
		Mesh->RegisterComponent();
		Mesh->SetWorldTransform(FTransform::Identity);
	}
	Mesh->ClearAllMeshSections();
	RebuildSteps();
	if (!Field.IsValid())
	{
		if (Field.Columns > 0 || Field.Heights.Num() > 0)
		{
			UE_LOG(LogThalassa, Warning, TEXT("%s: invalid height field (%d x %d samples, %d heights)"), *GetName(), Field.Columns,
			       Field.Rows, Field.Heights.Num());
		}
		return;
	}
	const double Spacing = static_cast<double>(Field.SpacingCm);
	const auto SampleHeight = [this](int32 I, int32 J)
	{
		return static_cast<double>(Field.Heights[FMath::Clamp(J, 0, Field.Rows - 1) * Field.Columns + FMath::Clamp(I, 0, Field.Columns - 1)]);
	};
	const int32 Quads = FMath::Clamp(TileQuads, 1, 255);
	int32 Section = 0;
	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	TArray<FVector> Normals;
	TArray<FVector2D> UV0;
	TArray<FLinearColor> Colors;
	TArray<FProcMeshTangent> Tangents;
	for (int32 TileJ = 0; TileJ < Field.Rows - 1; TileJ += Quads)
	{
		for (int32 TileI = 0; TileI < Field.Columns - 1; TileI += Quads)
		{
			const int32 LastI = FMath::Min(TileI + Quads, Field.Columns - 1);
			const int32 LastJ = FMath::Min(TileJ + Quads, Field.Rows - 1);
			const int32 Width = LastI - TileI + 1;
			Vertices.Reset();
			Triangles.Reset();
			Normals.Reset();
			UV0.Reset();
			Tangents.Reset();
			for (int32 J = TileJ; J <= LastJ; ++J)
			{
				for (int32 I = TileI; I <= LastI; ++I)
				{
					const double X = Field.OriginCm.X + static_cast<double>(I) * Spacing;
					const double Y = Field.OriginCm.Y + static_cast<double>(J) * Spacing;
					Vertices.Add(FVector(X, Y, SampleHeight(I, J)));
					// Smooth shading: the normal of the central-difference gradient.
					const double GX = (SampleHeight(I + 1, J) - SampleHeight(I - 1, J)) / (2.0 * Spacing);
					const double GY = (SampleHeight(I, J + 1) - SampleHeight(I, J - 1)) / (2.0 * Spacing);
					Normals.Add(FVector(-GX, -GY, 1.0).GetSafeNormal());
					Tangents.Add(FProcMeshTangent(FVector(1.0, 0.0, GX).GetSafeNormal(), false));
					UV0.Add(FVector2D(X, Y) / 100.0);  // meters (the ground material works in world space anyway)
				}
			}
			for (int32 J = 0; J < LastJ - TileJ; ++J)
			{
				for (int32 I = 0; I < LastI - TileI; ++I)
				{
					const int32 V00 = J * Width + I;
					const int32 V10 = V00 + 1;
					const int32 V01 = V00 + Width;
					const int32 V11 = V01 + 1;
					// Clockwise seen from above (X right, Y up), like the top of the engine's GenerateBoxMesh: front faces
					// point up. The split along V00 -> V11 matches FThalassaHeightField::HeightAt.
					Triangles.Append({V00, V11, V10, V00, V01, V11});
				}
			}
			Mesh->CreateMeshSection_LinearColor(Section, Vertices, Triangles, Normals, UV0, Colors, Tangents, /*bCreateCollision=*/false);
			if (Material)
			{
				Mesh->SetMaterial(Section, Material);
			}
			++Section;
		}
	}
}

int32 AThalassaTerrain::GetMeshSectionCount() const
{
	return Mesh ? Mesh->GetNumSections() : 0;
}

int32 AThalassaTerrain::GetDrawnStepCount() const
{
	return StepInstances ? StepInstances->GetInstanceCount() : 0;
}

void AThalassaTerrain::RebuildSteps()
{
	if (!StepInstances)
	{
		StepInstances = NewObject<UInstancedStaticMeshComponent>(this, TEXT("TerrainSteps"), RF_Transient);
		StepInstances->SetupAttachment(RootComponent);
		StepInstances->SetUsingAbsoluteLocation(true);
		StepInstances->SetUsingAbsoluteRotation(true);
		StepInstances->SetUsingAbsoluteScale(true);
		StepInstances->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		StepInstances->SetCanEverAffectNavigation(false);
		StepInstances->RegisterComponent();
		StepInstances->SetWorldTransform(FTransform::Identity);
	}
	StepInstances->ClearInstances();
	StepInstances->SetStaticMesh(StepMesh);
	StepInstances->SetMaterial(0, StepMaterial);
	if (!StepMesh)
	{
		return;
	}
	TArray<FTransform> Transforms;
	Transforms.Reserve(Steps.Num());
	for (const FThalassaTerrainStep& Step : Steps)
	{
		const double Depth = static_cast<double>(Step.DepthCm);
		Transforms.Add(FTransform(FRotator(0.0, static_cast<double>(Step.YawDeg), 0.0),
		                          FVector(Step.CenterCm.X, Step.CenterCm.Y, static_cast<double>(Step.TopCm) - Depth * 0.5),
		                          FVector(Step.HalfSizeCm.X / 50.0, Step.HalfSizeCm.Y / 50.0, Depth / 100.0)));
	}
	StepInstances->AddInstances(Transforms, /*bShouldReturnIndices=*/false, /*bWorldSpace=*/true);
}

AThalassaTerrain* AThalassaTerrain::Find(const UWorld* World)
{
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<AThalassaTerrain> It(World); It; ++It)
	{
		if (IsValid(*It))
		{
			return *It;
		}
	}
	return nullptr;
}

void AThalassaTerrain::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	RebuildMesh();
}

void AThalassaTerrain::PostInitializeComponents()
{
	Super::PostInitializeComponents();
	if (GetMeshSectionCount() == 0)
	{
		RebuildMesh();
	}
}

// --- ThalassaTerrain ----------------------------------------------------------------------------------------------------

namespace ThalassaTerrain
{
	FVector Lift(const UWorld* World, const FVector& GroundPoint)
	{
		const AThalassaTerrain* Terrain = AThalassaTerrain::Find(World);
		return Terrain ? Terrain->Lift(GroundPoint) : GroundPoint;
	}

	bool IntersectGround(const UWorld* World, const FVector& Origin, const FVector& Direction, FVector& OutGroundPoint)
	{
		const AThalassaTerrain* Terrain = AThalassaTerrain::Find(World);
		if (!Terrain || !Terrain->IntersectRay(Origin, Direction, OutGroundPoint))
		{
			return false;
		}
		OutGroundPoint.Z = 0.0;
		return true;
	}
}
