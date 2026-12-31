#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/net/game_client.hpp"
#include "thalassa/net/loopback_transport.hpp"
#include "thalassa/net/protocol.hpp"
#include "thalassa/net/reliable_channel.hpp"
#include "thalassa/server/game_server.hpp"
#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/courier.hpp"
#include "thalassa/sim/map_def.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/respawn.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/rts/rts.hpp"
#include "thalassa/sim/spellbook.hpp"
#include "thalassa/sim/systems/lane_waves.hpp"

using namespace thalassa;
using core::MatchId;
using core::PlayerId;
using core::SimTick;
using core::ecs::Entity;
using net::ClientState;
using net::GameClient;
using net::LinkConditions;
using net::LoopbackNetwork;
using server::GameServer;
using server::ServerConfig;
using sim::Command;
using sim::components::Health;
using sim::components::Owner;
using sim::components::Position;

namespace {

constexpr double kDt = 1.0 / 120.0;

// A server plus any number of clients on one simulated network.
struct World {
    explicit World(std::uint64_t seed, const LinkConditions& link = {}, ServerConfig cfg = {})
        : network(seed) {
        network.set_default_conditions(link);
        server_transport = network.create_endpoint();  // endpoint 0
        server = std::make_unique<GameServer>(*server_transport, cfg, 0.0);
    }

    GameClient& add_client(MatchId match, net::ClientConfig cfg = {}) {
        client_transports.push_back(network.create_endpoint());
        clients.push_back(std::make_unique<GameClient>(*client_transports.back(), server_transport->local_id(),
                                                       match.value(), now, cfg));
        return *clients.back();
    }

    void step() {
        server->update(now);
        for (std::size_t i = 0; i < clients.size(); ++i) {
            if (!silenced.contains(i)) clients[i]->update(now);
        }
        network.advance(kDt);
        now += kDt;
    }

    void run(double seconds) {
        const double end = now + seconds;
        while (now < end) step();
    }

    bool run_until_joined(double max_seconds = 10.0) {
        const double end = now + max_seconds;
        while (now < end) {
            step();
            bool all = true;
            for (auto& c : clients) all &= c->joined();
            if (all) return true;
        }
        return false;
    }

    // Stops the simulation and waits until every client's confirmed world has caught up to the server's tick.
    bool settle(MatchId match, double max_seconds = 30.0) {
        server->set_ticking(false);
        const double end = now + max_seconds;
        const std::uint64_t target = core::to_u64(server->host().match_tick(match));
        while (now < end) {
            step();
            bool all = true;
            for (std::size_t i = 0; i < clients.size(); ++i) {
                if (silenced.contains(i) || !clients[i]->joined()) continue;
                all &= core::to_u64(clients[i]->confirmed_tick()) == target;
            }
            if (all) return true;
        }
        return false;
    }

    LoopbackNetwork network;
    std::unique_ptr<net::LoopbackTransport> server_transport;
    std::unique_ptr<GameServer> server;
    std::vector<std::unique_ptr<net::LoopbackTransport>> client_transports;
    std::vector<std::unique_ptr<GameClient>> clients;
    std::set<std::size_t> silenced;  // clients that "crashed": no longer updated
    double now = 0.0;
};

// Initial arena, spawned by the server at tick 0: 3 units per player. Players join
// in order, so they are PlayerId 1 and 2. Mixed legacy / melee / ranged heroes.
void spawn_arena(GameServer& server, MatchId match) {
    for (int i = 0; i < 3; ++i) {
        const double y = i * 3.0;
        Command a = Command::spawn_unit({-12.0, y, 0.0}, PlayerId{1}, 0, 120.0, 12.0, 15.0, 0.8);
        Command b = Command::spawn_unit({12.0, y + 1.0, 0.0}, PlayerId{2}, 1, 120.0, 12.0, 15.0, 0.8);
        if (i == 1) { a = a.as_melee(0.2); b = b.as_ranged(0.25, 30.0); }
        server.schedule_command(match, SimTick{0}, a);
        server.schedule_command(match, SimTick{0}, b);
    }
}

std::vector<Entity> units_of(const sim::SimWorld& w, PlayerId p) {
    std::vector<Entity> out;
    w.world().each<Owner>([&](Entity e, const Owner& o) { if (o.player == p) out.push_back(e); });
    return out;
}

std::uint64_t checksum(const sim::SimWorld& w) { return sim::world_checksum(w); }

// Both players order their units to meet in the middle, a few seconds apart.
void play_fight(World& w, GameClient& a, GameClient& b) {
    for (const Entity e : units_of(a.confirmed_world(), a.player_id())) {
        REQUIRE(a.issue_command(Command::move_to(e, {-1.0, 4.0, 0.0}, 6.0)));
    }
    w.run(0.4);
    for (const Entity e : units_of(b.confirmed_world(), b.player_id())) {
        REQUIRE(b.issue_command(Command::move_to(e, {1.0, 4.0, 0.0}, 6.0)));
    }
    w.run(6.0);
}

}  // namespace

TEST_CASE("handshake: client joins, gets identity, seed and the initial history", "[net][server]") {
    World w(1, {.latency_seconds = 0.02});
    const MatchId m = w.server->create_match(777);
    spawn_arena(*w.server, m);
    GameClient& a = w.add_client(m);

    REQUIRE(w.run_until_joined());
    REQUIRE(a.state() == ClientState::Joined);
    REQUIRE(a.player_id() == PlayerId{1});
    REQUIRE(a.team() == 0);
    REQUIRE(w.server->client_count() == 1);

    w.run(0.5);
    REQUIRE(units_of(a.confirmed_world(), PlayerId{1}).size() == 3);
    REQUIRE(units_of(a.confirmed_world(), PlayerId{2}).size() == 3);
}

TEST_CASE("handshake: two players get different ids and teams", "[net][server]") {
    World w(2, {.latency_seconds = 0.02});
    const MatchId m = w.server->create_match(1);
    GameClient& a = w.add_client(m);
    GameClient& b = w.add_client(m);
    REQUIRE(w.run_until_joined());
    REQUIRE(a.player_id() != b.player_id());
    REQUIRE(a.team() != b.team());
}

TEST_CASE("handshake: unknown match and wrong protocol version are rejected", "[net][server]") {
    World w(3, {.latency_seconds = 0.01});
    const MatchId m = w.server->create_match(1);
    (void)m;

    GameClient& lost = w.add_client(MatchId{4242});
    w.run(1.0);
    REQUIRE(lost.state() == ClientState::Rejected);
    REQUIRE(lost.reject_reason() == net::RejectReason::UnknownMatch);

    // A hand-built Hello with a different protocol version.
    auto raw_transport = w.network.create_endpoint();
    net::ReliableChannel raw(*raw_transport, w.server_transport->local_id(), w.now);
    REQUIRE(raw.send_reliable(net::encode(net::HelloMsg{999, m.value()})));
    std::optional<net::RejectMsg> rejected;
    for (int i = 0; i < 300 && !rejected; ++i) {
        raw.update(w.now);
        w.server->update(w.now);
        w.network.advance(kDt);
        w.now += kDt;
        net::Datagram d;
        while (raw_transport->receive(d)) raw.on_datagram(d.payload, w.now);
        net::ChannelMessage cm;
        while (raw.receive(cm)) rejected = net::decode_reject(cm.payload);
    }
    REQUIRE(rejected);
    REQUIRE(rejected->reason == net::RejectReason::BadVersion);
    REQUIRE(w.server->stats().joins_rejected == 2);
}

TEST_CASE("two players fight; both clients converge bit-exactly to the server (clean link)", "[net][server]") {
    World w(4, {.latency_seconds = 0.03});
    const MatchId m = w.server->create_match(2024);
    spawn_arena(*w.server, m);
    GameClient& a = w.add_client(m);
    GameClient& b = w.add_client(m);
    REQUIRE(w.run_until_joined());
    w.run(0.5);

    play_fight(w, a, b);
    REQUIRE(w.settle(m));

    const auto replay = w.server->export_replay(m);
    REQUIRE(replay.total_ticks > 300);
    REQUIRE(checksum(a.confirmed_world()) == replay.final_checksum);
    REQUIRE(checksum(b.confirmed_world()) == replay.final_checksum);
    REQUIRE(w.server->stats().commands_accepted == 6);
    REQUIRE(w.server->stats().commands_rejected == 0);
}

TEST_CASE("convergence survives a nasty network (25% loss, jitter, duplication)", "[net][server]") {
    World w(5, {.latency_seconds = 0.04, .jitter_seconds = 0.03, .loss_probability = 0.25,
                .duplicate_probability = 0.15});
    const MatchId m = w.server->create_match(31337);
    spawn_arena(*w.server, m);
    GameClient& a = w.add_client(m);
    GameClient& b = w.add_client(m);
    REQUIRE(w.run_until_joined(30.0));
    w.run(1.0);

    play_fight(w, a, b);
    REQUIRE(w.settle(m, 120.0));

    const auto replay = w.server->export_replay(m);
    REQUIRE(checksum(a.confirmed_world()) == replay.final_checksum);
    REQUIRE(checksum(b.confirmed_world()) == replay.final_checksum);
    REQUIRE(w.network.stats().dropped > 100);  // the loss was real
}

TEST_CASE("the server's replay is unaffected by packet loss and plays back bit-identically", "[net][server][replay]") {
    World w(6, {.latency_seconds = 0.04, .jitter_seconds = 0.03, .loss_probability = 0.3});
    const MatchId m = w.server->create_match(99);
    spawn_arena(*w.server, m);
    GameClient& a = w.add_client(m);
    GameClient& b = w.add_client(m);
    REQUIRE(w.run_until_joined(30.0));
    play_fight(w, a, b);
    w.server->set_ticking(false);

    auto replay = w.server->export_replay(m);

    // Through the file format and back, as a downloaded replay would be.
    core::serialization::ByteWriter bytes;
    replay.serialize(bytes);
    sim::ReplayRecording loaded;
    core::serialization::ByteReader reader(bytes.bytes());
    REQUIRE(loaded.deserialize(reader));

    sim::ReplayPlayer player(loaded);
    while (player.step_tick()) {}
    REQUIRE(player.final_checksum_matches());
}

TEST_CASE("prediction: a player's own command shows up before the server confirms it", "[net][server]") {
    World w(7, {.latency_seconds = 0.08});  // 160 ms round trip
    const MatchId m = w.server->create_match(5);
    spawn_arena(*w.server, m);
    GameClient& a = w.add_client(m);
    REQUIRE(w.run_until_joined());
    w.run(1.0);

    const Entity unit = units_of(a.confirmed_world(), a.player_id())[0];
    const double start_x = a.predicted_world().world().get<Position>(unit).value.x;
    REQUIRE(a.issue_command(Command::move_to(unit, {10.0, 0.0, 0.0}, 12.0)));

    w.run(0.12);  // less than a round trip: the server's answer cannot have arrived yet
    const double predicted_x = a.predicted_world().world().get<Position>(unit).value.x;
    const double confirmed_x = a.confirmed_world().world().get<Position>(unit).value.x;
    REQUIRE(predicted_x > start_x + 0.5);          // already moving on screen
    REQUIRE(confirmed_x < predicted_x);            // server-confirmed state lags behind
    REQUIRE(core::to_u64(a.predicted_tick()) > core::to_u64(a.confirmed_tick()));

    w.run(0.5);  // let the command reach the server and execute
    REQUIRE(w.settle(m));
    REQUIRE(a.confirmed_world().world().get<Position>(unit).value.x > start_x + 0.5);  // and then it agrees
}

TEST_CASE("prediction: tick_fraction follows the clock between predicted ticks", "[net][server]") {
    World w(8, {.latency_seconds = 0.03});
    const MatchId m = w.server->create_match(5);
    spawn_arena(*w.server, m);
    GameClient& a = w.add_client(m);
    REQUIRE(a.tick_fraction() == 1.0);  // not joined: nothing to interpolate
    REQUIRE(w.run_until_joined());
    w.run(1.0);

    // Frames of half a tick (kDt): the drawn moment, predicted tick + fraction, only moves forward, and by about
    // half a tick per frame once the round-trip estimate has settled.
    double last = static_cast<double>(core::to_u64(a.predicted_tick())) + a.tick_fraction();
    double travelled = 0.0;
    for (int i = 0; i < 120; ++i) {
        w.step();
        REQUIRE(a.tick_fraction() >= 0.0);
        REQUIRE(a.tick_fraction() <= 1.0);
        const double now = static_cast<double>(core::to_u64(a.predicted_tick())) + a.tick_fraction();
        REQUIRE(now >= last - 0.25);  // round-trip estimate updates may nudge it back a little
        travelled += now - last;
        last = now;
    }
    REQUIRE(travelled > 55.0);  // 120 frames of half a tick
    REQUIRE(travelled < 65.0);
}

TEST_CASE("authority: a player cannot move another player's unit, nor spawn units", "[net][server]") {
    World w(8, {.latency_seconds = 0.02});
    const MatchId m = w.server->create_match(5);
    spawn_arena(*w.server, m);
    GameClient& a = w.add_client(m);
    GameClient& b = w.add_client(m);
    REQUIRE(w.run_until_joined());
    w.run(0.5);

    const Entity victim = units_of(a.confirmed_world(), a.player_id())[0];
    const auto before = a.confirmed_world().world().get<Position>(victim).value;

    REQUIRE(b.issue_command(Command::move_to(victim, {50.0, 50.0, 0.0}, 20.0)));  // B tries to steal A's unit
    REQUIRE(b.issue_command(Command::spawn_unit({0, 0, 0}, PlayerId{2}, 1, 100.0, 50.0, 30.0, 0.1)));
    w.run(1.0);

    REQUIRE(w.server->stats().commands_rejected == 2);
    REQUIRE(w.server->stats().commands_accepted == 0);
    REQUIRE(w.settle(m));
    REQUIRE(a.confirmed_world().world().get<Position>(victim).value == before);
    REQUIRE(units_of(a.confirmed_world(), PlayerId{2}).size() == 3);  // no extra unit appeared
    // B's own prediction of the illegal move is corrected away once the server's record catches up.
    REQUIRE(b.confirmed_world().world().get<Position>(victim).value == before);
    REQUIRE(b.predicted_world().world().get<Position>(victim).value == before);
}

TEST_CASE("a player who joins late replays the history and converges", "[net][server]") {
    World w(9, {.latency_seconds = 0.03, .loss_probability = 0.1});
    const MatchId m = w.server->create_match(2024);
    spawn_arena(*w.server, m);
    GameClient& a = w.add_client(m);
    GameClient& b = w.add_client(m);
    REQUIRE(w.run_until_joined(20.0));
    play_fight(w, a, b);

    GameClient& late = w.add_client(m);  // joins mid-match, after the whole fight
    w.run(3.0);
    REQUIRE(late.joined());
    REQUIRE(w.settle(m, 60.0));

    const auto replay = w.server->export_replay(m);
    REQUIRE(checksum(late.confirmed_world()) == replay.final_checksum);
}

TEST_CASE("a large command history streams in several batches", "[net][server]") {
    World w(10, {.latency_seconds = 0.02, .loss_probability = 0.1});
    const MatchId m = w.server->create_match(1);
    for (int i = 0; i < 300; ++i) {
        w.server->schedule_command(m, SimTick{static_cast<std::uint64_t>(i / 10)},
                                   Command::spawn_unit({static_cast<double>(i), 0, 0}, PlayerId{1}, 0, 50.0, 1.0, 1.0, 1.0));
    }
    GameClient& a = w.add_client(m);
    REQUIRE(w.run_until_joined());
    w.run(2.0);
    REQUIRE(w.settle(m, 60.0));
    REQUIRE(units_of(a.confirmed_world(), PlayerId{1}).size() == 300);
    REQUIRE(checksum(a.confirmed_world()) == w.server->export_replay(m).final_checksum);
}

TEST_CASE("matches are isolated from each other", "[net][server]") {
    World w(11, {.latency_seconds = 0.02});
    const MatchId m1 = w.server->create_match(1);
    const MatchId m2 = w.server->create_match(2);
    spawn_arena(*w.server, m1);  // only match 1 has units
    GameClient& c1 = w.add_client(m1);
    GameClient& c2 = w.add_client(m2);
    REQUIRE(w.run_until_joined());
    w.run(1.0);
    REQUIRE(units_of(c1.confirmed_world(), PlayerId{1}).size() == 3);
    REQUIRE(units_of(c2.confirmed_world(), PlayerId{1}).empty());
    REQUIRE(units_of(c2.confirmed_world(), PlayerId{2}).empty());
}

TEST_CASE("a client that stops responding is dropped by the server", "[net][server]") {
    ServerConfig cfg;
    cfg.channel.timeout_seconds = 2.0;
    World w(12, {.latency_seconds = 0.02}, cfg);
    const MatchId m = w.server->create_match(1);
    w.add_client(m);
    GameClient& b = w.add_client(m);
    (void)b;
    REQUIRE(w.run_until_joined());
    REQUIRE(w.server->client_count() == 2);

    w.silenced.insert(0);  // client 0 crashes: no more updates, no keepalives
    w.run(1.0);
    REQUIRE(w.server->client_count() == 2);  // not yet
    w.run(3.0);
    REQUIRE(w.server->client_count() == 1);
    REQUIRE(w.server->stats().clients_dropped == 1);
}

TEST_CASE("a client says goodbye and is removed", "[net][server]") {
    World w(13, {.latency_seconds = 0.02});
    const MatchId m = w.server->create_match(1);
    GameClient& a = w.add_client(m);
    REQUIRE(w.run_until_joined());
    a.disconnect(w.now);
    w.run(1.0);
    REQUIRE(w.server->client_count() == 0);
}

TEST_CASE("garbage from a stranger never joins anyone and is forgotten", "[net][server]") {
    ServerConfig cfg;
    cfg.join_timeout_seconds = 1.0;
    World w(14, {}, cfg);
    (void)w.server->create_match(1);

    auto stranger = w.network.create_endpoint();
    for (int i = 0; i < 20; ++i) {
        std::vector<std::byte> junk(static_cast<std::size_t>(10 + i * 7), static_cast<std::byte>(0xA5 + i));
        REQUIRE(stranger->send(w.server_transport->local_id(), junk));
        w.step();
    }
    REQUIRE(w.server->stats().clients_joined == 0);
    w.run(2.0);
    REQUIRE(w.server->client_count() == 0);  // the half-open peer expired
}

TEST_CASE("the server caps how many strangers it tracks", "[net][server]") {
    ServerConfig cfg;
    cfg.max_clients = 4;
    World w(15, {}, cfg);
    (void)w.server->create_match(1);
    std::vector<std::unique_ptr<net::LoopbackTransport>> strangers;
    for (int i = 0; i < 20; ++i) {
        strangers.push_back(w.network.create_endpoint());
        std::vector<std::byte> junk(16, std::byte{0x11});
        REQUIRE(strangers.back()->send(w.server_transport->local_id(), junk));
    }
    w.run(0.1);
    REQUIRE(w.server->client_count() <= 4);
}

TEST_CASE("stress: many seeds of a terrible network all converge exactly", "[net][server][stress]") {
    for (std::uint64_t seed = 200; seed < 212; ++seed) {
        INFO("seed " << seed);
        World w(seed, {.latency_seconds = 0.05, .jitter_seconds = 0.05, .loss_probability = 0.35,
                       .duplicate_probability = 0.25});
        const MatchId m = w.server->create_match(seed);
        spawn_arena(*w.server, m);
        GameClient& a = w.add_client(m);
        GameClient& b = w.add_client(m);
        REQUIRE(w.run_until_joined(60.0));
        w.run(1.0);
        play_fight(w, a, b);
        REQUIRE(w.settle(m, 180.0));
        const auto replay = w.server->export_replay(m);
        REQUIRE(checksum(a.confirmed_world()) == replay.final_checksum);
        REQUIRE(checksum(b.confirmed_world()) == replay.final_checksum);
    }
}

TEST_CASE("events: a client's animation events are exactly the replay's, each delivered once", "[net][server][events]") {
    World w(21, {.latency_seconds = 0.04, .jitter_seconds = 0.03, .loss_probability = 0.25, .duplicate_probability = 0.05});
    const MatchId m = w.server->create_match(7);
    spawn_arena(*w.server, m);
    GameClient& a = w.add_client(m);
    GameClient& b = w.add_client(m);
    a.set_events_enabled(true);  // before joining: applied when the world is created
    REQUIRE(w.run_until_joined(30.0));
    play_fight(w, a, b);
    REQUIRE(w.settle(m));

    // Drained in several slices, as a game would every frame; the result must be the same.
    std::vector<sim::SimEvent> got = a.drain_events();
    CHECK(b.drain_events().empty());  // b never asked for events

    const sim::ReplayRecording recording = w.server->export_replay(m);  // the player keeps a reference
    sim::ReplayPlayer player(recording);
    while (player.step_tick()) {}
    const std::vector<sim::SimEvent> want = player.drain_events();

    REQUIRE_FALSE(want.empty());
    bool has_attack = false;
    for (const auto& e : want) has_attack |= e.type == sim::SimEvent::Type::AttackStarted;
    CHECK(has_attack);

    REQUIRE(got.size() == want.size());
    for (std::size_t i = 0; i < got.size(); ++i) {
        CHECK(got[i].type == want[i].type);
        CHECK(got[i].tick == want[i].tick);
        CHECK(got[i].source == want[i].source);
        CHECK(got[i].target == want[i].target);
        CHECK(got[i].value == want[i].value);
    }
    // Nothing is delivered twice.
    CHECK(a.drain_events().empty());
}

// ---------------------------------------------------------------------------
// Client spawn requests
// ---------------------------------------------------------------------------
namespace {

ServerConfig spawn_config(std::uint32_t cap = 4) {
    ServerConfig c;
    auto& p = c.client_spawns;
    p.enabled = true;
    p.templates.push_back({1, Command::spawn_unit({}, PlayerId{}, 0, 200.0, 20.0, 3.0, 0.9).as_melee(0.2)});
    p.templates.push_back({2, Command::spawn_unit({}, PlayerId{}, 0, 80.0, 9.0, 12.0, 1.0).as_ranged(0.3, 30.0)});
    p.areas.push_back({0, {-20.0, -5.0, -1.0}, {-8.0, 15.0, 1.0}});
    p.areas.push_back({1, {8.0, -5.0, -1.0}, {20.0, 15.0, 1.0}});
    p.max_units_per_player = cap;
    p.min_ticks_between_spawns = 10;
    return c;
}

}  // namespace

TEST_CASE("client spawn: the server picks the stats; every client converges, even on a bad network",
          "[net][server][spawn]") {
    World w(31, {.latency_seconds = 0.03, .jitter_seconds = 0.02, .loss_probability = 0.25}, spawn_config());
    const MatchId m = w.server->create_match(5);
    GameClient& a = w.add_client(m);
    GameClient& b = w.add_client(m);
    REQUIRE(w.run_until_joined(30.0));

    // A cheating request: claims another owner/team and absurd stats. Only type + position count.
    Command cheat = Command::request_spawn(1, {-12.0, 2.0, 0.0});
    cheat.owner = PlayerId{2};
    cheat.team = 1;
    cheat.max_health = 1.0e5;
    cheat.attack_damage = 1.0e5;
    REQUIRE(a.issue_command(cheat));
    REQUIRE(b.issue_command(Command::request_spawn(2, {12.0, 3.0, 0.0})));
    w.run(1.0);
    REQUIRE(w.settle(m));

    const auto mine = units_of(a.confirmed_world(), a.player_id());
    REQUIRE(mine.size() == 1);
    const auto& wa = a.confirmed_world().world();
    CHECK(wa.get<sim::components::Owner>(mine[0]).player == a.player_id());
    CHECK(wa.get<sim::components::Team>(mine[0]).id == a.team());
    CHECK(wa.get<Health>(mine[0]).max == 200.0);  // the template's, not 1e5
    CHECK(wa.get<sim::components::CombatStats>(mine[0]).attack_damage == 20.0);
    REQUIRE(wa.has<sim::components::AttackProfile>(mine[0]));
    CHECK(wa.get<sim::components::AttackProfile>(mine[0]).kind == sim::components::AttackProfile::kMelee);

    const auto theirs = units_of(a.confirmed_world(), b.player_id());
    REQUIRE(theirs.size() == 1);
    CHECK(wa.get<Health>(theirs[0]).max == 80.0);

    const auto server_sum = checksum(w.server->host().match_world(m));
    CHECK(checksum(a.confirmed_world()) == server_sum);
    CHECK(checksum(b.confirmed_world()) == server_sum);
    CHECK(w.server->stats().commands_accepted == 2);

    // The fresh unit can be ordered by its owner (and only by its owner).
    w.server->set_ticking(true);  // settle() froze the simulation
    REQUIRE(a.issue_command(Command::move_to(mine[0], {-10.0, 8.0, 0.0}, 6.0)));
    REQUIRE(b.issue_command(Command::move_to(mine[0], {0.0, 0.0, 0.0}, 6.0)));  // not b's unit
    w.run(2.0);
    REQUIRE(w.settle(m));
    const auto& pos = a.confirmed_world().world().get<Position>(mine[0]).value;
    CHECK(pos.y > 4.0);  // walked toward y = 8, was not dragged to the origin
    CHECK(w.server->stats().commands_rejected == 1);
    CHECK(checksum(a.confirmed_world()) == checksum(w.server->host().match_world(m)));

    // The server's own replay of it all is exact.
    const sim::ReplayRecording recording = w.server->export_replay(m);
    sim::ReplayPlayer player(recording);
    while (player.step_tick()) {}
    CHECK(player.final_checksum_matches());
}

TEST_CASE("client spawn: bad requests are rejected and change nothing", "[net][server][spawn]") {
    World w(32, {.latency_seconds = 0.01}, spawn_config(/*cap=*/3));
    const MatchId m = w.server->create_match(5);
    GameClient& a = w.add_client(m);  // player 1, team 0: may spawn in x in [-20,-8]
    REQUIRE(w.run_until_joined());

    auto try_spawn = [&](const Command& c) {
        REQUIRE(a.issue_command(c));
        w.run(0.4);  // longer than the rate limit
    };
    auto my_units = [&] { return units_of(w.server->host().match_world(m), a.player_id()).size(); };

    try_spawn(Command::request_spawn(99, {-12.0, 2.0, 0.0}));   // unknown template
    try_spawn(Command::request_spawn(0, {-12.0, 2.0, 0.0}));    // "custom stats"
    try_spawn(Command::request_spawn(1, {12.0, 2.0, 0.0}));     // enemy team's area
    try_spawn(Command::request_spawn(1, {-12.0, 50.0, 0.0}));   // outside every area
    Command custom = Command::spawn_unit({-12.0, 2.0, 0.0}, PlayerId{1}, 0, 1.0e5, 1.0e5, 50.0, 0.1);
    try_spawn(custom);                                           // type 0 with its own stats
    CHECK(my_units() == 0);
    CHECK(w.server->stats().commands_rejected == 5);
    CHECK(w.server->stats().commands_accepted == 0);

    // Rate limit: two requests in the same instant, only the first counts.
    REQUIRE(a.issue_command(Command::request_spawn(1, {-12.0, 1.0, 0.0})));
    REQUIRE(a.issue_command(Command::request_spawn(1, {-12.0, 2.0, 0.0})));
    w.run(0.5);
    CHECK(my_units() == 1);

    // Cap of 3: the fourth request is refused no matter how patient we are.
    for (int i = 0; i < 4; ++i) try_spawn(Command::request_spawn(2, {-14.0, 3.0 + i, 0.0}));
    CHECK(my_units() == 3);

    REQUIRE(w.settle(m));
    CHECK(checksum(a.confirmed_world()) == checksum(w.server->host().match_world(m)));
}

TEST_CASE("client spawn: off by default, and a flood cannot exceed the cap", "[net][server][spawn]") {
    {
        World w(33, {.latency_seconds = 0.01});  // default config: spawning disabled
        const MatchId m = w.server->create_match(5);
        GameClient& a = w.add_client(m);
        REQUIRE(w.run_until_joined());
        REQUIRE(a.issue_command(Command::request_spawn(1, {-12.0, 2.0, 0.0})));
        w.run(0.5);
        CHECK(units_of(w.server->host().match_world(m), a.player_id()).empty());
        CHECK(w.server->stats().commands_rejected == 1);
    }
    {
        ServerConfig cfg = spawn_config(/*cap=*/5);
        cfg.client_spawns.min_ticks_between_spawns = 0;  // only the cap protects us
        World w(34, {.latency_seconds = 0.02}, cfg);
        const MatchId m = w.server->create_match(5);
        GameClient& a = w.add_client(m);
        REQUIRE(w.run_until_joined());
        for (int i = 0; i < 40; ++i) {
            (void)a.issue_command(Command::request_spawn(1, {-12.0, 2.0, 0.0}));  // window may fill: fine
        }
        w.run(2.0);
        CHECK(units_of(w.server->host().match_world(m), a.player_id()).size() == 5);
    }
}

// ---------------------------------------------------------------------------
// Client building requests
// ---------------------------------------------------------------------------
namespace {

ServerConfig build_config(std::uint32_t cap = 3) {
    ServerConfig c;
    auto& b = c.client_buildings;
    b.enabled = true;
    b.templates.push_back({1, Command::spawn_obstacle_box({}, 2.0, 2.0, 1).with_health(400.0)});
    b.templates.push_back({2, Command::spawn_obstacle_circle({}, 1.0, 2).with_health(600.0).with_attack(18.0, 14.0, 1.0)
                                  .as_ranged(0.3, 30.0)});
    b.areas.push_back({0, {-30.0, -15.0, -1.0}, {-6.0, 25.0, 1.0}});
    b.areas.push_back({1, {6.0, -15.0, -1.0}, {30.0, 25.0, 1.0}});
    b.max_buildings_per_player = cap;
    b.min_ticks_between_builds = 30;
    return c;
}

std::vector<Entity> buildings_of(const sim::SimWorld& world, PlayerId player) {
    std::vector<Entity> out;
    world.world().each<sim::components::Obstacle, Owner>(
        [&](Entity e, const sim::components::Obstacle&, const Owner& o) { if (o.player == player) out.push_back(e); });
    return out;
}

}  // namespace

TEST_CASE("client building: the server picks footprint and stats; clients converge on a bad network",
          "[net][server][build]") {
    World w(41, {.latency_seconds = 0.03, .jitter_seconds = 0.02, .loss_probability = 0.25}, build_config());
    const MatchId m = w.server->create_match(5);
    GameClient& a = w.add_client(m);
    GameClient& b = w.add_client(m);
    REQUIRE(w.run_until_joined(30.0));
    (void)b;
    REQUIRE(a.issue_command(Command::request_building(2, {a.team() == 0 ? -15.0 : 15.0, 5.0, 0.0})));  // join order is not guaranteed on a lossy link
    w.run(1.0);
    REQUIRE(w.settle(m));

    INFO("accepted " << w.server->stats().commands_accepted << " rejected " << w.server->stats().commands_rejected << " player " << a.player_id().value() << " team " << a.team());
    const auto mine = buildings_of(a.confirmed_world(), a.player_id());
    REQUIRE(mine.size() == 1);
    const auto& wa = a.confirmed_world().world();
    CHECK(wa.get<sim::components::Obstacle>(mine[0]).kind == 2);
    CHECK(wa.get<sim::components::Obstacle>(mine[0]).half_x == 1.0);
    CHECK(wa.get<Health>(mine[0]).max == 600.0);
    CHECK(wa.get<sim::components::Team>(mine[0]).id == a.team());
    CHECK(wa.has<sim::components::CombatStats>(mine[0]));  // a tower
    CHECK(checksum(a.confirmed_world()) == checksum(w.server->host().match_world(m)));
    CHECK(checksum(b.confirmed_world()) == checksum(w.server->host().match_world(m)));

    const sim::ReplayRecording recording = w.server->export_replay(m);
    sim::ReplayPlayer player(recording);
    while (player.step_tick()) {}
    CHECK(player.final_checksum_matches());
}

TEST_CASE("client building: bad requests are rejected and change nothing", "[net][server][build]") {
    World w(42, {.latency_seconds = 0.01}, build_config(/*cap=*/2));
    const MatchId m = w.server->create_match(5);
    GameClient& a = w.add_client(m);  // player 1, team 0: may build in x in [-30,-6]
    REQUIRE(w.run_until_joined());
    auto count = [&] { return buildings_of(w.server->host().match_world(m), a.player_id()).size(); };
    auto try_build = [&](const Command& c) {
        REQUIRE(a.issue_command(c));
        w.run(0.7);  // longer than the rate limit
    };

    try_build(Command::request_building(99, {-15.0, 5.0, 0.0}));  // unknown template
    try_build(Command::request_building(0, {-15.0, 5.0, 0.0}));   // "custom"
    try_build(Command::request_building(1, {15.0, 5.0, 0.0}));    // enemy area
    try_build(Command::request_building(1, {-15.0, 90.0, 0.0}));  // outside
    CHECK(count() == 0);
    CHECK(w.server->stats().commands_rejected == 4);

    // A cheating request: its own footprint/health/owner are ignored.
    Command cheat = Command::request_building(1, {-15.0, 5.0, 0.0});
    cheat.radius = 0.01; cheat.max_health = 1.0e6; cheat.owner = PlayerId{2}; cheat.team = 1;
    try_build(cheat);
    REQUIRE(count() == 1);
    const Entity first = buildings_of(w.server->host().match_world(m), a.player_id()).front();
    CHECK(w.server->host().match_world(m).world().get<Health>(first).max == 400.0);
    CHECK(w.server->host().match_world(m).world().get<sim::components::Obstacle>(first).half_x == 2.0);

    // The same spot again: refused by the placement rules.
    const auto rejected_before = w.server->stats().commands_rejected;
    try_build(Command::request_building(1, {-15.0, 5.0, 0.0}));
    CHECK(count() == 1);
    CHECK(w.server->stats().commands_rejected == rejected_before + 1);

    // Rate limit: two requests at once, one counts; then the cap of 2 holds.
    REQUIRE(a.issue_command(Command::request_building(1, {-25.0, 5.0, 0.0})));
    REQUIRE(a.issue_command(Command::request_building(1, {-25.0, 12.0, 0.0})));
    w.run(0.7);
    CHECK(count() == 2);
    try_build(Command::request_building(1, {-25.0, 18.0, 0.0}));
    CHECK(count() == 2);

    REQUIRE(w.settle(m));
    CHECK(checksum(a.confirmed_world()) == checksum(w.server->host().match_world(m)));
}

TEST_CASE("client building: off by default; buildings do not eat the unit cap", "[net][server][build]") {
    {
        World w(43, {.latency_seconds = 0.01});
        const MatchId m = w.server->create_match(5);
        GameClient& a = w.add_client(m);
        REQUIRE(w.run_until_joined());
        REQUIRE(a.issue_command(Command::request_building(1, {-15.0, 5.0, 0.0})));
        w.run(0.5);
        CHECK(buildings_of(w.server->host().match_world(m), a.player_id()).empty());
        CHECK(w.server->stats().commands_rejected == 1);
    }
    {
        ServerConfig cfg = build_config();
        cfg.client_spawns = spawn_config(/*cap=*/1).client_spawns;
        World w(44, {.latency_seconds = 0.01}, cfg);
        const MatchId m = w.server->create_match(5);
        GameClient& a = w.add_client(m);
        REQUIRE(w.run_until_joined());
        REQUIRE(a.issue_command(Command::request_building(1, {-15.0, 5.0, 0.0})));
        w.run(0.7);
        REQUIRE(a.issue_command(Command::request_spawn(1, {-12.0, 2.0, 0.0})));  // cap is 1 unit: still allowed
        w.run(0.5);
        CHECK(units_of(w.server->host().match_world(m), a.player_id()).size() == 2);  // units_of counts any Owner
        CHECK(buildings_of(w.server->host().match_world(m), a.player_id()).size() == 1);
    }
}

namespace {
// Builtin content with the footman changed: 300 HP, move speed 2.
std::shared_ptr<const sim::GameData> tweaked_data() {
    std::vector<sim::UnitDef> units;
    for (const auto& [id, def] : sim::GameData::builtin()->units()) {
        sim::UnitDef d = def;
        if (id == sim::kUnitFootman) { d.max_health = 300.0; d.move_speed = 2.0; }
        units.push_back(d);
    }
    std::vector<sim::AbilityDef> abilities;
    for (const auto& [id, a] : sim::GameData::builtin()->abilities()) abilities.push_back(a);
    return sim::GameData::create(std::move(units), sim::GameData::builtin()->modifiers(), std::move(abilities));
}
}  // namespace

TEST_CASE("game data: a client with different data is rejected; matching data joins", "[net][server][data]") {
    const auto data = tweaked_data();
    REQUIRE(data != nullptr);
    REQUIRE(data->hash() != sim::GameData::builtin()->hash());

    World w(41, {.latency_seconds = 0.01});
    const MatchId m = w.server->create_match(1, nullptr, data);
    net::ClientConfig plain;  // builtin data
    GameClient& bad = w.add_client(m, plain);
    net::ClientConfig same;
    same.game_data = data;
    GameClient& good = w.add_client(m, same);
    w.run(2.0);
    REQUIRE(bad.state() == ClientState::Rejected);
    REQUIRE(bad.reject_reason() == net::RejectReason::DataMismatch);
    REQUIRE(good.joined());
    CHECK(good.confirmed_world().data_hash() == data->hash());
}

TEST_CASE("game data: client spawn by def id takes stats and speed from the def; replay embeds the data",
          "[net][server][data]") {
    const auto data = tweaked_data();
    ServerConfig cfg;
    cfg.client_spawns.enabled = true;
    cfg.client_spawns.unit_defs = {sim::kUnitFootman};
    cfg.client_spawns.min_ticks_between_spawns = 0;
    World w(42, {.latency_seconds = 0.01}, cfg);
    const MatchId m = w.server->create_match(7, nullptr, data);
    net::ClientConfig cc;
    cc.game_data = data;
    GameClient& a = w.add_client(m, cc);
    REQUIRE(w.run_until_joined());

    Command cheat = Command::request_spawn(sim::kUnitFootman, {0.0, 0.0, 0.0});
    cheat.max_health = 1.0e5;
    cheat.attack_damage = 1.0e5;
    REQUIRE(a.issue_command(cheat));
    REQUIRE(a.issue_command(Command::request_spawn(sim::kUnitArcher, {1.0, 0.0, 0.0})));  // def not allowed
    w.run(0.5);
    const auto mine = units_of(w.server->host().match_world(m), a.player_id());
    REQUIRE(mine.size() == 1);
    const auto& sw = w.server->host().match_world(m).world();
    CHECK(sw.get<Health>(mine[0]).max == 300.0);
    CHECK(sw.get<sim::components::UnitInfo>(mine[0]).def_id == sim::kUnitFootman);

    // Speed hack: the order says 1000 m/s, the def says 2.
    w.server->set_ticking(true);
    REQUIRE(a.issue_command(Command::move_to(mine[0], {100.0, 0.0, 0.0}, 1000.0)));
    w.run(2.0);
    REQUIRE(w.settle(m));
    const double x = w.server->host().match_world(m).world().get<Position>(mine[0]).value.x;
    CHECK(x > 1.0);
    CHECK(x < 6.0);  // ~2 m/s for ~2 s, nowhere near 1000
    CHECK(checksum(a.confirmed_world()) == checksum(w.server->host().match_world(m)));

    const sim::ReplayRecording rec = w.server->export_replay(m);
    REQUIRE(rec.game_data != nullptr);
    CHECK(rec.game_data->hash() == data->hash());
    sim::ReplayPlayer player(rec);
    while (player.step_tick()) {}
    CHECK(player.final_checksum_matches());
}

TEST_CASE("abilities: clients cast over the network; cheats are rejected; replay is exact", "[net][server][ability]") {
    World w(43, {.latency_seconds = 0.02, .jitter_seconds = 0.01, .loss_probability = 0.2});
    const MatchId m = w.server->create_match(9);
    GameClient& a = w.add_client(m);  // player 1, team 0
    GameClient& b = w.add_client(m);  // player 2, team 1
    REQUIRE(w.run_until_joined(30.0));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kUnitArcher, {0.0, 0.0, 0.0}, a.player_id(), 0));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kUnitFootman, {8.0, 0.0, 0.0}, b.player_id(), 1));
    w.run(0.5);
    REQUIRE(w.settle(m));
    w.server->set_ticking(true);

    const Entity archer = units_of(a.confirmed_world(), a.player_id()).at(0);
    const Entity footman = units_of(a.confirmed_world(), b.player_id()).at(0);
    const auto& sw = w.server->host().match_world(m).world();
    const double hp0 = sw.get<Health>(footman).current;

    REQUIRE(a.issue_command(Command::learn_ability(archer, 0)));
    REQUIRE(a.issue_command(Command::cast_ability(archer, 0, footman)));       // legal
    REQUIRE(b.issue_command(Command::cast_ability(archer, 0, footman)));       // not b's unit
    REQUIRE(a.issue_command(Command::cast_ability(archer, 9, footman)));       // no such slot
    w.run(1.0);
    REQUIRE(w.settle(m));
    CHECK(w.server->stats().commands_rejected == 2);
    CHECK(sw.get<Health>(footman).current < hp0);
    CHECK(sw.get<sim::components::Mana>(archer).current < 150.0);
    CHECK(checksum(a.confirmed_world()) == checksum(w.server->host().match_world(m)));
    CHECK(checksum(b.confirmed_world()) == checksum(w.server->host().match_world(m)));

    const sim::ReplayRecording rec = w.server->export_replay(m);
    sim::ReplayPlayer player(rec);
    while (player.step_tick()) {}
    CHECK(player.final_checksum_matches());
}

TEST_CASE("items: clients buy, move and use items over the network; cheats are rejected; replay is exact",
          "[net][server][items]") {
    World w(44, {.latency_seconds = 0.02, .jitter_seconds = 0.01, .loss_probability = 0.2});
    const MatchId m = w.server->create_match(9);
    GameClient& a = w.add_client(m);  // player 1, team 0
    GameClient& b = w.add_client(m);  // player 2, team 1
    REQUIRE(w.run_until_joined(30.0));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kUnitFootman, {0.0, 0.0, 0.0}, a.player_id(), a.team()));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kUnitFootman, {30.0, 0.0, 0.0}, b.player_id(), b.team()));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_shop({0.0, 0.0, 0.0}, sim::kShopAll, 7.0, a.team()));
    w.run(0.5);
    REQUIRE(w.settle(m));
    w.server->set_ticking(true);

    const Entity mine = units_of(a.confirmed_world(), a.player_id()).at(0);
    const Entity theirs = units_of(a.confirmed_world(), b.player_id()).at(0);
    REQUIRE(a.issue_command(Command::buy_item(mine, sim::kItemShortBlade)));       // legal
    REQUIRE(a.issue_command(Command::buy_item(mine, sim::kItemHealingPotion)));    // legal
    REQUIRE(a.issue_command(Command::move_item(mine, 1, 6)));                      // legal
    REQUIRE(b.issue_command(Command::buy_item(mine, sim::kItemChainVest)));        // not b's hero
    REQUIRE(b.issue_command(Command::spawn_shop({30.0, 0.0, 0.0}, sim::kShopAll, 7.0)));  // server-only
    REQUIRE(a.issue_command(Command::grant_experience(mine, 100000)));            // server-only
    REQUIRE(a.issue_command(Command::set_cheats(mine, sim::components::kCheatAll)));  // server-only
    REQUIRE(a.issue_command(Command::spawn_tree({5.0, 0.0, 0.0}, 0.6)));            // server-only (map setup)
    REQUIRE(a.issue_command(Command::protect_building(theirs, mine)));              // server-only (map setup)
    REQUIRE(a.issue_command(Command::spawn_camp(sim::kCampWasps, {5.0, 0.0, 0.0}, 3.0, 0.0)));  // server-only (map setup)
    REQUIRE(a.issue_command(Command::add_lane_point(0, 0, sim::kWaveLane, {5.0, 0.0, 0.0})));  // server-only (map setup)
    REQUIRE(a.issue_command(Command::spawn_rune_spot(sim::kRuneSpotBounty, {5.0, 0.0, 0.0})));  // server-only (map setup)
    REQUIRE(a.issue_command(Command::spawn_rune(sim::kRuneHaste, {5.0, 0.0, 0.0})));            // server-only
    REQUIRE(a.issue_command(Command::sell_item(mine, 15)));                        // no such slot (9-14: the stash)
    REQUIRE(a.issue_command(Command::move_item(mine, 0, 12)));                     // no such slot
    REQUIRE(b.issue_command(Command::buy_item(theirs, sim::kItemChainVest)));      // legal: no shop near, into the stash
    w.run(1.0);
    REQUIRE(w.settle(m));
    CHECK(w.server->stats().commands_rejected == 12);
    const auto& sw = w.server->host().match_world(m).world();
    CHECK(sw.get<sim::components::Experience>(mine).level == 1);
    const auto* runes = sw.find_pool<sim::components::Rune>();  // guarded local: GCC's null analysis
    const bool no_runes = runes == nullptr || runes->empty();
    CHECK(no_runes);
    const auto* rune_spots = sw.find_pool<sim::components::RuneSpot>();  // guarded local: GCC's null analysis
    const bool no_rune_spots = rune_spots == nullptr || rune_spots->empty();
    CHECK(no_rune_spots);
    const auto* trees = sw.find_pool<sim::components::Tree>();  // guarded local: GCC's null analysis
    const bool no_trees = trees == nullptr || trees->empty();
    CHECK(no_trees);
    const auto* camps = sw.find_pool<sim::components::NeutralCamp>();  // guarded local: GCC's null analysis
    const bool no_camps = camps == nullptr || camps->empty();
    CHECK(no_camps);
    const auto* lanes = sw.find_pool<sim::components::LaneSpawner>();  // guarded local: GCC's null analysis
    const bool no_lanes = lanes == nullptr || lanes->empty();
    CHECK(no_lanes);
    CHECK_FALSE(sw.has<sim::components::Cheats>(mine));
    CHECK(sw.get<sim::components::Inventory>(mine).slots[0].item == sim::kItemShortBlade);
    CHECK(sw.get<sim::components::Inventory>(mine).slots[6].item == sim::kItemHealingPotion);
    CHECK(sw.get<sim::components::Inventory>(theirs).slots[0].item == 0);
    CHECK(sim::stash_of(sw, b.player_id())->slots[0].item == sim::kItemChainVest);
    CHECK(checksum(a.confirmed_world()) == checksum(w.server->host().match_world(m)));
    CHECK(checksum(b.confirmed_world()) == checksum(w.server->host().match_world(m)));

    // The stash sells from anywhere (slot 9 = stash slot 0).
    w.server->set_ticking(true);  // settle stopped it
    REQUIRE(b.issue_command(Command::sell_item(theirs, sim::kStashSlotBase)));
    w.run(3.0);  // the client ran ahead while the server stood still: its command targets a later tick
    REQUIRE(w.settle(m));
    CHECK(w.server->stats().commands_rejected == 12);
    CHECK(sim::stash_of(sw, b.player_id())->slots[0].item == 0);
    CHECK(checksum(b.confirmed_world()) == checksum(w.server->host().match_world(m)));

    const sim::ReplayRecording rec = w.server->export_replay(m);
    sim::ReplayPlayer player(rec);
    while (player.step_tick()) {}
    CHECK(player.final_checksum_matches());
}

TEST_CASE("courier: clients order their own couriers over the network; the delivery replays exactly",
          "[net][server][courier]") {
    World w(45, {.latency_seconds = 0.02, .jitter_seconds = 0.01, .loss_probability = 0.2});
    const MatchId m = w.server->create_match(9);
    GameClient& a = w.add_client(m);
    GameClient& b = w.add_client(m);
    REQUIRE(w.run_until_joined(30.0));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kUnitWizard, {0.0, 0.0, 0.0}, a.player_id(), a.team()));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kUnitWizard, {40.0, 0.0, 0.0}, b.player_id(), b.team()));
    w.run(0.5);
    REQUIRE(w.settle(m));
    w.server->set_ticking(true);

    const sim::SimWorld& view = a.confirmed_world();
    const Entity hero = sim::hero_of(view.world(), a.player_id());
    const Entity courier = sim::courier_of(view.world(), a.player_id());
    const Entity their_courier = sim::courier_of(view.world(), b.player_id());
    REQUIRE(courier.is_valid());
    REQUIRE(their_courier.is_valid());
    REQUIRE(a.issue_command(Command::move_to(hero, {0.0, 20.0, 0.0}, 6.0)));
    w.run(1.0);
    REQUIRE(a.issue_command(Command::buy_item(hero, sim::kItemShortBlade)));       // away from any shop: the stash
    REQUIRE(a.issue_command(Command::courier_order(courier, sim::kCourierDeliver)));  // legal
    REQUIRE(b.issue_command(Command::courier_order(courier, sim::kCourierReturn)));   // not b's courier
    REQUIRE(a.issue_command(Command::courier_order(their_courier, sim::kCourierDeliver)));  // not a's courier
    w.run(6.0);
    REQUIRE(w.settle(m));
    CHECK(w.server->stats().commands_rejected == 2);
    const auto& sw = w.server->host().match_world(m).world();
    CHECK(sw.get<sim::components::Inventory>(hero).slots[0].item == sim::kItemShortBlade);
    CHECK(checksum(a.confirmed_world()) == checksum(w.server->host().match_world(m)));
    CHECK(checksum(b.confirmed_world()) == checksum(w.server->host().match_world(m)));

    const sim::ReplayRecording rec = w.server->export_replay(m);
    sim::ReplayPlayer player(rec);
    while (player.step_tick()) {}
    CHECK(player.final_checksum_matches());
}

TEST_CASE("buyback: a client buys its own dead hero back over the network; it replays exactly",
          "[net][server][buyback]") {
    World w(46, {.latency_seconds = 0.02, .jitter_seconds = 0.01, .loss_probability = 0.2});
    const MatchId m = w.server->create_match(11);
    GameClient& a = w.add_client(m);
    GameClient& b = w.add_client(m);
    REQUIRE(w.run_until_joined(30.0));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kUnitWizard, {0.0, 0.0, 0.0}, a.player_id(), a.team()));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kUnitWizard, {60.0, 0.0, 0.0}, b.player_id(), b.team()));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kUnitFountain, {40.0, 0.0, 0.0}, core::PlayerId{}, b.team()));
    w.run(0.5);
    REQUIRE(w.settle(m));
    w.server->set_ticking(true);

    const auto& view = a.confirmed_world().world();
    const Entity hero = sim::hero_of(view, a.player_id());
    REQUIRE(hero.is_valid());
    REQUIRE(a.issue_command(Command::move_to(hero, {33.0, 0.0, 0.0}, 6.0)));  // into the enemy's fountain
    for (int i = 0; i < 100 && !sim::is_dead_hero(view, hero); ++i) w.run(0.1);
    REQUIRE(sim::is_dead_hero(view, hero));
    const auto rejected = w.server->stats().commands_rejected;
    REQUIRE(b.issue_command(Command::buy_back(hero)));  // not b's hero
    REQUIRE(a.issue_command(Command::buy_back(hero)));
    w.run(2.0);  // well before the 6 s respawn
    REQUIRE(w.settle(m));
    CHECK(w.server->stats().commands_rejected == rejected + 1);
    const auto& sw = w.server->host().match_world(m).world();
    CHECK_FALSE(sim::is_dead_hero(sw, hero));
    CHECK(sim::buyback_cooldown_left(sw, hero, 1.0 / 60.0) > 470.0);
    CHECK(checksum(a.confirmed_world()) == checksum(w.server->host().match_world(m)));
    CHECK(checksum(b.confirmed_world()) == checksum(w.server->host().match_world(m)));

    const sim::ReplayRecording rec = w.server->export_replay(m);
    sim::ReplayPlayer player(rec);
    while (player.step_tick()) {}
    CHECK(player.final_checksum_matches());
}

TEST_CASE("spellbook: clients change their own Arcanist's loadout over the network; it replays exactly",
          "[net][server][spellbook]") {
    World w(47, {.latency_seconds = 0.02, .jitter_seconds = 0.01, .loss_probability = 0.2});
    const MatchId m = w.server->create_match(13);
    GameClient& a = w.add_client(m);
    GameClient& b = w.add_client(m);
    REQUIRE(w.run_until_joined(30.0));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_shop({0.0, 0.0, 0.0}, sim::kShopBase, 7.0, a.team()));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kUnitArcanist, {1.0, 0.0, 0.0}, a.player_id(), a.team()));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kUnitArcanist, {40.0, 0.0, 0.0}, b.player_id(), b.team()));
    w.run(0.5);
    REQUIRE(w.settle(m));
    w.server->set_ticking(true);

    const sim::SimWorld& view = a.confirmed_world();
    const Entity hero = sim::hero_of(view.world(), a.player_id());
    const Entity theirs = sim::hero_of(view.world(), b.player_id());
    REQUIRE(hero.is_valid());
    REQUIRE(theirs.is_valid());
    const std::uint32_t lineup = sim::pack_loadout(4, 5, 3, 6);  // thunderbolt, icicle, ward, blizzard
    REQUIRE(a.issue_command(Command::set_loadout(hero, lineup)));        // legal: in its base, applies at once
    REQUIRE(b.issue_command(Command::set_loadout(hero, lineup)));        // not b's hero
    REQUIRE(b.issue_command(Command::set_loadout(theirs, 0x9012u))); // index 9: the protocol drops it
    REQUIRE(b.issue_command(Command::set_loadout(theirs, lineup)));      // legal: away from its base, queued
    w.run(2.0);
    REQUIRE(w.settle(m));
    CHECK(w.server->stats().commands_rejected == 1);  // not b's hero (index 9 never reached the server)
    const auto& sw = w.server->host().match_world(m).world();
    const sim::GameData& data = *w.server->host().match_world(m).game_data();
    CHECK(sim::current_loadout(sw, data, hero) == lineup);
    CHECK(sw.get<sim::components::Spellbook>(theirs).pending == lineup);
    CHECK(checksum(a.confirmed_world()) == checksum(w.server->host().match_world(m)));
    CHECK(checksum(b.confirmed_world()) == checksum(w.server->host().match_world(m)));

    const sim::ReplayRecording rec = w.server->export_replay(m);
    sim::ReplayPlayer player(rec);
    while (player.step_tick()) {}
    CHECK(player.final_checksum_matches());
}

TEST_CASE("rts: clients command their own workers and buildings; other rule sets' commands are refused; replay is exact",
          "[net][server][rts]") {
    const auto& data = sim::GameData::builtin_rts();
    World w(46, {.latency_seconds = 0.02, .jitter_seconds = 0.01, .loss_probability = 0.2});
    const MatchId m = w.server->create_match(12, nullptr, data);
    net::ClientConfig cc;
    cc.game_data = data;
    GameClient& a = w.add_client(m, cc);
    GameClient& b = w.add_client(m, cc);
    REQUIRE(w.run_until_joined(30.0));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kRtsHeadquarters, {0.0, 0.0, 0.0}, a.player_id(), a.team()));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_resource({0.0, 7.0, 0.0}, 1.0, 0.5, 0, 1500));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kRtsWorker, {3.5, 0.0, 0.0}, a.player_id(), a.team()));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kRtsWorker, {40.0, 0.0, 0.0}, b.player_id(), b.team()));
    // b needs a building too, or its team has lost (rts::systems::victory_system) and the server ends the match.
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kRtsHabitat, {45.0, 0.0, 0.0}, b.player_id(), b.team()));
    w.run(0.5);
    REQUIRE(w.settle(m));
    w.server->set_ticking(true);

    const sim::SimWorld& view = a.confirmed_world();
    const std::vector<Entity> mine = units_of(view, a.player_id());
    REQUIRE(mine.size() == 2);
    const Entity hq = view.world().has<sim::components::Production>(mine[0]) ? mine[0] : mine[1];
    const Entity worker = hq == mine[0] ? mine[1] : mine[0];
    Entity field{};
    view.world().each<sim::components::ResourceField>([&](Entity e, const sim::components::ResourceField&) { field = e; });
    REQUIRE(field.is_valid());
    REQUIRE(a.issue_command(Command::harvest(worker, field)));               // legal
    REQUIRE(a.issue_command(Command::train(hq, sim::kRtsWorker)));            // legal
    REQUIRE(b.issue_command(Command::train(hq, sim::kRtsWorker)));            // not b's building
    REQUIRE(a.issue_command(Command::buy_item(worker, sim::kItemShortBlade)));  // a Dota command in an Rts match
    w.run(15.0);
    REQUIRE(w.settle(m));
    CHECK(w.server->stats().commands_rejected == 2);
    const auto& server_world = w.server->host().match_world(m);
    CHECK(sim::rts::resources_of(server_world.world(), a.player_id(), 0) > 0);  // 50 - 50 for the worker + loads
    CHECK(units_of(server_world, a.player_id()).size() == 3);                  // the trained worker is out
    CHECK(checksum(a.confirmed_world()) == checksum(server_world));
    CHECK(checksum(b.confirmed_world()) == checksum(server_world));

    const sim::ReplayRecording rec = w.server->export_replay(m);
    sim::ReplayPlayer player(rec);
    while (player.step_tick()) {}
    CHECK(player.final_checksum_matches());
}

TEST_CASE("hud: statuses, scoreboard and economy events reach every client exactly like the replay",
          "[net][server][hud]") {
    // A creep that dies to one fire bolt, so the whole kill -> gold -> XP -> level chain happens in the test.
    std::vector<sim::UnitDef> units;
    for (const auto& [id, def] : sim::GameData::builtin()->units()) {
        sim::UnitDef d = def;
        if (id == sim::kUnitMeleeCreep) d.max_health = 30.0;
        units.push_back(d);
    }
    std::vector<sim::AbilityDef> abilities;
    for (const auto& [id, a] : sim::GameData::builtin()->abilities()) abilities.push_back(a);
    const auto data = sim::GameData::create(std::move(units), sim::GameData::builtin()->modifiers(), std::move(abilities));
    REQUIRE(data != nullptr);

    World w(44, {.latency_seconds = 0.02, .jitter_seconds = 0.01, .loss_probability = 0.15});
    const MatchId m = w.server->create_match(11, nullptr, data);
    net::ClientConfig cc;
    cc.game_data = data;
    GameClient& a = w.add_client(m, cc);  // player 1, team 0
    GameClient& b = w.add_client(m, cc);  // player 2, team 1
    a.set_events_enabled(true);
    REQUIRE(w.run_until_joined(30.0));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kUnitArcher, {0.0, 0.0, 0.0}, a.player_id(), 0));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kUnitFootman, {90.0, 0.0, 0.0}, b.player_id(), 1));
    w.server->schedule_command(m, SimTick{0}, Command::spawn_from_def(sim::kUnitMeleeCreep, {8.0, 0.0, 0.0}, PlayerId{9}, 1));
    w.run(0.5);
    REQUIRE(w.settle(m));
    w.server->set_ticking(true);

    const Entity archer = units_of(a.confirmed_world(), a.player_id()).at(0);
    const Entity creep = units_of(a.confirmed_world(), PlayerId{9}).at(0);

    // Before anything: 600 gold, level 1, one skill point, nothing learned.
    sim::PlayerStatus s = a.local_status();
    CHECK((s.gold >= 600 && s.gold < 610));  // start gold plus a little passive income
    CHECK(s.level == 1);
    CHECK(s.skill_points == 1);
    CHECK(s.abilities[0].learnable);
    CHECK(s.abilities[0].level == 0);

    REQUIRE(a.issue_command(Command::learn_ability(archer, 0)));
    // Prediction: the learned level shows up at once, without waiting for the server.
    for (int i = 0; i < 40; ++i) w.step();
    const std::uint64_t confirmed_before = core::to_u64(a.confirmed_tick());
    s = a.local_status();
    CHECK(s.abilities[0].level == 1);
    CHECK(s.skill_points == 0);
    (void)confirmed_before;

    REQUIRE(a.issue_command(Command::cast_ability(archer, 0, creep)));
    w.run(1.0);
    REQUIRE(w.settle(m));

    // The kill paid out and everyone agrees, via status and scoreboard.
    const auto& sw = w.server->host().match_world(m);
    const double dt = a.confirmed_world().tick_duration_seconds();
    const sim::PlayerStatus want = sim::player_status(sw.world(), *sw.game_data(), a.player_id(), dt);
    CHECK(want.gold >= 600 + 34);
    CHECK(want.xp == 57);
    CHECK(want.last_hits == 1);
    for (GameClient* c : {&a, &b}) {
        const auto board = c->scoreboard();
        REQUIRE(board.size() == 2);
        CHECK(board[0].player.value() < board[1].player.value());  // ordered by player id
        for (const sim::PlayerStatus& row : board) {
            if (row.player == a.player_id()) {
                CHECK(row.gold == want.gold);
                CHECK(row.xp == 57);
                CHECK(row.last_hits == 1);
            } else {
                CHECK(row.gold >= 600);
                CHECK(row.last_hits == 0);
            }
        }
    }
    CHECK(a.local_status().gold >= want.gold);  // the predicted world may be a tick or two ahead (passive income)
    CHECK(b.local_status().gold >= 600);

    // Events: exactly the replay's, including the new economy ones.
    const std::vector<sim::SimEvent> got = a.drain_events();
    const sim::ReplayRecording rec = w.server->export_replay(m);
    sim::ReplayPlayer player(rec);
    while (player.step_tick()) {}
    const std::vector<sim::SimEvent> expected = player.drain_events();
    REQUIRE(got.size() == expected.size());
    std::set<sim::SimEvent::Type> seen;
    for (std::size_t i = 0; i < got.size(); ++i) {
        CHECK(got[i].type == expected[i].type);
        CHECK(got[i].tick == expected[i].tick);
        CHECK(got[i].value == expected[i].value);
        seen.insert(got[i].type);
    }
    CHECK(seen.contains(sim::SimEvent::Type::AbilityLearned));
    CHECK(seen.contains(sim::SimEvent::Type::AbilityCast));
    CHECK(seen.contains(sim::SimEvent::Type::UnitDied));
    CHECK(seen.contains(sim::SimEvent::Type::GoldEarned));
    CHECK(seen.contains(sim::SimEvent::Type::XpGained));
}

namespace {
// Two towers and an ancient behind both (team 0), a tower (team 1), a shop, a camp and a lane each.
sim::MapDef server_map() {
    sim::MapDef m;
    m.trees = {{5.0, -12.0, 0.0}, {6.5, -12.0, 0.0}};
    m.units = {{sim::kUnitTowerTier1, {-10.0, 0.0, 0.0}, 0, {}, false},
               {sim::kUnitTowerTier2, {-16.0, 0.0, 0.0}, 0, {0}, false},
               {sim::kUnitAncient, {-23.0, 0.0, 0.0}, 0, {0, 1}, true},
               {sim::kUnitTowerTier1, {10.0, 0.0, 0.0}, 1, {}, false}};
    m.shops = {{{-26.0, 6.0, 0.0}, sim::kShopBase, 7.0, 0}};
    m.camps = {{sim::kCampWasps, {0.0, -25.0, 0.0}, 3.0}};
    m.lanes = {{0, sim::kWaveLane, {{-20.0, 10.0, 0.0}, {20.0, 10.0, 0.0}}},
               {1, sim::kWaveLane, {{20.0, 10.0, 0.0}, {-20.0, 10.0, 0.0}}}};
    m.hero_starts = {{0, {-28.0, 0.0, 0.0}}, {1, {28.0, 0.0, 0.0}}};
    return m;
}
}  // namespace

TEST_CASE("map: a match from a map spawns it at tick 0; joiners need its hash; clients, replay and a local match agree",
          "[net][server][map]") {
    const auto map = std::make_shared<const sim::MapDef>(server_map());
    World w(43, {.latency_seconds = 0.01});
    const MatchId m = w.server->create_match(3, nullptr, nullptr, map);
    GameClient& none = w.add_client(m);  // draws no map
    net::ClientConfig wrong;
    wrong.map_hash = sim::map_hash(*map) ^ 1u;
    GameClient& bad = w.add_client(m, wrong);
    net::ClientConfig right;
    right.map_hash = sim::map_hash(*map);
    GameClient& good = w.add_client(m, right);
    w.run(3.0);
    REQUIRE(none.state() == ClientState::Rejected);
    CHECK(none.reject_reason() == net::RejectReason::MapMismatch);
    REQUIRE(bad.state() == ClientState::Rejected);
    CHECK(bad.reject_reason() == net::RejectReason::MapMismatch);
    REQUIRE(good.joined());

    // The map is on the server's ground: lanes sending waves.
    const sim::SimWorld& served = w.server->host().match_world(m);
    CHECK(sim::find_lane(served.world(), 0, 0).is_valid());
    CHECK(sim::find_lane(served.world(), 1, 0).is_valid());
    std::size_t walkers = 0;
    served.world().each<sim::components::LaneWalk>([&](Entity, const sim::components::LaneWalk&) { ++walkers; });
    CHECK(walkers == 8);

    REQUIRE(w.settle(m));
    const sim::ReplayRecording replay = w.server->export_replay(m);
    CHECK(checksum(good.confirmed_world()) == replay.final_checksum);
    sim::ReplayPlayer player(replay);
    while (player.step_tick()) {}
    CHECK(player.final_checksum_matches());

    // The same map spawned locally (spawn_map between ticks, as Unreal does) makes the same match: the predicted
    // entities of the server's ProtectBuilding commands were right.
    sim::SimWorld local(3);
    (void)sim::spawn_map(*map, local, [&local](const Command& c) { return local.submit(c); });
    const std::uint64_t ticks = core::to_u64(w.server->host().match_tick(m));
    for (std::uint64_t t = 0; t < ticks; ++t) local.tick(SimTick{t});
    CHECK(checksum(local) == checksum(served));
}

namespace {
// The player's hero (a unit owned by it with the hero kind), or an invalid entity.
Entity hero_of(const sim::SimWorld& world, PlayerId player) {
    Entity found{};
    world.world().each<sim::components::UnitInfo>([&](Entity e, const sim::components::UnitInfo& info) {
        const auto* def = world.game_data()->unit(info.def_id);
        if (def != nullptr && (def->flags & sim::kUnitFlagHeroPool) != 0 && world.world().has<Owner>(e) &&
            world.world().get<Owner>(e).player == player) {
            found = e;
        }
    });
    return found;
}
}  // namespace

TEST_CASE("online match: each player asks for one hero of the pool; the server puts it on its team's hero start",
          "[net][server][map][hero]") {
    ServerConfig cfg;
    cfg.client_heroes.enabled = true;
    World w(44, {.latency_seconds = 0.01}, cfg);
    const auto map = std::make_shared<const sim::MapDef>(server_map());
    const MatchId m = w.server->create_match(5, nullptr, nullptr, map);
    net::ClientConfig cc;
    cc.map_hash = sim::map_hash(*map);
    GameClient& first = w.add_client(m, cc);
    GameClient& second = w.add_client(m, cc);
    GameClient& third = w.add_client(m, cc);
    REQUIRE(w.run_until_joined());

    // Positions and stats in the request are ignored: the def and the map decide.
    for (GameClient* c : {&first, &second, &third}) {
        Command ask = Command::request_spawn(sim::kUnitAssassin, {0.0, 0.0, 0.0});
        ask.max_health = 1.0e6;
        REQUIRE(c->issue_command(ask));
    }
    w.run(0.5);
    REQUIRE(first.issue_command(Command::request_spawn(sim::kUnitWizard, {0.0, 0.0, 0.0})));  // a second hero
    REQUIRE(first.issue_command(Command::request_spawn(sim::kUnitFootman, {-28.0, 0.0, 0.0})));  // not a hero, no spawns
    w.run(0.5);
    CHECK(w.server->stats().commands_rejected == 2);

    const sim::SimWorld& world = w.server->host().match_world(m);
    std::map<std::int32_t, std::vector<Entity>> heroes_of_team;
    for (GameClient* c : {&first, &second, &third}) {
        const Entity hero = hero_of(world, c->player_id());
        REQUIRE(hero.is_valid());
        CHECK(world.world().get<sim::components::Team>(hero).id == c->team());
        CHECK(world.world().get<Health>(hero).max < 1.0e5);
        heroes_of_team[c->team()].push_back(hero);
    }
    // One team got two heroes: the first on the start, the second 2 m from it.
    REQUIRE(heroes_of_team.size() == 2);
    for (const auto& [team, heroes] : heroes_of_team) {
        const core::math::Vec3* start = sim::hero_start(*map, team);
        REQUIRE(start != nullptr);
        const auto distance = [&](Entity e) {
            const core::math::Vec3 p = world.world().get<Position>(e).value;
            return std::hypot(p.x - start->x, p.y - start->y);
        };
        CHECK(distance(heroes[0]) < 0.5);
        if (heroes.size() == 2) CHECK(std::abs(distance(heroes[1]) - 2.0) < 0.5);
    }
}

TEST_CASE("online match: without the policy or without a map, a hero request is a plain (refused) spawn request",
          "[net][server][hero]") {
    World plain(45, {.latency_seconds = 0.01});  // policy off
    const auto map = std::make_shared<const sim::MapDef>(server_map());
    const MatchId m = plain.server->create_match(5, nullptr, nullptr, map);
    net::ClientConfig cc;
    cc.map_hash = sim::map_hash(*map);
    GameClient& c = plain.add_client(m, cc);
    REQUIRE(plain.run_until_joined());
    REQUIRE(c.issue_command(Command::request_spawn(sim::kUnitAssassin, {0.0, 0.0, 0.0})));
    plain.run(0.5);
    CHECK(plain.server->stats().commands_rejected == 1);
    CHECK_FALSE(hero_of(plain.server->host().match_world(m), c.player_id()).is_valid());

    ServerConfig cfg;
    cfg.client_heroes.enabled = true;
    World arena(46, {.latency_seconds = 0.01}, cfg);  // policy on, no map
    const MatchId a = arena.server->create_match(5);
    GameClient& d = arena.add_client(a);
    REQUIRE(arena.run_until_joined());
    REQUIRE(d.issue_command(Command::request_spawn(sim::kUnitAssassin, {0.0, 0.0, 0.0})));
    arena.run(0.5);
    CHECK(arena.server->stats().commands_rejected == 1);
}

TEST_CASE("desync detection: clients check the server's state hashes every second and find none on a fair match",
          "[net][server][desync]") {
    ServerConfig cfg;
    cfg.client_heroes.enabled = true;
    World w(47, {.latency_seconds = 0.03, .jitter_seconds = 0.01, .loss_probability = 0.1}, cfg);
    const auto map = std::make_shared<const sim::MapDef>(server_map());
    const MatchId m = w.server->create_match(9, nullptr, nullptr, map);
    net::ClientConfig cc;
    cc.map_hash = sim::map_hash(*map);
    GameClient& a = w.add_client(m, cc);
    GameClient& b = w.add_client(m, cc);
    REQUIRE(w.run_until_joined(20.0));
    REQUIRE(a.issue_command(Command::request_spawn(sim::kUnitAssassin, {})));
    REQUIRE(b.issue_command(Command::request_spawn(sim::kUnitWizard, {})));
    w.run(5.0);
    GameClient& late = w.add_client(m, cc);  // replays the whole history, hashing it on the way
    REQUIRE(w.run_until_joined(20.0));
    REQUIRE(w.settle(m, 60.0));
    w.run(1.0);  // the last hashes arrive
    for (GameClient* c : {&a, &b, &late}) {
        CHECK_FALSE(c->desync_tick().has_value());
        CHECK(c->state_hashes_checked() >= 4);
    }
    CHECK(w.server->stats().desyncs_reported == 0);

    // A client's own replay of the match is the server's and plays back to the same checksum.
    const sim::ReplayRecording mine = late.export_replay();
    const sim::ReplayRecording served = w.server->export_replay(m);
    CHECK(mine.total_ticks == served.total_ticks);
    CHECK(mine.final_checksum == served.final_checksum);
    sim::ReplayPlayer player(mine);
    while (player.step_tick()) {}
    CHECK(player.final_checksum_matches());
}

TEST_CASE("desync detection: the server counts and logs a joined client's desync report, not a stranger's",
          "[net][server][desync]") {
    World w(48, {.latency_seconds = 0.01});
    const MatchId m = w.server->create_match(3);
    // A raw client: a stranger's report first (ignored), then Hello, then a report.
    auto transport = w.network.create_endpoint();
    net::ReliableChannel channel(*transport, w.server_transport->local_id(), w.now);
    const auto pump = [&](double seconds) {
        const double end = w.now + seconds;
        while (w.now < end) {
            net::Datagram d;
            while (transport->receive(d)) channel.on_datagram(d.payload, w.now);
            net::ChannelMessage msg;
            while (channel.receive(msg)) {}
            channel.update(w.now);
            w.step();
        }
    };
    REQUIRE(channel.send_reliable(net::encode(net::DesyncReportMsg{60, 1})));
    pump(0.2);
    CHECK(w.server->stats().desyncs_reported == 0);
    net::HelloMsg hello;
    hello.match_id = m.value();
    hello.data_hash = sim::GameData::builtin()->hash();
    REQUIRE(channel.send_reliable(net::encode(hello)));
    pump(0.2);
    REQUIRE(w.server->stats().clients_joined == 1);
    REQUIRE(channel.send_reliable(net::encode(net::DesyncReportMsg{60, 1})));
    pump(0.2);
    CHECK(w.server->stats().desyncs_reported == 1);
}

namespace {
// The built-in content with a 1 HP ancient: the first lane creep that reaches it decides the match.
std::shared_ptr<const sim::GameData> fragile_ancient_data() {
    sim::GameDataTables tables = sim::GameData::builtin()->tables();
    for (sim::UnitDef& u : tables.units) {
        if (u.id == sim::kUnitAncient) u.max_health = 1.0;
    }
    return sim::GameData::create(std::move(tables));
}

// Team 1's ancient at the end of team 0's short lane (team 0's own far behind: the winner is the team with an ancient left).
sim::MapDef ancient_map() {
    sim::MapDef m;
    m.units = {{sim::kUnitAncient, {12.0, 0.0, 0.0}, 1, {}, false}, {sim::kUnitAncient, {-40.0, 0.0, 0.0}, 0, {}, false}};
    m.lanes = {{0, sim::kWaveLane, {{-4.0, 0.0, 0.0}, {9.0, 0.0, 0.0}}}};
    m.hero_starts = {{0, {-8.0, 0.0, 0.0}}, {1, {16.0, 0.0, 0.0}}};
    return m;
}
}  // namespace

TEST_CASE("match end: a decided match runs the grace time, ends, tells its clients and is forgotten",
          "[net][server][end]") {
    const auto data = fragile_ancient_data();
    REQUIRE(data != nullptr);
    ServerConfig cfg;
    cfg.match_end_grace_seconds = 2.0;
    World w(49, {.latency_seconds = 0.02}, cfg);
    const auto map = std::make_shared<const sim::MapDef>(ancient_map());
    const MatchId m = w.server->create_match(4, nullptr, data, map);
    net::ClientConfig cc;
    cc.game_data = data;
    cc.map_hash = sim::map_hash(*map);
    GameClient& a = w.add_client(m, cc);
    GameClient& b = w.add_client(m, cc);
    REQUIRE(w.run_until_joined());

    const double end = w.now + 60.0;
    while (w.now < end && !(a.match_end() && b.match_end())) w.step();
    REQUIRE(a.match_end().has_value());
    REQUIRE(b.match_end().has_value());
    const net::MatchEndedMsg ended = *a.match_end();
    CHECK(ended.reason == net::MatchEndReason::Decided);
    CHECK(ended.winner_team == 0);
    CHECK(ended.match_id == m.value());
    // Everything up to the end is confirmed on the client, and it saw the ancient fall.
    CHECK(core::to_u64(a.confirmed_tick()) == ended.end_tick);
    CHECK(sim::match_result(a.confirmed_world().world()).has_value());

    const std::vector<server::FinishedMatch> finished = w.server->take_finished_matches();
    REQUIRE(finished.size() == 1);
    CHECK(finished[0].match == m);
    CHECK(finished[0].end_tick == ended.end_tick);
    CHECK(finished[0].winner_team == 0);
    CHECK(finished[0].replay.total_ticks == ended.end_tick);
    CHECK(finished[0].replay.final_checksum == checksum(a.confirmed_world()));
    CHECK(w.server->take_finished_matches().empty());  // each once
    CHECK(w.server->stats().matches_finished == 1);

    // The clients are dropped (once they acknowledged the end), the match forgotten, a late joiner refused.
    w.run(1.0);
    CHECK(w.server->stats().clients_dropped == 2);
    CHECK_FALSE(w.server->has_match(m));
    GameClient& late = w.add_client(m, cc);
    w.run(1.0);
    REQUIRE(late.state() == ClientState::Rejected);
    CHECK(late.reject_reason() == net::RejectReason::UnknownMatch);
}

TEST_CASE("match end: a match its players all left ends as abandoned after the timeout; one never joined waits",
          "[net][server][end]") {
    ServerConfig cfg;
    cfg.empty_match_timeout_seconds = 1.0;
    World w(50, {.latency_seconds = 0.01}, cfg);
    const MatchId played = w.server->create_match(1);
    const MatchId waiting = w.server->create_match(2);
    GameClient& a = w.add_client(played);
    REQUIRE(w.run_until_joined());
    w.run(0.5);
    a.disconnect(w.now);
    w.run(0.5);
    CHECK(w.server->take_finished_matches().empty());  // within the timeout
    w.run(1.0);
    const std::vector<server::FinishedMatch> finished = w.server->take_finished_matches();
    REQUIRE(finished.size() == 1);
    CHECK(finished[0].match == played);
    CHECK(finished[0].reason == net::MatchEndReason::Abandoned);
    CHECK(finished[0].winner_team == -1);
    w.run(0.5);
    CHECK_FALSE(w.server->has_match(played));
    CHECK(w.server->has_match(waiting));  // nobody ever joined it: it waits for its players
}

TEST_CASE("late join: a client catches up a long history over several updates and converges", "[net][server][join]") {
    World w(51, {.latency_seconds = 0.02});
    const auto map = std::make_shared<const sim::MapDef>(server_map());
    const MatchId m = w.server->create_match(6, nullptr, nullptr, map);
    w.run(40.0);  // 2400 ticks of waves before anyone comes
    net::ClientConfig cc;
    cc.map_hash = sim::map_hash(*map);
    cc.max_catchup_ticks_per_update = 50;
    GameClient& late = w.add_client(m, cc);
    REQUIRE(w.run_until_joined());
    // Right after the history arrived the client is still behind: it catches up 50 ticks per update.
    bool seen_behind = false;
    for (int i = 0; i < 200 && !seen_behind; ++i) {
        w.step();
        seen_behind = core::to_u64(late.confirmed_tick()) > 0 &&
                      core::to_u64(late.confirmed_tick()) + 500 < core::to_u64(w.server->host().match_tick(m));
    }
    CHECK(seen_behind);
    REQUIRE(w.settle(m, 60.0));
    CHECK(checksum(late.confirmed_world()) == checksum(w.server->host().match_world(m)));
    CHECK(late.joined());
    w.run(0.5);
    CHECK(late.state_hashes_checked() >= 40);
    CHECK_FALSE(late.desync_tick().has_value());
}

TEST_CASE("wait for the first player: a match does not tick until someone joined", "[net][server][join]") {
    ServerConfig cfg;
    cfg.wait_for_first_player = true;
    World w(52, {.latency_seconds = 0.01}, cfg);
    const MatchId m = w.server->create_match(7);
    w.run(2.0);
    CHECK(core::to_u64(w.server->host().match_tick(m)) == 0);
    GameClient& a = w.add_client(m);
    REQUIRE(w.run_until_joined());
    w.run(1.0);
    CHECK(core::to_u64(w.server->host().match_tick(m)) > 30);
    CHECK(a.joined());
}
