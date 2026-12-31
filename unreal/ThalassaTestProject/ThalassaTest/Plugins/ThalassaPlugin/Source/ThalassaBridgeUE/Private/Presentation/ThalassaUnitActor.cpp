#include "Presentation/ThalassaUnitActor.h"

#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "TimerManager.h"

#include "Core/ThalassaSimSource.h"
#include "Presentation/ThalassaMinimapIconComponent.h"

#include "thalassa/sim/abilities.hpp"

namespace ThalassaAbilityFx
{
	constexpr float kAuraCheckSeconds = 0.25f;  // how often auras look whether their modifier is still on the unit
}

AThalassaUnitActor::AThalassaUnitActor()
{
	PrimaryActorTick.bCanEverTick = false;  // this actor is driven externally (see the owning game mode's Tick)

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	// Components only; meshes and materials are assigned in the Blueprint subclass (no asset paths in C++).
	BodyMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BodyMesh"));
	BodyMesh->SetupAttachment(Root);
	BodyMesh->SetWorldScale3D(FVector(0.5f, 0.5f, 0.5f));
	BodyMesh->SetRelativeLocation(FVector(0.0f, 0.0f, 25.0f));  // half the scaled cube's height, so it sits on the ground, not buried in it

	SelectionRing = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SelectionRing"));
	SelectionRing->SetupAttachment(Root);
	SelectionRing->SetVisibility(false);
	SelectionRing->SetCollisionEnabled(ECollisionEnabled::NoCollision);  // never intercepts click traces itself
}

UMaterialInterface* FThalassaRelationMaterials::Choose(const FThalassaEntityInfo& Info, int32 ViewerPlayerId,
                                                       int32 ViewerTeam) const
{
	switch (ThalassaSimQueries::GetViewerRelation(Info.OwnerPlayer, Info.Team, ViewerPlayerId, ViewerTeam))
	{
	case EThalassaViewerRelation::Own: return Own;
	case EThalassaViewerRelation::Ally: return Ally;
	case EThalassaViewerRelation::Enemy: return Enemy;
	case EThalassaViewerRelation::ObservedTeam: return Teams.IsValidIndex(Info.Team) ? Teams[Info.Team].Get() : Neutral.Get();
	case EThalassaViewerRelation::Neutral: break;
	}
	return Neutral;
}

UMaterialInterface* AThalassaUnitActor::ChooseBodyMaterial(const FThalassaEntityInfo& Info, int32 ViewerPlayerId,
                                                           int32 ViewerTeam) const
{
	return Info.bIsProjectile ? ProjectileMaterial.Get() : BodyMaterials.Choose(Info, ViewerPlayerId, ViewerTeam);
}

UMaterialInterface* AThalassaUnitActor::ChooseSelectionMaterial(const FThalassaEntityInfo& Info, int32 ViewerPlayerId,
                                                                int32 ViewerTeam) const
{
	return SelectionMaterials.Choose(Info, ViewerPlayerId, ViewerTeam);
}

void AThalassaUnitActor::InitializeFromInfo(const FThalassaEntityInfo& Info, int32 ViewerPlayerId, int32 ViewerTeam)
{
	EntityHandle = Info.Entity;
	UMaterialInterface* BodyMaterial = ChooseBodyMaterial(Info, ViewerPlayerId, ViewerTeam);
	if (BodyMaterial && BodyMesh)
	{
		BodyMesh->SetMaterial(0, BodyMaterial);
	}
	UMaterialInterface* RingMaterial = ChooseSelectionMaterial(Info, ViewerPlayerId, ViewerTeam);
	if (RingMaterial && SelectionRing)
	{
		SelectionRing->SetMaterial(0, RingMaterial);
	}
	UnitDefId = Info.DefId;
	bIsProjectile = Info.bIsProjectile;
	bIsGroundItem = Info.bIsGroundItem;
	bIsRune = Info.bIsRune;
	UnitKind = Info.Kind;
	if (bIsProjectile && BodyMesh)
	{
		BodyMesh->SetRelativeScale3D(FVector(0.15f, 0.15f, 0.15f));
		BodyMesh->SetRelativeLocation(FVector(0.0f, 0.0f, 80.0f));  // flies at roughly chest height
		BodyMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);  // never picked by clicks
	}
	else if (Info.Kind == EThalassaUnitKind::Hero && BodyMesh)
	{
		BodyMesh->SetRelativeScale3D(FVector(0.6f, 0.6f, 0.9f));  // heroes stand out from creeps
		BodyMesh->SetRelativeLocation(FVector(0.0f, 0.0f, 45.0f));
	}
	NativeOnPresented(Info);
	OnPresented(Info);
}

void AThalassaUnitActor::PostInitializeComponents()
{
	Super::PostInitializeComponents();
	MinimapIcon = FindComponentByClass<UThalassaMinimapIconComponent>();
}

void AThalassaUnitActor::SetSelected(bool bInSelected)
{
	bSelected = bInSelected;
	if (SelectionRing)
	{
		SelectionRing->SetVisibility(bSelected);
	}
}

void AThalassaUnitActor::ForEachOutlineMesh(TFunctionRef<void(UMeshComponent&)> Visit) const
{
	TInlineComponentArray<UMeshComponent*> Meshes(this);
	for (UMeshComponent* Mesh : Meshes)
	{
		if (Mesh && Mesh != SelectionRing)
		{
			Visit(*Mesh);
		}
	}
}

void AThalassaUnitActor::SetOutlined(bool bInOutlined, int32 StencilValue)
{
	bOutlined = bInOutlined;
	ForEachOutlineMesh([bInOutlined, StencilValue](UMeshComponent& Mesh)
	{
		Mesh.SetCustomDepthStencilValue(StencilValue);
		Mesh.SetRenderCustomDepth(bInOutlined);
	});
}

FBox AThalassaUnitActor::GetOutlineBounds() const
{
	FBox Bounds(ForceInit);
	ForEachOutlineMesh([&Bounds](UMeshComponent& Mesh)
	{
		if (Mesh.IsRegistered())
		{
			Bounds += Mesh.Bounds.GetBox();
		}
	});
	return Bounds;
}

double AThalassaUnitActor::GetSelectionRadius() const
{
	// Bounds are kept up to date while the ring is hidden (they follow the transform, not the visibility).
	if (SelectionRing && SelectionRing->GetStaticMesh())
	{
		return FMath::Max(SelectionRing->Bounds.BoxExtent.X, SelectionRing->Bounds.BoxExtent.Y);
	}
	return static_cast<double>(FallbackSelectionRadius);
}

void AThalassaUnitActor::FaceWhileStanding(const AThalassaUnitActor* Target, const FVector& Point)
{
	FacingActor = Target;
	FacingPoint = Point;
	bHasFacingPoint = Target == nullptr;
}

void AThalassaUnitActor::PresentMotion(const FVector& Location, const FVector& Velocity, double DeltaSeconds, bool bSnap)
{
	FVector Heading = Velocity;
	if (!FVector2D(Velocity).IsNearlyZero())
	{
		FacingActor.Reset();  // walking: face the way; a later stop does not turn back to an old target
		bHasFacingPoint = false;
	}
	else if (const AThalassaUnitActor* Target = FacingActor.Get())
	{
		Heading = Target->GetActorLocation() - Location;
	}
	else if (bHasFacingPoint)
	{
		Heading = FacingPoint - Location;
	}

	double Yaw = GetActorRotation().Yaw;
	if (!FVector2D(Heading).IsNearlyZero())
	{
		const double Target = FMath::RadiansToDegrees(FMath::Atan2(Heading.Y, Heading.X));
		const double Rate = static_cast<double>(TurnRateDegreesPerSecond);
		if (bSnap || bIsProjectile || !(Rate > 0.0))
		{
			Yaw = Target;
		}
		else
		{
			// The shorter way round, at most Rate * DeltaSeconds this frame.
			const double Turn = FMath::FindDeltaAngleDegrees(Yaw, Target);
			const double MaxTurn = Rate * FMath::Max(DeltaSeconds, 0.0);
			Yaw += FMath::Clamp(Turn, -MaxTurn, MaxTurn);
		}
	}
	SetActorLocationAndRotation(Location, FRotator(0.0, FRotator::NormalizeAxis(Yaw), 0.0));
	NativeOnMotion(Velocity, DeltaSeconds);
}

void AThalassaUnitActor::SetFogged(bool bInFogged)
{
	if (bFogged == bInFogged)
	{
		return;
	}
	bFogged = bInFogged;
	SetActorHiddenInGame(bFogged);
	SetActorEnableCollision(!bFogged);  // an unseen unit must not catch clicks meant for the ground or a unit behind it
	OnFogChanged(bFogged);
}

void AThalassaUnitActor::DispatchSimEvent(const FThalassaSimEvent& Event, AThalassaUnitActor* SourceActor,
                                          AThalassaUnitActor* TargetActor)
{
	if (SourceActor)
	{
		SourceActor->NativeOnSimEvent(Event, /*bIsSource=*/true, TargetActor);
	}
	if (TargetActor)  // also when it is the Source too (a unit killing itself is the source and the victim)
	{
		TargetActor->NativeOnSimEvent(Event, /*bIsSource=*/false, SourceActor);
	}

	switch (Event.Type)
	{
	case EThalassaSimEventType::AttackStarted:
		if (SourceActor)
		{
			if (TargetActor)  // the event's Location is the attacker's own position: nothing to face without a target
			{
				SourceActor->FaceWhileStanding(TargetActor, FVector::ZeroVector);
			}
			SourceActor->OnAttackStarted(TargetActor, Event.Value, Event.Value2);
		}
		break;
	case EThalassaSimEventType::AttackCancelled:
		if (SourceActor) SourceActor->OnAttackCancelled();
		break;
	case EThalassaSimEventType::MeleeHit:
		if (SourceActor) SourceActor->OnMeleeHit(TargetActor, Event.Value);
		break;
	case EThalassaSimEventType::ProjectileLaunched:
		if (SourceActor) SourceActor->OnProjectileLaunched(TargetActor, Event.Value);
		break;
	case EThalassaSimEventType::ProjectileHit:
		if (TargetActor) TargetActor->OnHitByProjectile(Event.Value);
		break;
	case EThalassaSimEventType::UnitDied:
		if (TargetActor)
		{
			TargetActor->StopWindUpEffects();
			TargetActor->bDied = true;
			TargetActor->OnDied(SourceActor, Event.Value > 0.5f);
		}
		break;
	case EThalassaSimEventType::CastStarted:
		if (SourceActor)
		{
			SourceActor->FaceWhileStanding(TargetActor, Event.Location);  // turns during the wind-up, like Dota
			SourceActor->StopWindUpEffects();  // a new wind-up replaces one still showing
			SourceActor->PlayAbilityEffects(static_cast<int32>(Event.Value), EThalassaAbilityEffectMoment::CastStart, Event,
			                                TargetActor);
		}
		break;
	case EThalassaSimEventType::AbilityCast:
		if (SourceActor)
		{
			SourceActor->FaceWhileStanding(TargetActor, Event.Location);  // a no-target cast is centered on the caster: no turn
			SourceActor->StopWindUpEffects();  // the wind-up is over: the cast's own effects take over
			SourceActor->PlayAbilityEffects(static_cast<int32>(Event.Value), EThalassaAbilityEffectMoment::Cast, Event,
			                                TargetActor);
			SourceActor->OnAbilityCast(static_cast<int32>(Event.Value), TargetActor, Event.Location);
		}
		break;
	case EThalassaSimEventType::AbilityImpact:
		if (SourceActor)
		{
			SourceActor->PlayAbilityEffects(static_cast<int32>(Event.Value), EThalassaAbilityEffectMoment::Landing, Event,
			                                TargetActor);
		}
		break;
	case EThalassaSimEventType::AbilityFailed:
		// Only an interrupted cast point ends the wind-up: a refused new command leaves the cast in progress going.
		if (SourceActor && static_cast<int32>(Event.Value) == static_cast<int32>(thalassa::sim::CastResult::Interrupted))
		{
			SourceActor->StopWindUpEffects();
		}
		break;
	case EThalassaSimEventType::LevelUp:
		if (TargetActor) TargetActor->OnLevelUp(static_cast<int32>(Event.Value));
		break;
	default:
		break;
	}
}

USceneComponent* AThalassaUnitActor::GetEffectAttachComponent() const
{
	return BodyMesh ? static_cast<USceneComponent*>(BodyMesh) : GetRootComponent();
}

void AThalassaUnitActor::PlayAbilityEffects(int32 AbilityId, EThalassaAbilityEffectMoment Moment,
                                            const FThalassaSimEvent& Event, const AThalassaUnitActor* Target)
{
	const FThalassaAbilityEffects* Entry = AbilityEffects.Find(AbilityId);
	UWorld* World = GetWorld();
	if (!Entry || !World || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	for (const FThalassaAbilityEffect& Effect : Entry->Effects)
	{
		if (!Effect.System || Effect.Moment != Moment)
		{
			continue;
		}
		++PlayedEffects;
		const FVector Scale(Effect.Scale);
		UNiagaraComponent* Spawned = nullptr;
		if (Effect.Place == EThalassaAbilityEffectPlace::Body)
		{
			USceneComponent* AttachTo = GetEffectAttachComponent();
			if (!AttachTo)
			{
				continue;
			}
			Spawned = UNiagaraFunctionLibrary::SpawnSystemAttached(Effect.System, AttachTo, Effect.Bone, Effect.Offset,
			                                                       FRotator::ZeroRotator, Scale, EAttachLocation::SnapToTarget,
			                                                       /*bAutoDestroy=*/true, ENCPoolMethod::None);
		}
		else
		{
			FVector Where = Event.Location;
			if (Effect.Place == EThalassaAbilityEffectPlace::Ground)
			{
				Where = GetActorLocation();
			}
			else if (Effect.Place == EThalassaAbilityEffectPlace::Target && Target)
			{
				Where = Target->GetActorLocation();
			}
			Spawned = UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, Effect.System, Where + Effect.Offset, GetActorRotation(), Scale,
			                                                         /*bAutoDestroy=*/true);
		}
		if (Spawned && Effect.WhileModifier <= 0 && Effect.MaxSeconds > 0.0f)
		{
			// Stopped, not destroyed: the particles already emitted fade out and the component then destroys itself.
			FTimerHandle Stop;
			World->GetTimerManager().SetTimer(Stop, FTimerDelegate::CreateWeakLambda(Spawned, [Spawned]() { Spawned->Deactivate(); }),
			                                  Effect.MaxSeconds, /*bLoop=*/false);
		}
		if (Spawned && Moment == EThalassaAbilityEffectMoment::CastStart && Effect.WhileModifier <= 0)
		{
			WindUpEffects.Add(Spawned);
		}
		if (Spawned && Effect.WhileModifier > 0)
		{
			Auras.Add(FAura{Spawned, Effect.WhileModifier});
			if (!AuraTimer.IsValid())
			{
				World->GetTimerManager().SetTimer(AuraTimer, this, &AThalassaUnitActor::PruneAuras,
				                                  ThalassaAbilityFx::kAuraCheckSeconds, /*bLoop=*/true);
			}
		}
	}
}

void AThalassaUnitActor::StopWindUpEffects()
{
	for (const TWeakObjectPtr<UNiagaraComponent>& Effect : WindUpEffects)
	{
		if (UNiagaraComponent* Component = Effect.Get())
		{
			Component->DeactivateImmediate();  // gone at once, particles included (auto destroy then removes it)
		}
	}
	WindUpEffects.Reset();
}

int32 AThalassaUnitActor::GetActiveWindUpEffectCount() const
{
	int32 Count = 0;
	for (const TWeakObjectPtr<UNiagaraComponent>& Effect : WindUpEffects)
	{
		Count += Effect.IsValid() ? 1 : 0;  // kept until stopped (IsActive is false without a renderer, e.g. -nullrhi)
	}
	return Count;
}

void AThalassaUnitActor::PruneAuras()
{
	const thalassa::sim::SimWorld* Sim = ThalassaSimSource::FindActiveSim(GetWorld());
	for (int32 Index = Auras.Num() - 1; Index >= 0; --Index)
	{
		UNiagaraComponent* Component = Auras[Index].Component.Get();
		if (Component && ThalassaSimQueries::HasModifier(Sim, EntityHandle, Auras[Index].Modifier))
		{
			continue;
		}
		if (Component)
		{
			Component->Deactivate();  // lets the last particles fade; auto-destroys when done
		}
		Auras.RemoveAtSwap(Index);
	}
	if (Auras.IsEmpty() && GetWorld())
	{
		GetWorld()->GetTimerManager().ClearTimer(AuraTimer);
	}
}
