#include "thalassa/net/session_client.hpp"

#include <algorithm>
#include <utility>

namespace thalassa::net {

SessionClient::SessionClient(ITransport& transport, PeerId server, double now, SessionConfig config)
    : transport_(transport), server_(server), config_(std::move(config)), channel_(transport, server, now, config_.channel), started_at_(now) {
    if (!valid_player_name(config_.name)) config_.name = "Player";
    (void)channel_.send_reliable(encode(LoginMsg{kProtocolVersion, config_.data_hash, config_.name}));
}

void SessionClient::update(double now) {
    if (state_ == SessionState::Refused || state_ == SessionState::Disconnected) return;

    Datagram d;
    while (transport_.receive(d)) {
        if (d.peer == server_) channel_.on_datagram(d.payload, now);
    }
    ChannelMessage m;
    while (channel_.receive(m)) {
        handle_message(m, now);
        if (state_ == SessionState::Refused) break;
    }
    channel_.update(now);  // also after a refusal: acknowledges it
    if (state_ == SessionState::MatchReady || state_ == SessionState::Refused) return;  // a lost link no longer matters
    if (channel_.timed_out(now) ||
        (state_ == SessionState::Connecting && now - started_at_ > config_.connect_timeout_seconds)) {
        state_ = SessionState::Disconnected;
    }
}

void SessionClient::handle_message(const ChannelMessage& message, double now) {
    const auto type = peek_type(message.payload);
    if (!type) return;
    switch (*type) {
        case MessageType::LoginOk: {
            const auto ok = decode_login_ok(message.payload);
            if (!ok || state_ != SessionState::Connecting) return;
            team_size_ = ok->team_size;
            state_ = SessionState::Idle;
            if (std::exchange(search_after_login_, false)) (void)search();
            break;
        }
        case MessageType::Reject: {
            const auto reject = decode_reject(message.payload);
            if (!reject) return;
            reject_reason_ = reject->reason;
            state_ = SessionState::Refused;
            break;
        }
        case MessageType::QueueStatus: {
            const auto status = decode_queue_status(message.payload);
            if (!status || !in_search() || status->ticket != ticket_) return;
            queue_ = *status;
            state_ = SessionState::Searching;
            break;
        }
        case MessageType::LobbyState: {
            auto lobby = decode_lobby_state(message.payload);
            if (!lobby || !in_search() || lobby->ticket != ticket_) return;
            lobby_ = std::move(*lobby);
            lobby_received_at_ = now;
            state_ = SessionState::InLobby;
            break;
        }
        case MessageType::MatchStart: {
            const auto start = decode_match_start(message.payload);
            if (!start || state_ != SessionState::InLobby || start->ticket != ticket_) return;
            match_start_ = *start;
            state_ = SessionState::MatchReady;
            break;
        }
        default:
            break;  // not for a session: ignore
    }
}

bool SessionClient::search() {
    if (state_ == SessionState::Connecting) {
        search_after_login_ = true;
        return true;
    }
    if (state_ != SessionState::Idle) return false;
    if (!channel_.send_reliable(encode(QueueJoinMsg{ticket_ + 1}))) return false;
    ++ticket_;
    queue_.reset();
    state_ = SessionState::Searching;
    return true;
}

void SessionClient::leave() {
    search_after_login_ = false;
    if (!in_search()) return;
    (void)channel_.send_reliable(encode_queue_leave());
    queue_.reset();
    state_ = SessionState::Idle;
}

const LobbySeatInfo* SessionClient::my_seat() const noexcept {
    return state_ == SessionState::InLobby && lobby_.your_seat < lobby_.seats.size() ? &lobby_.seats[lobby_.your_seat] : nullptr;
}

bool SessionClient::pick_hero(std::uint32_t hero_def) {
    const LobbySeatInfo* seat = my_seat();
    if (seat == nullptr || seat->locked || hero_def == 0) return false;
    return channel_.send_reliable(encode(PickHeroMsg{lobby_.lobby_id, hero_def, false}));
}

bool SessionClient::lock_hero() {
    const LobbySeatInfo* seat = my_seat();
    if (seat == nullptr || seat->locked || seat->hero_def == 0) return false;
    return channel_.send_reliable(encode(PickHeroMsg{lobby_.lobby_id, 0, true}));
}

double SessionClient::pick_seconds_left(double now) const noexcept {
    return state_ == SessionState::InLobby ? std::max(lobby_.seconds_left - (now - lobby_received_at_), 0.0) : 0.0;
}

void SessionClient::disconnect(double now) {
    if (state_ != SessionState::Refused && state_ != SessionState::Disconnected) {
        (void)channel_.send_reliable(encode_goodbye());
        channel_.update(now);  // out right away
    }
    if (state_ != SessionState::MatchReady) state_ = SessionState::Disconnected;
}

}  // namespace thalassa::net
