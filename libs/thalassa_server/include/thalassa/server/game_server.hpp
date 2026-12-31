#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "thalassa/core/types.hpp"
#include "thalassa/net/protocol.hpp"
#include "thalassa/net/reliable_channel.hpp"
#include "thalassa/net/transport.hpp"
#include "thalassa/server/match_host.hpp"
#include "thalassa/server/matchmaker.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/map_def.hpp"
#include "thalassa/sim/nav/nav_map.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/replay_recording.hpp"

// GameServer: the dedicated-server end of networked play. Sits on any
// ITransport (loopback in tests, UDP later), hosts matches through
// MatchHost, and speaks the protocol in thalassa/net/protocol.hpp:
//
//   - accepts Hello, assigns a player id and team, replies Welcome
//   - validates every client command (see "Authority" below) and schedules it
//     for its target tick
//   - ticks all matches at a fixed rate from the time you pass to update()
//   - streams each client the authoritative command log in batches (a late
//     joiner receives the whole history, so it converges by replaying it)
//   - sends each client the match's state hash (sim::world_checksum) after every net::kStateHashIntervalTicks
//     ticks, so clients can detect a desync (docs/online_match.md)
//   - drops silent clients
//   - answers ServerInfoRequest (status probes, net::ServerProbe) from anyone, joined or not; a peer that only
//     probes is dropped once the answer is acknowledged
//   - with MatchmakingPolicy: logs players in, queues them and runs their hero pick (Matchmaker), then makes their match
//     with player ids, teams and heroes from the lobby's seats; only a seat's token joins it (docs/matchmaking.md)
//
// Authority: clients are untrusted. A MoveTo is accepted only for an entity
// the sending player OWNS. Client SpawnUnit is refused unless
// ClientSpawnPolicy::enabled, and even then the client only REQUESTS a unit:
// it names a server-defined template (Command::unit_type) and a position; the
// server rejects unknown templates, positions outside the team's spawn area,
// spawns faster than min_ticks_between_spawns, and spawns beyond
// max_units_per_player (living units + spawns still waiting for their tick),
// then overwrites owner, team and ALL stats from the template. A client can
// therefore never choose health, damage, team or owner. Target ticks are
// clamped to [now, now + max lead].
// Spawning the initial units is the server's job: schedule_command().
//
// Every command the simulation ever runs is recorded in the match's command
// log at the moment its tick runs, so the log is exactly what the match
// executed no matter what packets were lost. export_replay() turns it into a
// ReplayRecording that replays bit-identically.

namespace thalassa::server {

// A unit a client may ask for. `stats` is a complete spawn command (health, damage,
// range, cooldown, attack kind/windup/projectile speed); its position, owner and team
// are ignored and replaced per request.
struct UnitTemplate {
    std::uint32_t id = 0;  // what clients put in Command::unit_type (must be non-zero)
    sim::Command stats;
};

// Where a team may spawn units (axis-aligned box, meters, Thalassa coordinates).
struct SpawnArea {
    std::int32_t team = 0;
    core::math::Vec3 min{0.0, 0.0, 0.0};
    core::math::Vec3 max{0.0, 0.0, 0.0};
};

struct ClientSpawnPolicy {
    bool enabled = false;
    std::vector<UnitTemplate> templates;
    // UnitDef ids (GameData) clients may spawn. A request naming one of these is stamped with
    // sim::Command::spawn_from_def: all stats come from the def, never from the client.
    // Checked after `templates`, so legacy template ids keep working.
    std::vector<std::uint32_t> unit_defs;
    // If empty, clients may spawn anywhere. If not empty, a request must lie inside an
    // area of the SENDER's team (a team without an area cannot spawn).
    std::vector<SpawnArea> areas;
    std::uint32_t max_units_per_player = 50;
    std::uint32_t min_ticks_between_spawns = 10;  // per player (10 ticks = 6 spawns/second at 60 Hz)
};

// A building a client may ask for. `stats` is a complete SpawnObstacle/PlaceBuilding command: footprint
// (radius / half_y), health (with_health), optional attack (with_attack, as_ranged ...). Its position, owner,
// team and unit_type are replaced per request; `id` becomes the Obstacle::kind of the building, so
// presentation can tell which building it is.
struct BuildingTemplate {
    std::uint32_t id = 0;  // what clients put in Command::unit_type (must be non-zero)
    sim::Command stats;
};

// Like ClientSpawnPolicy: clients only name a template and a center. The server refuses unknown templates,
// centers outside the sender's team build area, requests faster than min_ticks_between_builds, requests
// beyond max_buildings_per_player (standing + still queued), and placements the rules refuse right now
// (sim::check_placement; the simulation checks again when the command actually runs).
struct ClientBuildPolicy {
    bool enabled = false;
    std::vector<BuildingTemplate> templates;
    // Same meaning as ClientSpawnPolicy::areas, for the footprint CENTER; empty = anywhere.
    std::vector<SpawnArea> areas;
    std::uint32_t max_buildings_per_player = 10;
    std::uint32_t min_ticks_between_builds = 30;
};

// Heroes on a map (docs/online_match.md): a client of a match with a map asks for its hero once, with
// sim::Command::request_spawn(hero UnitDef, any position). The server accepts one hero per player, a def of the
// GameData hero pool (kUnitFlagHeroPool), and places it at the player's team's hero start of the map (sim::hero_start):
// the first hero of a team on the start, the next ones in a ring of `ring_radius` meters around it (five seats, like the
// local lobby match). The client chooses only the def: position, owner and team come from the server.
struct ClientHeroPolicy {
    bool enabled = false;
    core::Scalar ring_radius = 2.0;
};

// Matchmaking (docs/matchmaking.md): the server makes matches for the players who search, all on this content. Needs a map
// with a hero start per team and GameData with a hero pool.
struct MatchmakingPolicy {
    bool enabled = false;
    MatchmakerRules rules;
    std::uint32_t max_matches = 4;  // running at once; lobbies count, further players wait in the queue
    // A match starts ticking once every seat has joined, or after this long without the rest (they can still join). When
    // nobody came at all it ends as Abandoned.
    double load_timeout_seconds = 90.0;
    std::uint64_t seed = 1;  // of the first match (the next ones count up) and the random picks
    std::shared_ptr<const sim::MapDef> map;
    std::shared_ptr<const sim::nav::NavMap> nav_map;
    std::shared_ptr<const sim::GameData> game_data;  // null = builtin
};

struct ServerConfig {
    double tick_duration_seconds = 1.0 / 60.0;  // must equal SimWorld's tick duration (1/60)
    std::uint32_t batch_interval_ticks = 3;     // how often "up to tick N is final" is sent when idle
    std::size_t max_clients = 64;
    std::uint32_t max_command_lead_ticks = 120;  // furthest future tick a client may target
    ClientSpawnPolicy client_spawns;
    ClientBuildPolicy client_buildings;
    ClientHeroPolicy client_heroes;
    MatchmakingPolicy matchmaking;
    double join_timeout_seconds = 5.0;  // peers that never complete a Hello are dropped
    std::uint32_t max_catchup_ticks = 8;  // ticks run per update() at most (avoids a spiral after a stall)
    // The end of a match (docs/online_match.md): a decided match (an ancient fell) runs this much longer, so clients
    // can show the fall and their end screen, then ends; a match whose players all left ends after the timeout.
    double match_end_grace_seconds = 10.0;
    double empty_match_timeout_seconds = 30.0;
    // True: a match does not tick until its first player joined (a dedicated server waiting for players does not run
    // minutes of waves a late joiner would have to replay). False: matches tick from creation (tests, the arena demo).
    bool wait_for_first_player = false;
    net::ChannelConfig channel;
};

// A match the server ended (take_finished_matches): why, who won, and everything it ran as a replay.
struct FinishedMatch {
    core::MatchId match{};
    net::MatchEndReason reason = net::MatchEndReason::Decided;
    std::int32_t winner_team = -1;
    std::uint64_t end_tick = 0;
    sim::ReplayRecording replay;
};

struct ServerStats {
    std::uint64_t clients_joined = 0;
    std::uint64_t clients_dropped = 0;
    std::uint64_t commands_accepted = 0;
    std::uint64_t commands_rejected = 0;
    std::uint64_t malformed_messages = 0;
    std::uint64_t joins_rejected = 0;
    std::uint64_t info_requests = 0;  // ServerInfoRequest answered
    std::uint64_t desyncs_reported = 0;  // DesyncReport from clients (each also logged as a warning)
    std::uint64_t matches_finished = 0;
};

class GameServer {
public:
    GameServer(net::ITransport& transport, ServerConfig config, double now);

    // Creates a match. Players join it by id.
    // `nav_map` (optional): clients must present the same map hash to join, and
    // exported replays embed it. `game_data` likewise (hash checked at join, embedded in replays);
    // null = GameData::builtin().
    // `map` (optional; docs/map_file.md): its content is put on the ground by the first commands of tick 0
    // (sim::map_setup_commands, so they are in the history and the replay like any other), and clients must present
    // the same sim::map_hash to join. Check it first with sim::validate_map: a refused entry is just missing.
    [[nodiscard]] core::MatchId create_match(std::uint64_t rng_seed,
                                             std::shared_ptr<const sim::nav::NavMap> nav_map = nullptr,
                                             std::shared_ptr<const sim::GameData> game_data = nullptr,
                                             std::shared_ptr<const sim::MapDef> map = nullptr);

    // Server-authoritative command (e.g. initial spawns), scheduled for
    // `target_tick` (clamped up to the match's next tick if already past).
    void schedule_command(core::MatchId match, core::SimTick target_tick, const sim::Command& command);

    // Pumps the network, ticks matches (using `now`), streams batches, drops dead clients.
    void update(double now);

    // Pause/resume simulation ticking (networking keeps running). Handy for tests.
    void set_ticking(bool ticking) noexcept { ticking_ = ticking; }

    [[nodiscard]] const MatchHost& host() const noexcept { return host_; }
    [[nodiscard]] std::size_t client_count() const noexcept { return clients_.size(); }
    [[nodiscard]] const ServerStats& stats() const noexcept { return stats_; }

    // Everything the match has executed so far, as a replay (see class comment).
    [[nodiscard]] sim::ReplayRecording export_replay(core::MatchId match) const;

    // Matches that ended since the last call (each once). The server stops ticking an ended match, sends its clients the
    // last batches, state hashes and MatchEnded, drops them and then forgets the match (has_match turns false).
    [[nodiscard]] std::vector<FinishedMatch> take_finished_matches();
    [[nodiscard]] bool has_match(core::MatchId match) const { return matches_.contains(match.value()); }
    // The matches still running, in the order they were made.
    [[nodiscard]] std::vector<core::MatchId> running_matches() const;
    // Null without matchmaking.
    [[nodiscard]] const Matchmaker* matchmaker() const noexcept { return matchmaker_.get(); }

private:
    struct LoggedCommand {
        std::uint64_t tick;
        sim::Command command;
    };
    // A player's place in a match made by matchmaking. It outlives the connection: the token joins again as the same player.
    struct MatchSeat {
        std::uint64_t token = 0;
        std::uint32_t player_id = 0;
        std::int32_t team = 0;
        bool joined = false;  // at least once
    };
    struct MatchState {
        std::vector<MatchSeat> seats;  // empty: anybody with the match id joins
        bool started = false;          // it ticks (wait_for_first_player / the seats' loading)
        double created_at = 0.0;
        std::uint64_t seed = 0;
        std::shared_ptr<const sim::nav::NavMap> nav_map;
        std::shared_ptr<const sim::GameData> game_data;
        std::shared_ptr<const sim::MapDef> map;  // null: no map
        std::uint64_t map_hash = 0;
        std::map<std::int32_t, std::uint32_t> hero_seats;  // team -> heroes placed (ClientHeroPolicy)
        std::vector<net::StateHash> state_hashes;  // every kStateHashIntervalTicks ticks, ascending
        std::optional<std::uint64_t> decided_tick;  // ticks run when components::MatchResult appeared
        std::uint64_t empty_ticks = 0;              // ticks in a row without a joined player (after someone joined)
        bool ended = false;
        std::uint64_t end_tick = 0;
        double ended_at = 0.0;
        std::int32_t winner_team = -1;
        net::MatchEndReason end_reason = net::MatchEndReason::Decided;
        std::vector<LoggedCommand> history;                 // executed commands, ascending tick, execution order
        std::multimap<std::uint64_t, sim::Command> scheduled;  // future commands (insertion order kept per tick)
        std::uint32_t players_joined = 0;
    };
    enum class ClientPhase : std::uint8_t { AwaitingHello, Session, Joined };  // Session: logged in for matchmaking
    struct Client {
        Client(net::ITransport& t, net::PeerId peer, double now, const net::ChannelConfig& cc)
            : channel(t, peer, now, cc), connected_at(now) {}
        net::ReliableChannel channel;
        double connected_at;
        ClientPhase phase = ClientPhase::AwaitingHello;
        core::MatchId match{};
        core::PlayerId player{};
        std::int32_t team = 0;
        std::uint64_t seat_token = 0;  // 0: the match has no seats
        std::size_t history_cursor = 0;  // next history entry to send
        std::uint64_t last_up_to_sent = 0;
        bool leaving = false;
        bool has_spawned = false;
        std::uint64_t last_spawn_tick = 0;  // match tick of the last accepted spawn request
        bool has_built = false;
        std::uint64_t last_build_tick = 0;  // match tick of the last accepted building request
        bool has_hero = false;  // ClientHeroPolicy: this player's hero was accepted
        std::size_t hash_cursor = 0;  // next state hash to send
        bool end_sent = false;  // MatchEnded sent: dropped once it is acknowledged
        double end_sent_at = 0.0;
    };

    void receive_datagrams(double now);
    void handle_message(net::PeerId peer, Client& client, const net::ChannelMessage& message, double now);
    void handle_hello(net::PeerId peer, Client& client, const net::HelloMsg& hello);
    void handle_login(net::PeerId peer, Client& client, const net::LoginMsg& login);
    void handle_session_message(net::PeerId peer, net::MessageType type, const net::ChannelMessage& message);
    void reject(Client& client, net::RejectReason reason);
    void run_matchmaking(double now);
    void start_lobby_match(const ReadyLobby& lobby);
    [[nodiscard]] bool ready_to_start(core::MatchId id, MatchState& match);
    void handle_client_command(Client& client, const net::ClientCommandMsg& msg);
    void handle_server_info_request(Client& client, double now);
    void handle_desync_report(const Client& client, const net::DesyncReportMsg& report);
    [[nodiscard]] bool validate_and_stamp(Client& client, MatchState& match, sim::Command& command);
    [[nodiscard]] bool validate_hero_request(Client& client, MatchState& match, sim::Command& command);
    [[nodiscard]] bool validate_spawn_request(Client& client, const MatchState& match, sim::Command& command);
    [[nodiscard]] bool validate_building_request(Client& client, const MatchState& match, sim::Command& command);
    void step_matches();
    void flush_batches(Client& client);
    void flush_state_hashes(Client& client);
    void check_match_end(core::MatchId id, MatchState& match);
    void end_match(core::MatchId id, MatchState& match, net::MatchEndReason reason);
    void send_match_end(Client& client, const MatchState& match, double now);
    void forget_ended_matches(double now);
    void prune_clients(double now);

    net::ITransport& transport_;
    ServerConfig config_;
    MatchHost host_;
    std::map<core::MatchId::ValueType, MatchState> matches_;  // ordered: deterministic iteration
    std::map<net::PeerId, std::unique_ptr<Client>> clients_;
    core::PlayerId::ValueType next_player_id_ = 1;
    ServerStats stats_;
    std::unique_ptr<Matchmaker> matchmaker_;  // null: no matchmaking
    std::uint64_t matchmade_ = 0;             // matches made by it (seeds)

    bool ticking_ = true;
    double next_tick_time_;
    double started_at_;  // for ServerInfo::uptime_seconds
    double now_ = 0.0;  // the time of the current update()
    std::vector<FinishedMatch> finished_;
};

}  // namespace thalassa::server
