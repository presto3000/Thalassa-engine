#pragma once

#include "CoreMinimal.h"

// Ids the built-in scenarios use: GameData rows of thalassa/sim/game_data.cpp and the sandbox's players.
namespace ThalassaSandboxIds
{
	inline constexpr int32 kFootman = 101;
	inline constexpr int32 kArcher = 102;
	inline constexpr int32 kScout = 103;
	inline constexpr int32 kMeleeCreep = 104;
	inline constexpr int32 kRangedCreep = 105;
	inline constexpr int32 kWizard = 106;
	inline constexpr int32 kAssassin = 107;
	inline constexpr int32 kQuellingBlade = 312;  // item: cut a tree (docs/dota_map.md)
	inline constexpr int32 kFountainUnit = 125;
	inline constexpr int32 kRunes[] = {601, 602, 603, 604, 610, 611};  // haste, double damage, regeneration, arcane, bounty, water
	inline constexpr int32 kCampWasps = 401;           // neutral camp: three wasps (docs/neutral_creeps.md)
	inline constexpr int32 kCampSmallDinosaurs = 402;  // neutral camp: two small dinosaurs

	// The local player 1 on team 0 (the viewer) and an opponent 2 on team 1.
	inline constexpr int32 kPlayer = 1;
	inline constexpr int32 kEnemy = 2;
	inline constexpr int32 kNeutralPlayer = 0;  // owner of the lane creeps

	inline constexpr float kSpeed = 600.0f;  // only used for units without a UnitDef (def units use the def's speed)
}
