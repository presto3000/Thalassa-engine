#pragma once

#include "CoreMinimal.h"

class UAnimSequence;

// One weighted animation sample of the pose a unit shows this frame.
struct FThalassaAnimLayer
{
	const UAnimSequence* Sequence = nullptr;
	float Time = 0.0f;    // seconds into Sequence
	float Weight = 0.0f;  // the layers of one frame add up to 1
	bool bLooping = false;
};

using FThalassaAnimLayers = TArray<FThalassaAnimLayer, TInlineAllocator<4>>;

// What a unit's animation shows on top of locomotion.
enum class EThalassaUnitAction : uint8
{
	None,
	Attack,
	Cast,
	Leap,   // looped until another action replaces it (the flight of a leap); walking does not cut it
	Death,  // held at its last pose; nothing replaces it
};

// FThalassaUnitAnimState: the animation logic of one skeletal unit (docs/unit_animation.md), as plain data so it is
// tested without meshes or assets. AThalassaSkeletalUnitActor feeds it on the game thread (ground speed, simulated
// seconds, actions from the simulation's events); UThalassaUnitAnimInstance samples its GetLayers each frame.
//   Locomotion: Idle and Run, blended by whether the unit moves; Run's play rate follows the ground speed.
//   Actions: one current action blended over locomotion, plus the previous one fading out (cross-fade). Attacks and
//   casts end by blending out before their last frame, on StopAction (the simulation cancelled the attack), or when
//   the unit moves after the action's impact (the simulation keeps an attacker standing through its backswing, so it
//   moves then only on an order, which cancels the backswing, or once the backswing is over). Before the impact
//   walking does not cut it: the simulation lets no unit walk while it winds up, so movement then is only the drawn
//   unit catching up between two ticks, and every hit must show its swing. A death blends in and holds its last
//   pose.
// Time is simulated time: a paused match freezes the pose, a fast replay plays it faster.
class THALASSABRIDGEUE_API FThalassaUnitAnimState
{
public:
	struct FSettings
	{
		float RunSpeed = 450.0f;  // cm/s shown by Run at rate 1 (mesh space)
		float MinRunPlayRate = 0.5f;
		float MaxRunPlayRate = 2.0f;
		float MovingSpeed = 30.0f;  // cm/s (mesh space) above which the unit counts as moving
		float LocomotionBlendSeconds = 0.15f;
		float ActionBlendInSeconds = 0.08f;
		float ActionBlendOutSeconds = 0.2f;
	};

	// Starts over (standing, no action) with these loops; Length = the sequence's play length in seconds.
	void Reset(const UAnimSequence* Idle, float IdleLength, const UAnimSequence* Run, float RunLength, const FSettings& InSettings);

	// The unit's ground speed in mesh space (cm/s divided by the mesh scale).
	void SetGroundSpeed(float CmPerSecond);

	// Starts Kind over the current action (cross-fade). Ignored after a death; Kind None is ignored. ImpactTime: the
	// moment in the clip (seconds, rate 1) where the hit lands; walking cuts the action only after it.
	// bLoop: the clip repeats until another action replaces it (Leap); it never blends out on its own.
	void PlayAction(EThalassaUnitAction Kind, const UAnimSequence* Sequence, float Length, float PlayRate,
	                float ImpactTime = 0.0f, bool bLoop = false);

	// Blends the current attack / cast out (the simulation cancelled it). A death stays.
	void StopAction();

	// Moves every clock on by Seconds of simulated time.
	void Advance(float Seconds);

	// The weighted samples of this moment (weights add up to 1; zero-weight layers are left out).
	void GetLayers(FThalassaAnimLayers& OutLayers) const;

	[[nodiscard]] EThalassaUnitAction GetAction() const { return Current.Kind; }
	[[nodiscard]] bool IsMoving() const { return Speed > Settings.MovingSpeed; }
	[[nodiscard]] float GetRunWeight() const { return RunWeight; }
	[[nodiscard]] float GetRunPlayRate() const { return RunPlayRate; }

private:
	struct FLoop
	{
		const UAnimSequence* Sequence = nullptr;
		float Length = 0.0f;
		float Time = 0.0f;
	};

	struct FAction
	{
		EThalassaUnitAction Kind = EThalassaUnitAction::None;
		const UAnimSequence* Sequence = nullptr;
		float Length = 0.0f;
		float Time = 0.0f;
		float PlayRate = 1.0f;
		float ImpactTime = 0.0f;
		float Weight = 0.0f;
		bool bBlendingOut = false;
		bool bLooping = false;
	};

	void AdvanceAction(FAction& Action, float Seconds) const;
	static void AdvanceLoop(FLoop& Loop, float Seconds);

	FSettings Settings;
	FLoop IdleLoop;
	FLoop RunLoop;
	float Speed = 0.0f;
	float RunWeight = 0.0f;
	float RunPlayRate = 1.0f;
	FAction Current;
	FAction Fading;  // the action Current replaced, blending out
};
