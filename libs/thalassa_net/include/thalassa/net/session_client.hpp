#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "thalassa/net/protocol.hpp"
#include "thalassa/net/reliable_channel.hpp"
#include "thalassa/net/session_protocol.hpp"
#include "thalassa/net/transport.hpp"

// SessionClient: a player's side of matchmaking (docs/matchmaking.md): logs in, searches, picks a hero, learns which
// match to join. The match itself is played by a GameClient on its OWN transport (a new peer for the server), made from
// match_start(): GameClient(transport, server, match_id, now, {.seat_token = seat_token}).
//
//   SessionClient session(transport, server_peer, now, {name, data_hash});
//   session.search();                 // may be called at once: it is sent after the login
//   every frame: session.update(now); // Searching -> InLobby (<-> Searching if somebody leaves) -> MatchReady
//   session.pick_hero(def); session.lock_hero();
//
// The server decides everything: pick_hero only asks, lobby() shows what it answered. Polling, no threads.

namespace thalassa::net {

struct SessionConfig {
    std::string name;             // shown to the others (valid_player_name; else "Player")
    std::uint64_t data_hash = 0;  // our GameData hash
    double connect_timeout_seconds = 5.0;
    ChannelConfig channel;
};

enum class SessionState : std::uint8_t {
    Connecting,    // Login sent
    Idle,          // logged in, not searching
    Searching,     // in the queue (or QueueJoin on its way)
    InLobby,       // picking heroes: lobby()
    MatchReady,    // match_start(): join it; the session has nothing more to do
    Refused,       // reject_reason()
    Disconnected,  // no answer, or the link was lost
};

class SessionClient {
public:
    SessionClient(ITransport& transport, PeerId server, double now, SessionConfig config);

    void update(double now);

    // Joins the queue. False if already searching / in a lobby / finished.
    bool search();
    // Leaves the queue or the lobby: Idle at once.
    void leave();
    // Asks for a hero (InLobby, not locked yet). False if it cannot be asked for now.
    bool pick_hero(std::uint32_t hero_def);
    // Done picking: needs a pick the server has confirmed.
    bool lock_hero();
    // Leaves politely (Goodbye) and ends the session.
    void disconnect(double now);

    [[nodiscard]] SessionState state() const noexcept { return state_; }
    [[nodiscard]] std::optional<RejectReason> reject_reason() const noexcept { return reject_reason_; }
    [[nodiscard]] std::uint32_t team_size() const noexcept { return team_size_; }  // after the login
    // The last QueueStatus of this search (Searching; empty until the first).
    [[nodiscard]] const std::optional<QueueStatusMsg>& queue() const noexcept { return queue_; }
    // The lobby as the server last sent it (InLobby, MatchReady).
    [[nodiscard]] const LobbyStateMsg& lobby() const noexcept { return lobby_; }
    [[nodiscard]] double pick_seconds_left(double now) const noexcept;
    [[nodiscard]] const std::optional<MatchStartMsg>& match_start() const noexcept { return match_start_; }

private:
    void handle_message(const ChannelMessage& message, double now);
    [[nodiscard]] bool in_search() const noexcept { return state_ == SessionState::Searching || state_ == SessionState::InLobby; }
    [[nodiscard]] const LobbySeatInfo* my_seat() const noexcept;

    ITransport& transport_;
    PeerId server_;
    SessionConfig config_;
    ReliableChannel channel_;
    double started_at_;
    SessionState state_ = SessionState::Connecting;
    std::optional<RejectReason> reject_reason_;
    std::uint32_t team_size_ = 0;
    std::uint32_t ticket_ = 0;       // of the current search (session_protocol.hpp)
    bool search_after_login_ = false;
    std::optional<QueueStatusMsg> queue_;
    LobbyStateMsg lobby_;
    double lobby_received_at_ = 0.0;
    std::optional<MatchStartMsg> match_start_;
};

}  // namespace thalassa::net
