// Desync detection on the client (docs/online_match.md): GameClient hashes its confirmed world at every
// kStateHashIntervalTicks boundary and compares it with the server's StateHashes. Here a scripted "server" (a bare
// ReliableChannel) feeds a client a match and hashes of its choice, so a wrong hash can be sent on purpose.
#include <cstdint>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/net/game_client.hpp"
#include "thalassa/net/loopback_transport.hpp"
#include "thalassa/net/protocol.hpp"
#include "thalassa/net/reliable_channel.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/replay_recording.hpp"
#include "thalassa/sim/sim_world.hpp"

using namespace thalassa;
using namespace thalassa::net;

namespace {

constexpr std::uint64_t kSeed = 77;

// The state hash of an empty match after `ticks` ticks (what an honest server sends).
std::uint64_t honest_hash(std::uint64_t ticks) {
    sim::SimWorld world(kSeed);
    for (std::uint64_t t = 0; t < ticks; ++t) world.tick(core::SimTick{t});
    return sim::world_checksum(world);
}

struct ScriptedServer {
    ScriptedServer() : network(3) {
        server_transport = network.create_endpoint();
        client_transport = network.create_endpoint();
        client = std::make_unique<GameClient>(*client_transport, server_transport->local_id(), 0, now);
        channel = std::make_unique<ReliableChannel>(*server_transport, client_transport->local_id(), now);
    }

    void step(double seconds) {
        const double end = now + seconds;
        while (now < end) {
            Datagram d;
            while (server_transport->receive(d)) channel->on_datagram(d.payload, now);
            ChannelMessage m;
            while (channel->receive(m)) {  // Hello etc.: the script answers on its own schedule
                if (const auto report = decode_desync_report(m.payload)) reports.push_back(*report);
            }
            channel->update(now);
            client->update(now);
            network.advance(0.005);
            now += 0.005;
        }
    }

    void welcome() {
        WelcomeMsg w;
        w.player_id = 1;
        w.rng_seed = kSeed;
        w.data_hash = sim::GameData::builtin()->hash();
        REQUIRE(channel->send_reliable(encode(w)));
    }

    void final_up_to(std::uint64_t tick) { REQUIRE(channel->send_reliable(encode(BatchMsg{tick, {}}))); }
    void hashes(std::vector<StateHash> list) { REQUIRE(channel->send_reliable(encode(StateHashesMsg{std::move(list)}))); }

    LoopbackNetwork network;
    std::unique_ptr<LoopbackTransport> server_transport;
    std::unique_ptr<LoopbackTransport> client_transport;
    double now = 0.0;
    std::unique_ptr<GameClient> client;
    std::unique_ptr<ReliableChannel> channel;
    std::vector<DesyncReportMsg> reports;  // what the client told the "server"
};

}  // namespace

TEST_CASE("desync detection: matching hashes are checked, the first wrong one is reported with its tick", "[net][desync]") {
    ScriptedServer s;
    s.welcome();
    s.step(0.1);
    REQUIRE(s.client->joined());

    // Hashes before the client got there wait for it; the batch then takes it past both boundaries.
    s.hashes({{60, honest_hash(60)}, {120, honest_hash(120) ^ 1u}});
    s.step(0.05);
    CHECK(s.client->state_hashes_checked() == 0);
    s.final_up_to(150);
    s.step(0.05);
    CHECK(s.client->state_hashes_checked() == 2);
    REQUIRE(s.client->desync_tick().has_value());
    CHECK(*s.client->desync_tick() == 120);
    s.step(0.05);  // the report travels
    REQUIRE(s.reports.size() == 1);
    CHECK(s.reports[0].tick == 120);
    CHECK(s.reports[0].client_checksum == honest_hash(120));

    // Later matches do not clear it, a later mismatch does not move it.
    s.final_up_to(250);
    s.hashes({{180, honest_hash(180)}, {240, 0}});
    s.step(0.05);
    CHECK(s.client->state_hashes_checked() == 4);
    CHECK(*s.client->desync_tick() == 120);
    CHECK(s.reports.size() == 1);  // reported once
}

TEST_CASE("desync detection: hashes arriving after the client passed their tick are still checked", "[net][desync]") {
    ScriptedServer s;
    s.welcome();
    s.final_up_to(200);
    s.step(0.1);
    REQUIRE(s.client->joined());
    CHECK(s.client->state_hashes_checked() == 0);
    s.hashes({{60, honest_hash(60)}, {120, honest_hash(120)}, {180, honest_hash(180)}});
    s.step(0.05);
    CHECK(s.client->state_hashes_checked() == 3);
    CHECK_FALSE(s.client->desync_tick().has_value());
    CHECK(s.reports.empty());
}
