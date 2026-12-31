#include "thalassa/sim/sim_world.hpp"

#include "thalassa/sim/rules/rules.hpp"

namespace thalassa::sim {

// The fixed tick order, with the rule set's phases in brackets, is documented at the top of sim_world.hpp.
void SimWorld::tick(core::SimTick current_tick, const std::vector<Command>& commands) {
    (void)current_tick;
    events_.set_current_tick(ticks_simulated_);
    const core::Scalar dt = tick_duration_seconds_;

    const CommandContext context = command_context();
    (void)apply_commands(ecs_world_, commands, &context);
    for (const Command& command : commands) request_route(command);

    const rules::TickContext phase{ecs_world_,     *game_data_, context,         spatial_index_,   planner_.get(),
                                   &vision_,       &events_,    rng_,            dt,               ticks_simulated_,
                                   route_requests_, kills_,     fallen_ancients_, attack_starts_};

    systems::casting_system(ecs_world_, *game_data_, dt, &events_, &vision_);  // cast points that end now

    // Effects tick (periodic damage, expiry), the rule set's stat sources (Moba: items) count down and apply their
    // pools, then every unit's current stats are refreshed, once per tick, before anything reads them.
    systems::modifier_system(ecs_world_, game_data_->modifiers(), dt);
    rules::before_stats(phase);
    systems::stats_system(ecs_world_, game_data_.get());
    systems::ability_system(ecs_world_, dt);  // mana regeneration, ability cooldowns
    systems::tree_system(ecs_world_, spatial_index_, &events_);  // regrowth checks the units of the last tick's end
    rules::economy(phase);

    // Obstacles that appeared/disappeared (commands above, deaths last tick): update the working
    // grids, then repair the routes that the change broke, before new orders are planned.
    if (planner_) {
        const nav::ObstacleSyncResult change = planner_->nav_world().sync(ecs_world_);
        (void)planner_->repair_routes(ecs_world_, change);
    }

    // Route every move order issued since the last tick (in order: deterministic).
    if (planner_) {
        for (const core::ecs::Entity entity : route_requests_) {
            if (ecs_world_.is_alive(entity) && ecs_world_.has<components::Destination>(entity) &&
                !ecs_world_.has<components::Flying>(entity)) {  // a flyer goes straight
                if (ecs_world_.has<components::Path>(entity)) ecs_world_.remove<components::Path>(entity);
                planner_->plan(ecs_world_, entity);
            }
        }
    }
    route_requests_.clear();

    rules::before_movement(phase);
    systems::attack_move_system(ecs_world_, spatial_index_, *game_data_, planner_.get(), &vision_);
    systems::chase_system(ecs_world_, planner_.get(), &vision_, game_data_->economy().attack_range_buffer);
    rules::after_orders(phase);
    systems::steering_system(ecs_world_, dt, planner_.get());
    systems::integration_system(ecs_world_, dt);
    systems::leap_system(ecs_world_, *game_data_, nav_world(), dt, &events_);
    spatial_index_.rebuild(ecs_world_);
    if (systems::crowd_system(ecs_world_, spatial_index_, nav_world(), dt)) {
        spatial_index_.rebuild(ecs_world_);
    }

    attack_starts_.clear();
    systems::combat_system(ecs_world_, spatial_index_, dt, &events_, &vision_, &attack_starts_,
                           game_data_->economy().attack_range_buffer,
                           systems::UphillMiss{nav_map_.get(), game_data_->economy().uphill_miss_chance, &rng_});
    rules::after_combat(phase);
    systems::projectile_system(ecs_world_, dt, &events_);
    kills_.clear();
    fallen_ancients_.clear();
    systems::death_system(ecs_world_, &events_, &kills_, &fallen_ancients_);
    rules::after_death(phase);

    ++ticks_simulated_;
    refresh_vision();
}

}  // namespace thalassa::sim
