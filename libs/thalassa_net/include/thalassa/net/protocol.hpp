#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "thalassa/net/wire.hpp"
#include "thalassa/sim/commands.hpp"

// The game protocol spoken over ReliableChannel between GameClient and
// GameServer. All messages here are sent RELIABLY (exactly once, in order).
//
// Model (see docs/milestone3_networking_design.md): the simulation is
// deterministic, so the server does not stream world state; it streams the
// AUTHORITATIVE COMMAND LOG. A client that applies the same commands on the
// same ticks reproduces the server's world exactly, and predicts ahead of it
// with its own commands (PredictedClient). Bandwidth is tiny and a late
// joiner just replays the history.
//
//   client -> server
//     Hello          join a match (protocol version check)
//     ClientCommand  "run this command on tick T"
//     Goodbye        leaving
//     ServerInfoRequest  "how are you?" (a status probe; also before / without joining)
//     DesyncReport   "my world differed from your state hash at tick T" (logged by the server)
//   (matchmaking and the hero pick, before a match: session_protocol.hpp)
//   server -> client
//     Welcome        you are player P on team X; match seed; current tick
//     Reject         join refused (reason)
//     Batch          authoritative commands, plus "every tick < up_to_tick is final"
//     ServerInfo     protocol version, GameData hash, uptime, players, matches (answer to ServerInfoRequest)
//     StateHashes    world_checksum of the match after every kStateHashIntervalTicks ticks (desync detection)
//     MatchEnded     the match is over (decided or abandoned): no more batches; the server drops the client after it
//
// Decoders return nullopt for ANY malformed message (short, bad enum, NaN
// numbers, trailing bytes): network input is untrusted and must never crash.

namespace thalassa::net {

inline constexpr std::uint32_t kProtocolVersion = 35;  // v2: Command carries unit_type (client spawn requests); v3: + radius; v4: nav map hash in Hello/Welcome; v5: Command::target + AttackTarget; v6: obstacle commands, Command::half_y; v7: game data hash in Hello/Welcome, DataMismatch; v8: Command::CastAbility; v9: Command::LearnAbility; v10: move orders end exactly on the target (simulation rule: older builds would desync); v11: MoveTo mode in unit_type (move walks past enemies / attack-move); v12: item commands (BuyItem, SellItem, MoveItem, UseItem; SpawnShop is server-only); v13: cast points and leaps (simulation rules: older builds would desync), Command::GrantExperience (server-only); v14: leaps checked against walls along their path (simulation rule: older builds would desync); v15: Command::SetCheats (server-only); v16: Command::SpawnTree / ProtectBuilding (server-only), Dota map rules (older builds would desync); v17: Command::SpawnCamp (server-only), neutral creep AI and camps (older builds would desync); v18: lane creep target rules (priority, hero aggro, giving up a chase), heroes respawn (older builds would desync); v19: ServerInfoRequest / ServerInfo (server status for the start menu; docs/front_end.md), hero pool flag in the built-in GameData; v20: Command::AddLanePoint (server-only), lane creep waves in the simulation (older builds would desync); v21: map content hash in Hello / Welcome, RejectReason::MapMismatch (dedicated servers host maps from a map file), a Hello of another version is answered BadVersion, StateHashes (desync detection), heroes requested by clients on a map (ClientHeroPolicy); v22: DesyncReport (a client tells the server), MatchEnded (the server ends decided and abandoned matches); v23: kill streaks in the simulation (Wallet streak / multi-kill; older builds would desync); v24: attack backswing and attack range buffer (simulation rules, GameData v15: older builds would desync); v25: a unit whose walk is ended by an attack order / attack-move target / cast stops at once (it slid on with its last velocity; older builds would desync); v26: attack projectiles home on their target and hit only it (older builds would desync); v27: Command::CourierOrder, couriers and the stash (GameData v16; older builds would desync); v28: SellItem slots 9-14 sell from the stash (anywhere, also while dead), a dead hero buys into the stash, refund windows run in the stash and on the courier (older builds would desync); v29: Command::DropItem / GiveItem / PickUpItem, items on the ground (GameData v17; older builds would desync); v30: rule sets (GameData v18: the rule set is part of the data hash), Command::Harvest / Train / Build / CancelProduction / SetRally, SpawnResource (server-only) for the Rts rule set; the server refuses commands the match's rule set does not accept; v31: trees and high ground block the sight of ground units (GameData v19, nav map terrain levels; older builds would desync); v32: Command::SetLoadout, spellbook heroes (GameData v20; older builds would desync); v33: matchmaking and lobbies (session_protocol.hpp), HelloMsg::seat_token, WelcomeMsg::waiting_for_players, ServerInfo team size / searching (no simulation change); v34: runes (Command::SpawnRuneSpot / SpawnRune, server-only; GameData v21; older builds would desync); v35: buyback (Command::BuyBack; fountains; GameData v22)

enum class MessageType : std::uint8_t {
    Hello = 1,
    ClientCommand = 2,
    Goodbye = 3,
    ServerInfoRequest = 4,
    DesyncReport = 5,
    Login = 6,
    QueueJoin = 7,
    QueueLeave = 8,
    PickHero = 9,
    Welcome = 10,
    Reject = 11,
    Batch = 12,
    ServerInfo = 13,
    StateHashes = 14,
    MatchEnded = 15,
    LoginOk = 16,
    QueueStatus = 17,
    LobbyState = 18,
    MatchStart = 19,
};

enum class RejectReason : std::uint8_t {
    BadVersion = 1,
    UnknownMatch = 2,
    ServerFull = 3,
    NavMismatch = 4,  // client and match use different navigation maps
    DataMismatch = 5,  // client and server use different game data (units, effects)
    MapMismatch = 6,  // client and match use different map content (sim::map_hash; docs/map_file.md)
    NoMatchmaking = 7,  // a Login on a server that hosts a match without matchmaking
    BadSeat = 8,  // the match was made by matchmaking and the seat token is none of its seats'
};

// Wire rule across versions: `version` is the first field after the type, so the server can answer a client of another
// version BadVersion: decode_hello of another version returns only `version` (the rest is not read).
struct HelloMsg {
    std::uint32_t version = kProtocolVersion;
    std::uint32_t match_id = 0;
    std::uint64_t nav_hash = 0;  // hash of the client's nav map (0 = none); must equal the match's
    std::uint64_t data_hash = 0;  // hash of the client's GameData; must equal the server's
    std::uint64_t map_hash = 0;   // hash of the client's map content (sim::map_hash; 0 = none); must equal the match's
    std::uint64_t seat_token = 0;  // a match made by matchmaking: the seat (MatchStartMsg::seat_token); 0 otherwise
};
struct ClientCommandMsg {
    std::uint64_t target_tick = 0;
    sim::Command command;
};
struct WelcomeMsg {
    std::uint32_t player_id = 0;
    std::int32_t team = 0;
    std::uint32_t match_id = 0;
    std::uint64_t rng_seed = 0;
    double tick_duration_seconds = 1.0 / 60.0;
    std::uint64_t server_tick = 0;  // the server's current tick when it sent this
    std::uint64_t nav_hash = 0;     // the match's nav map hash (0 = none)
    std::uint64_t data_hash = 0;    // the server's GameData hash
    std::uint64_t map_hash = 0;     // the match's map content hash (0 = none)
    // The match stands at tick 0 until its players have loaded: the client's clock starts with the first Batch, not now.
    bool waiting_for_players = false;
};
struct RejectMsg {
    RejectReason reason = RejectReason::BadVersion;
};
// A status probe (net::ServerProbe; the start menu's server panel). Allowed before or without a Hello: the server
// answers and drops a peer that only probes once the answer is acknowledged.
struct ServerInfoRequestMsg {
    std::uint32_t version = kProtocolVersion;
    std::uint64_t data_hash = 0;  // the asker's GameData hash (the server only reports its own; the asker compares)
};
// Wire rule across versions: `version` is always the first field after the type, so a probe can tell an incompatible
// server from a silent one. decode_server_info of another version returns only `version` (the rest is not read).
struct ServerInfoMsg {
    std::uint32_t version = kProtocolVersion;
    std::uint64_t data_hash = 0;      // the server's GameData hash (joining needs the same)
    double uptime_seconds = 0.0;      // since the GameServer was created
    std::uint32_t players = 0;        // clients joined to a match
    std::uint32_t matches = 0;        // matches hosted
    std::uint32_t max_clients = 0;    // connection limit (players + probes + joins in progress)
    std::uint32_t team_size = 0;      // players per team of its matchmaking; 0: no matchmaking (join by match id)
    std::uint32_t searching = 0;      // players in the queue
};
// Desync detection (docs/online_match.md): the server hashes its match (sim::world_checksum) every
// kStateHashIntervalTicks ticks, at the tick boundary where that many ticks have run (tick = ticks simulated), and sends
// every hash to every joined client; the client hashes its confirmed world at the same boundaries and compares.
inline constexpr std::uint64_t kStateHashIntervalTicks = 60;  // once a second at 60 Hz
struct StateHash {
    std::uint64_t tick = 0;      // ticks simulated (a multiple of kStateHashIntervalTicks)
    std::uint64_t checksum = 0;  // sim::world_checksum after them
};
struct StateHashesMsg {
    std::vector<StateHash> hashes;  // ascending ticks
};
// The end of a match (docs/online_match.md). Sent after the last batch (every tick < end_tick is final) and the last
// state hash; the server then drops the client and forgets the match.
enum class MatchEndReason : std::uint8_t {
    Decided = 1,    // an ancient fell (components::MatchResult), plus the server's grace time for the end screen
    Abandoned = 2,  // every player left and none came back in time
};
struct MatchEndedMsg {
    std::uint32_t match_id = 0;
    std::uint64_t end_tick = 0;      // ticks the match ran
    std::int32_t winner_team = -1;   // Decided: the team that still has an ancient; else -1
    MatchEndReason reason = MatchEndReason::Decided;
};

// A client whose confirmed world differed from a StateHash tells the server once (the first differing tick).
struct DesyncReportMsg {
    std::uint64_t tick = 0;
    std::uint64_t client_checksum = 0;
};
inline constexpr std::size_t kStateHashesHeaderBytes = 3;  // type + u16 count
[[nodiscard]] constexpr std::size_t max_state_hashes(std::size_t max_message_bytes) {
    return (max_message_bytes - kStateHashesHeaderBytes) / 16;
}

struct BatchEntry {
    std::uint64_t tick = 0;
    sim::Command command;
};
struct BatchMsg {
    std::uint64_t up_to_tick = 0;  // every tick < up_to_tick is complete: no more commands will ever arrive for it
    std::vector<BatchEntry> entries;
};

// Encoded size of one Command, and the most entries a Batch can carry while
// fitting a ReliableChannel message.
inline constexpr std::size_t kCommandWireBytes = 129;
inline constexpr std::size_t kBatchHeaderBytes = 11;
inline constexpr std::size_t kBatchEntryBytes = 8 + kCommandWireBytes;
[[nodiscard]] constexpr std::size_t max_batch_entries(std::size_t max_message_bytes) {
    return (max_message_bytes - kBatchHeaderBytes) / kBatchEntryBytes;
}

[[nodiscard]] std::optional<MessageType> peek_type(std::span<const std::byte> message);

[[nodiscard]] std::vector<std::byte> encode(const HelloMsg& m);
[[nodiscard]] std::vector<std::byte> encode(const ClientCommandMsg& m);
[[nodiscard]] std::vector<std::byte> encode_goodbye();
[[nodiscard]] std::vector<std::byte> encode(const WelcomeMsg& m);
[[nodiscard]] std::vector<std::byte> encode(const RejectMsg& m);
[[nodiscard]] std::vector<std::byte> encode(const BatchMsg& m);
[[nodiscard]] std::vector<std::byte> encode(const ServerInfoRequestMsg& m);
[[nodiscard]] std::vector<std::byte> encode(const ServerInfoMsg& m);
[[nodiscard]] std::vector<std::byte> encode(const StateHashesMsg& m);
[[nodiscard]] std::vector<std::byte> encode(const DesyncReportMsg& m);
[[nodiscard]] std::vector<std::byte> encode(const MatchEndedMsg& m);

[[nodiscard]] std::optional<HelloMsg> decode_hello(std::span<const std::byte> message);
[[nodiscard]] std::optional<ClientCommandMsg> decode_client_command(std::span<const std::byte> message);
[[nodiscard]] std::optional<WelcomeMsg> decode_welcome(std::span<const std::byte> message);
[[nodiscard]] std::optional<RejectMsg> decode_reject(std::span<const std::byte> message);
[[nodiscard]] std::optional<BatchMsg> decode_batch(std::span<const std::byte> message);
[[nodiscard]] std::optional<ServerInfoRequestMsg> decode_server_info_request(std::span<const std::byte> message);
[[nodiscard]] std::optional<ServerInfoMsg> decode_server_info(std::span<const std::byte> message);
[[nodiscard]] std::optional<StateHashesMsg> decode_state_hashes(std::span<const std::byte> message);
[[nodiscard]] std::optional<DesyncReportMsg> decode_desync_report(std::span<const std::byte> message);
[[nodiscard]] std::optional<MatchEndedMsg> decode_match_ended(std::span<const std::byte> message);

// Exposed for tests / reuse.
void write_command(WireWriter& w, const sim::Command& c);
[[nodiscard]] bool read_command(WireReader& r, sim::Command& out);  // false on malformed/non-finite

}  // namespace thalassa::net
