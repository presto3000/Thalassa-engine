#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include "thalassa/core/types.hpp"
#include "thalassa/net/udp_transport.hpp"
#include "thalassa/server/game_server.hpp"

// DedicatedServer: a GameServer on a real UDP socket with a wall-clock loop.
// This is what the headless server executable runs, and it is a library class
// (not code in main) so tests can host one in-process on 127.0.0.1.
//
// It owns one match. With a map (`map`, from a map file: docs/map_file.md) the match starts on that map (its content
// is spawned at tick 0, joiners must hold the same map); without one it spawns the demo arena for `players` players
// at tick 0 (3 units each: legacy / melee / ranged mix, teams facing each other). It
// writes each match's replay (`replay_path`) when it ends and on shutdown, and starts the next match (or stops:
// `exit_after_match`) when the server ends one (docs/online_match.md). The
// replay comes from the server's own executed-command log, so packet loss
// on any client link cannot affect it.
//
// With `matchmaking` it hosts no match of its own: players search, pick heroes and get a match each time a lobby is full,
// several at once (docs/matchmaking.md).
//
//   auto s = DedicatedServer::create(config, &error);
//   s->run();           // blocks until stop()   (or run_for(seconds) in tests)
//   s->stop();          // thread/signal safe

namespace thalassa::server {

struct DedicatedServerConfig {
    std::string bind_address = "0.0.0.0";
    std::uint16_t port = 27015;
    std::uint64_t seed = 1;
    std::uint32_t players = 2;  // arena size: players 1..N get units
    // Where replays go (empty = not saved): the first match's at this path, a later match N's next to it as
    // <stem>_<N><extension>. A match is saved when the server ends it (decided or abandoned: GameServer) and the
    // running one on shutdown.
    std::filesystem::path replay_path;
    // When the match ends: false = start the next one on the same map (a new match id, printed in the log), true = stop
    // run() (one process per match, e.g. one container per match).
    bool exit_after_match = false;
    // Let players spawn units. Offered unit types: 1 = footman (melee), 2 = archer (ranged),
    // 3 = scout (legacy instant attack); each team may spawn on its own side of the arena
    // (x in [-20,-8] for even teams, [8,20] for odd), up to 12 units per player.
    bool client_spawns = false;
    std::shared_ptr<const sim::nav::NavMap> nav_map;  // optional; joiners must hold the same map
    std::shared_ptr<const sim::GameData> game_data;   // optional (null = builtin); joiners must hold the same data
    // Optional: the match's map content (sim::MapFile::content; its nav map goes in `nav_map`). Replaces the arena;
    // create() refuses a map that does not pass sim::validate_map, and refuses `client_spawns` with a map (the spawn
    // and build areas are the arena's).
    std::shared_ptr<const sim::MapDef> map;
    // Matches are made for the players who search (docs/matchmaking.md) on `map`: create() refuses it without a map that
    // has a hero start for both teams, and with `exit_after_match`. The rules (team size, pick time, matches at once) are
    // server.matchmaking's; its content and seed come from this config.
    bool matchmaking = false;
    ServerConfig server;
};

class DedicatedServer {
public:
    [[nodiscard]] static std::unique_ptr<DedicatedServer> create(const DedicatedServerConfig& config,
                                                                 std::string* error = nullptr);
    ~DedicatedServer();

    // One iteration of the loop with an explicit clock (seconds since start).
    void poll(double now);

    // Blocking loops. Sleep ~1 ms between iterations when idle.
    void run();
    void run_for(double seconds);
    void stop() noexcept { running_.store(false, std::memory_order_relaxed); }
    // exit_after_match and the match ended: run() / run_for() return (and return at once if called again).
    [[nodiscard]] bool exit_requested() const noexcept { return exit_requested_; }

    // Writes the running matches' replays now (also done automatically on destruction when replay_path is set); an ended
    // match was saved when it ended. False: nothing to save, or a file could not be written.
    [[nodiscard]] bool save_replay() const;
    // Where save_replay writes the hosted match (replay_path for match 0, <stem>_<id><ext> later).
    [[nodiscard]] std::filesystem::path current_replay_path() const { return replay_path_for(match_); }

    [[nodiscard]] std::uint16_t port() const noexcept { return transport_->local_port(); }
    // The hosted match (without matchmaking).
    [[nodiscard]] core::MatchId match_id() const noexcept { return match_; }
    [[nodiscard]] GameServer& game() noexcept { return *game_; }
    [[nodiscard]] const GameServer& game() const noexcept { return *game_; }
    [[nodiscard]] const net::UdpTransport& transport() const noexcept { return *transport_; }

private:
    DedicatedServer() = default;
    [[nodiscard]] double wall_now() const;
    void start_match();
    void on_match_finished(const FinishedMatch& finished);
    [[nodiscard]] std::filesystem::path replay_path_for(core::MatchId match) const;

    DedicatedServerConfig config_;
    std::unique_ptr<net::UdpTransport> transport_;
    std::unique_ptr<GameServer> game_;
    core::MatchId match_{};
    std::atomic<bool> running_{false};
    double start_seconds_ = 0.0;
    bool saved_ = false;
    std::uint64_t matches_started_ = 0;
    bool exit_requested_ = false;  // exit_after_match: the match ended
};

}  // namespace thalassa::server
