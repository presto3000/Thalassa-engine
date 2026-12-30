add_executable(thalassa_sim_tests
    movement_tests.cpp
    spatial_index_tests.cpp
    replay_tests.cpp
    combat_tests.cpp
    command_tests.cpp
    replay_recording_tests.cpp
    attack_profile_tests.cpp
    kill_credit_tests.cpp
    damage_tests.cpp
    modifier_tests.cpp
    game_data_tests.cpp
    ability_tests.cpp
    economy_tests.cpp
    experience_tests.cpp
    player_view_tests.cpp
    nav_tests.cpp
    nav_movement_tests.cpp
    nav_debug_tests.cpp
    crowd_tests.cpp
    chase_tests.cpp
    obstacle_tests.cpp
)

target_link_libraries(thalassa_sim_tests
    PRIVATE
        thalassa::core
        thalassa::sim
        Catch2::Catch2WithMain
)

thalassa_set_warnings(thalassa_sim_tests)
thalassa_apply_deterministic_fp(thalassa_sim_tests)

include(CTest)
add_test(NAME thalassa_sim_tests COMMAND thalassa_sim_tests)
