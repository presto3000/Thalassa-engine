#include "thalassa/bridge/bridge.hpp"

// thalassa_bridge is header-only so far (every function in
// coordinate_conversion.hpp/entity_handle.hpp/command_builders.hpp is
// small enough to be a plain inline function). This translation unit
// exists so thalassa_bridge is a real compiled library target from the
// start, consistent with every other module in this repo — see e.g.
// thalassa_sim's sim_world.cpp for the same pattern at Milestone 0.

namespace thalassa::bridge {

// Intentionally empty.

}  // namespace thalassa::bridge
