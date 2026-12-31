#include "Presentation/ThalassaSkeletalUnitActor.h"

#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/CollisionProfile.h"

#include "Presentation/ThalassaUnitAnimInstance.h"
#include "Presentation/ThalassaUnitAnimSet.h"

namespace ThalassaUnitAnim
{
	float LengthOf(const UAnimSequence* Sequence)
	{
		return Sequence ? Sequence->GetPlayLength() : 0.0f;
	}
}

AThalassaSkeletalUnitActor::AThalassaSkeletalUnitActor()
{
	// Ticks only as a corpse (PlayDeath): alive, the presenter drives it.
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	bHideOnDeath = false;

	// Components only; the mesh, its transform and the AnimSet come from the Blueprint subclass.
	SkeletalBody = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("SkeletalBody"));
	SkeletalBody->SetupAttachment(GetRootComponent());
	SkeletalBody->AnimClass = UThalassaUnitAnimInstance::StaticClass();  // AnimationMode is AnimationBlueprint by default
	// Click traces hit the mesh's physics asset bodies; nothing simulates or overlaps.
	SkeletalBody->SetCollisionProfileName(UCollisionProfile::BlockAllDynamic_ProfileName);
	SkeletalBody->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	SkeletalBody->SetGenerateOverlapEvents(false);
	// Many units on screen (docs/unit_animation.md, "Cost"): no pose work off screen, fewer updates far away.
	SkeletalBody->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	SkeletalBody->bEnableUpdateRateOptimizations = true;
}

void AThalassaSkeletalUnitActor::NativeOnPresented(const FThalassaEntityInfo& Info)
{
	Variety.Initialize(static_cast<int32>(static_cast<uint32>(Info.Entity.Index) * 7919u + static_cast<uint32>(Info.Entity.Generation)));
	ResetAnimation();
}

void AThalassaSkeletalUnitActor::ResetAnimation()
{
	if (!AnimSet)
	{
		AnimState = FThalassaUnitAnimState();
		return;
	}
	FThalassaUnitAnimState::FSettings Settings;
	Settings.RunSpeed = AnimSet->RunSpeed;
	Settings.MinRunPlayRate = AnimSet->MinRunPlayRate;
	Settings.MaxRunPlayRate = AnimSet->MaxRunPlayRate;
	Settings.MovingSpeed = AnimSet->MovingSpeed;
	Settings.LocomotionBlendSeconds = AnimSet->LocomotionBlendSeconds;
	Settings.ActionBlendInSeconds = AnimSet->ActionBlendInSeconds;
	Settings.ActionBlendOutSeconds = AnimSet->ActionBlendOutSeconds;
	using ThalassaUnitAnim::LengthOf;
	AnimState.Reset(AnimSet->Idle, LengthOf(AnimSet->Idle), AnimSet->Run, LengthOf(AnimSet->Run), Settings);
}

void AThalassaSkeletalUnitActor::NativeOnMotion(const FVector& Velocity, double DeltaSeconds)
{
	if (AnimState.GetAction() == EThalassaUnitAction::Death)
	{
		return;  // a corpse plays on in Tick
	}
	// The anim set's speeds are in mesh space: a mesh drawn at half size covers half the ground per step.
	const double MeshScale = SkeletalBody ? FMath::Abs(SkeletalBody->GetComponentScale().X) : 1.0;
	AnimState.SetGroundSpeed(static_cast<float>(Velocity.Size2D() / FMath::Max(MeshScale, UE_KINDA_SMALL_NUMBER)));
	UpdateLeap(Velocity);
	AnimState.Advance(static_cast<float>(DeltaSeconds));
}

void AThalassaSkeletalUnitActor::NativeOnSimEvent(const FThalassaSimEvent& Event, bool bIsSource, AThalassaUnitActor* Other)
{
	switch (Event.Type)
	{
	case EThalassaSimEventType::AttackStarted:
		if (bIsSource) PlayAttack(Event.Value);
		break;
	case EThalassaSimEventType::AttackCancelled:
		if (bIsSource) AnimState.StopAction();
		break;
	case EThalassaSimEventType::CastStarted:
		if (bIsSource) PlayCastStart(static_cast<int32>(Event.Value), Event.Value2);
		break;
	case EThalassaSimEventType::AbilityCast:
		if (bIsSource) PlayCast(static_cast<int32>(Event.Value), Event.Location);
		break;
	case EThalassaSimEventType::AbilityFailed:
		if (bIsSource && PendingCastAbility != INDEX_NONE)  // the cast point was interrupted (or the cast refused)
		{
			PendingCastAbility = INDEX_NONE;
			AnimState.StopAction();
		}
		break;
	case EThalassaSimEventType::AbilityImpact:
		if (bIsSource && LeapAbility == static_cast<int32>(Event.Value))
		{
			if (!bLeapLanding)  // landed early (in front of a wall): no time left for the descent
			{
				const FThalassaLeapAnims* Leap = AnimSet ? AnimSet->FindLeap(LeapAbility) : nullptr;
				if (Leap)
				{
					AnimState.PlayAction(EThalassaUnitAction::Cast, Leap->End.Sequence,
					                     ThalassaUnitAnim::LengthOf(Leap->End.Sequence), 1.0f, Leap->End.ImpactSeconds);
				}
			}
			LeapAbility = INDEX_NONE;
			bLeapLanding = false;
		}
		break;
	case EThalassaSimEventType::UnitDied:
		if (!bIsSource) PlayDeath();
		break;
	default:
		break;
	}
}

USceneComponent* AThalassaSkeletalUnitActor::GetEffectAttachComponent() const
{
	return SkeletalBody;  // effects attach to its bones
}

void AThalassaSkeletalUnitActor::PlayAttack(float WindupSeconds)
{
	if (!AnimSet || AnimSet->Attacks.IsEmpty())
	{
		return;
	}
	const FThalassaAnimClip& Clip = AnimSet->Attacks[Variety.RandRange(0, AnimSet->Attacks.Num() - 1)];
	const float Rate = UThalassaUnitAnimSet::ImpactPlayRate(Clip, WindupSeconds, AnimSet->MinAttackPlayRate, AnimSet->MaxAttackPlayRate);
	AnimState.PlayAction(EThalassaUnitAction::Attack, Clip.Sequence, ThalassaUnitAnim::LengthOf(Clip.Sequence), Rate,
	                     Clip.ImpactSeconds);
}

void AThalassaSkeletalUnitActor::PlayCastStart(int32 AbilityId, float CastPointSeconds)
{
	if (!AnimSet)
	{
		return;
	}
	const FThalassaLeapAnims* Leap = AnimSet->FindLeap(AbilityId);
	const FThalassaAnimClip* Clip = Leap ? &Leap->Start : AnimSet->FindCast(AbilityId);
	if (!Clip)
	{
		return;
	}
	PendingCastAbility = AbilityId;
	const float Rate = UThalassaUnitAnimSet::ImpactPlayRate(*Clip, CastPointSeconds, AnimSet->MinCastPlayRate, AnimSet->MaxCastPlayRate);
	AnimState.PlayAction(EThalassaUnitAction::Cast, Clip->Sequence, ThalassaUnitAnim::LengthOf(Clip->Sequence), Rate,
	                     Clip->ImpactSeconds);
}

void AThalassaSkeletalUnitActor::PlayCast(int32 AbilityId, const FVector& Location)
{
	const bool bWoundUp = PendingCastAbility == AbilityId;  // its cast point already played the clip
	PendingCastAbility = INDEX_NONE;
	if (!AnimSet)
	{
		return;
	}
	if (const FThalassaLeapAnims* Leap = AnimSet->FindLeap(AbilityId))
	{
		LeapAbility = AbilityId;
		LeapLanding = Location;
		bLeapLanding = false;
		AnimState.PlayAction(EThalassaUnitAction::Leap, Leap->Loop, ThalassaUnitAnim::LengthOf(Leap->Loop), 1.0f, 0.0f,
		                     /*bLoop=*/true);
		return;
	}
	const FThalassaAnimClip* Clip = bWoundUp ? nullptr : AnimSet->FindCast(AbilityId);
	if (Clip)
	{
		AnimState.PlayAction(EThalassaUnitAction::Cast, Clip->Sequence, ThalassaUnitAnim::LengthOf(Clip->Sequence), 1.0f,
		                     Clip->ImpactSeconds);
	}
}

void AThalassaSkeletalUnitActor::UpdateLeap(const FVector& Velocity)
{
	const FThalassaLeapAnims* Leap = LeapAbility != INDEX_NONE && !bLeapLanding && AnimSet ? AnimSet->FindLeap(LeapAbility) : nullptr;
	const double Speed = Velocity.Size2D();
	if (!Leap || !(Speed > UE_KINDA_SMALL_NUMBER))
	{
		return;
	}
	// Seconds to the landing at the leap's speed; the touchdown frame of End is that far into it.
	const double SecondsLeft = FVector::Dist2D(GetActorLocation(), LeapLanding) / Speed;
	if (SecondsLeft <= Leap->End.ImpactSeconds)
	{
		bLeapLanding = true;
		const float Rate = SecondsLeft > UE_KINDA_SMALL_NUMBER
			? FMath::Clamp(static_cast<float>(Leap->End.ImpactSeconds / SecondsLeft), 1.0f, AnimSet->MaxCastPlayRate)
			: AnimSet->MaxCastPlayRate;
		AnimState.PlayAction(EThalassaUnitAction::Cast, Leap->End.Sequence, ThalassaUnitAnim::LengthOf(Leap->End.Sequence),
		                     Rate, Leap->End.ImpactSeconds);
	}
}

void AThalassaSkeletalUnitActor::PlayDeath()
{
	SetActorEnableCollision(false);  // a corpse catches no clicks
	if (AnimSet && !AnimSet->Deaths.IsEmpty())
	{
		const UAnimSequence* Death = AnimSet->Deaths[Variety.RandRange(0, AnimSet->Deaths.Num() - 1)];
		AnimState.SetGroundSpeed(0.0f);
		AnimState.PlayAction(EThalassaUnitAction::Death, Death, ThalassaUnitAnim::LengthOf(Death), 1.0f);
	}
	SetActorTickEnabled(true);  // the presenter stops moving a dead unit's actor: play the death on our own
}

void AThalassaSkeletalUnitActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	AnimState.Advance(DeltaSeconds);
}
