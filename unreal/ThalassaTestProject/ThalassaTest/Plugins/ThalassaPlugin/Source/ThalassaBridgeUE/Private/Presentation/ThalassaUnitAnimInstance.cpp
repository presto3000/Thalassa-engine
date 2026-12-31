#include "Presentation/ThalassaUnitAnimInstance.h"

#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNodeBase.h"
#include "Animation/AnimSequence.h"
#include "AnimationRuntime.h"

#include "Presentation/ThalassaSkeletalUnitActor.h"
#include "Presentation/ThalassaUnitAnimState.h"

namespace ThalassaUnitAnim
{
	// Evaluates the layers of the owning AThalassaSkeletalUnitActor natively (no anim graph). The base proxy's
	// destructor is virtual, so UAnimInstance::DestroyAnimInstanceProxy deletes it correctly.
	struct FUnitAnimInstanceProxy final : public FAnimInstanceProxy
	{
		explicit FUnitAnimInstanceProxy(UAnimInstance* Instance) : FAnimInstanceProxy(Instance) {}

		// Game thread, before the (possibly parallel) update: the only place the actor is read.
		virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override
		{
			FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
			Layers.Reset();
			if (const AThalassaSkeletalUnitActor* Actor = Cast<AThalassaSkeletalUnitActor>(InAnimInstance->GetOwningActor()))
			{
				Actor->GetAnimState().GetLayers(Layers);
			}
			Layers.RemoveAll([](const FThalassaAnimLayer& Layer) { return Layer.Sequence == nullptr; });
		}

		// Any thread.
		virtual bool Evaluate(FPoseContext& Output) override
		{
			if (Layers.IsEmpty())
			{
				Output.ResetToRefPose();
				return true;
			}
			if (Layers.Num() == 1)
			{
				Sample(Layers[0], Output);
				return true;
			}

			TArray<FPoseContext, TInlineAllocator<4>> Samples;
			Samples.Reserve(Layers.Num());  // no reallocation: the pointers below stay valid
			TArray<const FCompactPose*, TInlineAllocator<4>> Poses;
			TArray<const FBlendedCurve*, TInlineAllocator<4>> Curves;
			TArray<const UE::Anim::FStackAttributeContainer*, TInlineAllocator<4>> Attributes;
			TArray<float, TInlineAllocator<4>> Weights;
			float TotalWeight = 0.0f;
			for (const FThalassaAnimLayer& Layer : Layers)
			{
				TotalWeight += Layer.Weight;
			}
			for (const FThalassaAnimLayer& Layer : Layers)
			{
				FPoseContext& Into = Samples.Emplace_GetRef(Output);
				Sample(Layer, Into);
				Poses.Add(&Into.Pose);
				Curves.Add(&Into.Curve);
				Attributes.Add(&Into.CustomAttributes);
				Weights.Add(Layer.Weight / TotalWeight);  // layers without a sequence were removed: renormalize
			}
			FAnimationPoseData Blended(Output);
			FAnimationRuntime::BlendPosesTogetherIndirect(Poses, Curves, Attributes, Weights, Blended);
			return true;
		}

		static void Sample(const FThalassaAnimLayer& Layer, FPoseContext& Into)
		{
			FAnimationPoseData Data(Into);
			const FAnimExtractContext Context(static_cast<double>(Layer.Time), /*bExtractRootMotion=*/false, FDeltaTimeRecord(),
			                                  Layer.bLooping);
			Layer.Sequence->GetAnimationPose(Data, Context);
		}

		FThalassaAnimLayers Layers;
	};
}

FAnimInstanceProxy* UThalassaUnitAnimInstance::CreateAnimInstanceProxy()
{
	return new ThalassaUnitAnim::FUnitAnimInstanceProxy(this);
}
