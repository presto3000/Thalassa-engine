#include "thalassa/sim/rules/rules.hpp"

#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/rules/moba_rules.hpp"
#include "thalassa/sim/rules/rts_rules.hpp"

namespace thalassa::sim::rules {

bool is_core_command(Command::Type type) noexcept {
    // Exhaustive on purpose: a new command type must be classified here (core, or one rule set's).
    switch (type) {
        case Command::Type::SpawnUnit:
        case Command::Type::MoveTo:
        case Command::Type::AttackTarget:
        case Command::Type::SpawnObstacle:
        case Command::Type::RemoveObstacle:
        case Command::Type::PlaceBuilding:
        case Command::Type::ApplyModifier:
        case Command::Type::CastAbility:
        case Command::Type::LearnAbility:
        case Command::Type::SetCheats:
        case Command::Type::SpawnTree:
            return true;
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
        case Command::Type::Harvest:
        case Command::Type::Train:
        case Command::Type::Build:
        case Command::Type::CancelProduction:
        case Command::Type::SetRally:
        case Command::Type::SpawnResource:
        case Command::Type::SetLoadout:
        case Command::Type::SpawnRuneSpot:
        case Command::Type::SpawnRune:
        case Command::Type::BuyBack:
            return false;
    }
    return false;
}

namespace {

// Calls the given phase function of the match's rule set: one switch per phase, no virtual call.
template <typename MobaFn, typename RtsFn>
void dispatch(const TickContext& context, MobaFn moba, RtsFn rts) {
    switch (context.data.rule_set()) {
        case RuleSet::Moba: moba(context); return;
        case RuleSet::Rts: rts(context); return;
    }
}

}  // namespace

bool accepts(RuleSet rule_set, Command::Type type) noexcept {
    switch (rule_set) {
        case RuleSet::Moba: return MobaRules::accepts(type);
        case RuleSet::Rts: return RtsRules::accepts(type);
    }
    return false;
}

void before_stats(const TickContext& context) { dispatch(context, &MobaRules::before_stats, &RtsRules::before_stats); }
void economy(const TickContext& context) { dispatch(context, &MobaRules::economy, &RtsRules::economy); }
void before_movement(const TickContext& context) {
    dispatch(context, &MobaRules::before_movement, &RtsRules::before_movement);
}
void after_orders(const TickContext& context) { dispatch(context, &MobaRules::after_orders, &RtsRules::after_orders); }
void after_combat(const TickContext& context) { dispatch(context, &MobaRules::after_combat, &RtsRules::after_combat); }
void after_death(const TickContext& context) { dispatch(context, &MobaRules::after_death, &RtsRules::after_death); }

}  // namespace thalassa::sim::rules
