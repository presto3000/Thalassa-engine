#pragma once

#include <cstdint>

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/sim/components.hpp"

// Cheats (components::Cheats, Command::SetCheats): the one read of a unit's cheat flags, used by damage (god mode),
// abilities and items (free spells) and the HUD view.
namespace thalassa::sim {

// The components::kCheat* bits of `e` (0 without the component).
[[nodiscard]] inline std::uint32_t cheat_flags(const core::ecs::World& world, core::ecs::Entity e) {
    return world.has<components::Cheats>(e) ? world.get<components::Cheats>(e).flags : 0u;
}

}  // namespace thalassa::sim
