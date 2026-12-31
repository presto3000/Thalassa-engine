#pragma once

#include "CoreMinimal.h"
#include "thalassa/bridge/entity_handle.hpp"
#include "thalassa/core/ecs/entity.hpp"

#include "ThalassaEntityHandle.generated.h"

// FThalassaEntityHandle: a Blueprint-friendly wrapper around
// thalassa::core::ecs::Entity (an index + generation pair — see
// docs/ecs_decision.md in the Thalassa repository for why Entity carries a
// generation at all). This is NOT a second entity-identity system, just a
// UE-reflectable shape for the one that already exists — see
// docs/milestone4_ue5_integration_design.md ("FThalassaEntityHandle").
//
// Conversion to/from the underlying Entity goes through
// thalassa::bridge::pack_entity/unpack_entity (tested — see
// tests/thalassa_bridge/entity_handle_tests.cpp), not reimplemented here.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaEntityHandle
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa")
	int32 Index = -1;

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa")
	int32 Generation = 0;

	FThalassaEntityHandle() = default;

	explicit FThalassaEntityHandle(const thalassa::core::ecs::Entity& Entity)
	{
		const thalassa::bridge::PackedEntityHandle Packed = thalassa::bridge::pack_entity(Entity);
		Index = Packed.index;
		Generation = Packed.generation;
	}

	[[nodiscard]] thalassa::core::ecs::Entity ToEntity() const
	{
		return thalassa::bridge::unpack_entity(thalassa::bridge::PackedEntityHandle{Index, Generation});
	}

	[[nodiscard]] bool IsValid() const { return ToEntity().is_valid(); }

	bool operator==(const FThalassaEntityHandle& Other) const
	{
		return Index == Other.Index && Generation == Other.Generation;
	}
};
