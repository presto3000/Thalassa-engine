#include "Presentation/ThalassaHealthBars.h"

#include "Components/InstancedStaticMeshComponent.h"

#include "Core/ThalassaSimSource.h"
#include "Core/ThalassaStats.h"
#include "Core/ThalassaTerrain.h"
#include "Presentation/ThalassaDrawnLocations.h"
#include "thalassa/sim/sim_world.hpp"

DECLARE_CYCLE_STAT(TEXT("Health bars update"), STAT_ThalassaHealthBars, STATGROUP_Thalassa);

AThalassaHealthBars::AThalassaHealthBars()
{
	PrimaryActorTick.bCanEverTick = false;  // updated by the presenter
	SetCanBeDamaged(false);

	// Mesh and material come from the Blueprint subclass (BP_ThalassaHealthBars; no asset paths in C++).
	Bars = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Bars"));
	SetRootComponent(Bars);
	Bars->SetMobility(EComponentMobility::Movable);
	Bars->SetCollisionEnabled(ECollisionEnabled::NoCollision);  // never intercepts click traces
	Bars->SetCastShadow(false);
	Bars->SetCanEverAffectNavigation(false);
	Bars->bAffectDistanceFieldLighting = false;
	Bars->NumCustomDataFloats = kCustomDataFloats;

	// Dota's bar colors: own units bright green, allies green, enemies red.
	Colors.Own = FLinearColor(0.15f, 0.9f, 0.15f);
	Colors.Ally = FLinearColor(0.05f, 0.55f, 0.08f);
	Colors.Enemy = FLinearColor(0.85f, 0.08f, 0.05f);
}

int32 AThalassaHealthBars::GetBarCount() const
{
	return Bars->GetInstanceCount();
}

const FThalassaHealthBarShape& AThalassaHealthBars::ShapeFor(EThalassaUnitKind Kind, bool bIsObstacle) const
{
	if (Kind == EThalassaUnitKind::Hero)
	{
		return HeroBar;
	}
	if (bIsObstacle || Kind == EThalassaUnitKind::Building)
	{
		return BuildingBar;
	}
	return Kind == EThalassaUnitKind::LaneCreep || Kind == EThalassaUnitKind::NeutralCreep ? CreepBar : UnitBar;
}

namespace
{
	uint64 HealthBarEntityKey(const FThalassaEntityHandle& Entity)
	{
		return (static_cast<uint64>(static_cast<uint32>(Entity.Generation)) << 32) | static_cast<uint64>(static_cast<uint32>(Entity.Index));
	}
}

float AThalassaHealthBars::GetLostHealthEnd(const FThalassaEntityHandle& Entity) const
{
	const FBarInstance* Bar = Instances.Find(HealthBarEntityKey(Entity));
	return Bar ? Bar->LostEnd : -1.0f;
}

float AThalassaHealthBars::LostHealthAt(const FBarInstance& Bar, double NowSeconds) const
{
	const double Shrinking = FMath::Max(0.0, NowSeconds - Bar.LostSince - static_cast<double>(LostHealthHoldSeconds));
	const double End = static_cast<double>(Bar.LostFrom) - Shrinking * static_cast<double>(LostHealthShrinkPerSecond);
	return FMath::Max(Bar.Health, static_cast<float>(End));
}

void AThalassaHealthBars::AnimateLostHealth(double NowSeconds)
{
	bool bAnyLeft = false;
	for (TPair<uint64, FBarInstance>& Pair : Instances)
	{
		FBarInstance& Bar = Pair.Value;
		if (Bar.LostEnd <= Bar.Health)
		{
			continue;
		}
		const float End = LostHealthAt(Bar, NowSeconds);
		if (End != Bar.LostEnd)
		{
			Bar.LostEnd = End;
			Bars->SetCustomDataValueById(Bar.Id, 1, End);
		}
		bAnyLeft |= End > Bar.Health;
	}
	bLostHealthAnimating = bAnyLeft;
}

bool AThalassaHealthBars::UpdateBars(const IThalassaSimSource* Source, const FVector& CameraLocation,
                                     const FRotator& CameraRotation, double NowSeconds,
                                     const IThalassaDrawnLocations* Drawn)
{
	const thalassa::sim::SimWorld* Sim = Source ? Source->GetPresentedSim() : nullptr;
	const uint64 SimTick = Sim ? Sim->ticks_simulated() : 0;
	const int32 ViewerPlayer = Source ? Source->GetViewerPlayerId() : -1;
	const int32 ViewerTeam = Source ? Source->GetViewerTeam() : -1;
	const int32 VisionTeam = Source ? Source->GetVisionTeam() : ThalassaSimQueries::kVisionAll;
	const uint64 DrawnVersion = Drawn ? Drawn->GetDrawnLocationsVersion() : 0;
	if (bUpdated && Sim == LastSim && SimTick == LastSimTick && Drawn == LastDrawn && DrawnVersion == LastDrawnVersion &&
	    ViewerPlayer == LastViewerPlayer &&
	    ViewerTeam == LastViewerTeam && VisionTeam == LastVisionTeam && CameraRotation.Equals(LastCameraRotation, 0.01) &&
	    CameraLocation.Equals(LastCameraLocation, 0.1))
	{
		// Nothing a bar shows changed; only the lost health may still be shrinking.
		if (bLostHealthAnimating)
		{
			AnimateLostHealth(NowSeconds);
		}
		return false;
	}
	SCOPE_CYCLE_COUNTER(STAT_ThalassaHealthBars);
	bUpdated = true;
	LastSim = Sim;
	LastSimTick = SimTick;
	LastDrawn = Drawn;
	LastDrawnVersion = DrawnVersion;
	LastViewerPlayer = ViewerPlayer;
	LastViewerTeam = ViewerTeam;
	LastVisionTeam = VisionTeam;
	LastCameraRotation = CameraRotation;
	LastCameraLocation = CameraLocation;
	++UpdateStamp;

	ThalassaSimQueries::GetHealthBars(Sim, VisionTeam, BarData);  // fog of war: only what the view's team sees
	// Every bar faces the camera: the plane's X along the camera's right, its normal (+Z) towards the camera; it grows
	// from its lower edge along the camera's up.
	const FRotationMatrix Camera(CameraRotation);
	const FQuat Facing = FRotationMatrix::MakeFromXZ(Camera.GetScaledAxis(EAxis::Y), -Camera.GetScaledAxis(EAxis::X)).ToQuat();
	const FVector CameraUp = Camera.GetScaledAxis(EAxis::Z);
	const double Mesh = static_cast<double>(MeshSize);
	const AThalassaTerrain* Terrain = AThalassaTerrain::Find(GetWorld());
	for (const FThalassaHealthBarData& Bar : BarData)
	{
		const bool bCreep = Bar.Kind == EThalassaUnitKind::LaneCreep || Bar.Kind == EThalassaUnitKind::NeutralCreep;
		const FThalassaHealthBarShape& Shape = ShapeFor(Bar.Kind, Bar.bIsObstacle);
		FVector Ground = Bar.Location;
		if (!Drawn || !Drawn->FindDrawnLocation(Bar.Entity, Ground))
		{
			Ground = Terrain ? Terrain->Lift(Bar.Location) : Bar.Location;  // the simulated location on the drawn ground
		}
		const FVector LowerEdge = Ground + FVector(0.0, 0.0, static_cast<double>(Shape.HeightAboveGround));
		const double Distance = static_cast<double>(ConstantScreenSizeDistance);
		const double Scale = Distance > 0.0 ? FVector::Dist(CameraLocation, LowerEdge) / Distance : 1.0;
		const FVector2D Size = Shape.Size * Scale;
		const FTransform Transform(Facing, LowerEdge + CameraUp * (Size.Y * 0.5), FVector(Size.X / Mesh, Size.Y / Mesh, 1.0));
		const FLinearColor Color = Colors.Choose(
			ThalassaSimQueries::GetViewerRelation(Bar.OwnerPlayer, Bar.Team, ViewerPlayer, ViewerTeam), Bar.Team);

		FBarInstance* Instance = Instances.Find(HealthBarEntityKey(Bar.Entity));
		if (!Instance)
		{
			// A new bar appears without lost health.
			Instance = &Instances.Add(HealthBarEntityKey(Bar.Entity));
			Instance->Id = Bars->AddInstanceById(Transform, /*bWorldSpace=*/true);
			Instance->LostFrom = Bar.HealthFraction;
		}
		else
		{
			// Drawn after TSR (see the class comment): no motion vectors to keep, every move is a teleport.
			Bars->UpdateInstanceTransformById(Instance->Id, Transform, /*bWorldSpace=*/true, /*bTeleport=*/true);
			if (Bar.HealthFraction < Instance->Health && (!bCreep || bCreepLostHealth))
			{
				// A hit: the white part starts where the bar ends now (a running white part keeps growing).
				Instance->LostFrom = FMath::Max(Instance->LostEnd, Instance->Health);
				Instance->LostSince = NowSeconds;
			}
		}
		Instance->UpdateStamp = UpdateStamp;
		Instance->Health = Bar.HealthFraction;
		if (bCreep && !bCreepLostHealth)
		{
			Instance->LostFrom = Bar.HealthFraction;  // no white part: the bar just drops
		}
		Instance->LostEnd = LostHealthAt(*Instance, NowSeconds);  // healing past it removes it
		bLostHealthAnimating |= Instance->LostEnd > Instance->Health;
		const float Data[kCustomDataFloats] = {Bar.HealthFraction, Instance->LostEnd, Bar.ManaFraction, Color.R, Color.G, Color.B};
		Bars->SetCustomDataById(Instance->Id, MakeArrayView(Data));
	}

	// Entities gone: their bars go.
	GoneIds.Reset();
	for (auto It = Instances.CreateIterator(); It; ++It)
	{
		if (It->Value.UpdateStamp != UpdateStamp)
		{
			GoneIds.Add(It->Value.Id);
			It.RemoveCurrent();
		}
	}
	if (GoneIds.Num() > 0)
	{
		Bars->RemoveInstancesById(GoneIds, /*bUpdateNavigation=*/false);
	}
	return true;
}
