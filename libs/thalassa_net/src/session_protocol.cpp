#include "thalassa/net/session_protocol.hpp"

#include <algorithm>
#include <cmath>

namespace thalassa::net {

namespace {

template <typename T>
std::optional<T> finish(const WireReader& r, T value) {
    if (!r.ok() || r.remaining() != 0) return std::nullopt;
    return value;
}

bool expect_type(WireReader& r, MessageType t) { return r.u8() == static_cast<std::uint8_t>(t); }

WireWriter begin(MessageType t) {
    WireWriter w;
    w.u8(static_cast<std::uint8_t>(t));
    return w;
}

void write_name(WireWriter& w, const std::string& name) {
    const std::size_t size = std::min(name.size(), kMaxPlayerNameBytes);
    w.u8(static_cast<std::uint8_t>(size));
    for (std::size_t i = 0; i < size; ++i) w.u8(static_cast<std::uint8_t>(name[i]));
}

bool read_name(WireReader& r, std::string& out) {
    const std::size_t size = r.u8();
    if (!r.ok() || size > kMaxPlayerNameBytes || size > r.remaining()) return false;
    out.clear();
    for (std::size_t i = 0; i < size; ++i) out.push_back(static_cast<char>(r.u8()));
    return valid_player_name(out);
}

// A bool is 0 or 1 on the wire; anything else is not ours.
bool read_bool(WireReader& r, bool& out) {
    const std::uint8_t v = r.u8();
    out = v == 1;
    return v <= 1;
}

}  // namespace

bool valid_player_name(const std::string& name) {
    if (name.empty() || name.size() > kMaxPlayerNameBytes) return false;
    return std::none_of(name.begin(), name.end(), [](char c) {
        const auto byte = static_cast<unsigned char>(c);
        return byte < 0x20 || byte == 0x7F;
    });
}

std::vector<std::byte> encode(const LoginMsg& m) {
    WireWriter w = begin(MessageType::Login);
    w.u32(m.version);
    w.u64(m.data_hash);
    write_name(w, m.name);
    return w.take();
}

std::optional<LoginMsg> decode_login(std::span<const std::byte> message) {
    WireReader r(message);
    if (!expect_type(r, MessageType::Login)) return std::nullopt;
    LoginMsg m;
    m.version = r.u32();
    if (r.ok() && m.version != kProtocolVersion) return m;  // see LoginMsg
    m.data_hash = r.u64();
    if (!read_name(r, m.name)) return std::nullopt;
    return finish(r, std::move(m));
}

std::vector<std::byte> encode(const LoginOkMsg& m) {
    WireWriter w = begin(MessageType::LoginOk);
    w.u32(m.team_size);
    return w.take();
}

std::optional<LoginOkMsg> decode_login_ok(std::span<const std::byte> message) {
    WireReader r(message);
    if (!expect_type(r, MessageType::LoginOk)) return std::nullopt;
    LoginOkMsg m;
    m.team_size = r.u32();
    return finish(r, m);
}

std::vector<std::byte> encode(const QueueJoinMsg& m) {
    WireWriter w = begin(MessageType::QueueJoin);
    w.u32(m.ticket);
    return w.take();
}

std::optional<QueueJoinMsg> decode_queue_join(std::span<const std::byte> message) {
    WireReader r(message);
    if (!expect_type(r, MessageType::QueueJoin)) return std::nullopt;
    QueueJoinMsg m;
    m.ticket = r.u32();
    return finish(r, m);
}

std::vector<std::byte> encode_queue_leave() { return begin(MessageType::QueueLeave).take(); }

std::vector<std::byte> encode(const PickHeroMsg& m) {
    WireWriter w = begin(MessageType::PickHero);
    w.u32(m.lobby_id);
    w.u32(m.hero_def);
    w.u8(m.lock ? 1 : 0);
    return w.take();
}

std::optional<PickHeroMsg> decode_pick_hero(std::span<const std::byte> message) {
    WireReader r(message);
    if (!expect_type(r, MessageType::PickHero)) return std::nullopt;
    PickHeroMsg m;
    m.lobby_id = r.u32();
    m.hero_def = r.u32();
    if (!read_bool(r, m.lock)) return std::nullopt;
    return finish(r, m);
}

std::vector<std::byte> encode(const QueueStatusMsg& m) {
    WireWriter w = begin(MessageType::QueueStatus);
    w.u32(m.ticket);
    w.u32(m.players_waiting);
    w.u32(m.players_needed);
    w.u8(m.requeued ? 1 : 0);
    return w.take();
}

std::optional<QueueStatusMsg> decode_queue_status(std::span<const std::byte> message) {
    WireReader r(message);
    if (!expect_type(r, MessageType::QueueStatus)) return std::nullopt;
    QueueStatusMsg m;
    m.ticket = r.u32();
    m.players_waiting = r.u32();
    m.players_needed = r.u32();
    if (!read_bool(r, m.requeued)) return std::nullopt;
    return finish(r, m);
}

std::vector<std::byte> encode(const LobbyStateMsg& m) {
    WireWriter w = begin(MessageType::LobbyState);
    w.u32(m.ticket);
    w.u32(m.lobby_id);
    w.f64(m.seconds_left);
    w.u8(m.unique_heroes ? 1 : 0);
    w.u8(m.your_seat);
    w.u8(static_cast<std::uint8_t>(m.seats.size()));
    for (const LobbySeatInfo& s : m.seats) {
        w.u32(s.player_id);
        w.i32(s.team);
        w.u32(s.hero_def);
        w.u8(s.locked ? 1 : 0);
        write_name(w, s.name);
    }
    return w.take();
}

std::optional<LobbyStateMsg> decode_lobby_state(std::span<const std::byte> message) {
    WireReader r(message);
    if (!expect_type(r, MessageType::LobbyState)) return std::nullopt;
    LobbyStateMsg m;
    m.ticket = r.u32();
    m.lobby_id = r.u32();
    m.seconds_left = r.f64();
    if (!read_bool(r, m.unique_heroes)) return std::nullopt;
    m.your_seat = r.u8();
    const std::uint8_t count = r.u8();
    if (!r.ok() || !std::isfinite(m.seconds_left) || count > kMaxLobbySeats || m.your_seat >= count) return std::nullopt;
    for (std::uint8_t i = 0; i < count; ++i) {
        LobbySeatInfo s;
        s.player_id = r.u32();
        s.team = r.i32();
        s.hero_def = r.u32();
        if (!read_bool(r, s.locked) || !read_name(r, s.name)) return std::nullopt;
        m.seats.push_back(std::move(s));
    }
    return finish(r, std::move(m));
}

std::vector<std::byte> encode(const MatchStartMsg& m) {
    WireWriter w = begin(MessageType::MatchStart);
    w.u32(m.ticket);
    w.u32(m.match_id);
    w.u64(m.seat_token);
    return w.take();
}

std::optional<MatchStartMsg> decode_match_start(std::span<const std::byte> message) {
    WireReader r(message);
    if (!expect_type(r, MessageType::MatchStart)) return std::nullopt;
    MatchStartMsg m;
    m.ticket = r.u32();
    m.match_id = r.u32();
    m.seat_token = r.u64();
    if (r.ok() && m.seat_token == 0) return std::nullopt;
    return finish(r, m);
}

}  // namespace thalassa::net
