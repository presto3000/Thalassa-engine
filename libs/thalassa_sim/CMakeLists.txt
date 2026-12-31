add_library(thalassa_sim STATIC
    src/sim_world.cpp
    src/rules/rules.cpp
    src/rules/moba_rules.cpp
    src/rules/rts_rules.cpp
    src/rts/rts.cpp
    src/rts/harvest.cpp
    src/rts/construction.cpp
    src/rts/production.cpp
    src/systems/movement.cpp
    src/systems/combat.cpp
    src/stats.cpp
    src/damage.cpp
    src/modifiers.cpp
    src/abilities.cpp
    src/spellbook.cpp
    src/buildings.cpp
    src/trees.cpp
    src/items.cpp
    src/courier.cpp
    src/item_orders.cpp
    src/runes.cpp
    src/fountain.cpp
    src/respawn.cpp
    src/kill_streaks.cpp
    src/economy.cpp
    src/player_view.cpp
    src/vision.cpp
    src/game_data.cpp
    src/game_data_builtin.cpp
    src/game_data_serialization.cpp
    src/map_def.cpp
    src/map_file.cpp
    src/systems/crowd.cpp
    src/systems/chase.cpp
    src/systems/attack_move.cpp
    src/systems/lane_creeps.cpp
    src/systems/lane_waves.cpp
    src/systems/neutrals.cpp
    src/group_move.cpp
    src/placement.cpp
    src/nav/nav_grid.cpp
    src/nav/pathfinder.cpp
    src/nav/nav_map.cpp
    src/nav/nav_world.cpp
    src/nav/path_planner.cpp
    src/nav/nav_debug.cpp
    src/commands.cpp
    src/replay.cpp
    src/replay_recording.cpp
    src/replay_file.cpp
)
add_library(thalassa::sim ALIAS thalassa_sim)

target_include_directories(thalassa_sim
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(thalassa_sim
    PUBLIC
        thalassa::core
)

target_compile_features(thalassa_sim PUBLIC cxx_std_20)

thalassa_set_warnings(thalassa_sim)
thalassa_apply_deterministic_fp(thalassa_sim)
