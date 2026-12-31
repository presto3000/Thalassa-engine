#pragma once

#include <filesystem>
#include <string>

#include "CoreMinimal.h"
#include "thalassa/bridge/coordinate_conversion.hpp"

// Unreal <-> Thalassa value conversions shared by the bridge's .cpp files. One implementation on purpose: the module
// is a unity build, so file-local copies with the same name collide (and drift). Positions follow
// thalassa/bridge/coordinate_conversion.hpp (Unreal cm, left-handed <-> Thalassa m, right-handed: Y flips).
namespace ThalassaConvert
{
	inline thalassa::core::math::Vec3 ToSim(const FVector& V)
	{
		return thalassa::bridge::to_thalassa(thalassa::bridge::UnrealVector{V.X, V.Y, V.Z});
	}

	inline FVector ToUnreal(const thalassa::core::math::Vec3& V)
	{
		const thalassa::bridge::UnrealVector P = thalassa::bridge::to_unreal(V);
		return FVector(P.x, P.y, P.z);
	}

	// FString (UTF-16 on every platform the plugin builds for) -> std::filesystem::path without a lossy narrowing.
	inline std::filesystem::path ToStdPath(const FString& Path)
	{
		return std::filesystem::path(std::u16string(reinterpret_cast<const char16_t*>(*Path)));
	}
}
