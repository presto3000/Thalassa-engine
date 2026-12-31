#include <cmath>
#include <limits>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/net/protocol.hpp"
#include "thalassa/net/reliable_channel.hpp"
#include "thalassa/sim/courier.hpp"
#include "thalassa/sim/spellbook.hpp"

using namespace thalassa::net;
using thalassa::core::ecs::Entity;
using thalassa::sim::Command;

namespace {

Command sample_command() {
    Command c = Command::spawn_unit({1.5, -2.5, 3.0}, thalassa::core::PlayerId{7}, 1, 123.0, 14.0, 12.5, 0.75)
                    .as_ranged(0.3, 22.0)
                    .with_radius(0.6);
    c.unit_type = 9;
    c.target = thalassa::core::ecs::Entity{11, 4};
    c.half_y = 2.25;
    return c;
}

bool same(const Command& a, const Command& b) {
    return a.type == b.type && a.entity == b.entity && a.position == b.position && a.speed == b.speed &&
           a.owner == b.owner && a.team == b.team && a.max_health == b.max_health &&
           a.attack_damage == b.attack_damage && a.attack_range == b.attack_range &&
           a.attack_cooldown_seconds == b.attack_cooldown_seconds && a.attack_kind == b.attack_kind &&
           a.attack_windup_seconds == b.attack_windup_seconds && a.projectile_speed == b.projectile_speed &&
           a.unit_type == b.unit_type && a.radius == b.radius && a.target == b.target && a.half_y == b.half_y;
}

}  // namespace

TEST_CASE("protocol: a Command is exactly kCommandWireBytes on the wire and round-trips", "[protocol]") {
    WireWriter w;
    write_command(w, sample_command());
    REQUIRE(w.size() == kCommandWireBytes);

    WireReader r(w.bytes());
    Command out;
    REQUIRE(read_command(r, out));
    REQUIRE(same(out, sample_command()));

    const Command mv = Command::move_to(thalassa::core::ecs::Entity{5, 2}, {9, 8, 7}, 4.5);
    WireWriter w2;
    write_command(w2, mv);
    WireReader r2(w2.bytes());
    REQUIRE(read_command(r2, out));
    REQUIRE(same(out, mv));

    const Command atk = Command::attack_target(thalassa::core::ecs::Entity{5, 2}, thalassa::core::ecs::Entity{8, 3}, 6.0);
    WireWriter w3;
    write_command(w3, atk);
    REQUIRE(w3.size() == kCommandWireBytes);
    WireReader r3(w3.bytes());
    REQUIRE(read_command(r3, out));
    REQUIRE(same(out, atk));
    REQUIRE(out.type == Command::Type::AttackTarget);

    const Command obs = Command::spawn_obstacle_box({4.0, 5.0, 0.0}, 2.0, 3.0, 7).with_health(40.0, thalassa::core::PlayerId{}, 9);
    WireWriter w4;
    write_command(w4, obs);
    WireReader r4(w4.bytes());
    REQUIRE(read_command(r4, out));
    REQUIRE(same(out, obs));
    REQUIRE(out.type == Command::Type::SpawnObstacle);
    const Command rem = Command::remove_obstacle(thalassa::core::ecs::Entity{3, 1});
    WireWriter w5;
    write_command(w5, rem);
    WireReader r5(w5.bytes());
    REQUIRE(read_command(r5, out));
    REQUIRE(out.type == Command::Type::RemoveObstacle);

    // A command type beyond the known ones is refused.
    std::vector<std::byte> bad = w3.bytes();
    REQUIRE(!bad.empty());
    // Guarded local pointer: GCC 15 release fires -Wnull-dereference on bad[0] (see CLAUDE.md).
    if (std::byte* first = bad.data(); first != nullptr) first[0] = std::byte{99};
    WireReader rb(bad);
    REQUIRE_FALSE(read_command(rb, out));
}

TEST_CASE("protocol: every message type round-trips", "[protocol]") {
    const auto hello = decode_hello(encode(HelloMsg{kProtocolVersion, 42, 0xABCDEF0123ull, 0x55ull, 0x0123456789ull, 0x77ull}));
    REQUIRE(hello);
    REQUIRE(hello->match_id == 42);
    REQUIRE(hello->nav_hash == 0xABCDEF0123ull);
    REQUIRE(hello->data_hash == 0x55ull);
    REQUIRE(hello->map_hash == 0x0123456789ull);
    REQUIRE(hello->seat_token == 0x77ull);

    const auto cc = decode_client_command(encode(ClientCommandMsg{777, sample_command()}));
    REQUIRE(cc);
    REQUIRE(cc->target_tick == 777);
    REQUIRE(same(cc->command, sample_command()));

    WelcomeMsg wm;
    wm.player_id = 3;
    wm.team = 1;
    wm.match_id = 9;
    wm.rng_seed = 0xDEADBEEFCAFEull;
    wm.server_tick = 1234;
    wm.nav_hash = 0x1122334455667788ull;
    wm.map_hash = 0x99AABBCCDDEEFF00ull;
    wm.waiting_for_players = true;
    const auto w = decode_welcome(encode(wm));
    REQUIRE(w);
    REQUIRE(w->player_id == 3);
    REQUIRE(w->team == 1);
    REQUIRE(w->rng_seed == 0xDEADBEEFCAFEull);
    REQUIRE(w->server_tick == 1234);
    REQUIRE(w->nav_hash == 0x1122334455667788ull);
    REQUIRE(w->map_hash == 0x99AABBCCDDEEFF00ull);
    REQUIRE(w->waiting_for_players);

    REQUIRE(decode_reject(encode(RejectMsg{RejectReason::UnknownMatch}))->reason == RejectReason::UnknownMatch);
    REQUIRE(decode_reject(encode(RejectMsg{RejectReason::NavMismatch}))->reason == RejectReason::NavMismatch);
    REQUIRE(decode_reject(encode(RejectMsg{RejectReason::MapMismatch}))->reason == RejectReason::MapMismatch);
    std::vector<std::byte> unknown_reason = encode(RejectMsg{RejectReason::MapMismatch});
    unknown_reason.back() = std::byte{9};
    REQUIRE_FALSE(decode_reject(unknown_reason));

    BatchMsg b;
    b.up_to_tick = 99;
    for (std::uint64_t i = 0; i < 5; ++i) b.entries.push_back({i, sample_command()});
    const auto db = decode_batch(encode(b));
    REQUIRE(db);
    REQUIRE(db->up_to_tick == 99);
    REQUIRE(db->entries.size() == 5);
    REQUIRE(db->entries[4].tick == 4);

    REQUIRE(peek_type(encode_goodbye()) == MessageType::Goodbye);
}

TEST_CASE("protocol: a full batch fits a reliable channel message", "[protocol]") {
    const std::size_t n = max_batch_entries(ReliableChannel::kMaxMessageBytes);
    REQUIRE(n >= 8);
    BatchMsg b;
    for (std::size_t i = 0; i < n; ++i) b.entries.push_back({i, sample_command()});
    const auto bytes = encode(b);
    REQUIRE(bytes.size() <= ReliableChannel::kMaxMessageBytes);
    REQUIRE(bytes.size() == kBatchHeaderBytes + n * kBatchEntryBytes);
    REQUIRE(decode_batch(bytes)->entries.size() == n);
}

TEST_CASE("protocol: malformed input is rejected, never crashes", "[protocol]") {
    // Empty / unknown type / truncated at every length.
    REQUIRE_FALSE(peek_type({}));
    const std::vector<std::byte> unknown{std::byte{0x7F}, std::byte{0}};
    REQUIRE_FALSE(peek_type(unknown));

    const auto good = encode(ClientCommandMsg{1, sample_command()});
    for (std::size_t len = 0; len < good.size(); ++len) {
        REQUIRE_FALSE(decode_client_command(std::span<const std::byte>(good.data(), len)));
    }
    auto trailing = good;
    trailing.push_back(std::byte{0});
    REQUIRE_FALSE(decode_client_command(trailing));  // trailing garbage

    const auto good_batch = encode(BatchMsg{5, {{1, sample_command()}}});
    for (std::size_t len = 0; len < good_batch.size(); ++len) {
        REQUIRE_FALSE(decode_batch(std::span<const std::byte>(good_batch.data(), len)));
    }

    // A batch claiming 65535 entries must not allocate/loop on that claim.
    WireWriter w;
    w.u8(static_cast<std::uint8_t>(MessageType::Batch));
    w.u64(0);
    w.u16(65535);
    REQUIRE_FALSE(decode_batch(w.bytes()));

    // A Hello truncated anywhere after its version is refused.
    const auto good_hello = encode(HelloMsg{kProtocolVersion, 1, 2, 3, 4});
    for (std::size_t len = 0; len < good_hello.size(); ++len) {
        REQUIRE_FALSE(decode_hello(std::span<const std::byte>(good_hello.data(), len)));
    }

    // Wrong decoder for the type.
    REQUIRE_FALSE(decode_hello(good));
}

TEST_CASE("protocol: a Hello of another version decodes to its version only, so it can be refused BadVersion", "[protocol]") {
    // A v20 Hello (no map hash) and a longer future one: either way only the version is read.
    WireWriter old;
    old.u8(static_cast<std::uint8_t>(MessageType::Hello));
    old.u32(kProtocolVersion - 1);
    old.u32(7);
    old.u64(1);
    old.u64(2);
    const auto o = decode_hello(old.bytes());
    REQUIRE(o);
    REQUIRE(o->version == kProtocolVersion - 1);
    REQUIRE(o->match_id == 0);
    auto future = encode(HelloMsg{kProtocolVersion + 1, 7, 1, 2, 3});
    future.push_back(std::byte{0});
    const auto f = decode_hello(future);
    REQUIRE(f);
    REQUIRE(f->version == kProtocolVersion + 1);
    // Too short to hold a version: malformed.
    REQUIRE_FALSE(decode_hello(std::span<const std::byte>(old.bytes().data(), 3)));
}

TEST_CASE("protocol: NaN/inf numbers and bad enums are rejected", "[protocol]") {
    auto cmd = sample_command();
    cmd.position.x = std::numeric_limits<double>::quiet_NaN();
    REQUIRE_FALSE(decode_client_command(encode(ClientCommandMsg{1, cmd})));

    cmd = sample_command();
    cmd.attack_damage = std::numeric_limits<double>::infinity();
    REQUIRE_FALSE(decode_client_command(encode(ClientCommandMsg{1, cmd})));

    cmd = sample_command();
    cmd.attack_kind = 5;
    REQUIRE_FALSE(decode_client_command(encode(ClientCommandMsg{1, cmd})));

    cmd = sample_command();
    cmd.type = static_cast<Command::Type>(static_cast<std::uint8_t>(Command::Type::BuyBack) + 1);  // past the last
    REQUIRE_FALSE(decode_client_command(encode(ClientCommandMsg{1, cmd})));

    // A loadout names a book index per slot; one past the book is refused.
    const Command loadout = Command::set_loadout(Entity(3, 1), thalassa::sim::pack_loadout(0, 4, 2, 7));
    const auto decoded_loadout = decode_client_command(encode(ClientCommandMsg{1, loadout}));
    REQUIRE(decoded_loadout);
    REQUIRE(decoded_loadout->command.type == Command::Type::SetLoadout);
    REQUIRE(decoded_loadout->command.unit_type == loadout.unit_type);
    REQUIRE_FALSE(decode_client_command(
        encode(ClientCommandMsg{1, Command::set_loadout(Entity(3, 1), thalassa::sim::pack_loadout(0, 1, 2, 8))})));
    REQUIRE_FALSE(decode_client_command(encode(ClientCommandMsg{1, Command::set_loadout(Entity(3, 1), 0x10000u)})));

    // Rts commands travel too; a cancel names a queue slot or the construction.
    for (const Command& rts : {Command::harvest(Entity(3, 1), Entity(4, 1)), Command::train(Entity(3, 1), 1001),
                               Command::build(Entity(3, 1), 1102, {4, 5, 0}), Command::cancel_production(Entity(3, 1), 4),
                               Command::cancel_production(Entity(3, 1), Command::kCancelConstruction),
                               Command::set_rally(Entity(3, 1), {1, 2, 0}, Entity(4, 1)),
                               Command::spawn_resource({1, 2, 0}, 1.0, 0.5, 0, 1500)}) {
        const auto decoded = decode_client_command(encode(ClientCommandMsg{1, rts}));
        REQUIRE(decoded);
        REQUIRE(decoded->command.type == rts.type);
        REQUIRE(decoded->command.unit_type == rts.unit_type);
    }
    REQUIRE_FALSE(decode_client_command(encode(ClientCommandMsg{1, Command::cancel_production(Entity(3, 1), 5)})));

    // Item commands travel like any other (the server decides who may send them).
    for (const Command& item : {Command::buy_item(Entity(3, 1), 302), Command::sell_item(Entity(3, 1), 8),
                                Command::move_item(Entity(3, 1), 7, 2), Command::use_item(Entity(3, 1), 0, Entity(4, 1)),
                                Command::spawn_shop({1, 2, 0}, 3, 7.0, 1)}) {
        const auto decoded = decode_client_command(encode(ClientCommandMsg{1, item}));
        REQUIRE(decoded);
        CHECK(decoded->command.type == item.type);
        CHECK(decoded->command.unit_type == item.unit_type);
    }
    CHECK(Command::moved_item_from(Command::move_item(Entity(3, 1), 7, 2).unit_type) == 7);
    CHECK(Command::moved_item_to(Command::move_item(Entity(3, 1), 7, 2).unit_type) == 2);

    // MoveTo modes: move and attack-move pass, anything else is refused.
    REQUIRE(decode_client_command(encode(ClientCommandMsg{1, Command::move_to(Entity(3, 1), {1, 2, 0}, 5.0)})));
    REQUIRE(decode_client_command(encode(ClientCommandMsg{1, Command::attack_move_to(Entity(3, 1), {1, 2, 0}, 5.0)})));
    cmd = Command::move_to(Entity(3, 1), {1, 2, 0}, 5.0);
    cmd.unit_type = 2;
    REQUIRE_FALSE(decode_client_command(encode(ClientCommandMsg{1, cmd})));

    // Courier orders: deliver and return pass, anything else is refused.
    REQUIRE(decode_client_command(encode(ClientCommandMsg{1, Command::courier_order(Entity(3, 1), thalassa::sim::kCourierDeliver)})));
    REQUIRE(decode_client_command(encode(ClientCommandMsg{1, Command::courier_order(Entity(3, 1), thalassa::sim::kCourierReturn)})));
    REQUIRE_FALSE(decode_client_command(encode(ClientCommandMsg{1, Command::courier_order(Entity(3, 1), 2)})));

    // Item orders: a real slot (0-8) to drop / give; a pick-up names its item on the ground.
    REQUIRE(decode_client_command(encode(ClientCommandMsg{1, Command::drop_item(Entity(3, 1), 8, {1, 2, 0})})));
    REQUIRE(decode_client_command(encode(ClientCommandMsg{1, Command::give_item(Entity(3, 1), 0, Entity(4, 1))})));
    REQUIRE(decode_client_command(encode(ClientCommandMsg{1, Command::pick_up_item(Entity(3, 1), Entity(5, 1))})));
    REQUIRE_FALSE(decode_client_command(encode(ClientCommandMsg{1, Command::drop_item(Entity(3, 1), 9, {1, 2, 0})})));
    REQUIRE_FALSE(decode_client_command(encode(ClientCommandMsg{1, Command::give_item(Entity(3, 1), 9, Entity(4, 1))})));

    WelcomeMsg wm;
    wm.tick_duration_seconds = 0.0;
    REQUIRE_FALSE(decode_welcome(encode(wm)));

    const std::vector<std::byte> bad_reject{std::byte{11}, std::byte{99}};
    REQUIRE_FALSE(decode_reject(bad_reject));
}

TEST_CASE("protocol: absurd or negative unit radius is rejected", "[protocol]") {
    for (const double bad : {-1.0, 1.0e9, std::numeric_limits<double>::infinity(), std::nan("")}) {
        Command c = sample_command();
        c.radius = bad;
        WireWriter w;
        write_command(w, c);
        WireReader r(w.bytes());
        Command out;
        CHECK_FALSE(read_command(r, out));
    }
}

TEST_CASE("protocol: server info messages round-trip and survive other versions and hostile bytes", "[protocol]") {
    const auto request = decode_server_info_request(encode(ServerInfoRequestMsg{kProtocolVersion, 0xABCDu}));
    REQUIRE(request);
    CHECK(request->version == kProtocolVersion);
    CHECK(request->data_hash == 0xABCDu);
    CHECK(peek_type(encode(ServerInfoRequestMsg{})) == MessageType::ServerInfoRequest);

    ServerInfoMsg info;
    info.data_hash = 0x1234'5678'9ABC'DEF0u;
    info.uptime_seconds = 61.5;
    info.players = 3;
    info.matches = 1;
    info.max_clients = 64;
    info.team_size = 5;
    info.searching = 2;
    const auto bytes = encode(info);
    CHECK(peek_type(bytes) == MessageType::ServerInfo);
    const auto back = decode_server_info(bytes);
    REQUIRE(back);
    CHECK(back->version == kProtocolVersion);
    CHECK(back->data_hash == info.data_hash);
    CHECK(back->uptime_seconds == 61.5);
    CHECK(back->players == 3);
    CHECK(back->matches == 1);
    CHECK(back->max_clients == 64);
    CHECK(back->team_size == 5);
    CHECK(back->searching == 2);

    // Another version's answer: only the version is read, whatever follows it.
    WireWriter other;
    other.u8(static_cast<std::uint8_t>(MessageType::ServerInfo));
    other.u32(kProtocolVersion + 1);
    other.u16(7);  // a layout this build does not know
    const auto newer = decode_server_info(other.take());
    REQUIRE(newer);
    CHECK(newer->version == kProtocolVersion + 1);
    CHECK(newer->players == 0);

    // Truncated, trailing bytes, a negative or NaN uptime: refused.
    auto truncated = bytes;
    truncated.pop_back();
    CHECK_FALSE(decode_server_info(truncated));
    auto trailing = bytes;
    trailing.push_back(std::byte{0});
    CHECK_FALSE(decode_server_info(trailing));
    ServerInfoMsg negative = info;
    negative.uptime_seconds = -1.0;
    CHECK_FALSE(decode_server_info(encode(negative)));
    ServerInfoMsg nan = info;
    nan.uptime_seconds = std::numeric_limits<double>::quiet_NaN();
    CHECK_FALSE(decode_server_info(encode(nan)));
    CHECK_FALSE(decode_server_info(std::vector<std::byte>{std::byte{13}}));
    CHECK_FALSE(decode_server_info_request(std::vector<std::byte>{std::byte{4}, std::byte{1}}));
}

TEST_CASE("protocol: state hashes round-trip; a count that does not match the bytes is refused", "[protocol][desync]") {
    StateHashesMsg m;
    m.hashes = {{60, 0x1111ull}, {120, 0x2222ull}};
    const auto bytes = encode(m);
    REQUIRE(peek_type(bytes) == MessageType::StateHashes);
    const auto d = decode_state_hashes(bytes);
    REQUIRE(d);
    REQUIRE(d->hashes.size() == 2);
    REQUIRE(d->hashes[1].tick == 120);
    REQUIRE(d->hashes[1].checksum == 0x2222ull);
    for (std::size_t len = 0; len < bytes.size(); ++len) {
        REQUIRE_FALSE(decode_state_hashes(std::span<const std::byte>(bytes.data(), len)));
    }
    auto trailing = bytes;
    trailing.push_back(std::byte{0});
    REQUIRE_FALSE(decode_state_hashes(trailing));

    const std::size_t n = max_state_hashes(ReliableChannel::kMaxMessageBytes);
    StateHashesMsg full;
    for (std::size_t i = 0; i < n; ++i) full.hashes.push_back({i * kStateHashIntervalTicks, i});
    REQUIRE(encode(full).size() <= ReliableChannel::kMaxMessageBytes);
    REQUIRE(decode_state_hashes(encode(full))->hashes.size() == n);
}

TEST_CASE("protocol: a desync report round-trips and is refused when cut short", "[protocol][desync]") {
    const auto bytes = encode(DesyncReportMsg{180, 0xABCDull});
    REQUIRE(peek_type(bytes) == MessageType::DesyncReport);
    const auto d = decode_desync_report(bytes);
    REQUIRE(d);
    REQUIRE(d->tick == 180);
    REQUIRE(d->client_checksum == 0xABCDull);
    for (std::size_t len = 0; len < bytes.size(); ++len) {
        REQUIRE_FALSE(decode_desync_report(std::span<const std::byte>(bytes.data(), len)));
    }
}

TEST_CASE("protocol: match ended round-trips; an unknown reason is refused", "[protocol][end]") {
    MatchEndedMsg m;
    m.match_id = 3;
    m.end_tick = 9000;
    m.winner_team = 1;
    m.reason = MatchEndReason::Abandoned;
    const auto bytes = encode(m);
    REQUIRE(peek_type(bytes) == MessageType::MatchEnded);
    const auto d = decode_match_ended(bytes);
    REQUIRE(d);
    REQUIRE(d->match_id == 3);
    REQUIRE(d->end_tick == 9000);
    REQUIRE(d->winner_team == 1);
    REQUIRE(d->reason == MatchEndReason::Abandoned);
    auto bad = bytes;
    bad.back() = std::byte{3};
    REQUIRE_FALSE(decode_match_ended(bad));
    for (std::size_t len = 0; len < bytes.size(); ++len) {
        REQUIRE_FALSE(decode_match_ended(std::span<const std::byte>(bytes.data(), len)));
    }
}
