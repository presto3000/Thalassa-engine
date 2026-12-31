add_library(thalassa_server STATIC
    src/headless_app.cpp
    src/game_server.cpp
    src/matchmaker.cpp
)
add_library(thalassa::server ALIAS thalassa_server)

# DedicatedServer sits on UdpTransport (POSIX only for now).
if(NOT WIN32)
    target_sources(thalassa_server PRIVATE src/dedicated_server.cpp)
endif()

target_include_directories(thalassa_server
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(thalassa_server
    PUBLIC
        thalassa::core
        thalassa::sim
        thalassa::net
)

target_compile_features(thalassa_server PUBLIC cxx_std_20)

thalassa_set_warnings(thalassa_server)
thalassa_apply_deterministic_fp(thalassa_server)
