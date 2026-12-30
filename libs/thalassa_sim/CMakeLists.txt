add_library(thalassa_sim STATIC
    src/sim_world.cpp
    src/systems/movement.cpp
    src/systems/combat.cpp
    src/stats.cpp
    src/damage.cpp
    src/modifiers.cpp
    src/abilities.cpp
    src/economy.cpp
    src/player_view.cpp
    src/game_data.cpp
    src/systems/crowd.cpp
    src/systems/chase.cpp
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
