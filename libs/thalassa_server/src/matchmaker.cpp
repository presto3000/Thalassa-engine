#include "thalassa/server/matchmaker.hpp"

#include <algorithm>
#include <utility>

#include "thalassa/core/assert.hpp"
#include "thalassa/core/log.hpp"

namespace thalassa::server {

using net::PeerId;

Matchmaker::Matchmaker(MatchmakerRules rules, std::vector<std::uint32_t> hero_pool, std::uint64_t seed)
    : rules_(rules), hero_pool_(std::move(hero_pool)), rng_(seed) {
    THALASSA_ASSERT_MSG(rules_.players_per_team >= 1 && players_needed() <= net::kMaxLobbySeats, "Matchmaker: 1 to 5 players per team");
    THALASSA_ASSERT_MSG(!hero_pool_.empty(), "Matchmaker: the hero pool is empty");
}

void Matchmaker::login(PeerId peer, std::string name) {
    logout(peer);
    sessions_[peer].name = std::move(name);
}

void Matchmaker::logout(PeerId peer) {
    leave(peer);
    sessions_.erase(peer);
}

void Matchmaker::join_queue(PeerId peer, std::uint32_t ticket) {
    leave(peer);  // a new search replaces the old one
    const auto it = sessions_.find(peer);
    if (it == sessions_.end()) return;
    it->second.ticket = ticket;
    it->second.queued = true;
    it->second.requeued = false;
    it->second.reported_waiting = 0;
    queue_.push_back(peer);
}

void Matchmaker::leave(PeerId peer) {
    const auto it = sessions_.find(peer);
    if (it == sessions_.end()) return;
    if (it->second.queued) {
        std::erase(queue_, peer);
        it->second.queued = false;
    }
    if (it->second.lobby != 0) break_lobby(it->second.lobby, peer);
}

void Matchmaker::break_lobby(std::uint32_t id, PeerId leaver) {
    const auto it = lobbies_.find(id);
    if (it == lobbies_.end()) return;
    THALASSA_LOG_INFO("lobby {}: a player left, the others search again", id);
    // The others were first in the queue once: they are again, in the same order.
    const std::vector<Seat> seats = std::move(it->second.seats);
    lobbies_.erase(it);
    for (auto seat = seats.rbegin(); seat != seats.rend(); ++seat) {
        Session& session = sessions_.at(seat->peer);
        session.lobby = 0;
        if (seat->peer == leaver) continue;
        session.queued = true;
        session.requeued = true;
        session.reported_waiting = 0;
        queue_.push_front(seat->peer);
    }
}

bool Matchmaker::taken(const Lobby& lobby, std::uint32_t hero_def, PeerId except) {
    return std::any_of(lobby.seats.begin(), lobby.seats.end(),
                       [&](const Seat& s) { return s.peer != except && s.hero_def == hero_def; });
}

bool Matchmaker::pick_hero(PeerId peer, const net::PickHeroMsg& pick) {
    const auto session = sessions_.find(peer);
    if (session == sessions_.end() || session->second.lobby == 0 || session->second.lobby != pick.lobby_id) return false;
    Lobby& lobby = lobbies_.at(pick.lobby_id);
    const auto seat = std::find_if(lobby.seats.begin(), lobby.seats.end(), [&](const Seat& s) { return s.peer == peer; });
    if (seat == lobby.seats.end() || seat->locked) return false;
    const std::uint32_t hero = pick.hero_def != 0 ? pick.hero_def : seat->hero_def;
    if (std::find(hero_pool_.begin(), hero_pool_.end(), hero) == hero_pool_.end()) return false;  // also: a lock without a pick
    if (unique_heroes() && taken(lobby, hero, peer)) return false;
    lobby.changed |= seat->hero_def != hero || pick.lock;
    seat->hero_def = hero;
    seat->locked = pick.lock;
    return true;
}

void Matchmaker::update(double now, std::size_t free_matches) {
    while (queue_.size() >= players_needed() && lobbies_.size() < free_matches) open_lobby(now);

    for (auto it = lobbies_.begin(); it != lobbies_.end();) {
        const std::uint32_t id = it->first;
        Lobby& lobby = it->second;
        const bool all_locked = std::all_of(lobby.seats.begin(), lobby.seats.end(), [](const Seat& s) { return s.locked; });
        const bool done = all_locked || now >= lobby.deadline;
        if (done) finish_pick(id, lobby);
        if (lobby.changed) send_lobby(id, lobby, now);  // the final picks too, before the match starts
        lobby.changed = false;
        it = done ? lobbies_.erase(it) : std::next(it);
    }
    send_queue_status();
}

void Matchmaker::open_lobby(double now) {
    const std::uint32_t id = next_lobby_++;
    Lobby lobby;
    lobby.deadline = now + rules_.pick_seconds;
    for (std::size_t i = 0; i < players_needed(); ++i) {
        const PeerId peer = queue_.front();
        queue_.pop_front();
        Session& session = sessions_.at(peer);
        session.queued = false;
        session.lobby = id;
        Seat seat;
        seat.peer = peer;
        seat.team = static_cast<std::int32_t>(i % 2);
        lobby.seats.push_back(seat);
    }
    THALASSA_LOG_INFO("lobby {}: {} players pick their heroes", id, lobby.seats.size());
    lobbies_.emplace(id, std::move(lobby));
}

void Matchmaker::finish_pick(std::uint32_t id, Lobby& lobby) {
    ReadyLobby ready;
    ready.lobby_id = id;
    for (Seat& seat : lobby.seats) {
        if (seat.hero_def == 0) {
            std::vector<std::uint32_t> free;
            for (const std::uint32_t hero : hero_pool_) {
                if (!unique_heroes() || !taken(lobby, hero, seat.peer)) free.push_back(hero);
            }
            seat.hero_def = free[rng_.next_range(0, static_cast<std::uint32_t>(free.size() - 1))];  // never empty: see unique_heroes
        }
        lobby.changed |= !seat.locked;
        seat.locked = true;
        Session& session = sessions_.at(seat.peer);
        session.lobby = 0;
        ready.seats.push_back({seat.peer, session.ticket, static_cast<std::uint32_t>(ready.seats.size() + 1), seat.team,
                               seat.hero_def, session.name});
    }
    ready_.push_back(std::move(ready));
}

void Matchmaker::send_lobby(std::uint32_t id, const Lobby& lobby, double now) {
    net::LobbyStateMsg msg;
    msg.lobby_id = id;
    msg.seconds_left = std::max(lobby.deadline - now, 0.0);
    msg.unique_heroes = unique_heroes();
    for (const Seat& seat : lobby.seats) {
        msg.seats.push_back({static_cast<std::uint32_t>(msg.seats.size() + 1), seat.team, seat.hero_def, seat.locked,
                             sessions_.at(seat.peer).name});
    }
    for (std::size_t i = 0; i < lobby.seats.size(); ++i) {
        msg.ticket = sessions_.at(lobby.seats[i].peer).ticket;
        msg.your_seat = static_cast<std::uint8_t>(i);
        outgoing_.push_back({lobby.seats[i].peer, net::encode(msg)});
    }
}

void Matchmaker::send_queue_status() {
    const auto waiting = static_cast<std::uint32_t>(queue_.size());
    for (const PeerId peer : queue_) {
        Session& session = sessions_.at(peer);
        if (session.reported_waiting == waiting) continue;
        session.reported_waiting = waiting;
        outgoing_.push_back({peer, net::encode(net::QueueStatusMsg{session.ticket, waiting, static_cast<std::uint32_t>(players_needed()),
                                                                   session.requeued})});
    }
}

std::vector<OutgoingMessage> Matchmaker::take_outgoing() { return std::exchange(outgoing_, {}); }

std::vector<ReadyLobby> Matchmaker::take_ready() { return std::exchange(ready_, {}); }

}  // namespace thalassa::server
