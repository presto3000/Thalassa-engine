#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "thalassa/core/log.hpp"
#include "thalassa/server/dedicated_server.hpp"
#include "thalassa/sim/map_file.hpp"

// Thalassa dedicated server: hosts one match (or matchmaking) over UDP until Ctrl-C / SIGTERM.
//
//   thalassa_headless_server [--port N] [--bind ADDR] [--seed N] [--players N]
//                            [--replay FILE] [--max-clients N] [--client-spawns]
//                            [--nav-file FILE | --map FILE] [--exit-after-match]
//                            [--matchmaking [--team-size N] [--pick-seconds N] [--max-matches N]]
//
// --map loads a map file (.tmap, docs/map_file.md: exported from a level by Unreal's thalassa.map.export): the match
// starts on that map instead of the demo arena, with its nav map; clients must hold the same map content and nav map.
// --nav-file loads a serialized NavMap (NavMap::serialize bytes) for the arena; clients must hold the same map.
//
// When the match ends (an ancient fell, or every player left: docs/online_match.md) its replay is written (--replay;
// later matches as FILE_<id>) and the next match starts on the same map with a new id; --exit-after-match stops instead.
//
// --matchmaking (with --map; docs/matchmaking.md): no match until enough players search; they pick heroes in a lobby, then
// their match is made. --team-size 1 makes 1v1 (two test clients), default 5; --pick-seconds: the pick's time (60);
// --max-matches: matches at once (4), more players wait in the queue.
//
// --client-spawns lets players spawn footmen/archers/scouts (keys 1-3) and build houses/towers (keys 4-5) on their side of the arena.
//
// Clients connect to <host>:<port> and join the printed match id.

namespace {
thalassa::server::DedicatedServer* g_server = nullptr;
void handle_signal(int) {
    if (g_server != nullptr) g_server->stop();
}

void usage() {
    THALASSA_LOG_INFO(
        "usage: thalassa_headless_server [--port N] [--bind ADDR] [--seed N] [--players N] "
        "[--replay FILE] [--max-clients N] [--client-spawns] [--nav-file FILE | --map FILE] [--exit-after-match] "
        "[--matchmaking [--team-size N] [--pick-seconds N] [--max-matches N]]");
}
}  // namespace

int main(int argc, char** argv) {
    thalassa::core::log::set_min_level(thalassa::core::log::Level::Info);
    thalassa::server::DedicatedServerConfig config;
    std::shared_ptr<const thalassa::sim::nav::NavMap> map_nav;  // the map file's nav map
    std::string map_path;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        try {
            if (arg == "--port" && has_value) config.port = static_cast<std::uint16_t>(std::stoul(argv[++i]));
            else if (arg == "--bind" && has_value) config.bind_address = argv[++i];
            else if (arg == "--seed" && has_value) config.seed = std::stoull(argv[++i]);
            else if (arg == "--players" && has_value) config.players = static_cast<std::uint32_t>(std::stoul(argv[++i]));
            else if (arg == "--replay" && has_value) config.replay_path = argv[++i];
            else if (arg == "--nav-file" && has_value) {
                std::ifstream in(argv[++i], std::ios::binary);
                const std::vector<char> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                std::vector<std::byte> bytes(raw.size());
                for (std::size_t k = 0; k < raw.size(); ++k) bytes[k] = static_cast<std::byte>(raw[k]);
                config.nav_map = thalassa::sim::nav::NavMap::deserialize(bytes);
                if (config.nav_map == nullptr) {
                    THALASSA_LOG_ERROR("cannot load nav map from {}", argv[i]);
                    return EXIT_FAILURE;
                }
            }
            else if (arg == "--map" && has_value) {
                auto file = thalassa::sim::load_map_file(argv[++i]);
                if (!file) {
                    THALASSA_LOG_ERROR("cannot load map file {}", argv[i]);
                    return EXIT_FAILURE;
                }
                config.map = std::make_shared<const thalassa::sim::MapDef>(std::move(file->content));
                map_nav = std::move(file->nav_map);
                map_path = argv[i];
            }
            else if (arg == "--client-spawns") config.client_spawns = true;
            else if (arg == "--exit-after-match") config.exit_after_match = true;
            else if (arg == "--matchmaking") config.matchmaking = true;
            else if (arg == "--team-size" && has_value) config.server.matchmaking.rules.players_per_team = static_cast<std::uint32_t>(std::stoul(argv[++i]));
            else if (arg == "--pick-seconds" && has_value) config.server.matchmaking.rules.pick_seconds = std::stod(argv[++i]);
            else if (arg == "--max-matches" && has_value) config.server.matchmaking.max_matches = static_cast<std::uint32_t>(std::stoul(argv[++i]));
            else if (arg == "--max-clients" && has_value) config.server.max_clients = std::stoul(argv[++i]);
            else { usage(); return arg == "--help" ? EXIT_SUCCESS : EXIT_FAILURE; }
        } catch (const std::exception&) {
            usage();
            return EXIT_FAILURE;
        }
    }

    if (config.map != nullptr) {
        if (config.nav_map != nullptr) {
            THALASSA_LOG_ERROR("--map carries its own nav map: drop --nav-file");
            return EXIT_FAILURE;
        }
        config.nav_map = map_nav;
    }

    std::string error;
    auto server = thalassa::server::DedicatedServer::create(config, &error);
    if (server == nullptr) {
        THALASSA_LOG_ERROR("cannot start server: {}", error);
        return EXIT_FAILURE;
    }
    g_server = server.get();
    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    if (config.matchmaking) {
        const auto& rules = config.server.matchmaking.rules;
        THALASSA_LOG_INFO("Thalassa dedicated server listening on {}:{}  matchmaking {}v{}, {} s to pick, up to {} matches  seed {}  map {} (hash {:016x}, nav {:016x})",
                          config.bind_address, server->port(), rules.players_per_team, rules.players_per_team, rules.pick_seconds,
                          config.server.matchmaking.max_matches, config.seed, map_path, thalassa::sim::map_hash(*config.map),
                          config.nav_map ? config.nav_map->hash() : std::uint64_t{0});
    } else if (const thalassa::sim::MapDef* map = config.map.get()) {
        THALASSA_LOG_INFO("Thalassa dedicated server listening on {}:{}  match id {}  seed {}  map {} (hash {:016x}, nav {:016x}): "
                          "{} trees, {} units, {} shops, {} camps, {} lanes, {} rune spots",
                          config.bind_address, server->port(), server->match_id().value(), config.seed, map_path,
                          thalassa::sim::map_hash(*map), config.nav_map ? config.nav_map->hash() : std::uint64_t{0}, map->trees.size(),
                          map->units.size(), map->shops.size(), map->camps.size(), map->lanes.size(), map->rune_spots.size());
    } else {
        THALASSA_LOG_INFO("Thalassa dedicated server listening on {}:{}  match id {}  seed {}  arena for {} players",
                          config.bind_address, server->port(), server->match_id().value(), config.seed, config.players);
    }
    server->run();

    const auto& stats = server->game().stats();
    const bool hosted = server->game().has_match(server->match_id());
    THALASSA_LOG_INFO("shutting down: tick {}, joined {}, dropped {}, commands ok/rejected {}/{}, desyncs reported {}",
                      hosted ? thalassa::core::to_u64(server->game().host().match_tick(server->match_id())) : std::uint64_t{0},
                      stats.clients_joined, stats.clients_dropped, stats.commands_accepted, stats.commands_rejected, stats.desyncs_reported);
    // An ended match was saved when it ended.
    if (!config.replay_path.empty() && !server->exit_requested() && !server->game().running_matches().empty()) {
        if (server->save_replay()) THALASSA_LOG_INFO("replay written to {}", server->current_replay_path().string());
        else THALASSA_LOG_ERROR("failed to write replay to {}", server->current_replay_path().string());
    }
    g_server = nullptr;
    return EXIT_SUCCESS;
}
