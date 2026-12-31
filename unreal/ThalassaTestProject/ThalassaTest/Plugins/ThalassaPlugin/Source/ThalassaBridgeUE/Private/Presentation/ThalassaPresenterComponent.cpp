#include "Presentation/ThalassaPresenterComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "HAL/PlatformTime.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameModeBase.h"

#include "Core/ThalassaLog.h"
#include "Core/ThalassaSimQueries.h"
#include "Core/ThalassaSimSource.h"
#include "Core/ThalassaTerrain.h"
#include "Presentation/ThalassaFogOfWar.h"
#include "Presentation/ThalassaHealthBars.h"
#include "Presentation/ThalassaUnitActor.h"
#include "thalassa/sim/sim_world.hpp"

UThalassaPresenterComponent::UThalassaPresenterComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;  // after the subsystems ran this frame's ticks
}

void UThalassaPresenterComponent::TickComponent(float DeltaTime, ELevelTick TickType,
                                                FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (IThalassaSimSource* Source = ThalassaSimSource::FindActive(GetWorld()))
	{
		Present(*Source);
	}
	else
	{
		UpdateHealthBars(nullptr);  // no simulation: no bars, no fog
		UpdateFogOfWar(nullptr);
	}
}

void UThalassaPresenterComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Visuals.Reset();  // the actors belong to the level and go with it
	HealthBars = nullptr;
	FogOfWar = nullptr;
	Super::EndPlay(EndPlayReason);
}

void UThalassaPresenterComponent::Present(IThalassaSimSource& Source)
{
	// Events first (the actors of units that died this frame still exist), then reconcile actors with the world.
	DispatchEvents(Source);
	SyncActors(Source);
	UpdateHealthBars(&Source);
	UpdateFogOfWar(&Source);
	TreeSync.Update(*GetWorld(), Source.GetPresentedSim());
}

AActor* UThalassaPresenterComponent::SpawnConfiguredActor(const TSoftClassPtr<AActor>& Class, const TCHAR* What,
                                                          bool& bUnavailable)
{
	UClass* Loaded = Class.LoadSynchronous();
	if (!Loaded)
	{
		bUnavailable = true;
		UE_LOG(LogThalassa, Warning, TEXT("Presenter: %s '%s' is unset or not loadable; not drawn"), What, *Class.ToString());
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.ObjectFlags |= RF_Transient;
	return GetWorld()->SpawnActor<AActor>(Loaded, FTransform::Identity, Params);
}

void UThalassaPresenterComponent::UpdateFogOfWar(const IThalassaSimSource* Source)
{
	if (!FogOfWar && !bFogOfWarUnavailable)
	{
		FogOfWar = Cast<AThalassaFogOfWar>(SpawnConfiguredActor(FogOfWarClass, TEXT("FogOfWarClass"), bFogOfWarUnavailable));
	}
	if (FogOfWar)
	{
		(void)FogOfWar->UpdateFog(Source, FPlatformTime::Seconds());
	}
}

void UThalassaPresenterComponent::UpdateHealthBars(const IThalassaSimSource* Source)
{
	if (!HealthBars && !bHealthBarsUnavailable)
	{
		HealthBars = Cast<AThalassaHealthBars>(SpawnConfiguredActor(HealthBarsClass, TEXT("HealthBarsClass"), bHealthBarsUnavailable));
	}
	if (!HealthBars)
	{
		return;
	}
	// The bars face the local player's camera (none: server / tests, a fixed view will do).
	const APlayerController* Player = GetWorld()->GetFirstPlayerController();
	const APlayerCameraManager* Camera = Player ? Player->PlayerCameraManager.Get() : nullptr;
	(void)HealthBars->UpdateBars(Source, Camera ? Camera->GetCameraLocation() : FVector(-1600.0, 0.0, 2770.0),
	                             Camera ? Camera->GetCameraRotation() : FRotator(-60.0, 0.0, 0.0), FPlatformTime::Seconds(),
	                             this);
}

UThalassaPresenterComponent* UThalassaPresenterComponent::FindInWorld(const UWorld* World)
{
	const AGameModeBase* GameMode = World ? World->GetAuthGameMode() : nullptr;
	return GameMode ? GameMode->FindComponentByClass<UThalassaPresenterComponent>() : nullptr;
}

AThalassaUnitActor* UThalassaPresenterComponent::FindActor(FThalassaEntityHandle Entity) const
{
	const FVisual* Visual = Visuals.Find(KeyOf(Entity));
	return Visual ? Visual->Actor.Get() : nullptr;
}

TArray<AThalassaUnitActor*> UThalassaPresenterComponent::GetVisibleActors() const
{
	TArray<AThalassaUnitActor*> Result;
	ForEachVisibleActor([&Result](AThalassaUnitActor& Actor) { Result.Add(&Actor); });
	return Result;
}

void UThalassaPresenterComponent::ForEachVisibleActor(TFunctionRef<void(AThalassaUnitActor&)> Visit) const
{
	for (const TPair<uint64, FVisual>& Pair : Visuals)
	{
		AThalassaUnitActor* Actor = Pair.Value.Actor.Get();
		if (Actor && !Pair.Value.bGone && !Actor->IsFogged())
		{
			Visit(*Actor);
		}
	}
}

void UThalassaPresenterComponent::ClearActors()
{
	for (TPair<uint64, FVisual>& Pair : Visuals)
	{
		if (AThalassaUnitActor* Actor = Pair.Value.Actor.Get())
		{
			Actor->Destroy();
		}
	}
	Visuals.Reset();
	TreeSync.Reset();  // the next match's trees are matched afresh (all standing)
}

AThalassaUnitActor* UThalassaPresenterComponent::FindDrawnActor(const FThalassaEntityHandle& Entity) const
{
	AThalassaUnitActor* Actor = FindActor(Entity);
	return Actor && !Actor->IsFogged() ? Actor : nullptr;
}

bool UThalassaPresenterComponent::FindDrawnLocation(const FThalassaEntityHandle& Entity, FVector& OutLocation) const
{
	const FVisual* Visual = Visuals.Find(KeyOf(Entity));
	const AThalassaUnitActor* Actor = Visual && !Visual->bGone ? Visual->Actor.Get() : nullptr;
	if (!Actor || Actor->IsFogged())
	{
		return false;
	}
	OutLocation = Actor->GetActorLocation();
	return true;
}

void UThalassaPresenterComponent::DispatchEvents(IThalassaSimSource& Source)
{
	// The actors still show last frame's fog here (SyncActors runs after), so a unit that died this frame counts as
	// drawn if it was; IsEventVisible also asks the vision of now.
	const thalassa::sim::SimWorld* Sim = Source.GetPresentedSim();
	const int32 VisionTeam = Source.GetVisionTeam();
	const auto IsDrawn = [this](const FThalassaEntityHandle& Entity) { return FindDrawnActor(Entity) != nullptr; };
	const AThalassaTerrain* Terrain = AThalassaTerrain::Find(GetWorld());
	for (FThalassaSimEvent Event : Source.DrainPresentationEvents())
	{
		if (Terrain)
		{
			Event.Location = Terrain->Lift(Event.Location);  // effects and listeners get the point on the drawn ground
		}
		if (ThalassaSimQueries::IsEventVisible(Sim, Event, VisionTeam, IsDrawn))
		{
			// Hooks only on actors the view shows (an attack from the fog animates the victim, not the attacker).
			AThalassaUnitActor::DispatchSimEvent(Event, FindDrawnActor(Event.Source), FindDrawnActor(Event.Target));
			if (Event.Type == EThalassaSimEventType::ProjectileHit)
			{
				if (AThalassaUnitActor* Projectile = FindDrawnActor(Event.Projectile))
				{
					Projectile->PresentProjectileHit(Event);  // its impact, before it is retired below
				}
			}
			OnSimEvent.Broadcast(Event);
		}

		// The authoritative end of an entity's life: retire its actor now if the drawn world already lost it.
		const FThalassaEntityHandle* Ended = nullptr;
		if (Event.Type == EThalassaSimEventType::UnitDied)
		{
			Ended = &Event.Target;
		}
		else if (Event.Type == EThalassaSimEventType::ProjectileHit)
		{
			Ended = &Event.Projectile;
		}
		if (Ended)
		{
			const uint64 Key = KeyOf(*Ended);
			const FVisual* Visual = Visuals.Find(Key);
			if (Visual && Visual->bGone)
			{
				RetireVisual(Key);
			}
		}
	}
}

AThalassaUnitActor* UThalassaPresenterComponent::SpawnActorFor(IThalassaSimSource& Source, const FThalassaEntityHandle& Entity)
{
	const thalassa::sim::SimWorld* Sim = Source.GetPresentedSim();
	const FThalassaEntityInfo Info = ThalassaSimQueries::GetEntityInfo(Sim, Entity);

	const TSubclassOf<AThalassaUnitActor> Class = Info.bIsProjectile      ? ResolveProjectileClass(Sim, Info)
	                                              : Info.bIsGroundItem    ? ResolveGroundItemClass()
	                                              : Info.bIsRune          ? ResolveRuneClass()
	                                              : Info.bIsResourceField ? ResolveResourceFieldClass()
	                                                                      : ResolveActorClass(Info.DefId);
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	FTransform Transform = ThalassaSimQueries::GetTransform(Sim, Entity);
	Transform.SetLocation(ThalassaTerrain::Lift(GetWorld(), Transform.GetLocation()));
	AThalassaUnitActor* Actor = GetWorld()->SpawnActor<AThalassaUnitActor>(Class, Transform, Params);
	if (!Actor)
	{
		return nullptr;
	}

	Actor->InitializeFromInfo(Info, Source.GetViewerPlayerId(), Source.GetViewerTeam());
	return Actor;
}

TSubclassOf<AThalassaUnitActor> UThalassaPresenterComponent::ResolveProjectileClass(const thalassa::sim::SimWorld* Sim,
                                                                                     const FThalassaEntityInfo& Info)
{
	// The shooter's look decides (a Wizard fires magic bolts); its class is already resolved and loaded, since the
	// shooter is drawn. A shooter that is gone, or a look without a ProjectileClass: the default look.
	const int32 SourceDefId = ThalassaSimQueries::GetDefId(Sim, Info.ProjectileSource);
	const TSubclassOf<AThalassaUnitActor> SourceClass = SourceDefId != 0 ? ResolveActorClass(SourceDefId) : nullptr;
	const AThalassaUnitActor* SourceLook = SourceClass ? SourceClass->GetDefaultObject<AThalassaUnitActor>() : nullptr;
	return SourceLook && SourceLook->ProjectileClass ? SourceLook->ProjectileClass : ResolveActorClass(0);
}

TSubclassOf<AThalassaUnitActor> UThalassaPresenterComponent::ResolveActorClass(int32 UnitDefId)
{
	if (const TSubclassOf<AThalassaUnitActor>* Known = ResolvedActorClasses.Find(UnitDefId))
	{
		return *Known;
	}
	TSubclassOf<AThalassaUnitActor> Class;
	const FThalassaUnitActorClass* Entry = UnitDefId != 0
		? UnitActorClasses.FindByPredicate([UnitDefId](const FThalassaUnitActorClass& E) { return E.UnitDefId == UnitDefId; })
		: nullptr;
	if (Entry)
	{
		Class = Entry->ActorClass.LoadSynchronous();
		if (!Class)
		{
			UE_LOG(LogThalassa, Warning, TEXT("Presenter: the actor class '%s' of UnitDef %d is unset or not loadable; using UnitActorClass"),
			       *Entry->ActorClass.ToString(), UnitDefId);
		}
	}
	if (!Class)
	{
		Class = ResolveDefaultActorClass();
	}
	ResolvedActorClasses.Add(UnitDefId, Class);
	return Class;
}

TSubclassOf<AThalassaUnitActor> UThalassaPresenterComponent::ResolveResourceFieldClass()
{
	if (!ResolvedResourceFieldClass)
	{
		ResolvedResourceFieldClass = ResourceFieldActorClass.LoadSynchronous();
		if (!ResolvedResourceFieldClass)
		{
			UE_LOG(LogThalassa, Warning, TEXT("Presenter: ResourceFieldActorClass '%s' is unset or not loadable; using UnitActorClass"),
			       *ResourceFieldActorClass.ToString());
			ResolvedResourceFieldClass = ResolveDefaultActorClass();
		}
	}
	return ResolvedResourceFieldClass;
}

TSubclassOf<AThalassaUnitActor> UThalassaPresenterComponent::ResolveRuneClass()
{
	if (!ResolvedRuneClass)
	{
		ResolvedRuneClass = RuneActorClass.LoadSynchronous();
		if (!ResolvedRuneClass)
		{
			UE_LOG(LogThalassa, Warning, TEXT("Presenter: RuneActorClass '%s' is unset or not loadable; using UnitActorClass"),
			       *RuneActorClass.ToString());
			ResolvedRuneClass = ResolveDefaultActorClass();
		}
	}
	return ResolvedRuneClass;
}

TSubclassOf<AThalassaUnitActor> UThalassaPresenterComponent::ResolveGroundItemClass()
{
	if (!ResolvedGroundItemClass)
	{
		ResolvedGroundItemClass = GroundItemActorClass.LoadSynchronous();
		if (!ResolvedGroundItemClass)
		{
			UE_LOG(LogThalassa, Warning, TEXT("Presenter: GroundItemActorClass '%s' is unset or not loadable; using UnitActorClass"),
			       *GroundItemActorClass.ToString());
			ResolvedGroundItemClass = ResolveDefaultActorClass();
		}
	}
	return ResolvedGroundItemClass;
}

TSubclassOf<AThalassaUnitActor> UThalassaPresenterComponent::ResolveDefaultActorClass()
{
	// LoadSynchronous returns the loaded class directly once it is in memory (every spawn after the first).
	if (UClass* Loaded = UnitActorClass.LoadSynchronous())
	{
		return Loaded;
	}
	if (!bWarnedNoActorClass)
	{
		bWarnedNoActorClass = true;
		UE_LOG(LogThalassa, Warning, TEXT("Presenter: UnitActorClass '%s' is unset or not loadable; drawing plain AThalassaUnitActor (no mesh)"),
		       *UnitActorClass.ToString());
	}
	return AThalassaUnitActor::StaticClass();
}

void UThalassaPresenterComponent::SyncActors(IThalassaSimSource& Source)
{
	const thalassa::sim::SimWorld* Sim = Source.GetPresentedSim();
	const int32 VisionTeam = Source.GetVisionTeam();
	const double Now = GetWorld()->GetTimeSeconds();
	const FMotionFrame Frame = BeginMotionFrame(Source);
	TSet<uint64> Seen;

	for (const FThalassaEntityHandle& Entity : ThalassaSimQueries::GetAllEntities(Sim))
	{
		const uint64 Key = KeyOf(Entity);
		Seen.Add(Key);
		const bool bVisible = ThalassaSimQueries::IsVisibleToTeam(Sim, Entity, VisionTeam);

		FVisual* Visual = Visuals.Find(Key);
		if (!Visual || !Visual->Actor.IsValid())
		{
			if (!bVisible)
			{
				continue;  // no actor until the view's team first sees the entity
			}
			FVisual NewVisual;
			NewVisual.Actor = SpawnActorFor(Source, Entity);
			Visual = &Visuals.Add(Key, NewVisual);
			++DrawnVersion;
		}
		if (AThalassaUnitActor* Actor = Visual->Actor.Get())
		{
			if (Visual->bGone)
			{
				Actor->SetActorHiddenInGame(Actor->IsFogged());  // back again (replay seek / restart)
				Visual->bSampled = false;
			}
			if (Actor->IsFogged() != !bVisible)
			{
				Actor->SetFogged(!bVisible);
				++DrawnVersion;
			}
			if (bVisible)
			{
				PresentMotion(*Visual, *Actor, Sim, Entity, Frame);
			}
			else
			{
				Visual->bSampled = false;  // fogged: stays where last seen; seen again, it is drawn where it is
			}
		}
		Visual->bGone = false;
	}

	TArray<uint64> ToRetire;
	for (TPair<uint64, FVisual>& Pair : Visuals)
	{
		if (Seen.Contains(Pair.Key))
		{
			continue;
		}
		FVisual& Visual = Pair.Value;
		if (!Visual.bGone)
		{
			Visual.bGone = true;
			Visual.GoneAtSeconds = Now;
			AThalassaUnitActor* Actor = Visual.Actor.Get();
			if (Actor && !Actor->ShowsCorpse())
			{
				Actor->SetActorHiddenInGame(true);
			}
		}
		if (Now - Visual.GoneAtSeconds >= static_cast<double>(GoneGraceSeconds))
		{
			ToRetire.Add(Pair.Key);
		}
	}
	for (const uint64 Key : ToRetire)
	{
		RetireVisual(Key);
	}
}

UThalassaPresenterComponent::FMotionFrame UThalassaPresenterComponent::BeginMotionFrame(const IThalassaSimSource& Source)
{
	const thalassa::sim::SimWorld* Sim = Source.GetPresentedSim();
	FMotionFrame Frame;
	Frame.Terrain = AThalassaTerrain::Find(GetWorld());
	if (!Sim)
	{
		LastMotionSim = nullptr;
		return Frame;
	}
	Frame.Tick = Sim->ticks_simulated();
	Frame.Alpha = FMath::Clamp(static_cast<double>(Source.GetTickAlpha()), 0.0, 1.0);
	Frame.TickSeconds = static_cast<double>(Sim->tick_duration_seconds());
	Frame.bContinuous = Sim == LastMotionSim && Frame.Tick >= LastMotionTick && Frame.Tick - LastMotionTick <= kMaxInterpolatedTicks;

	// The drawn moment in simulated time; turning advances with it (stops with a pause, speeds up with a fast replay).
	const double DrawnSeconds = (static_cast<double>(Frame.Tick) - 1.0 + Frame.Alpha) * Frame.TickSeconds;
	Frame.DeltaSeconds = Frame.bContinuous ? FMath::Max(DrawnSeconds - LastDrawnSeconds, 0.0) : 0.0;
	LastMotionSim = Sim;
	LastMotionTick = Frame.Tick;
	LastDrawnSeconds = DrawnSeconds;
	return Frame;
}

void UThalassaPresenterComponent::PresentMotion(FVisual& Visual, AThalassaUnitActor& Actor, const thalassa::sim::SimWorld* Sim,
                                                const FThalassaEntityHandle& Entity, const FMotionFrame& Frame)
{
	FVector Location;
	FVector Velocity;
	(void)ThalassaSimQueries::GetMotion(Sim, Entity, Location, Velocity);

	const bool bFollow = Frame.bContinuous && Visual.bSampled && Frame.Tick >= Visual.SampledTick &&
	                     Frame.Tick - Visual.SampledTick <= kMaxInterpolatedTicks;
	if (!bFollow)
	{
		Visual.Previous = Location;  // a jump: drawn where it is now
	}
	else if (Frame.Tick == Visual.SampledTick + 1)
	{
		Visual.Previous = Visual.Current;  // the common case: exactly the last tick's location
	}
	else if (Frame.Tick > Visual.SampledTick)
	{
		// Several ticks in one frame: the tick before the last one was never seen here; its location is about one
		// tick of the current velocity back (exact for plain walking; crowd pushes of that tick are not in it).
		Visual.Previous = Location - Velocity * Frame.TickSeconds;
	}
	// Same tick as the last frame: Previous stays (a network correction may still move Current).
	Visual.Current = Location;
	Visual.SampledTick = Frame.Tick;
	Visual.bSampled = true;

	// Interpolated on the simulation's flat ground, then lifted onto the drawn terrain.
	FVector Drawn = FMath::Lerp(Visual.Previous, Visual.Current, Frame.Alpha);
	if (Frame.Terrain)
	{
		FVector Target;
		if (Actor.bIsProjectile && ThalassaSimQueries::GetProjectileTarget(Sim, Entity, Target))
		{
			// A shot from the high ground does not drop at the cliff: it goes from the shooter's ground height over to
			// its target's, by the share of the way it has flown.
			if (!Visual.bLaunchKnown)
			{
				Visual.bLaunchKnown = true;
				Visual.LaunchGround = Drawn;
				Visual.LaunchHeight = Frame.Terrain->Field.HeightAt(Drawn.X, Drawn.Y);
			}
			const double Flown = FVector::Dist2D(Visual.LaunchGround, Drawn);
			const double Left = FVector::Dist2D(Drawn, Target);
			const double Share = Flown + Left > 0.0 ? Flown / (Flown + Left) : 1.0;
			Drawn.Z += FMath::Lerp(Visual.LaunchHeight, Frame.Terrain->Field.HeightAt(Target.X, Target.Y), Share);
		}
		else
		{
			const double Ground = Frame.Terrain->GroundAt(Drawn.X, Drawn.Y);
			Visual.GroundHeight = !bFollow || !Visual.bGroundKnown || GroundFollowSpeed <= 0.0f
				? Ground
				: FMath::FInterpTo(Visual.GroundHeight, Ground, Frame.DeltaSeconds, static_cast<double>(GroundFollowSpeed));
			Visual.bGroundKnown = true;
			Drawn.Z += Visual.GroundHeight;
		}
	}
	if (Drawn != Actor.GetActorLocation())
	{
		++DrawnVersion;  // health bars follow
	}
	Actor.PresentMotion(Drawn, Velocity, Frame.DeltaSeconds, /*bSnap=*/!bFollow);
}

void UThalassaPresenterComponent::RetireVisual(uint64 Key)
{
	if (const FVisual* Visual = Visuals.Find(Key))
	{
		if (AThalassaUnitActor* Actor = Visual->Actor.Get())
		{
			if (!Actor->ShowsCorpse())
			{
				const float LingerSeconds = Actor->BeginRetire();
				if (LingerSeconds > 0.0f)
				{
					Actor->SetLifeSpan(LingerSeconds);  // e.g. a projectile's trail fades out where it hit
				}
				else
				{
					Actor->Destroy();
				}
			}
			else
			{
				Actor->SetLifeSpan(FMath::Max(Actor->CorpseSeconds, UE_KINDA_SMALL_NUMBER));  // let a death animation play out
			}
		}
		Visuals.Remove(Key);
	}
}
