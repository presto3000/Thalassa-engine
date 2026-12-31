#include <memory>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/net/game_client.hpp"
#include "thalassa/net/loopback_transport.hpp"
#include "thalassa/net/protocol.hpp"
#include "thalassa/net/server_probe.hpp"
#include "thalassa/server/game_server.hpp"
#include "thalassa/sim/game_data.hpp"

using namespace thalassa;
using net::LoopbackNetwork;
using net::ProbeState;
using net::ServerProbe;
using server::GameServer;

namespace {

constexpr double kDt = 1.0 / 120.0;

struct ProbeWorld {
    explicit ProbeWorld(std::uint64_t seed, const net::LinkConditions& link = {}) : network(seed) {
        network.set_default_conditions(link);
        server_transport = network.create_endpoint();
        server = std::make_unique<GameServer>(*server_transport, server::ServerConfig{}, 0.0);
    }

    // Runs the network until the probe finishes (or the time runs out); the server keeps running if there is one.
    void run_probe(ServerProbe& probe, double max_seconds, bool server_running = true) {
        const double end = now + max_seconds;
        while (now < end && probe.state() == ProbeState::Pending) step(&probe, server_running);
    }

    void step(ServerProbe* probe, bool server_running = true) {
        if (server_running) server->update(now);
        if (probe != nullptr) probe->update(now);
        network.advance(kDt);
        now += kDt;
    }

    LoopbackNetwork network;
    std::unique_ptr<net::LoopbackTransport> server_transport;
    std::unique_ptr<GameServer> server;
    double now = 0.0;
};

}  // namespace

TEST_CASE("server probe: a server answers with its status and the round trip is measured", "[net][server][probe]") {
    ProbeWorld w(11, {.latency_seconds = 0.03});
    (void)w.server->create_match(1);
    auto player_transport = w.network.create_endpoint();
    net::GameClient player(*player_transport, w.server_transport->local_id(), 0, w.now);
    for (int i = 0; i < 120 && !player.joined(); ++i) {
        player.update(w.now);
        w.step(nullptr);
    }
    REQUIRE(player.joined());

    auto probe_transport = w.network.create_endpoint();
    ServerProbe probe(*probe_transport, w.server_transport->local_id(), w.now, sim::GameData::builtin()->hash());
    const double asked_at = w.now;
    const double end = w.now + 3.0;
    while (w.now < end && probe.state() == ProbeState::Pending) {
        player.update(w.now);
        w.step(&probe);
    }
    REQUIRE(probe.state() == ProbeState::Answered);
    CHECK(probe.compatible());
    CHECK(probe.info().version == net::kProtocolVersion);
    CHECK(probe.info().data_hash == sim::GameData::builtin()->hash());
    CHECK(probe.info().players == 1);
    CHECK(probe.info().matches == 1);
    CHECK(probe.info().max_clients == 64);
    CHECK(probe.info().uptime_seconds >= asked_at);
    CHECK(probe.round_trip_seconds() >= 0.06);  // two 30 ms legs
    CHECK(probe.round_trip_seconds() < 0.5);
    CHECK(w.server->stats().info_requests == 1);

    // The probing peer is let go once its answer is acknowledged; the player stays.
    for (int i = 0; i < 60; ++i) {
        player.update(w.now);
        w.step(&probe);
    }
    CHECK(w.server->client_count() == 1);
    CHECK(player.joined());
}

TEST_CASE("server probe: other game data is reported as incompatible", "[net][server][probe]") {
    ProbeWorld w(12);
    auto probe_transport = w.network.create_endpoint();
    ServerProbe probe(*probe_transport, w.server_transport->local_id(), w.now, /*data_hash=*/42);
    w.run_probe(probe, 2.0);
    REQUIRE(probe.state() == ProbeState::Answered);
    CHECK_FALSE(probe.compatible());
    CHECK(probe.info().matches == 0);
    CHECK(probe.info().data_hash == sim::GameData::builtin()->hash());  // no match yet: the built-in data
}

TEST_CASE("server probe: no server means a timeout, a lossy link still gets an answer", "[net][server][probe]") {
    ProbeWorld silent(13);
    auto lonely = silent.network.create_endpoint();
    ServerProbe nobody(*lonely, silent.server_transport->local_id(), silent.now, 0, /*timeout_seconds=*/1.0);
    silent.run_probe(nobody, 3.0, /*server_running=*/false);
    CHECK(nobody.state() == ProbeState::TimedOut);
    CHECK_FALSE(nobody.compatible());

    ProbeWorld lossy(14, {.latency_seconds = 0.02, .loss_probability = 0.3});
    auto probe_transport = lossy.network.create_endpoint();
    ServerProbe probe(*probe_transport, lossy.server_transport->local_id(), lossy.now, sim::GameData::builtin()->hash());
    lossy.run_probe(probe, 3.0);
    CHECK(probe.state() == ProbeState::Answered);  // the reliable channel retransmits
}
