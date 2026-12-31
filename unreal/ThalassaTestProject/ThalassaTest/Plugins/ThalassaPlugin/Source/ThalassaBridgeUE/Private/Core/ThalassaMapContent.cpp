#include "Core/ThalassaMapContent.h"

#include "Components/ArrowComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"

#include "Core/ThalassaConversions.h"
#include "Core/ThalassaLog.h"
#include "thalassa/bridge/bridge.hpp"

AThalassaMapMarker::AThalassaMapMarker()
{
	PrimaryActorTick.bCanEverTick = false;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
#if WITH_EDITORONLY_DATA
	Arrow = CreateEditorOnlyDefaultSubobject<UArrowComponent>(TEXT("Arrow"));
	if (Arrow)
	{
		Arrow->SetupAttachment(Root);
		Arrow->ArrowSize = 3.0f;
		Arrow->SetRelativeRotation(FRotator(90.0f, 0.0f, 0.0f));  // points up: easy to spot from the top-down camera
	}
#endif
}

AThalassaLanePath::AThalassaLanePath()
{
	PrimaryActorTick.bCanEverTick = false;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
}

TArray<FVector> AThalassaLanePath::GetWorldPoints() const
{
	TArray<FVector> Out;
	Out.Reserve(Points.Num());
	const FTransform& Transform = GetActorTransform();
	for (const FVector& Local : Points)
	{
		FVector World = Transform.TransformPosition(Local);
		World.Z = 0.0;
		Out.Add(World);
	}
	return Out;
}

FVector FThalassaMapContent::GetHeroStart(int32 Team, bool& bOutFound) const
{
	for (const AThalassaMapMarker* Marker : Markers)
	{
		if (Marker->Kind == EThalassaMapMarkerKind::HeroStart && Marker->Team == Team)
		{
			bOutFound = true;
			FVector Location = Marker->GetActorLocation();
			Location.Z = 0.0;
			return Location;
		}
	}
	bOutFound = false;
	return FVector::ZeroVector;
}

const AThalassaLanePath* FThalassaMapContent::FindLane(int32 Team, FName Lane) const
{
	for (const AThalassaLanePath* Path : Lanes)
	{
		if (Path->Team == Team && Path->Lane == Lane)
		{
			return Path;
		}
	}
	return nullptr;
}

FThalassaMapContent CollectThalassaMapContent(const UWorld& World, FName TreeTag)
{
	FThalassaMapContent Content;
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		const AActor* Actor = *It;
		if (const AThalassaMapMarker* Marker = Cast<AThalassaMapMarker>(Actor))
		{
			Content.Markers.Add(Marker);
		}
		else if (const AThalassaLanePath* Lane = Cast<AThalassaLanePath>(Actor))
		{
			Content.Lanes.Add(Lane);
		}
		else if (Actor->ActorHasTag(TreeTag))
		{
			TInlineComponentArray<const UInstancedStaticMeshComponent*> Instanced(Actor);
			for (const UInstancedStaticMeshComponent* Component : Instanced)
			{
				const int32 Count = Component->GetInstanceCount();
				for (int32 Index = 0; Index < Count; ++Index)
				{
					FTransform Transform;
					if (Component->GetInstanceTransform(Index, Transform, /*bWorldSpace=*/true))
					{
						Content.Trees.Add(FVector(Transform.GetLocation().X, Transform.GetLocation().Y, 0.0));
					}
				}
			}
		}
	}
	// Actor iteration order is an engine detail: sort, so the same level always spawns the same match.
	Content.Markers.Sort([](const AThalassaMapMarker& A, const AThalassaMapMarker& B) { return A.GetFName().LexicalLess(B.GetFName()); });
	Content.Lanes.Sort([](const AThalassaLanePath& A, const AThalassaLanePath& B) { return A.GetFName().LexicalLess(B.GetFName()); });
	Content.Trees.Sort([](const FVector& A, const FVector& B) { return A.X != B.X ? A.X < B.X : A.Y < B.Y; });
	return Content;
}

thalassa::sim::MapDef ToThalassaMapDef(const FThalassaMapContent& Content, float TreeRadiusCm,
                                       TArray<const AThalassaMapMarker*>* OutUnitMarkers)
{
	const auto OnGround = [](FVector Location)
	{
		Location.Z = 0.0;
		return ThalassaConvert::ToSim(Location);
	};
	thalassa::sim::MapDef Map;
	Map.tree_radius = thalassa::bridge::unreal_units_to_meters(static_cast<double>(TreeRadiusCm));
	Map.trees.reserve(static_cast<size_t>(Content.Trees.Num()));
	for (const FVector& Tree : Content.Trees)
	{
		Map.trees.push_back(OnGround(Tree));
	}
	TMap<const AThalassaMapMarker*, uint32> UnitIndex;
	TArray<const AThalassaMapMarker*> UnitMarkers;
	for (const AThalassaMapMarker* Marker : Content.Markers)
	{
		if (Marker->Kind == EThalassaMapMarkerKind::Unit)
		{
			UnitIndex.Add(Marker, static_cast<uint32>(Map.units.size()));
			UnitMarkers.Add(Marker);
			thalassa::sim::MapUnit Unit;
			Unit.unit_def = static_cast<std::uint32_t>(FMath::Max(Marker->UnitDefId, 0));
			Unit.position = OnGround(Marker->GetActorLocation());
			Unit.team = Marker->Team;
			Unit.protected_while_all_stand = Marker->bProtectedWhileAllStand;
			Map.units.push_back(Unit);
		}
	}
	for (const AThalassaMapMarker* Marker : Content.Markers)
	{
		const uint32* Index = UnitIndex.Find(Marker);
		switch (Marker->Kind)
		{
		case EThalassaMapMarkerKind::Unit:
			for (const TObjectPtr<AThalassaMapMarker>& Protector : Marker->ProtectedBy)
			{
				if (const uint32* ProtectorIndex = UnitIndex.Find(Protector.Get()))
				{
					Map.units[*Index].protected_by.push_back(*ProtectorIndex);
				}
				else
				{
					UE_LOG(LogThalassa, Warning, TEXT("Map content: %s is protected by %s, which is not a unit marker"),
					       *Marker->GetName(), Protector ? *Protector->GetName() : TEXT("(none)"));
				}
			}
			break;
		case EThalassaMapMarkerKind::HeroStart:
			Map.hero_starts.push_back({Marker->Team, OnGround(Marker->GetActorLocation())});
			break;
		case EThalassaMapMarkerKind::Shop:
			Map.shops.push_back({OnGround(Marker->GetActorLocation()), static_cast<std::uint32_t>(FMath::Max(Marker->ShopKinds, 0)),
			                     thalassa::bridge::unreal_units_to_meters(static_cast<double>(Marker->ShopRadiusCm)), Marker->Team});
			break;
		case EThalassaMapMarkerKind::Camp:
			Map.camps.push_back({static_cast<std::uint32_t>(FMath::Max(Marker->CampDefId, 0)), OnGround(Marker->GetActorLocation()),
			                     thalassa::bridge::unreal_units_to_meters(static_cast<double>(Marker->CampRadiusCm))});
			break;
		case EThalassaMapMarkerKind::Resource:
		{
			thalassa::sim::MapResource Field;
			Field.position = OnGround(Marker->GetActorLocation());
			Field.kind = static_cast<std::uint32_t>(FMath::Max(Marker->ResourceKind, 0));
			Field.amount = static_cast<std::uint32_t>(FMath::Max(Marker->ResourceAmount, 0));
			Field.half_x = thalassa::bridge::unreal_units_to_meters(Marker->ResourceHalfExtentCm.X);
			Field.half_y = thalassa::bridge::unreal_units_to_meters(Marker->ResourceHalfExtentCm.Y);
			Map.resources.push_back(Field);
			break;
		}
		case EThalassaMapMarkerKind::RuneSpot:
			Map.rune_spots.push_back({OnGround(Marker->GetActorLocation()), static_cast<std::uint32_t>(FMath::Max(Marker->RuneSpotKind, 0))});
			break;
		}
	}
	for (const AThalassaLanePath* Path : Content.Lanes)
	{
		thalassa::sim::MapLane Lane;
		Lane.team = Path->Team;
		Lane.wave_def = static_cast<std::uint32_t>(FMath::Max(Path->WaveDefId, 0));
		for (const FVector& Point : Path->GetWorldPoints())
		{
			Lane.points.push_back(ThalassaConvert::ToSim(Point));
		}
		Map.lanes.push_back(MoveTemp(Lane));
	}
	if (OutUnitMarkers)
	{
		*OutUnitMarkers = MoveTemp(UnitMarkers);
	}
	return Map;
}
