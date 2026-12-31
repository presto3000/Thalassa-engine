#pragma once

#include <cmath>
#include <cstdint>

#include "thalassa/core/types.hpp"

namespace thalassa::sim {

// Whole simulation ticks covering `seconds` at `dt` seconds per tick (rounded up; 0 for a non-positive duration or
// tick length). std::ceil is exact (not a transcendental), so this is safe in simulation code.
[[nodiscard]] inline std::uint32_t seconds_to_ticks(core::Scalar seconds, core::Scalar dt) {
    if (!(seconds > 0.0) || !(dt > 0.0)) return 0u;
    return static_cast<std::uint32_t>(std::ceil(seconds / dt - 1.0e-9));
}

}  // namespace thalassa::sim
