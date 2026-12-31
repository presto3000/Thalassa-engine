#pragma once

#include "thalassa/sim/rules/rules.hpp"

// The Rts rule set (StarCraft 2 style rules; docs/rts.md): construction and production in the economy phase,
// harvesting and build orders after the orders, the victory check after the deaths (thalassa/sim/rts/).
namespace thalassa::sim::rules {

struct RtsRules {
    static constexpr RuleSet kId = RuleSet::Rts;

    [[nodiscard]] static bool accepts(Command::Type type) noexcept;
    static void before_stats(const TickContext& context);
    static void economy(const TickContext& context);
    static void before_movement(const TickContext& context);
    static void after_orders(const TickContext& context);
    static void after_combat(const TickContext& context);
    static void after_death(const TickContext& context);
};
static_assert(RuleSetRules<RtsRules>);

}  // namespace thalassa::sim::rules
