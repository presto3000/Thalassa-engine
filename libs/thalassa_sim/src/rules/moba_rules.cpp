#include "thalassa/sim/rules/moba_rules.hpp"

#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/courier.hpp"
#include "thalassa/sim/economy.hpp"
#include "thalassa/sim/fountain.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/item_orders.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/kill_streaks.hpp"
#include "thalassa/sim/respawn.hpp"
#include "thalassa/sim/runes.hpp"
#include "thalassa/sim/spellbook.hpp"
#include "thalassa/sim/systems/lane_creeps.hpp"
#include "thalassa/sim/systems/lane_waves.hpp"
#include "thalassa/sim/systems/neutrals.hpp"

namespace thalassa::sim::rules {

bool MobaRules::accepts(Command::Type type) noexcept {
    if (is_core_command(type)) return true;
    switch (type) {
        case Command::Type::SpawnShop:
        case Command::Type::BuyItem:
        case Command::Type::SellItem:
        case Command::Type::MoveItem:
        case Command::Type::UseItem:
        case Command::Type::GrantExperience:
        case Command::Type::ProtectBuilding:
        case Command::Type::SpawnCamp:
        case Command::Type::AddLanePoint:
        case Command::Type::CourierOrder:
        case Command::Type::DropItem:
        case Command::Type::GiveItem:
        case Command::Type::PickUpItem:
        case Command::Type::SetLoadout:
        case Command::Type::SpawnRuneSpot:
        case Command::Type::SpawnRune:
        case Command::Type::BuyBack:
            return true;
        default:
            return false;
    }
}

void MobaRules::before_stats(const TickContext& c) {
    systems::item_system(c.world, c.data, c.dt);  // item cooldowns, backpack delays, item max health / mana
    systems::fountain_system(c.world, c.data, c.dt);       // health and mana for the units at their fountain
    systems::spellbook_system(c.world, c.data, c.events);  // queued loadouts reach the base, the book's cooldowns
}

void MobaRules::economy(const TickContext& c) {
    systems::income_system(c.world, c.data, c.tick + 1, c.dt);  // passive gold on the tick that completes an interval
    // Neutral camps due now spawn their creeps if their area (as of the last tick's end) is empty.
    systems::neutral_camp_system(c.world, c.data, c.spatial, c.commands, c.tick);
    // Lane creep waves due now spawn; lane creeps walk on along their lane (their orders are routed at step 2a).
    systems::lane_wave_system(c.world, c.data, c.commands, c.tick, c.route_requests);
    systems::rune_system(c.world, c.data, c.rng, c.dt, c.tick, c.events);  // runes due now appear on their spots
    systems::courier_system(c.world, c.data, c.events);  // deliveries: stash -> hero -> home
}

void MobaRules::before_movement(const TickContext& c) {
    systems::neutral_ai_system(c.world, c.data, c.planner);           // aggro, leash, the walk home
    systems::lane_creep_system(c.world, c.data, c.vision, c.dt);      // hero aggro, giving up a chase
}

void MobaRules::after_orders(const TickContext& c) {
    systems::item_order_system(c.world, c.data, c.planner, c.dt, c.tick, c.events);  // walk within reach, drop / give / pick up
}

void MobaRules::after_combat(const TickContext& c) {
    for (const systems::AttackStart& start : c.attack_starts) {  // a hero swinging at a hero draws creep aggro
        systems::draw_lane_creep_aggro(c.world, c.data, c.vision, start.attacker, start.target, c.dt);
    }
}

void MobaRules::after_death(const TickContext& c) {
    systems::respawn_system(c.world, c.data, c.dt, c.events);  // dead heroes leave the map / come back
    systems::match_system(c.world, c.fallen_ancients, c.tick, c.events);
    systems::kill_streak_system(c.world, c.data, c.kills, c.tick, c.dt, c.events);  // before the scoreboard
    systems::bounty_system(c.world, c.data, c.rng, c.kills, c.events);  // last-hit gold
    systems::experience_system(c.world, c.data, c.kills, c.events);    // shared XP, level-ups
}

}  // namespace thalassa::sim::rules
