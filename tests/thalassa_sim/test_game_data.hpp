#pragma once

#include <memory>
#include <utility>
#include <vector>

#include "thalassa/sim/game_data.hpp"

// Shared test content: the built-in GameData with other vision rules (fog of war, vision.hpp) or economy
// rules (without camps, waves and runes), and small data of a few rows.
namespace thalassa::sim::test {

[[nodiscard]] inline std::shared_ptr<const GameData> builtin_with(const VisionRules& vision, const EconomyRules& economy) {
    GameDataTables tables = GameData::builtin()->tables();
    tables.vision = vision;
    tables.economy = economy;
    tables.camps.clear();
    tables.waves.clear();
    tables.runes.clear();
    tables.rune_spawns.clear();
    return GameData::create(std::move(tables));
}

// Only these rows and economy rules, with the built-in modifiers (null if they are refused).
[[nodiscard]] inline std::shared_ptr<const GameData> data_of(std::vector<UnitDef> units, std::vector<ItemDef> items,
                                                             const EconomyRules& economy = {},
                                                             std::vector<AbilityDef> abilities = {}) {
    GameDataTables tables;
    tables.units = std::move(units);
    tables.modifiers = builtin_catalog();
    tables.abilities = std::move(abilities);
    tables.items = std::move(items);
    tables.economy = economy;
    return GameData::create(std::move(tables));
}

[[nodiscard]] inline std::shared_ptr<const GameData> builtin_with_vision(const VisionRules& vision) {
    return builtin_with(vision, GameData::builtin()->economy());
}

// For tests of mechanics that predate fog of war (long chases, sieges across the map): everything visible.
[[nodiscard]] inline std::shared_ptr<const GameData> builtin_without_fog() {
    VisionRules rules;
    rules.enabled = false;
    return builtin_with_vision(rules);
}

}  // namespace thalassa::sim::test
