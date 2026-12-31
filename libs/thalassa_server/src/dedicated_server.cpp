#include "thalassa/server/dedicated_server.hpp"

#include <chrono>
#include <thread>

#include "thalassa/core/log.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/replay_file.hpp"

namespace thalassa::server {

namespace {

double steady_seconds() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
}

// Players 1..N, three units each, teams on opposite sides (player i: team i-1).
void spawn_arena(GameServer& server, core::MatchId match, std::uint32_t players) {
    for (std::uint32_t p = 1; p <= players; ++p) {
        const double x = (p % 2 == 1) ? -12.0 : 12.0;
        const double x_offset = static_cast<double>((p - 1) / 2) * 3.0 * ((p % 2 == 1) ? -1.0 : 1.0);
        for (int i = 0; i < 3; ++i) {
            sim::Command c = sim::Command::spawn_unit({x + x_offset, i * 3.0 + (p % 2 == 0 ? 1.0 : 0.0), 0.0},
                                                      core::PlayerId{p}, static_cast<std::int32_t>(p - 1), 120.0,
                                                      12.0, 15.0, 0.8);
            if (i == 1) c = (p % 2 == 1) ? c.as_melee(0.2) : c.as_ranged(0.25, 30.0);
            server.schedule_command(match, core::SimTick{0}, c);
        }
    }
}

void configure_client_spawns(ServerConfig& server, std::uint32_t players) {
    ClientSpawnPolicy& p = server.client_spawns;
    p.enabled = true;
    // Data-driven units (GameData ids): clients may ask for these by def id; legacy templates 1-3 stay for old clients.
    p.unit_defs = {sim::kUnitFootman, sim::kUnitArcher, sim::kUnitScout};
    p.templates.push_back({1, sim::Command::spawn_unit({}, core::PlayerId{}, 0, 140.0, 14.0, 2.5, 0.9).as_melee(0.25)});
    p.templates.push_back({2, sim::Command::spawn_unit({}, core::PlayerId{}, 0, 90.0, 11.0, 15.0, 1.0).as_ranged(0.3, 30.0)});
    p.templates.push_back({3, sim::Command::spawn_unit({}, core::PlayerId{}, 0, 100.0, 12.0, 15.0, 0.8)});
    for (std::uint32_t team = 0; team < players; ++team) {
        const bool left = team % 2 == 0;
        p.areas.push_back({static_cast<std::int32_t>(team),
                           {left ? -20.0 : 8.0, -5.0, -1.0}, {left ? -8.0 : 20.0, 15.0, 1.0}});
    }
    p.max_units_per_player = 12;
    p.min_ticks_between_spawns = 10;

    // Buildings (keys 4 / 5 in the Unreal net controller): 1 = house, 2 = arrow tower.
    ClientBuildPolicy& b = server.client_buildings;
    b.enabled = true;
    b.templates.push_back({1, sim::Command::spawn_obstacle_box({}, 2.0, 2.0, 1).with_health(400.0)});
    b.templates.push_back({2, sim::Command::spawn_obstacle_circle({}, 1.0, 2)
                                  .with_health(600.0)
                                  .with_attack(18.0, 14.0, 1.0)
                                  .as_ranged(0.3, 30.0)});
    for (std::uint32_t team = 0; team < players; ++team) {
        const bool left = team % 2 == 0;
        b.areas.push_back({static_cast<std::int32_t>(team),
                           {left ? -30.0 : 6.0, -15.0, -1.0}, {left ? -6.0 : 30.0, 25.0, 1.0}});
    }
    b.max_buildings_per_player = 8;
    b.min_ticks_between_builds = 30;
}

}  // namespace

std::unique_ptr<DedicatedServer> DedicatedServer::create(const DedicatedServerConfig& config, std::string* error) {
    if (config.map != nullptr) {
        const auto& data = config.game_data ? config.game_data : sim::GameData::builtin();
        std::string why;
        if (!sim::validate_map(*config.map, *data, &why)) {
            if (error != nullptr) *error = "invalid map: " + why;
            return nullptr;
        }
        if (config.client_spawns) {
            if (error != nullptr) *error = "client spawns are for the arena, not for a map";
            return nullptr;
        }
    }
    if (config.matchmaking) {
        const char* why = nullptr;
        const std::uint32_t team = config.server.matchmaking.rules.players_per_team;
        if (config.map == nullptr) why = "matchmaking needs a map";
        else if (sim::hero_start(*config.map, 0) == nullptr || sim::hero_start(*config.map, 1) == nullptr) why = "matchmaking needs a hero start for both teams";
        else if (sim::hero_pool(config.game_data ? *config.game_data : *sim::GameData::builtin()).empty()) why = "matchmaking needs a hero pool";
        else if (config.exit_after_match) why = "matchmaking hosts match after match: drop exit_after_match";
        else if (team < 1 || std::size_t{team} * 2 > net::kMaxLobbySeats) why = "a team has 1 to 5 players";
        if (why != nullptr) {
            if (error != nullptr) *error = why;
            return nullptr;
        }
    }
    std::unique_ptr<DedicatedServer> s(new DedicatedServer());
    s->config_ = config;

    net::UdpConfig udp;
    udp.bind_address = config.bind_address;
    udp.port = config.port;
    s->transport_ = net::UdpTransport::create(udp, error);
    if (s->transport_ == nullptr) return nullptr;

    s->start_seconds_ = steady_seconds();
    ServerConfig server_config = config.server;
    if (config.client_spawns) configure_client_spawns(server_config, config.players);
    server_config.client_heroes.enabled = config.map != nullptr;  // players ask for their hero on a map
    server_config.wait_for_first_player = true;  // the match starts with its first player, not with the process
    server_config.matchmaking.enabled = config.matchmaking;
    if (config.matchmaking) {
        server_config.matchmaking.seed = config.seed;
        server_config.matchmaking.map = config.map;
        server_config.matchmaking.nav_map = config.nav_map;
        server_config.matchmaking.game_data = config.game_data;
    }
    s->game_ = std::make_unique<GameServer>(*s->transport_, server_config, 0.0);
    if (!config.matchmaking) s->start_match();
    return s;
}

DedicatedServer::~DedicatedServer() {
    if (!config_.replay_path.empty() && !saved_ && game_ != nullptr) (void)save_replay();
}

double DedicatedServer::wall_now() const { return steady_seconds() - start_seconds_; }

void DedicatedServer::start_match() {
    // Each match its own seed (the first one the configured seed), the same map / arena.
    match_ = game_->create_match(config_.seed + matches_started_, config_.nav_map, config_.game_data, config_.map);
    ++matches_started_;
    saved_ = false;
    if (config_.map == nullptr) spawn_arena(*game_, match_, config_.players);
}

void DedicatedServer::on_match_finished(const FinishedMatch& finished) {
    if (!config_.replay_path.empty() && finished.end_tick > 0) {  // tick 0: nobody ever came
        const std::filesystem::path path = replay_path_for(finished.match);
        if (sim::save_replay_file(path, finished.replay)) {
            THALASSA_LOG_INFO("replay of match {} written to {}", finished.match.value(), path.string());
        } else {
            THALASSA_LOG_ERROR("failed to write the replay of match {} to {}", finished.match.value(), path.string());
        }
    }
    if (config_.matchmaking || finished.match != match_) return;
    if (config_.exit_after_match) {
        saved_ = true;  // nothing more to save on shutdown
        exit_requested_ = true;  // run() / run_for() return (now, or at once if called later)
        return;
    }
    start_match();
    THALASSA_LOG_INFO("next match: id {}", match_.value());
}

std::filesystem::path DedicatedServer::replay_path_for(core::MatchId match) const {
    if (match.value() == 0) return config_.replay_path;
    std::filesystem::path path = config_.replay_path;
    path.replace_filename(config_.replay_path.stem().string() + "_" + std::to_string(match.value()) +
                          config_.replay_path.extension().string());
    return path;
}

void DedicatedServer::poll(double now) {
    game_->update(now);
    for (const FinishedMatch& finished : game_->take_finished_matches()) on_match_finished(finished);
}

void DedicatedServer::run() {
    running_.store(true, std::memory_order_relaxed);
    while (running_.load(std::memory_order_relaxed) && !exit_requested_) {
        poll(wall_now());
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void DedicatedServer::run_for(double seconds) {
    running_.store(true, std::memory_order_relaxed);
    const double end = wall_now() + seconds;
    while (running_.load(std::memory_order_relaxed) && !exit_requested_ && wall_now() < end) {
        poll(wall_now());
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

bool DedicatedServer::save_replay() const {
    if (config_.replay_path.empty()) return false;
    const std::vector<core::MatchId> running = game_->running_matches();
    bool ok = !running.empty();
    for (const core::MatchId match : running) ok &= sim::save_replay_file(replay_path_for(match), game_->export_replay(match));
    // `saved_` is only bookkeeping for the destructor.
    const_cast<DedicatedServer*>(this)->saved_ = ok;
    return ok;
}

}  // namespace thalassa::server
