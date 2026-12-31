#include "thalassa/sim/rules/rts_rules.hpp"

#include "thalassa/sim/rts/rts.hpp"

namespace thalassa::sim::rules {

bool RtsRules::accepts(Command::Type type) noexcept {
    if (is_core_command(type)) return true;
    switch (type) {
        case Command::Type::Harvest:
        case Command::Type::Train:
        case Command::Type::Build:
        case Command::Type::CancelProduction:
        case Command::Type::SetRally:
        case Command::Type::SpawnResource:
            return true;
        default:
            return false;
    }
}

void RtsRules::before_stats(const TickContext&) {}

void RtsRules::economy(const TickContext& c) {
    rts::systems::construction_system(c.world, c.data, c.events);  // buildings gain health and finish
    // Queues start (supply permitting) and finish units, which walk to the rally point (routed at step 2a).
    rts::systems::production_system(c.world, c.data, c.commands, c.route_requests);
}

void RtsRules::before_movement(const TickContext&) {}

void RtsRules::after_orders(const TickContext& c) {
    rts::systems::harvest_system(c.world, c.data, c.planner, c.events, c.dt);  // walk, gather, carry, deliver
    rts::systems::build_order_system(c.world, c.data, c.commands);            // workers at their site build
}

void RtsRules::after_combat(const TickContext&) {}

void RtsRules::after_death(const TickContext& c) {
    rts::systems::victory_system(c.world, c.tick, c.events);  // a team without buildings loses
}

}  // namespace thalassa::sim::rules
