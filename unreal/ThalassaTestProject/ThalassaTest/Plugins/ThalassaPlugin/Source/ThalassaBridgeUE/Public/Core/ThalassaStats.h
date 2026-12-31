#pragma once

#include "Stats/Stats.h"

// The "Thalassa" stat group: game-thread cost of the plugin's presentation code. Shown in game with the console
// command `stat Thalassa`; the same scopes appear as CPU events in Unreal Insights. Declare counters in the .cpp that
// uses them: DECLARE_CYCLE_STAT(TEXT("..."), STAT_..., STATGROUP_Thalassa).
DECLARE_STATS_GROUP(TEXT("Thalassa"), STATGROUP_Thalassa, STATCAT_Advanced);
