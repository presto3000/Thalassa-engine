#pragma once

#include "thalassa/core/ecs/world.hpp"
#include "thalassa/core/types.hpp"

namespace thalassa::sim {
class GameData;
class Vision;
}

// Lane creeps (docs/lane_creeps.md; Dota 2 rules). Units made from a LaneCreep UnitDef carry components::LaneCreepAI.
// They walk their lane on attack-move orders (systems/attack_move.hpp); these rules decide what they fight on the
// way. The numbers are EconomyRules (GameData): lane_creep_aggro_radius / _seconds, lane_creep_give_up_seconds,
// lane_creep_leash_radius.
//
// The leash: while a creep walks (its lane, or back to it), its LaneCreepAI::anchor follows it; when it stops to fight,
// the anchor stays where it stopped. Nothing farther than lane_creep_leash_radius from the anchor is chased or picked,
// so a fight never drags a creep far: it gives up and walks back (and on, along its lane).
//
// Target priority (lane_creep_target_class, used by attack_move_system's acquisition): among the enemies in
// acquisition range a lane creep picks the nearest of the best class: (0) units that are neither heroes, couriers nor
// buildings (creeps, summons, a pulled neutral camp), (1) heroes, (2) couriers (one flying past is hit when nothing
// else is near), (3) buildings. So a hero among the enemy wave is left alone while there are creeps to fight. Not acquirable: a target past the leash, and the target it gave up (below) unless
// it stands within attack range. Once on a target, the creep keeps it (no switching to a nearer one) until one of the
// rules below ends the chase.
//
// Hero aggro (draw_lane_creep_aggro): a hero that attacks an enemy hero - an attack order on it (apply_commands,
// even from afar: Dota's aggro trick) or the start of a swing at it (combat_system, auto-attacks too) - draws the
// aggro of the victim's lane creeps within lane_creep_aggro_radius of the attacker that see it and are on their lane
// (an attack-move): for lane_creep_aggro_seconds they chase and fight that hero, whatever else is near (no leash). An
// attack order of that hero on one of its own team's units (a deny attempt) drops the aggro drawn on it (de-aggro).
//
// lane_creep_system, every tick, for each lane creep (pool order), before attack_move_system:
//   1. timers count down (aggro, given-up target); a walking creep's anchor follows it;
//   2. aggro active and its hero still a target (alive, seen, an enemy) -> chase it (the walk and any other chase
//      stop); aggro ending -> its chase on that hero ends too, the hero counts as given up (below) and the creep picks
//      a target again by priority (or walks back to its lane);
//   3. chasing without aggro, the chase is given up when the target stands farther than the creep's acquisition range
//      or farther than the leash from the anchor, or when the target is a hero chased for lane_creep_give_up_seconds
//      (hits or not: a hero walking away is not followed for long). A given-up target is not chased again for
//      lane_creep_give_up_seconds; attack_move_system picks the next target or walks on along the lane.
// A lane creep without an attack-move (idle at the end of its lane, or ordered by hand) is left to the usual rules.
//
// Order in SimWorld::tick: lane_creep_system after neutral_ai_system, before attack_move_system (whose acquisition
// then follows the priority) and chase_system (a new Chase is planned the same tick).

namespace thalassa::sim::systems {

// A unit that cannot be acquired by `self` (past its leash, or a given-up target outside its attack range).
inline constexpr int kNotAcquirable = -1;

// Acquisition class of `candidate` for `self` (lower = preferred): 0 for every candidate when `self` is not a lane
// creep; otherwise as described above, or kNotAcquirable.
[[nodiscard]] int lane_creep_target_class(const core::ecs::World& world, const GameData& data, core::ecs::Entity self,
                                          core::ecs::Entity candidate);

// A hero `attacker` attacks `target` (an order or a swing): draws or drops lane creep aggro as described above. Does
// nothing for any other pair. `vision` may be null (everything seen).
void draw_lane_creep_aggro(core::ecs::World& world, const GameData& data, const Vision* vision,
                           core::ecs::Entity attacker, core::ecs::Entity target, core::Scalar tick_duration_seconds);

void lane_creep_system(core::ecs::World& world, const GameData& data, const Vision* vision,
                       core::Scalar tick_duration_seconds);

}  // namespace thalassa::sim::systems
