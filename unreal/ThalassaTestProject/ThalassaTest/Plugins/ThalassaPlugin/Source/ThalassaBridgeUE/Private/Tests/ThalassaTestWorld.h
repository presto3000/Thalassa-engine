#pragma once

#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

// A bare game world for ThalassaBridgeUE automation tests (no BeginPlay, not ticked by the engine), destroyed with
// the object. Its world subsystems exist (e.g. UThalassaWorldSubsystem). Shared here because the test files are one
// unity file, where per-file copies collide.
struct FThalassaTestWorld
{
	UWorld* World = nullptr;

	explicit FThalassaTestWorld(const TCHAR* Name = TEXT("ThalassaTestWorld"))
	{
		World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld=*/false, Name);
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	}
	~FThalassaTestWorld()
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(/*bInformEngineOfWorld=*/false);
	}
	FThalassaTestWorld(const FThalassaTestWorld&) = delete;
	FThalassaTestWorld& operator=(const FThalassaTestWorld&) = delete;

	// An actor whose bounds are the box Center +- HalfExtent (a box component needs no asset).
	AActor* SpawnBox(const FVector& Center, const FVector& HalfExtent, FName Tag) const
	{
		AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(Center));
		UBoxComponent* Shape = NewObject<UBoxComponent>(Actor, TEXT("Box"));
		Shape->SetBoxExtent(HalfExtent, /*bUpdateOverlaps=*/false);
		Actor->SetRootComponent(Shape);
		Shape->RegisterComponent();
		Shape->SetWorldLocation(Center);
		Actor->Tags.Add(Tag);
		return Actor;
	}
};
