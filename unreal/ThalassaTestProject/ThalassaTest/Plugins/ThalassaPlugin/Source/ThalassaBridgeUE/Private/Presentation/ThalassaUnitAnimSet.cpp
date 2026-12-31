#include "Presentation/ThalassaUnitAnimSet.h"

#include "Animation/AnimSequence.h"

const FThalassaAnimClip* UThalassaUnitAnimSet::FindCast(int32 AbilityId) const
{
	const FThalassaAnimClip* Own = CastByAbility.Find(AbilityId);
	if (Own && Own->Sequence)
	{
		return Own;
	}
	return DefaultCast.Sequence ? &DefaultCast : nullptr;
}

const FThalassaLeapAnims* UThalassaUnitAnimSet::FindLeap(int32 AbilityId) const
{
	const FThalassaLeapAnims* Leap = LeapByAbility.Find(AbilityId);
	return Leap && Leap->Start.Sequence && Leap->Loop && Leap->End.Sequence ? Leap : nullptr;
}

float UThalassaUnitAnimSet::ImpactPlayRate(const FThalassaAnimClip& Clip, float WindupSeconds, float MinRate, float MaxRate)
{
	if (!(Clip.ImpactSeconds > 0.0f) || !(WindupSeconds > 0.0f))
	{
		return 1.0f;
	}
	return FMath::Clamp(Clip.ImpactSeconds / WindupSeconds, MinRate, FMath::Max(MinRate, MaxRate));
}
