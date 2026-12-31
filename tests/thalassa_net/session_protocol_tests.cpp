#include <limits>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/net/session_protocol.hpp"

using namespace thalassa::net;

namespace {

LobbyStateMsg full_lobby() {
    LobbyStateMsg m;
    m.ticket = 7;
    m.lobby_id = 3;
    m.seconds_left = 41.5;
    m.unique_heroes = false;
    m.your_seat = 9;
    for (std::uint32_t i = 0; i < kMaxLobbySeats; ++i) {
        m.seats.push_back({i + 1, static_cast<std::int32_t>(i % 2), 100 + i, i % 3 == 0, std::string(kMaxPlayerNameBytes, 'x')});
    }
    return m;
}

// Every shorter prefix and one trailing byte must be refused, never crash.
template <typename Decode>
void check_sizes(const std::vector<std::byte>& bytes, Decode decode) {
    REQUIRE(decode(bytes).has_value());
    for (std::size_t n = 0; n < bytes.size(); ++n) CHECK_FALSE(decode(std::span(bytes).first(n)).has_value());
    std::vector<std::byte> longer = bytes;
    longer.push_back(std::byte{0});
    CHECK_FALSE(decode(longer).has_value());
}

}  // namespace

TEST_CASE("session protocol: every message round-trips and refuses other sizes", "[net][session]") {
    const LoginMsg login{kProtocolVersion, 0x1234567890ull, "Ania"};
    const auto l = decode_login(encode(login));
    REQUIRE(l.has_value());
    CHECK(l->data_hash == login.data_hash);
    CHECK(l->name == "Ania");
    check_sizes(encode(login), decode_login);

    const auto pick = decode_pick_hero(encode(PickHeroMsg{4, 107, true}));
    REQUIRE(pick.has_value());
    CHECK(pick->lobby_id == 4);
    CHECK(pick->hero_def == 107);
    CHECK(pick->lock);
    check_sizes(encode(PickHeroMsg{4, 107, true}), decode_pick_hero);

    const auto queue = decode_queue_status(encode(QueueStatusMsg{5, 3, 10, true}));
    REQUIRE(queue.has_value());
    CHECK(queue->ticket == 5);
    CHECK(queue->players_waiting == 3);
    CHECK(queue->players_needed == 10);
    CHECK(queue->requeued);
    check_sizes(encode(QueueStatusMsg{5, 3, 10, true}), decode_queue_status);

    const LobbyStateMsg lobby = full_lobby();
    const auto bytes = encode(lobby);
    CHECK(bytes.size() <= 1100);  // ten seats with the longest names fit one datagram
    const auto s = decode_lobby_state(bytes);
    REQUIRE(s.has_value());
    CHECK(s->seconds_left == 41.5);
    CHECK_FALSE(s->unique_heroes);
    CHECK(s->your_seat == 9);
    REQUIRE(s->seats.size() == kMaxLobbySeats);
    CHECK(s->seats[4].player_id == 5);
    CHECK(s->seats[4].hero_def == 104);
    CHECK(s->seats[3].locked);
    CHECK(s->seats[3].team == 1);
    check_sizes(bytes, decode_lobby_state);

    const auto start = decode_match_start(encode(MatchStartMsg{7, 2, 0xFFFFFFFFFFFFFFFEull}));
    REQUIRE(start.has_value());
    CHECK(start->seat_token == 0xFFFFFFFFFFFFFFFEull);
    check_sizes(encode(MatchStartMsg{7, 2, 1}), decode_match_start);
    check_sizes(encode(LoginOkMsg{5}), decode_login_ok);
    check_sizes(encode(QueueJoinMsg{9}), decode_queue_join);
    CHECK(peek_type(encode_queue_leave()) == MessageType::QueueLeave);
}

TEST_CASE("session protocol: another version decodes to its version, bad values are refused", "[net][session]") {
    auto future = encode(LoginMsg{kProtocolVersion + 1, 1, "x"});
    future.push_back(std::byte{42});  // a layout we do not know
    const auto l = decode_login(future);
    REQUIRE(l.has_value());
    CHECK(l->version == kProtocolVersion + 1);

    CHECK_FALSE(decode_login(encode(LoginMsg{kProtocolVersion, 1, ""})).has_value());
    CHECK_FALSE(decode_login(encode(LoginMsg{kProtocolVersion, 1, "a\nb"})).has_value());
    CHECK_FALSE(valid_player_name(std::string(kMaxPlayerNameBytes + 1, 'a')));
    CHECK(valid_player_name("Za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87"));  // UTF-8

    CHECK_FALSE(decode_match_start(encode(MatchStartMsg{1, 1, 0})).has_value());  // no token
    LobbyStateMsg bad = full_lobby();
    bad.seconds_left = std::numeric_limits<double>::quiet_NaN();
    CHECK_FALSE(decode_lobby_state(encode(bad)).has_value());
    bad = full_lobby();
    bad.your_seat = 10;
    CHECK_FALSE(decode_lobby_state(encode(bad)).has_value());
    bad = full_lobby();
    bad.seats.push_back(bad.seats.front());
    CHECK_FALSE(decode_lobby_state(encode(bad)).has_value());
}
