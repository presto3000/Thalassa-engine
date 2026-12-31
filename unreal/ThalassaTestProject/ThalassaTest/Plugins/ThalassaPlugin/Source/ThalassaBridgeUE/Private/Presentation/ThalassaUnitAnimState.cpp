#include "Presentation/ThalassaUnitAnimState.h"

namespace ThalassaUnitAnim
{
	// Moves Value towards Target by Seconds / BlendSeconds (a blend of 0 seconds jumps).
	float BlendTowards(float Value, float Target, float Seconds, float BlendSeconds)
	{
		if (!(BlendSeconds > 0.0f))
		{
			return Target;
		}
		const float Step = Seconds / BlendSeconds;
		return Value < Target ? FMath::Min(Value + Step, Target) : FMath::Max(Value - Step, Target);
	}

	constexpr float kMinWeight = 1.0e-3f;
}

void FThalassaUnitAnimState::Reset(const UAnimSequence* Idle, float IdleLength, const UAnimSequence* Run, float RunLength,
                                   const FSettings& InSettings)
{
	*this = FThalassaUnitAnimState();
	Settings = InSettings;
	IdleLoop = {Idle, FMath::Max(IdleLength, 0.0f), 0.0f};
	RunLoop = {Run, FMath::Max(RunLength, 0.0f), 0.0f};
}

void FThalassaUnitAnimState::SetGroundSpeed(float CmPerSecond)
{
	Speed = FMath::Max(CmPerSecond, 0.0f);
}

void FThalassaUnitAnimState::PlayAction(EThalassaUnitAction Kind, const UAnimSequence* Sequence, float Length, float PlayRate,
                                        float ImpactTime, bool bLoop)
{
	if (Kind == EThalassaUnitAction::None || Current.Kind == EThalassaUnitAction::Death)
	{
		return;
	}
	if (Current.Kind != EThalassaUnitAction::None)
	{
		Fading = Current;
		Fading.bBlendingOut = true;
	}
	Current = FAction();
	Current.Kind = Kind;
	Current.Sequence = Sequence;
	Current.Length = FMath::Max(Length, 0.0f);
	Current.PlayRate = PlayRate > 0.0f ? PlayRate : 1.0f;
	Current.ImpactTime = FMath::Clamp(ImpactTime, 0.0f, Current.Length);
	Current.bLooping = bLoop && Current.Length > 0.0f;
}

void FThalassaUnitAnimState::StopAction()
{
	if (Current.Kind == EThalassaUnitAction::Attack || Current.Kind == EThalassaUnitAction::Cast)
	{
		Current.bBlendingOut = true;
	}
}

void FThalassaUnitAnimState::AdvanceLoop(FLoop& Loop, float Seconds)
{
	Loop.Time = Loop.Length > 0.0f ? FMath::Fmod(Loop.Time + Seconds, Loop.Length) : 0.0f;
}

void FThalassaUnitAnimState::AdvanceAction(FAction& Action, float Seconds) const
{
	using namespace ThalassaUnitAnim;
	if (Action.Kind == EThalassaUnitAction::None)
	{
		return;
	}
	if (Action.bLooping)
	{
		Action.Time = FMath::Fmod(Action.Time + Seconds * Action.PlayRate, Action.Length);
		Action.Weight = BlendTowards(Action.Weight, Action.bBlendingOut ? 0.0f : 1.0f, Seconds,
		                             Action.bBlendingOut ? Settings.ActionBlendOutSeconds : Settings.ActionBlendInSeconds);
		if (Action.bBlendingOut && Action.Weight <= 0.0f)
		{
			Action = FAction();
		}
		return;
	}
	Action.Time = FMath::Min(Action.Time + Seconds * Action.PlayRate, Action.Length);
	if (Action.Kind == EThalassaUnitAction::Death)
	{
		Action.Weight = BlendTowards(Action.Weight, 1.0f, Seconds, Settings.ActionBlendInSeconds);
		return;
	}
	// Blend out so that the weight reaches 0 on the last frame (or right away when the clip is shorter).
	const float SecondsLeft = (Action.Length - Action.Time) / Action.PlayRate;
	if (SecondsLeft <= Settings.ActionBlendOutSeconds)
	{
		Action.bBlendingOut = true;
	}
	if (Action.bBlendingOut)
	{
		Action.Weight = BlendTowards(Action.Weight, 0.0f, Seconds, Settings.ActionBlendOutSeconds);
		if (Action.Weight <= 0.0f)
		{
			Action = FAction();
		}
	}
	else
	{
		Action.Weight = BlendTowards(Action.Weight, 1.0f, Seconds, Settings.ActionBlendInSeconds);
	}
}

void FThalassaUnitAnimState::Advance(float Seconds)
{
	using namespace ThalassaUnitAnim;
	Seconds = FMath::Max(Seconds, 0.0f);
	const bool bMoving = IsMoving();
	RunWeight = BlendTowards(RunWeight, bMoving ? 1.0f : 0.0f, Seconds, Settings.LocomotionBlendSeconds);
	if (bMoving)
	{
		// Keeps the last rate while Run fades out after a stop.
		RunPlayRate = FMath::Clamp(Speed / FMath::Max(Settings.RunSpeed, 1.0f), Settings.MinRunPlayRate,
		                           FMath::Max(Settings.MinRunPlayRate, Settings.MaxRunPlayRate));
	}
	AdvanceLoop(IdleLoop, Seconds);
	AdvanceLoop(RunLoop, Seconds * RunPlayRate);

	if (bMoving && Current.Time >= Current.ImpactTime)
	{
		StopAction();  // walking after the hit: an order cancelled the backswing, or it is over
	}
	AdvanceAction(Fading, Seconds);
	AdvanceAction(Current, Seconds);
}

void FThalassaUnitAnimState::GetLayers(FThalassaAnimLayers& OutLayers) const
{
	using namespace ThalassaUnitAnim;
	OutLayers.Reset();
	// Current over Fading over locomotion: each weight takes its share of what the layers above leave.
	const float CurrentWeight = Current.Kind != EThalassaUnitAction::None ? Current.Weight : 0.0f;
	const float FadingWeight = (Fading.Kind != EThalassaUnitAction::None ? Fading.Weight : 0.0f) * (1.0f - CurrentWeight);
	const float LocomotionWeight = 1.0f - CurrentWeight - FadingWeight;
	const auto Add = [&OutLayers](const UAnimSequence* Sequence, float Time, float Weight, bool bLooping)
	{
		if (Weight > kMinWeight)
		{
			OutLayers.Add({Sequence, Time, Weight, bLooping});
		}
	};
	Add(IdleLoop.Sequence, IdleLoop.Time, LocomotionWeight * (1.0f - RunWeight), true);
	Add(RunLoop.Sequence, RunLoop.Time, LocomotionWeight * RunWeight, true);
	Add(Fading.Sequence, Fading.Time, FadingWeight, Fading.bLooping);
	Add(Current.Sequence, Current.Time, CurrentWeight, Current.bLooping);
}
