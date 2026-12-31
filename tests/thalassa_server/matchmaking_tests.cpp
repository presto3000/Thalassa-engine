#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "thalassa/net/game_client.hpp"
#include "thalassa/net/loopback_transport.hpp"
#include "thalassa/net/server_probe.hpp"
#include "thalassa/net/session_client.hpp"
#include "thalassa/server/game_server.hpp"
#include "thalassa/server/matchmaker.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/map_def.hpp"
#include "thalassa/sim/replay_recording.hpp"

using namespace thalassa;
using core::MatchId;
using net::GameClient;
using net::LobbyStateMsg;
using net::PeerId;
using net::PickHeroMsg;
using net::SessionClient;
using net::SessionState;
using server::GameServer;
using server::Matchmaker;
using server::ReadyLobby;

// --- Matchmaker: pure state ---------------------------------------------------------------------------------------------

namespace {

const std::vector<std::uint32_t> kPool = {101, 106, 107, 108};

struct Desk {
    explicit Desk(std::uint32_t team, double pick_seconds = 60.0) : maker({team, pick_seconds}, kPool, 5) {}

    void join(PeerId peer) {
        maker.login(peer, "P" + std::to_string(peer));
        maker.join_queue(peer, 1);
    }
    // Updates and keeps the newest lobby / queue message of every peer.
    void update(double now, std::size_t free_matches = 4) {
        maker.update(now, free_matches);
        for (const auto& out : maker.take_outgoing()) {
            if (const auto l = net::decode_lobby_state(out.payload)) lobby[out.peer] = *l;
            if (const auto q = net::decode_queue_status(out.payload)) queue[out.peer] = *q;
            ++messages;
        }
        for (auto& r : maker.take_ready()) ready.push_back(r);
    }
    Matchmaker maker;
    std::map<PeerId, LobbyStateMsg> lobby;
    std::map<PeerId, net::QueueStatusMsg> queue;
    std::vector<ReadyLobby> ready;
    int messages = 0;
};

}  // namespace

TEST_CASE("matchmaker: ten players in queue order make a 5v5; four heroes cannot be unique for ten", "[server][matchmaking]") {
    Desk d(5);
    for (PeerId p = 1; p <= 9; ++p) d.join(p);
    d.update(0.0);
    CHECK(d.maker.lobby_count() == 0);
    CHECK(d.queue[1].players_waiting == 9);
    CHECK(d.queue[9].players_needed == 10);
    const int before = d.messages;
    d.update(0.1);
    CHECK(d.messages == before);  // nothing changed: nothing sent

    d.join(10);
    d.join(11);
    d.update(1.0);
    REQUIRE(d.maker.lobby_count() == 1);
    CHECK(d.maker.queue_size() == 1);
    CHECK(d.queue[11].players_waiting == 1);
    REQUIRE(d.lobby[10].seats.size() == 10);
    CHECK(d.lobby[10].your_seat == 9);
    CHECK(d.lobby[1].seats[0].name == "P1");
    CHECK(d.lobby[1].seconds_left == 60.0);
    CHECK_FALSE(d.lobby[1].unique_heroes);
    int radiant = 0;
    for (const auto& s : d.lobby[1].seats) radiant += s.team == 0 ? 1 : 0;
    CHECK(radiant == 5);

    const std::uint32_t id = d.lobby[1].lobby_id;
    for (PeerId p = 1; p <= 10; ++p) CHECK(d.maker.pick_hero(p, {id, 107, true}));  // duplicates are fine here
    d.update(2.0);
    REQUIRE(d.ready.size() == 1);
    REQUIRE(d.ready[0].seats.size() == 10);
    CHECK(d.ready[0].seats[9].player_id == 10);
    CHECK(d.maker.lobby_count() == 0);
}

TEST_CASE("matchmaker: pick rules, and random free heroes when the time is up", "[server][matchmaking]") {
    Desk d(2, 30.0);
    for (PeerId p = 1; p <= 4; ++p) d.join(p);
    d.update(0.0);
    const std::uint32_t id = d.lobby[1].lobby_id;
    CHECK(d.lobby[1].unique_heroes);  // four heroes, four players
    CHECK(d.maker.pick_hero(1, {id, 107, false}));
    CHECK_FALSE(d.maker.pick_hero(2, {id, 107, false}));     // taken
    CHECK_FALSE(d.maker.pick_hero(2, {id, 104, false}));     // not in the pool
    CHECK_FALSE(d.maker.pick_hero(2, {id, 0, true}));        // a lock without a pick
    CHECK_FALSE(d.maker.pick_hero(2, {id + 1, 101, false}));  // another lobby
    CHECK_FALSE(d.maker.pick_hero(99, {id, 101, false}));    // a stranger
    CHECK(d.maker.pick_hero(1, {id, 106, false}));           // changed his mind: 107 is free again
    CHECK(d.maker.pick_hero(2, {id, 107, true}));
    CHECK_FALSE(d.maker.pick_hero(2, {id, 101, false}));     // locked
    d.update(10.0);
    CHECK(d.ready.empty());
    CHECK(d.lobby[3].seats[0].hero_def == 106);
    CHECK(d.lobby[3].seats[1].locked);
    CHECK(d.lobby[3].seconds_left == 20.0);

    d.update(30.0);
    REQUIRE(d.ready.size() == 1);
    std::set<std::uint32_t> heroes;
    for (const auto& s : d.ready[0].seats) heroes.insert(s.hero_def);
    CHECK(heroes.size() == 4);  // the two without a pick got the two free heroes
    CHECK(d.ready[0].seats[0].hero_def == 106);
    CHECK(d.lobby[4].seats[3].hero_def != 0);  // the final picks were shown
}

TEST_CASE("matchmaker: a player who leaves the lobby sends the others to the front of the queue", "[server][matchmaking]") {
    Desk d(2);
    for (PeerId p = 1; p <= 5; ++p) d.join(p);
    d.update(0.0);
    REQUIRE(d.maker.lobby_count() == 1);
    d.maker.logout(2);  // lost the link: as good as leaving
    CHECK(d.maker.lobby_count() == 0);
    d.update(1.0);  // 1, 3, 4 and the waiting 5 are enough again
    REQUIRE(d.maker.lobby_count() == 1);
    REQUIRE(d.lobby[5].seats.size() == 4);
    CHECK(d.lobby[5].seats[0].name == "P1");
    CHECK(d.lobby[5].seats[1].name == "P3");
    CHECK(d.lobby[5].seats[3].name == "P5");

    d.maker.leave(5);
    d.update(2.0);
    CHECK(d.maker.lobby_count() == 0);
    CHECK(d.queue[1].requeued);
    CHECK(d.queue[1].players_waiting == 3);
    d.maker.join_queue(5, 8);  // still logged in: searches again
    d.maker.join_queue(5, 9);  // twice: one place
    CHECK(d.maker.queue_size() == 4);
}

TEST_CASE("matchmaker: no free match, no lobby", "[server][matchmaking]") {
    Desk d(1);
    for (PeerId p = 1; p <= 4; ++p) d.join(p);
    d.update(0.0, 0);
    CHECK(d.maker.lobby_count() == 0);
    d.update(0.1, 1);
    CHECK(d.maker.lobby_count() == 1);
    d.update(0.2, 2);
    CHECK(d.maker.lobby_count() == 2);
}

// --- Through the server -------------------------------------------------------------------------------------------------

namespace {

constexpr double kDt = 1.0 / 120.0;

std::shared_ptr<const sim::MapDef> small_map() {
    sim::MapDef m;
    m.units = {{sim::kUnitTowerTier1, {-10.0, 0.0, 0.0}, 0, {}, false}, {sim::kUnitTowerTier1, {10.0, 0.0, 0.0}, 1, {}, false}};
    m.hero_starts = {{0, {-28.0, 0.0, 0.0}}, {1, {28.0, 0.0, 0.0}}};
    return std::make_shared<const sim::MapDef>(m);
}

// One player: a session, then a match on a second transport, like the game does it.
struct Player {
    std::unique_ptr<net::LoopbackTransport> session_transport;
    std::unique_ptr<SessionClient> session;
    std::unique_ptr<net::LoopbackTransport> match_transport;
    std::unique_ptr<GameClient> match;
};

struct Online {
    explicit Online(std::uint32_t team, const net::LinkConditions& link = {.latency_seconds = 0.02}, double pick_seconds = 60.0,
                    double load_timeout = 90.0)
        : network(77), map(small_map()) {
        network.set_default_conditions(link);
        transport = network.create_endpoint();
        server::ServerConfig cfg;
        cfg.matchmaking.enabled = true;
        cfg.matchmaking.rules = {team, pick_seconds};
        cfg.matchmaking.max_matches = 2;
        cfg.matchmaking.load_timeout_seconds = load_timeout;
        cfg.matchmaking.map = map;
        cfg.empty_match_timeout_seconds = 2.0;
        server = std::make_unique<GameServer>(*transport, cfg, 0.0);
    }

    Player& add_player(const std::string& name, std::uint64_t data_hash = sim::GameData::builtin()->hash()) {
        players.push_back(std::make_unique<Player>());
        Player& p = *players.back();
        p.session_transport = network.create_endpoint();
        net::SessionConfig cfg;
        cfg.name = name;
        cfg.data_hash = data_hash;
        p.session = std::make_unique<SessionClient>(*p.session_transport, transport->local_id(), now, cfg);
        return p;
    }

    void join_match(Player& p, std::uint64_t token_xor = 0) {
        const auto start = p.session->match_start();
        REQUIRE(start.has_value());
        const std::uint32_t match_id = start ? start->match_id : 0;
        const std::uint64_t token = start ? start->seat_token : 0;
        p.session->disconnect(now);
        net::ClientConfig cfg;
        cfg.map_hash = sim::map_hash(*map);
        cfg.seat_token = token ^ token_xor;
        p.match.reset();
        p.match_transport = network.create_endpoint();
        p.match = std::make_unique<GameClient>(*p.match_transport, transport->local_id(), match_id, now, cfg);
    }

    void step() {
        server->update(now);
        for (auto& p : players) {
            if (p->session) p->session->update(now);
            if (p->match) p->match->update(now);
        }
        network.advance(kDt);
        now += kDt;
    }
    void run(double seconds) {
        for (const double end = now + seconds; now < end;) step();
    }
    template <typename Done>
    bool run_until(Done done, double max_seconds = 10.0) {
        for (const double end = now + max_seconds; now < end;) {
            step();
            if (done()) return true;
        }
        return false;
    }
    bool all_in(SessionState state, double max_seconds = 10.0) {
        return run_until([&] {
            for (auto& p : players) {
                if (p->session->state() != state) return false;
            }
            return true;
        }, max_seconds);
    }

    net::LoopbackNetwork network;
    std::shared_ptr<const sim::MapDef> map;
    std::unique_ptr<net::LoopbackTransport> transport;
    std::unique_ptr<GameServer> server;
    std::vector<std::unique_ptr<Player>> players;
    double now = 0.0;
};

core::ecs::Entity hero_of(const sim::SimWorld& w, core::PlayerId player) {
    core::ecs::Entity hero;
    w.world().each<sim::components::HeroRespawn, sim::components::Owner>(
        [&](core::ecs::Entity e, const sim::components::HeroRespawn&, const sim::components::Owner& o) {
            if (o.player == player) hero = e;
        });
    return hero;
}

void play_through(Online& w) {
    Player& a = w.add_player("Ania");
    Player& b = w.add_player("Bartek");
    CHECK(a.session->search());  // before the login is answered: sent after it
    CHECK(b.session->search());
    REQUIRE(w.all_in(SessionState::InLobby, 20.0));
    CHECK(a.session->team_size() == 1);
    REQUIRE(a.session->pick_hero(sim::kUnitWizard));
    REQUIRE(w.run_until([&] { return b.session->lobby().seats[a.session->lobby().your_seat].hero_def == sim::kUnitWizard; }, 20.0));
    REQUIRE(w.run_until([&] { return a.session->lock_hero(); }, 20.0));  // A may hear of its own pick after B did
    REQUIRE(b.session->pick_hero(sim::kUnitAssassin));
    REQUIRE(w.run_until([&] { return b.session->lock_hero(); }, 20.0));  // as soon as the server confirmed the pick
    REQUIRE(w.all_in(SessionState::MatchReady, 20.0));
    const std::uint32_t seat_a = a.session->lobby().your_seat;

    // A loads faster than B: the match waits at tick 0, however long it takes.
    w.join_match(a);
    REQUIRE(w.run_until([&] { return a.match->joined(); }, 20.0));
    w.run(8.0);
    const MatchId id = w.server->running_matches().at(0);
    CHECK(a.match->waiting_for_players());
    CHECK(core::to_u64(w.server->host().match_tick(id)) == 0);
    CHECK_FALSE(a.match->issue_command(sim::Command::move_to(core::ecs::Entity{}, {}, 1.0)).has_value());

    w.join_match(b);
    REQUIRE(w.run_until([&] { return b.match->joined() && !a.match->waiting_for_players() && !b.match->waiting_for_players(); }, 20.0));
    w.run(5.0);
    CHECK(a.match->player_id().value() == seat_a + 1);
    CHECK(a.match->team() != b.match->team());

    // Both see both picked heroes at their team's start; nobody asked for them.
    for (GameClient* c : {a.match.get(), b.match.get()}) {
        const sim::SimWorld& world = c->confirmed_world();
        const core::ecs::Entity wizard = hero_of(world, a.match->player_id());
        const core::ecs::Entity assassin = hero_of(world, b.match->player_id());
        REQUIRE(wizard.is_valid());
        REQUIRE(assassin.is_valid());
        CHECK(world.world().get<sim::components::UnitInfo>(wizard).def_id == sim::kUnitWizard);
        CHECK(world.world().get<sim::components::UnitInfo>(assassin).def_id == sim::kUnitAssassin);
        const core::math::Vec3 p = world.world().get<sim::components::Position>(wizard).value;
        const core::math::Vec3* start = sim::hero_start(*w.map, a.match->team());
        REQUIRE(start != nullptr);
        if (start != nullptr) CHECK(std::hypot(p.x - start->x, p.y - start->y) < 0.5);
        CHECK_FALSE(c->desync_tick().has_value());
        CHECK(c->state_hashes_checked() > 0);
    }
}

}  // namespace

TEST_CASE("matchmaking: search, pick, load at different speeds, play", "[net][server][matchmaking]") {
    Online w(1);
    play_through(w);
    // The clock started with the match, not with A's early Welcome: orders are not seconds ahead of the server.
    const auto server_tick = core::to_u64(w.server->host().match_tick(w.server->running_matches().at(0)));
    for (auto& p : w.players) CHECK(core::to_u64(p->match->predicted_tick()) <= server_tick + 15);
}

TEST_CASE("matchmaking: the same over a terrible network", "[net][server][matchmaking]") {
    Online w(1, {.latency_seconds = 0.04, .jitter_seconds = 0.03, .loss_probability = 0.25, .duplicate_probability = 0.1});
    play_through(w);
}

TEST_CASE("matchmaking: cancelling, leaving a lobby and a lost player", "[net][server][matchmaking]") {
    Online w(1);
    Player& a = w.add_player("A");
    a.session->search();
    REQUIRE(w.run_until([&] { return a.session->queue().has_value(); }));
    CHECK(a.session->queue()->players_waiting == 1);
    CHECK(a.session->queue()->players_needed == 2);
    a.session->leave();
    CHECK(a.session->state() == SessionState::Idle);
    w.run(0.5);
    CHECK(w.server->matchmaker()->queue_size() == 0);
    CHECK(a.session->state() == SessionState::Idle);  // answers of the cancelled search did not bring it back

    Player& b = w.add_player("B");
    a.session->search();
    b.session->search();
    REQUIRE(w.all_in(SessionState::InLobby));
    a.session->leave();
    REQUIRE(w.run_until([&] { return b.session->state() == SessionState::Searching; }));
    CHECK(b.session->queue()->requeued);
    CHECK(a.session->state() == SessionState::Idle);

    a.session->search();
    REQUIRE(w.all_in(SessionState::InLobby));
    a.session.reset();  // crashed: silent
    REQUIRE(w.run_until([&] { return b.session->state() == SessionState::Searching; }, 10.0));
}

TEST_CASE("matchmaking: logins the server refuses", "[net][server][matchmaking]") {
    Online w(5);
    Player& other_data = w.add_player("X", 42);
    REQUIRE(w.run_until([&] { return other_data.session->state() == SessionState::Refused; }));
    CHECK(other_data.session->reject_reason() == net::RejectReason::DataMismatch);

    // A server without matchmaking says so.
    net::LoopbackNetwork network(3);
    auto st = network.create_endpoint();
    auto ct = network.create_endpoint();
    GameServer plain(*st, server::ServerConfig{}, 0.0);
    net::SessionConfig cfg;
    cfg.name = "Y";
    cfg.data_hash = sim::GameData::builtin()->hash();
    SessionClient session(*ct, st->local_id(), 0.0, cfg);
    double now = 0.0;
    for (int i = 0; i < 240 && session.state() == SessionState::Connecting; ++i, now += kDt) {
        plain.update(now);
        session.update(now);
        network.advance(kDt);
    }
    CHECK(session.state() == SessionState::Refused);
    CHECK(session.reject_reason() == net::RejectReason::NoMatchmaking);
}

TEST_CASE("matchmaking: only a seat's token joins its match, and joins again as the same player", "[net][server][matchmaking]") {
    Online w(1);
    Player& a = w.add_player("A");
    Player& b = w.add_player("B");
    a.session->search();
    b.session->search();
    REQUIRE(w.all_in(SessionState::InLobby));
    for (Player* p : {&a, &b}) REQUIRE(p->session->pick_hero(p == &a ? sim::kUnitWizard : sim::kUnitAssassin));
    REQUIRE(w.run_until([&] { return a.session->lock_hero(); }));
    REQUIRE(w.run_until([&] { return b.session->lock_hero(); }));
    REQUIRE(w.all_in(SessionState::MatchReady));

    w.join_match(a, /*token_xor=*/1);
    REQUIRE(w.run_until([&] { return a.match->state() == net::ClientState::Rejected; }));
    CHECK(a.match->reject_reason() == net::RejectReason::BadSeat);
    w.join_match(a);
    w.join_match(b);
    REQUIRE(w.run_until([&] { return a.match->joined() && b.match->joined(); }));
    w.run(3.0);
    const core::PlayerId player = a.match->player_id();
    const std::int32_t team = a.match->team();

    w.join_match(a);  // the old client is gone without a word (a crash), the server still holds it
    REQUIRE(w.run_until([&] { return a.match->joined(); }));
    CHECK(a.match->player_id() == player);
    CHECK(a.match->team() == team);
    w.run(2.0);
    const core::ecs::Entity hero = hero_of(a.match->confirmed_world(), player);
    REQUIRE(hero.is_valid());
    CHECK(a.match->issue_command(sim::Command::move_to(hero, {0.0, -8.0, 0.0}, 5.0)).has_value());
    const auto accepted = w.server->stats().commands_accepted;
    w.run(0.5);
    CHECK(w.server->stats().commands_accepted == accepted + 1);
    CHECK_FALSE(a.match->desync_tick().has_value());
}

TEST_CASE("matchmaking: a match starts without the player who never loads; one nobody loads ends", "[net][server][matchmaking]") {
    Online w(1, {.latency_seconds = 0.01}, /*pick_seconds=*/0.5, /*load_timeout=*/3.0);
    Player& a = w.add_player("A");
    Player& b = w.add_player("B");
    a.session->search();
    b.session->search();
    REQUIRE(w.all_in(SessionState::MatchReady));  // nobody picked: random heroes after half a second
    w.join_match(a);
    REQUIRE(w.run_until([&] { return a.match->joined(); }));
    CHECK(a.match->waiting_for_players());
    REQUIRE(w.run_until([&] { return !a.match->waiting_for_players(); }, 5.0));

    Player& c = w.add_player("C");
    Player& d = w.add_player("D");
    b.session->disconnect(w.now);
    c.session->search();
    d.session->search();
    REQUIRE(w.run_until([&] { return c.session->match_start().has_value() && d.session->match_start().has_value(); }));
    CHECK(w.server->running_matches().size() == 2);
    REQUIRE(w.run_until([&] { return w.server->running_matches().size() == 1; }, 5.0));
    const auto finished = w.server->take_finished_matches();
    REQUIRE(finished.size() == 1);
    CHECK(finished[0].reason == net::MatchEndReason::Abandoned);
    CHECK(finished[0].end_tick == 0);
    CHECK(a.match->joined());  // the other match is not disturbed
}

TEST_CASE("matchmaking: the replay of a lobby match plays back exactly; a full 5v5 gets ten heroes", "[net][server][matchmaking][replay]") {
    Online w(5, {.latency_seconds = 0.01}, /*pick_seconds=*/1.0);
    for (int i = 0; i < 10; ++i) w.add_player("P" + std::to_string(i)).session->search();
    REQUIRE(w.all_in(SessionState::MatchReady));

    auto probe_transport = w.network.create_endpoint();
    net::ServerProbe probe(*probe_transport, w.transport->local_id(), w.now, sim::GameData::builtin()->hash());
    REQUIRE(w.run_until([&] { probe.update(w.now); return probe.state() == net::ProbeState::Answered; }));
    CHECK(probe.compatible());
    CHECK(probe.info().team_size == 5);
    CHECK(probe.info().searching == 0);

    for (auto& p : w.players) w.join_match(*p);
    REQUIRE(w.run_until([&] {
        for (auto& p : w.players) {
            if (!p->match->joined() || p->match->waiting_for_players()) return false;
        }
        return true;
    }));
    w.run(3.0);
    const MatchId id = w.server->running_matches().at(0);
    const sim::SimWorld& world = w.server->host().match_world(id);
    std::set<std::pair<double, double>> places;
    for (std::uint32_t player = 1; player <= 10; ++player) {
        const core::ecs::Entity hero = hero_of(world, core::PlayerId{player});
        REQUIRE(hero.is_valid());
        const core::math::Vec3 p = world.world().get<sim::components::Position>(hero).value;
        places.insert({std::round(p.x * 2.0), std::round(p.y * 2.0)});
    }
    CHECK(places.size() == 10);  // beside each other, not in one spot
    const sim::ReplayRecording replay = w.server->export_replay(id);
    sim::ReplayPlayer player(replay);
    while (player.step_tick()) {}
    CHECK(player.final_checksum_matches());

    // Everybody leaves: the match ends and its place is free again.
    for (auto& p : w.players) p->match->disconnect(w.now);
    REQUIRE(w.run_until([&] { return w.server->running_matches().empty(); }, 10.0));
}
