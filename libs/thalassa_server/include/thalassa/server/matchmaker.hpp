#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "thalassa/core/random.hpp"
#include "thalassa/net/session_protocol.hpp"
#include "thalassa/net/transport.hpp"

// Matchmaker: logged-in players, the queue and the lobbies of a server (docs/matchmaking.md). Pure state: no sockets, no
// matches. GameServer feeds it the players' messages and the clock, sends what take_outgoing() returns and turns
// take_ready() into matches.
//
//   login -> (idle) --join_queue--> queue --(enough players)--> lobby --(all locked / time up)--> ready
//                        ^                                        |
//                        +---- the others, at the front <---------+ somebody left or lost the link
//
// The queue is first come, first served; seats alternate between the teams in queue order. The pick is Dota's All Pick:
// any hero of the pool, one of each per match if the pool has enough for everybody (else duplicates are allowed: ten
// players cannot share four heroes otherwise). Whoever has no hero when the time is up gets a random free one.

namespace thalassa::server {

struct MatchmakerRules {
    std::uint32_t players_per_team = 5;  // 1..5
    double pick_seconds = 60.0;
};

// One seat of a lobby whose pick is done.
struct ReadySeat {
    net::PeerId peer = 0;
    std::uint32_t ticket = 0;
    std::uint32_t player_id = 0;  // in the match: 1..N in seat order
    std::int32_t team = 0;
    std::uint32_t hero_def = 0;
    std::string name;
};
struct ReadyLobby {
    std::uint32_t lobby_id = 0;
    std::vector<ReadySeat> seats;
};

struct OutgoingMessage {
    net::PeerId peer = 0;
    std::vector<std::byte> payload;
};

class Matchmaker {
public:
    // `hero_pool`: UnitDef ids (sim::hero_pool), not empty. `seed`: for the random picks.
    Matchmaker(MatchmakerRules rules, std::vector<std::uint32_t> hero_pool, std::uint64_t seed);

    void login(net::PeerId peer, std::string name);
    void logout(net::PeerId peer);  // left or lost: also leaves the queue / lobby
    void join_queue(net::PeerId peer, std::uint32_t ticket);
    void leave(net::PeerId peer);  // the queue or the lobby
    // False (nothing changes): not in that lobby, locked, not in the pool, taken, or a lock without a pick.
    bool pick_hero(net::PeerId peer, const net::PickHeroMsg& pick);

    // Opens lobbies (at most `free_matches` open at once: each becomes a match), ends picks, queues status messages.
    void update(double now, std::size_t free_matches);

    [[nodiscard]] std::vector<OutgoingMessage> take_outgoing();
    [[nodiscard]] std::vector<ReadyLobby> take_ready();

    [[nodiscard]] std::size_t players_needed() const noexcept { return std::size_t{rules_.players_per_team} * 2; }
    [[nodiscard]] std::size_t queue_size() const noexcept { return queue_.size(); }
    [[nodiscard]] std::size_t lobby_count() const noexcept { return lobbies_.size(); }
    [[nodiscard]] const MatchmakerRules& rules() const noexcept { return rules_; }

private:
    struct Session {
        std::string name;
        std::uint32_t ticket = 0;
        std::uint32_t lobby = 0;  // 0: none
        bool queued = false;
        bool requeued = false;            // back from a broken lobby (QueueStatus)
        std::uint32_t reported_waiting = 0;  // the queue length last sent (0: nothing sent yet)
    };
    struct Seat {
        net::PeerId peer = 0;
        std::int32_t team = 0;
        std::uint32_t hero_def = 0;
        bool locked = false;
    };
    struct Lobby {
        std::vector<Seat> seats;
        double deadline = 0.0;
        bool changed = true;  // the seats must be sent
    };

    void open_lobby(double now);
    void break_lobby(std::uint32_t id, net::PeerId leaver);
    void finish_pick(std::uint32_t id, Lobby& lobby);
    void send_lobby(std::uint32_t id, const Lobby& lobby, double now);
    void send_queue_status();
    [[nodiscard]] bool unique_heroes() const noexcept { return hero_pool_.size() >= players_needed(); }
    [[nodiscard]] static bool taken(const Lobby& lobby, std::uint32_t hero_def, net::PeerId except);

    MatchmakerRules rules_;
    std::vector<std::uint32_t> hero_pool_;
    core::Rng rng_;
    std::map<net::PeerId, Session> sessions_;
    std::deque<net::PeerId> queue_;
    std::map<std::uint32_t, Lobby> lobbies_;
    std::uint32_t next_lobby_ = 1;
    std::vector<OutgoingMessage> outgoing_;
    std::vector<ReadyLobby> ready_;
};

}  // namespace thalassa::server
