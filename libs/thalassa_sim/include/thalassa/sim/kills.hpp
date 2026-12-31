#pragma once

#include "thalassa/core/ecs/entity.hpp"
#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/math/vector.hpp"
#include "thalassa/core/types.hpp"
#include "thalassa/sim/components.hpp"

// Kill credit (economy step E1).
//
// Whenever damage lands, the victim's components::LastAttacker is overwritten with who dealt it (and that
// attacker's team/player, copied at that moment so credit survives the attacker dying). When
// death_system removes a unit it turns that record into a Kill for the economy (gold, experience).
//
// A kill is a DENY when the killer's team is the victim's own team. Dota allows attacking your own
// units once they are low: below kDenyHealthFraction of max health (explicit attack orders only;
// units never auto-target allies). Obstacles (trees, buildings) can't be denied here.
namespace thalassa::sim {

inline constexpr core::Scalar kDenyHealthFraction = 0.5;

struct Kill {
    core::ecs::Entity victim{};
    std::int32_t victim_team = -1;
    core::ecs::Entity killer{};  // invalid when nobody was credited (e.g. damage from nothing)
    std::int32_t killer_team = -1;
    core::PlayerId killer_player{};
    bool denied = false;
    std::uint32_t victim_def = 0;   // UnitInfo::def_id of the victim (0 = made without a UnitDef): bounty / XP lookup
    std::uint32_t victim_kind = 0;  // UnitInfo::kind (the victim is gone by the time the economy reads this)
    core::PlayerId victim_player{};  // the victim's Owner (invalid if it had none)
    std::int32_t victim_level = 0;  // heroes: level and total XP at death (hero bounty scales with both)
    std::int32_t victim_xp = 0;
    core::math::Vec3 position{0.0, 0.0, 0.0};
};

// May `attacker_team` attack `victim` with an explicit order? Enemies always; allies only to deny.
[[nodiscard]] inline bool is_deniable(const core::ecs::World& world, core::ecs::Entity victim) {
    if (!world.is_alive(victim) || !world.has<components::Health>(victim) || world.has<components::Obstacle>(victim)) {
        return false;
    }
    const components::Health& h = world.get<components::Health>(victim);
    return h.current > 0.0 && h.current < h.max * kDenyHealthFraction;
}

}  // namespace thalassa::sim
