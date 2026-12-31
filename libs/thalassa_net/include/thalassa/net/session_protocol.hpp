#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "thalassa/net/protocol.hpp"

// The session part of the protocol: matchmaking and the hero pick, before any match (docs/matchmaking.md). Same rules as
// protocol.hpp (reliable messages, one MessageType space, decoders return nullopt for anything malformed).
//
//   client -> server
//     Login          "I am <name>, with this version and GameData" (answered LoginOk or Reject)
//     QueueJoin      look for a match
//     QueueLeave     stop looking / leave the lobby (whatever the server has us in when it arrives)
//     PickHero       this hero, please (and optionally: lock it)
//   server -> client
//     LoginOk        welcome; the size of a team
//     QueueStatus    you are in the queue (also after a lobby broke up: `requeued`)
//     LobbyState     you are in a lobby: every seat, pick and lock, the time left (sent whole on every change)
//     MatchStart     your match exists: join it with a GameClient (ClientConfig::seat_token)
//
// Tickets: every QueueJoin carries a number the client chose, and everything the server says about that search repeats
// it. A client that left (or searched again) ignores answers with another ticket, so a message that crossed its
// QueueLeave on the wire cannot pull it back into a queue or a lobby.

namespace thalassa::net {

inline constexpr std::size_t kMaxPlayerNameBytes = 24;  // UTF-8
inline constexpr std::size_t kMaxLobbySeats = 10;       // two teams of five

// A name others may be shown: 1..kMaxPlayerNameBytes bytes, no control characters.
[[nodiscard]] bool valid_player_name(const std::string& name);

// `version` first, like HelloMsg: another version decodes to only its version and is answered BadVersion.
struct LoginMsg {
    std::uint32_t version = kProtocolVersion;
    std::uint64_t data_hash = 0;  // the client's GameData hash (a match needs the same: refused here, not after the pick)
    std::string name;
};
struct LoginOkMsg {
    std::uint32_t team_size = 0;
};
struct QueueJoinMsg {
    std::uint32_t ticket = 0;
};
struct PickHeroMsg {
    std::uint32_t lobby_id = 0;  // a pick for a lobby that broke up meanwhile is ignored
    std::uint32_t hero_def = 0;  // a UnitDef of the hero pool; 0 with `lock`: keep the current pick
    bool lock = false;           // done picking (final)
};
struct QueueStatusMsg {
    std::uint32_t ticket = 0;
    std::uint32_t players_waiting = 0;  // in the queue, with us
    std::uint32_t players_needed = 0;   // for one match
    bool requeued = false;  // our lobby broke up (somebody left): back at the front of the queue
};
struct LobbySeatInfo {
    std::uint32_t player_id = 0;  // the player id in the match
    std::int32_t team = 0;
    std::uint32_t hero_def = 0;  // 0: not picked yet
    bool locked = false;
    std::string name;
};
struct LobbyStateMsg {
    std::uint32_t ticket = 0;
    std::uint32_t lobby_id = 0;
    double seconds_left = 0.0;   // of the pick, when sent
    bool unique_heroes = true;   // one hero per match (only when the pool has enough for everybody)
    std::uint8_t your_seat = 0;  // index into `seats`
    std::vector<LobbySeatInfo> seats;
};
struct MatchStartMsg {
    std::uint32_t ticket = 0;
    std::uint32_t match_id = 0;
    std::uint64_t seat_token = 0;  // proves which seat is ours (HelloMsg::seat_token); a secret, never 0
};

[[nodiscard]] std::vector<std::byte> encode(const LoginMsg& m);
[[nodiscard]] std::vector<std::byte> encode(const LoginOkMsg& m);
[[nodiscard]] std::vector<std::byte> encode(const QueueJoinMsg& m);
[[nodiscard]] std::vector<std::byte> encode_queue_leave();
[[nodiscard]] std::vector<std::byte> encode(const PickHeroMsg& m);
[[nodiscard]] std::vector<std::byte> encode(const QueueStatusMsg& m);
[[nodiscard]] std::vector<std::byte> encode(const LobbyStateMsg& m);
[[nodiscard]] std::vector<std::byte> encode(const MatchStartMsg& m);

[[nodiscard]] std::optional<LoginMsg> decode_login(std::span<const std::byte> message);
[[nodiscard]] std::optional<LoginOkMsg> decode_login_ok(std::span<const std::byte> message);
[[nodiscard]] std::optional<QueueJoinMsg> decode_queue_join(std::span<const std::byte> message);
[[nodiscard]] std::optional<PickHeroMsg> decode_pick_hero(std::span<const std::byte> message);
[[nodiscard]] std::optional<QueueStatusMsg> decode_queue_status(std::span<const std::byte> message);
[[nodiscard]] std::optional<LobbyStateMsg> decode_lobby_state(std::span<const std::byte> message);
[[nodiscard]] std::optional<MatchStartMsg> decode_match_start(std::span<const std::byte> message);

}  // namespace thalassa::net
