#pragma once

#include "thalassa/sim/rules/rules.hpp"

// The Moba rule set (Dota 2 rules; docs/rule_sets.md): the phases call today's Dota systems, in the order the tick
// ran them before the rule sets existed (items, income, neutral camps, lane waves, the courier, neutral and lane creep
// AI, item orders, lane creep aggro, respawn, the match, kill streaks, bounties, experience).
namespace thalassa::sim::rules {

struct MobaRules {
    static constexpr RuleSet kId = RuleSet::Moba;

    [[nodiscard]] static bool accepts(Command::Type type) noexcept;
    static void before_stats(const TickContext& context);
    static void economy(const TickContext& context);
    static void before_movement(const TickContext& context);
    static void after_orders(const TickContext& context);
    static void after_combat(const TickContext& context);
    static void after_death(const TickContext& context);
};
static_assert(RuleSetRules<MobaRules>);

}  // namespace thalassa::sim::rules
