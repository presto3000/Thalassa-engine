#include "thalassa/server/game_server.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <utility>

#include "thalassa/core/assert.hpp"
#include "thalassa/core/log.hpp"
#include "thalassa/core/math/strictfp.hpp"
#include "thalassa/sim/buildings.hpp"
#include "thalassa/sim/components.hpp"
#include "thalassa/sim/courier.hpp"
#include "thalassa/sim/items.hpp"
#include "thalassa/sim/rules/rules.hpp"
#include "thalassa/sim/spellbook.hpp"

namespace thalassa::server {

using net::BatchEntry;
using net::BatchMsg;
using net::ChannelMessage;
using net::MessageType;
using net::PeerId;

namespace {

// Where the nth hero of a team stands: the first on the team's start, the next ones in a ring of five seats around it.
core::math::Vec3 hero_position(const core::math::Vec3& start, std::uint32_t nth, core::Scalar ring_radius) {
    core::math::Vec3 position = start;
    if (nth > 0) {
        const core::Scalar angle = static_cast<core::Scalar>(nth - 1) * core::math::strictfp::kTwoPi / 5.0;
        position.x += ring_radius * core::math::strictfp::cos(angle);
        position.y += ring_radius * core::math::strictfp::sin(angle);
    }
    return position;
}

// A seat's secret: from the operating system, never from the match's seed (every client knows that one).
std::uint64_t make_seat_token() {
    std::random_device device;
    std::uint64_t token = 0;
    while (token == 0) token = (std::uint64_t{device()} << 32) | std::uint64_t{device()};
    return token;
}

}  // namespace

GameServer::GameServer(net::ITransport& transport, ServerConfig config, double now)
    : transport_(transport), config_(config), next_tick_time_(now), started_at_(now) {
    THALASSA_ASSERT_MSG(std::abs(config_.tick_duration_seconds - 1.0 / 60.0) < 1e-12,
                         "GameServer: tick duration must match SimWorld's (1/60 s)");
    if (MatchmakingPolicy& policy = config_.matchmaking; policy.enabled) {
        THALASSA_ASSERT_MSG(policy.map != nullptr, "GameServer: matchmaking needs a map");
        if (policy.game_data == nullptr) policy.game_data = sim::GameData::builtin();
        matchmaker_ = std::make_unique<Matchmaker>(policy.rules, sim::hero_pool(*policy.game_data), policy.seed);
    }
}

core::MatchId GameServer::create_match(std::uint64_t rng_seed, std::shared_ptr<const sim::nav::NavMap> nav_map,
                                       std::shared_ptr<const sim::GameData> game_data,
                                       std::shared_ptr<const sim::MapDef> map) {
    const core::MatchId id = host_.create_match(rng_seed, nav_map, game_data);
    MatchState state;
    state.seed = rng_seed;
    state.created_at = now_;
    state.nav_map = std::move(nav_map);
    state.game_data = host_.match_world(id).game_data();
    state.map_hash = map ? sim::map_hash(*map) : 0;
    state.map = std::move(map);
    const MatchState& made = matches_.emplace(id.value(), std::move(state)).first->second;
    if (made.map != nullptr) {
        // First commands of tick 0, so they make the entities map_setup_commands predicted (its ProtectBuilding
        // commands name them).
        for (const sim::Command& command : sim::map_setup_commands(*made.map, made.game_data, made.nav_map)) {
            schedule_command(id, core::SimTick{0}, command);
        }
    }
    return id;
}

void GameServer::schedule_command(core::MatchId match, core::SimTick target_tick, const sim::Command& command) {
    const auto it = matches_.find(match.value());
    THALASSA_ASSERT_MSG(it != matches_.end(), "GameServer::schedule_command: unknown match");
    const std::uint64_t current = core::to_u64(host_.match_tick(match));
    it->second.scheduled.emplace(std::max(core::to_u64(target_tick), current), command);
}

void GameServer::update(double now) {
    now_ = now;
    receive_datagrams(now);

    // Handle everything clients said.
    for (auto& [peer, client] : clients_) {
        ChannelMessage m;
        while (client->channel.receive(m)) {
            handle_message(peer, *client, m, now);
        }
    }

    if (matchmaker_ != nullptr) run_matchmaking(now);

    // Fixed-rate ticking from the supplied time.
    if (ticking_) {
        std::uint32_t ran = 0;
        while (now >= next_tick_time_ && ran < config_.max_catchup_ticks) {
            step_matches();
            next_tick_time_ += config_.tick_duration_seconds;
            ++ran;
        }
        if (now >= next_tick_time_) {
            next_tick_time_ = now;  // fell too far behind: drop the backlog instead of spiralling
        }
    } else {
        next_tick_time_ = now;
    }

    for (auto& [peer, client] : clients_) {
        (void)peer;
        if (client->phase == ClientPhase::Joined) {
            flush_batches(*client);
            flush_state_hashes(*client);
            if (const auto m = matches_.find(client->match.value()); m != matches_.end() && m->second.ended) {
                send_match_end(*client, m->second, now);
            }
        }
        client->channel.update(now);
    }

    prune_clients(now);
    forget_ended_matches(now);
}

void GameServer::receive_datagrams(double now) {
    net::Datagram d;
    while (transport_.receive(d)) {
        auto it = clients_.find(d.peer);
        if (it == clients_.end()) {
            if (clients_.size() >= config_.max_clients) {
                continue;  // table full: ignore strangers (a real transport could also send "server full")
            }
            it = clients_.emplace(d.peer, std::make_unique<Client>(transport_, d.peer, now, config_.channel)).first;
        }
        it->second->channel.on_datagram(d.payload, now);
    }
}

void GameServer::handle_message(PeerId peer, Client& client, const ChannelMessage& message, double now) {
    const auto type = net::peek_type(message.payload);
    if (!type) {
        ++stats_.malformed_messages;
        return;
    }
    switch (*type) {
        case MessageType::Hello: {
            const auto hello = net::decode_hello(message.payload);
            if (!hello) { ++stats_.malformed_messages; return; }
            handle_hello(peer, client, *hello);
            break;
        }
        case MessageType::ClientCommand: {
            const auto cmd = net::decode_client_command(message.payload);
            if (!cmd) { ++stats_.malformed_messages; return; }
            if (client.phase != ClientPhase::Joined) { ++stats_.commands_rejected; return; }
            handle_client_command(client, *cmd);
            break;
        }
        case MessageType::Goodbye:
            client.leaving = true;
            break;
        case MessageType::Login: {
            const auto login = net::decode_login(message.payload);
            if (!login) { ++stats_.malformed_messages; return; }
            handle_login(peer, client, *login);
            break;
        }
        case MessageType::QueueJoin:
        case MessageType::QueueLeave:
        case MessageType::PickHero:
            if (client.phase == ClientPhase::Session) handle_session_message(peer, *type, message);
            else ++stats_.malformed_messages;
            break;
        case MessageType::DesyncReport: {
            const auto report = net::decode_desync_report(message.payload);
            if (!report) { ++stats_.malformed_messages; return; }
            if (client.phase == ClientPhase::Joined) handle_desync_report(client, *report);
            break;
        }
        case MessageType::ServerInfoRequest:
            // Answered whatever the request's layout: an asker of another protocol version learns ours from the
            // answer (ServerInfoMsg keeps `version` first in every version).
            handle_server_info_request(client, now);
            break;
        default:
            ++stats_.malformed_messages;  // server->client types are not valid from a client
            break;
    }
}

void GameServer::handle_server_info_request(Client& client, double now) {
    net::ServerInfoMsg info;
    // The data a joiner must hold: matchmaking's, else the first match's, else the built-in.
    info.data_hash = matchmaker_ != nullptr ? config_.matchmaking.game_data->hash()
                     : matches_.empty()     ? sim::GameData::builtin()->hash()
                                            : matches_.begin()->second.game_data->hash();
    info.uptime_seconds = std::max(now - started_at_, 0.0);
    std::uint32_t players = 0;
    for (const auto& [peer, other] : clients_) {
        (void)peer;
        if (other->phase == ClientPhase::Joined) ++players;
    }
    info.players = players;
    info.matches = static_cast<std::uint32_t>(matches_.size());
    info.max_clients = static_cast<std::uint32_t>(config_.max_clients);
    if (matchmaker_ != nullptr) {
        info.team_size = matchmaker_->rules().players_per_team;
        info.searching = static_cast<std::uint32_t>(matchmaker_->queue_size());
    }
    (void)client.channel.send_reliable(net::encode(info));
    ++stats_.info_requests;
    // A peer that only probes is done once the answer is acknowledged (prune_clients drops a leaving peer that never
    // joined after its last reliable message is acked); a joined player just keeps playing.
    if (client.phase == ClientPhase::AwaitingHello) client.leaving = true;
}

void GameServer::reject(Client& client, net::RejectReason reason) {
    (void)client.channel.send_reliable(net::encode(net::RejectMsg{reason}));
    ++stats_.joins_rejected;
    client.leaving = true;  // dropped once the Reject has had a chance to go out
}

void GameServer::handle_login(PeerId peer, Client& client, const net::LoginMsg& login) {
    if (client.phase != ClientPhase::AwaitingHello || client.leaving) return;
    if (login.version != net::kProtocolVersion) return reject(client, net::RejectReason::BadVersion);
    if (matchmaker_ == nullptr) return reject(client, net::RejectReason::NoMatchmaking);
    if (login.data_hash != config_.matchmaking.game_data->hash()) return reject(client, net::RejectReason::DataMismatch);
    client.phase = ClientPhase::Session;
    matchmaker_->login(peer, login.name);
    (void)client.channel.send_reliable(net::encode(net::LoginOkMsg{matchmaker_->rules().players_per_team}));
}

void GameServer::handle_session_message(PeerId peer, MessageType type, const ChannelMessage& message) {
    if (type == MessageType::QueueJoin) {
        const auto join = net::decode_queue_join(message.payload);
        if (join) matchmaker_->join_queue(peer, join->ticket);
        else ++stats_.malformed_messages;
    } else if (type == MessageType::PickHero) {
        const auto pick = net::decode_pick_hero(message.payload);
        if (pick) (void)matchmaker_->pick_hero(peer, *pick);  // refused: the lobby state simply does not change
        else ++stats_.malformed_messages;
    } else {
        matchmaker_->leave(peer);
    }
}

void GameServer::run_matchmaking(double now) {
    // An ended match only waits for its clients to hear so: it does not hold a place.
    const std::size_t running = running_matches().size();
    const std::size_t limit = config_.matchmaking.max_matches;
    matchmaker_->update(now, limit > running ? limit - running : 0);
    for (const OutgoingMessage& out : matchmaker_->take_outgoing()) {
        const auto it = clients_.find(out.peer);
        // A full window: the player is not acknowledging anything. It goes (prune_clients logs it out).
        if (it != clients_.end() && !it->second->channel.send_reliable(out.payload)) it->second->leaving = true;
    }
    for (const ReadyLobby& lobby : matchmaker_->take_ready()) start_lobby_match(lobby);
}

void GameServer::start_lobby_match(const ReadyLobby& lobby) {
    const MatchmakingPolicy& policy = config_.matchmaking;
    const core::MatchId id = create_match(policy.seed + matchmade_, policy.nav_map, policy.game_data, policy.map);
    ++matchmade_;
    MatchState& match = matches_.at(id.value());
    for (const ReadySeat& seat : lobby.seats) {
        MatchSeat made;
        made.token = make_seat_token();
        made.player_id = seat.player_id;
        made.team = seat.team;
        // The heroes stand on the map from tick 0, whether their player has loaded or not.
        if (const core::math::Vec3* start = sim::hero_start(*policy.map, seat.team); start != nullptr) {
            const core::math::Vec3 position = hero_position(*start, match.hero_seats[seat.team]++, config_.client_heroes.ring_radius);
            schedule_command(id, core::SimTick{0},
                             sim::Command::spawn_from_def(seat.hero_def, position, core::PlayerId{seat.player_id}, seat.team));
        }
        if (const auto client = clients_.find(seat.peer); client != clients_.end()) {
            (void)client->second->channel.send_reliable(net::encode(net::MatchStartMsg{seat.ticket, id.value(), made.token}));
        }
        match.seats.push_back(made);
    }
    THALASSA_LOG_INFO("lobby {}: match {} made for {} players", lobby.lobby_id, id.value(), lobby.seats.size());
}

void GameServer::handle_hello(PeerId peer, Client& client, const net::HelloMsg& hello) {
    (void)peer;
    if (client.phase != ClientPhase::AwaitingHello || client.leaving) return;  // duplicate Hello, or a session: ignore

    if (hello.version != net::kProtocolVersion) return reject(client, net::RejectReason::BadVersion);
    const core::MatchId match_id{hello.match_id};
    const auto it = matches_.find(match_id.value());
    if (it == matches_.end() || it->second.ended || !host_.has_match(match_id)) {
        return reject(client, net::RejectReason::UnknownMatch);
    }

    MatchState& match = it->second;
    const std::uint64_t match_nav_hash = match.nav_map ? match.nav_map->hash() : 0;
    if (hello.nav_hash != match_nav_hash) return reject(client, net::RejectReason::NavMismatch);
    const std::uint64_t match_data_hash = match.game_data->hash();
    if (hello.data_hash != match_data_hash) return reject(client, net::RejectReason::DataMismatch);
    if (hello.map_hash != match.map_hash) return reject(client, net::RejectReason::MapMismatch);
    MatchSeat* seat = nullptr;
    if (!match.seats.empty()) {
        for (MatchSeat& s : match.seats) {
            if (s.token == hello.seat_token) seat = &s;
        }
        if (seat == nullptr) return reject(client, net::RejectReason::BadSeat);
        // The same player again (a crash, a lost link the server has not noticed yet): the new connection replaces the old.
        for (auto& [other_peer, other] : clients_) {
            (void)other_peer;
            if (other->phase == ClientPhase::Joined && other->match == match_id && other->seat_token == seat->token) other->leaving = true;
        }
    }
    client.phase = ClientPhase::Joined;
    client.match = match_id;
    if (seat != nullptr) {
        client.player = core::PlayerId{seat->player_id};
        client.team = seat->team;
        client.seat_token = seat->token;
        client.has_hero = true;  // picked in the lobby
        seat->joined = true;
    } else {
        client.player = core::PlayerId{next_player_id_++};
        client.team = static_cast<std::int32_t>(match.players_joined % 2);
    }
    ++match.players_joined;
    client.history_cursor = 0;  // a joiner receives the whole history
    client.last_up_to_sent = 0;
    ++stats_.clients_joined;

    net::WelcomeMsg welcome;
    welcome.player_id = client.player.value();
    welcome.team = client.team;
    welcome.match_id = match_id.value();
    welcome.rng_seed = match.seed;
    welcome.tick_duration_seconds = config_.tick_duration_seconds;
    welcome.server_tick = core::to_u64(host_.match_tick(match_id));
    welcome.nav_hash = match_nav_hash;
    welcome.data_hash = match_data_hash;
    welcome.map_hash = match.map_hash;
    welcome.waiting_for_players = !match.seats.empty() && !match.started;
    (void)client.channel.send_reliable(net::encode(welcome));
}

bool GameServer::validate_hero_request(Client& client, MatchState& match, sim::Command& command) {
    if (client.has_hero || match.map == nullptr) return false;
    const sim::UnitDef* def = match.game_data->unit(command.unit_type);
    if (def == nullptr || (def->flags & sim::kUnitFlagHeroPool) == 0) return false;
    const core::math::Vec3* start = sim::hero_start(*match.map, client.team);
    if (start == nullptr) return false;
    const core::math::Vec3 position = hero_position(*start, match.hero_seats[client.team]++, config_.client_heroes.ring_radius);
    command = sim::Command::spawn_from_def(def->id, position, client.player, client.team);
    client.has_hero = true;
    return true;
}

namespace {

// On the map's scale (also refuses NaN) and inside one of the team's areas; no areas at all = anywhere.
bool allowed_position(const std::vector<SpawnArea>& areas, std::int32_t team, const core::math::Vec3& p) {
    if (!(std::abs(p.x) <= 1.0e5) || !(std::abs(p.y) <= 1.0e5) || !(std::abs(p.z) <= 1.0e5)) return false;
    return areas.empty() || std::any_of(areas.begin(), areas.end(), [&](const SpawnArea& a) {
        return a.team == team && p.x >= a.min.x && p.x <= a.max.x && p.y >= a.min.y && p.y <= a.max.y &&
               p.z >= a.min.z && p.z <= a.max.z;
    });
}

}  // namespace

bool GameServer::validate_spawn_request(Client& client, const MatchState& match, sim::Command& command) {
    const ClientSpawnPolicy& policy = config_.client_spawns;
    if (!policy.enabled) return false;

    const UnitTemplate* unit = nullptr;
    for (const UnitTemplate& t : policy.templates) {
        if (t.id != 0 && t.id == command.unit_type) { unit = &t; break; }
    }
    const sim::UnitDef* def = nullptr;
    if (unit == nullptr) {
        for (const std::uint32_t id : policy.unit_defs) {
            if (id != 0 && id == command.unit_type) { def = match.game_data->unit(id); break; }
        }
    }
    if (unit == nullptr && def == nullptr) return false;  // unknown (or 0 = "custom stats"), never from a client

    const core::math::Vec3 p = command.position;
    if (!allowed_position(policy.areas, client.team, p)) return false;

    const std::uint64_t now_tick = core::to_u64(host_.match_tick(client.match));
    if (client.has_spawned && now_tick < client.last_spawn_tick + policy.min_ticks_between_spawns) return false;

    // Cap: units alive now + spawns accepted but not yet executed.
    std::uint32_t count = 0;
    host_.match_world(client.match).world().each<sim::components::Owner>(
        [&](core::ecs::Entity e, const sim::components::Owner& o) {
            // Buildings have an Owner too but count against their own cap.
            if (o.player == client.player && !host_.match_world(client.match).world().has<sim::components::Obstacle>(e)) ++count;
        });
    for (const auto& [tick, queued] : match.scheduled) {
        (void)tick;
        if (queued.type == sim::Command::Type::SpawnUnit && queued.owner == client.player) ++count;
    }
    if (count >= policy.max_units_per_player) return false;

    // Accepted: everything but position comes from the server.
    sim::Command stamped = unit != nullptr ? unit->stats
                                           : sim::Command::spawn_from_def(def->id, p, client.player, client.team);
    stamped.type = sim::Command::Type::SpawnUnit;
    stamped.position = p;
    stamped.owner = client.player;
    stamped.team = client.team;
    stamped.unit_type = unit != nullptr ? unit->id : def->id;
    command = stamped;
    client.has_spawned = true;
    client.last_spawn_tick = now_tick;
    return true;
}

bool GameServer::validate_building_request(Client& client, const MatchState& match, sim::Command& command) {
    const ClientBuildPolicy& policy = config_.client_buildings;
    if (!policy.enabled) return false;

    const BuildingTemplate* building = nullptr;
    for (const BuildingTemplate& t : policy.templates) {
        if (t.id != 0 && t.id == command.unit_type) { building = &t; break; }
    }
    if (building == nullptr) return false;

    const core::math::Vec3 p = command.position;
    if (!allowed_position(policy.areas, client.team, p)) return false;

    const std::uint64_t now_tick = core::to_u64(host_.match_tick(client.match));
    if (client.has_built && now_tick < client.last_build_tick + policy.min_ticks_between_builds) return false;

    const sim::SimWorld& world = host_.match_world(client.match);
    std::uint32_t count = 0;
    world.world().each<sim::components::Owner, sim::components::Obstacle>(
        [&](core::ecs::Entity, const sim::components::Owner& o, const sim::components::Obstacle&) {
            if (o.player == client.player) ++count;
        });
    for (const auto& [tick, queued] : match.scheduled) {
        (void)tick;
        if (queued.type == sim::Command::Type::PlaceBuilding && queued.owner == client.player) ++count;
    }
    if (count >= policy.max_buildings_per_player) return false;

    // Everything but the center comes from the template.
    sim::Command stamped = building->stats;
    stamped.type = sim::Command::Type::PlaceBuilding;
    stamped.position = p;
    stamped.owner = client.player;
    stamped.team = client.team;
    stamped.unit_type = building->id;
    if (!(stamped.radius > 0.0)) return false;  // a misconfigured template must not create a zero-size building

    // Cheap early refusal against the world as it is now; the simulation decides for real when the command runs.
    const auto footprint = sim::components::make_footprint(stamped.radius, stamped.half_y);
    if (world.check_placement(p, footprint) != sim::PlacementResult::Ok) return false;

    command = stamped;
    client.has_built = true;
    client.last_build_tick = now_tick;
    return true;
}

bool GameServer::validate_and_stamp(Client& client, MatchState& match, sim::Command& command) {
    // A command of another rule set (an item purchase in an Rts match, a harvest order in a Dota match) is refused.
    if (!sim::rules::accepts(match.game_data->rule_set(), command.type)) return false;
    switch (command.type) {
        case sim::Command::Type::SpawnUnit: {
            // A hero-pool def in a match with a map is a hero request (ClientHeroPolicy); anything else a unit request.
            const sim::UnitDef* def = match.game_data->unit(command.unit_type);
            if (config_.client_heroes.enabled && match.map != nullptr && def != nullptr &&
                (def->flags & sim::kUnitFlagHeroPool) != 0) {
                return validate_hero_request(client, match, command);
            }
            return validate_spawn_request(client, match, command);
        }
        case sim::Command::Type::MoveTo: {
            const auto& world = host_.match_world(client.match).world();
            if (!world.is_alive(command.entity)) return false;
            if (!world.has<sim::components::Owner>(command.entity)) return false;
            if (world.get<sim::components::Owner>(command.entity).player != client.player) return false;  // not yours
            if (!(command.speed >= 0.0) || command.speed > 1.0e4) return false;
            return true;
        }
        case sim::Command::Type::BuyBack: {
            // Owner only; whether the hero is dead, the cooldown and the gold are decided by the simulation (respawn.hpp).
            const auto& world = host_.match_world(client.match).world();
            if (!world.is_alive(command.entity)) return false;
            if (!world.has<sim::components::Owner>(command.entity)) return false;
            return world.get<sim::components::Owner>(command.entity).player == client.player;
        }
        case sim::Command::Type::LearnAbility: {
            // Owner only, real slot; whether a skill point is available is decided by the simulation.
            const auto& world = host_.match_world(client.match).world();
            if (!world.is_alive(command.entity)) return false;
            if (!world.has<sim::components::Owner>(command.entity)) return false;
            if (world.get<sim::components::Owner>(command.entity).player != client.player) return false;
            return command.unit_type < sim::components::kMaxAbilitySlots;
        }
        case sim::Command::Type::CastAbility: {
            // Only the caster's owner may cast, and only a real slot. Everything else (mana, cooldown, range, team
            // of the target) is decided by the simulation when the command runs, so a cheat just fails there.
            const auto& world = host_.match_world(client.match).world();
            if (!world.is_alive(command.entity)) return false;
            if (!world.has<sim::components::Owner>(command.entity)) return false;
            if (world.get<sim::components::Owner>(command.entity).player != client.player) return false;
            if (command.unit_type >= sim::components::kMaxAbilitySlots) return false;
            const auto& p = command.position;
            if (!(std::abs(p.x) < 1.0e5 && std::abs(p.y) < 1.0e5 && std::abs(p.z) < 1.0e5)) return false;
            return true;
        }
        case sim::Command::Type::BuyItem:
        case sim::Command::Type::SellItem:
        case sim::Command::Type::MoveItem:
        case sim::Command::Type::UseItem: {
            // Owner only, real slots; shops, gold, cooldowns and targets are decided by the simulation.
            const auto& world = host_.match_world(client.match).world();
            if (!world.is_alive(command.entity)) return false;
            if (!world.has<sim::components::Owner>(command.entity)) return false;
            if (world.get<sim::components::Owner>(command.entity).player != client.player) return false;
            const std::uint32_t arg = command.unit_type;
            switch (command.type) {
                case sim::Command::Type::BuyItem: return arg != 0;
                case sim::Command::Type::SellItem: return arg < sim::kStashSlotBase + sim::components::kStashSlots;
                case sim::Command::Type::MoveItem:
                    return arg <= 0xFFFFu && sim::Command::moved_item_from(arg) < sim::components::kItemSlots &&
                           sim::Command::moved_item_to(arg) < sim::components::kItemSlots;
                default: {
                    const auto& p = command.position;
                    return arg < sim::components::kInventorySlots && std::abs(p.x) < 1.0e5 && std::abs(p.y) < 1.0e5 &&
                           std::abs(p.z) < 1.0e5;
                }
            }
        }
        case sim::Command::Type::SpawnObstacle:
        case sim::Command::Type::RemoveObstacle:
        case sim::Command::Type::ApplyModifier:
        case sim::Command::Type::SpawnShop:
        case sim::Command::Type::GrantExperience:
        case sim::Command::Type::SetCheats:
        case sim::Command::Type::SpawnTree:
        case sim::Command::Type::ProtectBuilding:
        case sim::Command::Type::SpawnCamp:
        case sim::Command::Type::AddLanePoint:
        case sim::Command::Type::SpawnResource:
        case sim::Command::Type::SpawnRuneSpot:
        case sim::Command::Type::SpawnRune:
            return false;  // server-issued only
        case sim::Command::Type::PlaceBuilding:
            return validate_building_request(client, match, command);
        case sim::Command::Type::DropItem:
        case sim::Command::Type::GiveItem:
        case sim::Command::Type::PickUpItem: {
            // Owner only, a real slot and a sane point; the receiver / the item on the ground, reach and room are the
            // simulation's (item_orders.hpp).
            const auto& world = host_.match_world(client.match).world();
            if (!world.is_alive(command.entity)) return false;
            if (!world.has<sim::components::Owner>(command.entity)) return false;
            if (world.get<sim::components::Owner>(command.entity).player != client.player) return false;
            if (command.type == sim::Command::Type::PickUpItem) return true;
            if (command.unit_type >= sim::components::kItemSlots) return false;
            const auto& p = command.position;
            return std::abs(p.x) < 1.0e5 && std::abs(p.y) < 1.0e5 && std::abs(p.z) < 1.0e5;
        }
        case sim::Command::Type::Harvest:
        case sim::Command::Type::Train:
        case sim::Command::Type::Build:
        case sim::Command::Type::CancelProduction:
        case sim::Command::Type::SetRally: {
            // The Rts rule set's orders: the owner only, sane numbers; costs, supply, placement and targets are decided
            // by the simulation (rts/rts.hpp).
            const auto& world = host_.match_world(client.match).world();
            if (!world.is_alive(command.entity)) return false;
            if (!world.has<sim::components::Owner>(command.entity)) return false;
            if (world.get<sim::components::Owner>(command.entity).player != client.player) return false;
            const auto& p = command.position;
            return std::abs(p.x) < 1.0e5 && std::abs(p.y) < 1.0e5 && std::abs(p.z) < 1.0e5;
        }
        case sim::Command::Type::CourierOrder: {
            // Owner only, a known order; whether there is anything to deliver is decided by the simulation.
            const auto& world = host_.match_world(client.match).world();
            if (!world.is_alive(command.entity)) return false;
            if (!world.has<sim::components::Owner>(command.entity)) return false;
            if (world.get<sim::components::Owner>(command.entity).player != client.player) return false;
            return command.unit_type <= sim::kCourierReturn;
        }
        case sim::Command::Type::SetLoadout: {
            // Owner only, book indices within a book; which spells fit which slot, and where the hero may change them,
            // is decided by the simulation (spellbook.hpp).
            const auto& world = host_.match_world(client.match).world();
            if (!world.is_alive(command.entity)) return false;
            if (!world.has<sim::components::Owner>(command.entity)) return false;
            if (world.get<sim::components::Owner>(command.entity).player != client.player) return false;
            return sim::loadout_in_range(command.unit_type);
        }
        case sim::Command::Type::AttackTarget: {
            const auto& world = host_.match_world(client.match).world();
            if (!world.is_alive(command.entity) || !world.is_alive(command.target)) return false;
            if (command.entity == command.target) return false;
            if (!world.has<sim::components::Owner>(command.entity)) return false;
            if (world.get<sim::components::Owner>(command.entity).player != client.player) return false;  // not yours
            if (!(command.speed >= 0.0) || command.speed > 1.0e4) return false;
            return true;
        }
    }
    return false;
}

void GameServer::handle_client_command(Client& client, const net::ClientCommandMsg& msg) {
    const auto it = matches_.find(client.match.value());
    if (it == matches_.end()) return;
    MatchState& match = it->second;
    if (match.ended) {
        ++stats_.commands_rejected;
        return;
    }

    sim::Command command = msg.command;
    if (!validate_and_stamp(client, match, command)) {
        ++stats_.commands_rejected;
        return;
    }

    const std::uint64_t current = core::to_u64(host_.match_tick(client.match));
    const std::uint64_t target =
        std::clamp(msg.target_tick, current, current + config_.max_command_lead_ticks);  // late -> now, far -> capped
    match.scheduled.emplace(target, command);
    ++stats_.commands_accepted;
}

void GameServer::step_matches() {
    // Per match: move the commands due this tick into the executed history (schedule order), run one tick, hash the
    // state every kStateHashIntervalTicks ticks (clients compare their confirmed world), see whether it is over.
    for (auto& [raw_id, match] : matches_) {
        if (match.ended) continue;  // stopped: its clients get the end and the match is forgotten
        const core::MatchId id{raw_id};
        if (!match.started && !ready_to_start(id, match)) continue;  // waiting for its players
        match.started = true;
        const std::uint64_t t = core::to_u64(host_.match_tick(id));
        while (!match.scheduled.empty() && match.scheduled.begin()->first <= t) {
            const sim::Command command = match.scheduled.begin()->second;
            match.scheduled.erase(match.scheduled.begin());
            host_.submit_command(id, core::SimTick{t}, command);
            match.history.push_back({t, command});
        }
        host_.tick_match(id);
        const std::uint64_t ticks = t + 1;
        if (ticks % net::kStateHashIntervalTicks == 0) {
            match.state_hashes.push_back({ticks, sim::world_checksum(host_.match_world(id))});
        }
        check_match_end(id, match);
    }
}

bool GameServer::ready_to_start(core::MatchId id, MatchState& match) {
    if (match.seats.empty()) return !config_.wait_for_first_player || match.players_joined > 0;
    if (std::all_of(match.seats.begin(), match.seats.end(), [](const MatchSeat& s) { return s.joined; })) return true;
    if (now_ - match.created_at < config_.matchmaking.load_timeout_seconds) return false;
    if (match.players_joined > 0) return true;  // the others may still come
    end_match(id, match, net::MatchEndReason::Abandoned);
    return false;
}

void GameServer::flush_batches(Client& client) {
    const auto it = matches_.find(client.match.value());
    if (it == matches_.end()) return;
    const MatchState& match = it->second;

    const std::uint64_t final_up_to = core::to_u64(host_.match_tick(client.match));  // ticks < this are final
    const std::size_t per_batch = net::max_batch_entries(net::ReliableChannel::kMaxMessageBytes);

    for (;;) {
        const std::size_t pending = match.history.size() - client.history_cursor;
        // While the simulation is paused nothing else will advance the clients' view, so flush any progress.
        const bool advance_due = final_up_to >= client.last_up_to_sent + config_.batch_interval_ticks ||
                                 ((!ticking_ || match.ended) && final_up_to > client.last_up_to_sent);
        if (pending == 0 && !advance_due) return;

        BatchMsg batch;
        const std::size_t take = std::min(pending, per_batch);
        for (std::size_t i = 0; i < take; ++i) {
            const LoggedCommand& lc = match.history[client.history_cursor + i];
            batch.entries.push_back(BatchEntry{lc.tick, lc.command});
        }
        const std::size_t next = client.history_cursor + take;
        // Ticks below the first unsent entry's tick are complete; with nothing left, everything below final_up_to is.
        batch.up_to_tick = next < match.history.size() ? match.history[next].tick : final_up_to;
        batch.up_to_tick = std::max(batch.up_to_tick, client.last_up_to_sent);

        if (!client.channel.send_reliable(net::encode(batch))) return;  // window full: continue next update
        client.history_cursor = next;
        client.last_up_to_sent = batch.up_to_tick;
        if (take == 0) return;  // pure "advance" batch sent
    }
}

void GameServer::prune_clients(double now) {
    for (auto it = clients_.begin(); it != clients_.end();) {
        Client& c = *it->second;
        const bool silent = c.channel.timed_out(now);
        const bool never_joined = c.phase == ClientPhase::AwaitingHello && now - c.connected_at > config_.join_timeout_seconds;
        // A leaving client is kept one more update so its Reject/last data can be flushed, then dropped.
        // Said Goodbye: nothing more to deliver, drop immediately. Rejected join: keep it briefly so the
        // Reject can go out (and be acked), bounded by the join timeout.
        const bool said_goodbye = c.leaving && c.phase != ClientPhase::AwaitingHello;
        const bool reject_flushed = c.leaving && c.phase == ClientPhase::AwaitingHello &&
                                    (c.channel.unacked_reliable_count() == 0 ||
                                     now - c.connected_at > config_.join_timeout_seconds);
        // Its match ended and MatchEnded was delivered (or had time to be).
        const bool match_over = c.end_sent && (c.channel.unacked_reliable_count() == 0 || now - c.end_sent_at > 5.0);
        if (silent || never_joined || said_goodbye || reject_flushed || match_over) {
            if (c.phase == ClientPhase::Joined || silent) ++stats_.clients_dropped;
            if (c.phase == ClientPhase::Session) matchmaker_->logout(it->first);
            it = clients_.erase(it);
        } else {
            ++it;
        }
    }
}

sim::ReplayRecording GameServer::export_replay(core::MatchId match) const {
    const auto it = matches_.find(match.value());
    THALASSA_ASSERT_MSG(it != matches_.end(), "GameServer::export_replay: unknown match");

    sim::ReplayRecording rec;
    rec.seed = it->second.seed;
    rec.tick_duration_seconds = config_.tick_duration_seconds;
    rec.total_ticks = core::to_u64(host_.match_tick(match));
    rec.final_checksum = sim::world_checksum(host_.match_world(match));
    rec.checkpoint_interval = 0;
    rec.nav_map = it->second.nav_map;
    rec.game_data = it->second.game_data;
    for (const LoggedCommand& lc : it->second.history) rec.commands.add(lc.tick, lc.command);
    return rec;
}

void GameServer::flush_state_hashes(Client& client) {
    const auto it = matches_.find(client.match.value());
    if (it == matches_.end()) return;
    const std::vector<net::StateHash>& hashes = it->second.state_hashes;
    const std::size_t per_message = net::max_state_hashes(net::ReliableChannel::kMaxMessageBytes);
    while (client.hash_cursor < hashes.size()) {
        net::StateHashesMsg msg;
        const std::size_t take = std::min(hashes.size() - client.hash_cursor, per_message);
        msg.hashes.assign(hashes.begin() + static_cast<std::ptrdiff_t>(client.hash_cursor),
                          hashes.begin() + static_cast<std::ptrdiff_t>(client.hash_cursor + take));
        if (!client.channel.send_reliable(net::encode(msg))) return;  // window full: continue next update
        client.hash_cursor += take;
    }
}

void GameServer::handle_desync_report(const Client& client, const net::DesyncReportMsg& report) {
    ++stats_.desyncs_reported;
    std::uint64_t server_checksum = 0;
    const auto it = matches_.find(client.match.value());
    if (it != matches_.end()) {
        for (const net::StateHash& h : it->second.state_hashes) {
            if (h.tick == report.tick) server_checksum = h.checksum;
        }
    }
    THALASSA_LOG_WARN("DESYNC: player {} of match {} differs from the server at tick {} (client {:016x}, server {:016x})",
                      client.player.value(), client.match.value(), report.tick, report.client_checksum, server_checksum);
}

void GameServer::check_match_end(core::MatchId id, MatchState& match) {
    const std::uint64_t ticks = core::to_u64(host_.match_tick(id));
    if (!match.decided_tick && sim::match_result(host_.match_world(id).world()).has_value()) match.decided_tick = ticks;
    bool anyone = false;
    for (const auto& [peer, client] : clients_) {
        (void)peer;
        anyone |= client->phase == ClientPhase::Joined && client->match == id && !client->leaving;
    }
    match.empty_ticks = (match.players_joined > 0 && !anyone) ? match.empty_ticks + 1 : 0;
    const auto to_ticks = [this](double seconds) {
        return static_cast<std::uint64_t>(std::max(seconds, 0.0) / config_.tick_duration_seconds);
    };
    if (match.decided_tick && ticks >= *match.decided_tick + to_ticks(config_.match_end_grace_seconds)) {
        end_match(id, match, net::MatchEndReason::Decided);
    } else if (match.players_joined > 0 && match.empty_ticks >= to_ticks(config_.empty_match_timeout_seconds)) {
        end_match(id, match, net::MatchEndReason::Abandoned);
    }
}

void GameServer::end_match(core::MatchId id, MatchState& match, net::MatchEndReason reason) {
    match.ended = true;
    match.end_reason = reason;
    match.end_tick = core::to_u64(host_.match_tick(id));
    match.ended_at = now_;
    const auto result = sim::match_result(host_.match_world(id).world());
    match.winner_team = reason == net::MatchEndReason::Decided && result ? result->winner_team : -1;
    match.scheduled.clear();  // never runs
    finished_.push_back({id, reason, match.winner_team, match.end_tick, export_replay(id)});
    ++stats_.matches_finished;
    THALASSA_LOG_INFO("match {} ended ({}) after {} ticks, winner team {}", id.value(),
                      reason == net::MatchEndReason::Decided ? "decided" : "abandoned", match.end_tick, match.winner_team);
}

void GameServer::send_match_end(Client& client, const MatchState& match, double now) {
    // Only after everything else: the last batch (every tick < end_tick final) and the last state hash.
    if (client.end_sent || client.history_cursor < match.history.size() || client.last_up_to_sent < match.end_tick ||
        client.hash_cursor < match.state_hashes.size()) {
        return;
    }
    net::MatchEndedMsg end;
    end.match_id = client.match.value();
    end.end_tick = match.end_tick;
    end.winner_team = match.winner_team;
    end.reason = match.end_reason;
    if (client.channel.send_reliable(net::encode(end))) {
        client.end_sent = true;
        client.end_sent_at = now;
    }
}

void GameServer::forget_ended_matches(double now) {
    constexpr double kForgetAfterSeconds = 30.0;  // clients that never acknowledge the end do not keep a match alive
    for (auto it = matches_.begin(); it != matches_.end();) {
        const core::MatchId id{it->first};
        bool clients_left = false;
        for (const auto& [peer, client] : clients_) {
            (void)peer;
            clients_left |= client->phase == ClientPhase::Joined && client->match == id;
        }
        if (it->second.ended && (!clients_left || now - it->second.ended_at > kForgetAfterSeconds)) {
            for (auto& [peer, client] : clients_) {
                (void)peer;
                if (client->phase == ClientPhase::Joined && client->match == id) client->leaving = true;
            }
            host_.destroy_match(id);
            it = matches_.erase(it);
        } else {
            ++it;
        }
    }
}

std::vector<core::MatchId> GameServer::running_matches() const {
    std::vector<core::MatchId> ids;
    for (const auto& [id, match] : matches_) {
        if (!match.ended) ids.push_back(core::MatchId{id});
    }
    return ids;
}

std::vector<FinishedMatch> GameServer::take_finished_matches() { return std::exchange(finished_, {}); }

}  // namespace thalassa::server
