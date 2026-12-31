#include "thalassa/net/game_client.hpp"

#include <algorithm>
#include <cmath>

#include "thalassa/sim/replay_recording.hpp"

namespace thalassa::net {

GameClient::GameClient(ITransport& transport, PeerId server, std::uint32_t match_id, double now,
                       ClientConfig config)
    : transport_(transport),
      server_(server),
      match_id_(match_id),
      config_(config),
      channel_(transport, server, now, config.channel),
      started_at_(now) {
    (void)channel_.send_reliable(encode(HelloMsg{kProtocolVersion, match_id_, config_.nav_map ? config_.nav_map->hash() : 0, own_data_hash(),
                                                 config_.map_hash, config_.seat_token}));
}

void GameClient::update(double now) {
    if (state_ == ClientState::Rejected || state_ == ClientState::Disconnected) {
        return;
    }

    Datagram d;
    while (transport_.receive(d)) {
        if (d.peer == server_) channel_.on_datagram(d.payload, now);
    }

    ChannelMessage m;
    while (channel_.receive(m)) {
        handle_message(m, now);
        if (state_ == ClientState::Rejected || state_ == ClientState::Disconnected) {
            return;
        }
    }

    if (reconcile_needed_ && prediction_ != nullptr) {
        // One reconcile per update, after all batches were absorbed. On the way, the confirmed world stops at every
        // state-hash boundary to be hashed (desync detection).
        // A late joiner catches up at most max_catchup_ticks_per_update per update (the rest next time).
        const std::uint64_t confirmed = core::to_u64(prediction_->confirmed_tick());
        const std::uint64_t target =
            std::min<std::uint64_t>(authoritative_up_to_, confirmed + std::max<std::uint32_t>(config_.max_catchup_ticks_per_update, 1u));
        std::uint64_t boundary = (confirmed / kStateHashIntervalTicks + 1) * kStateHashIntervalTicks;
        for (; boundary <= target; boundary += kStateHashIntervalTicks) {
            prediction_->advance_confirmed(core::SimTick{boundary}, authoritative_log_);
            own_hashes_[boundary] = sim::world_checksum(prediction_->confirmed_world());
        }
        prediction_->reconcile(core::SimTick{target}, authoritative_log_);
        compare_state_hashes();
        reconcile_needed_ = target < authoritative_up_to_;
    }

    advance_prediction(now);
    channel_.update(now);

    if (channel_.timed_out(now) ||
        (state_ == ClientState::Connecting && now - started_at_ > config_.connect_timeout_seconds)) {
        state_ = ClientState::Disconnected;
    }
}

void GameClient::handle_message(const ChannelMessage& message, double now) {
    const auto type = peek_type(message.payload);
    if (!type) return;

    switch (*type) {
        case MessageType::Welcome: {
            const auto w = decode_welcome(message.payload);
            if (!w || state_ != ClientState::Connecting) return;
            // Our simulation worlds tick at SimWorld's default rate.
            if (std::abs(w->tick_duration_seconds - 1.0 / 60.0) > 1e-12) {
                state_ = ClientState::Disconnected;  // incompatible server
                return;
            }
            const std::uint64_t own_hash = config_.nav_map ? config_.nav_map->hash() : 0;
            if (w->nav_hash != own_hash) {  // defensive: the server should already have rejected us
                reject_reason_ = RejectReason::NavMismatch;
                state_ = ClientState::Rejected;
                return;
            }
            if (w->data_hash != own_data_hash()) {  // defensive, like the nav check above
                reject_reason_ = RejectReason::DataMismatch;
                state_ = ClientState::Rejected;
                return;
            }
            if (w->map_hash != config_.map_hash) {  // defensive, like the nav check above
                reject_reason_ = RejectReason::MapMismatch;
                state_ = ClientState::Rejected;
                return;
            }
            player_id_ = core::PlayerId{w->player_id};
            team_ = w->team;
            tick_duration_ = w->tick_duration_seconds;
            welcome_tick_ = w->server_tick;
            welcome_time_ = now;
            waiting_for_players_ = w->waiting_for_players;
            prediction_ = std::make_unique<PredictedClient>(w->rng_seed, config_.nav_map, config_.game_data);
            rng_seed_ = w->rng_seed;
            prediction_->set_confirmed_events_enabled(events_enabled_);
            state_ = ClientState::Joined;
            break;
        }
        case MessageType::Reject: {
            const auto r = decode_reject(message.payload);
            if (!r) return;
            reject_reason_ = r->reason;
            state_ = ClientState::Rejected;
            break;
        }
        case MessageType::Batch: {
            const auto b = decode_batch(message.payload);
            if (!b || state_ != ClientState::Joined) return;
            for (const BatchEntry& e : b->entries) {
                authoritative_log_.add(e.tick, e.command);
            }
            // up_to only moves forward (reliable + ordered, but be defensive).
            if (b->up_to_tick > authoritative_up_to_) {
                authoritative_up_to_ = b->up_to_tick;
                reconcile_needed_ = true;
                if (waiting_for_players_) {  // the match has started: so does our clock
                    waiting_for_players_ = false;
                    welcome_tick_ = b->up_to_tick;
                    welcome_time_ = now;
                }
            }
            break;
        }
        case MessageType::MatchEnded: {
            const auto end = decode_match_ended(message.payload);
            if (!end || state_ != ClientState::Joined) return;
            match_end_ = *end;
            break;
        }
        case MessageType::StateHashes: {
            const auto h = decode_state_hashes(message.payload);
            if (!h || state_ != ClientState::Joined) return;
            for (const StateHash& s : h->hashes) server_hashes_[s.tick] = s.checksum;
            compare_state_hashes();
            break;
        }
        default:
            break;  // client->server types are meaningless here: ignore
    }
}

void GameClient::advance_prediction(double now) {
    if (state_ != ClientState::Joined || prediction_ == nullptr || waiting_for_players_) return;

    // horizon = server tick at Welcome + elapsed ticks + one round trip + margin
    const double rtt = channel_.stats().smoothed_rtt_seconds;
    const double horizon_ticks =
        static_cast<double>(welcome_tick_) +
        ((now - welcome_time_) + rtt + config_.safety_margin_seconds) / tick_duration_;
    const auto horizon = static_cast<std::uint64_t>(std::max(horizon_ticks, 0.0));

    const std::uint64_t cap = core::to_u64(prediction_->confirmed_tick()) + config_.max_prediction_ticks;
    const std::uint64_t target = std::min(horizon, cap);
    while (core::to_u64(prediction_->predicted_tick()) < target) {
        prediction_->predict_tick(prediction_->predicted_tick());
    }
    // Ahead of the clock (the round trip shrank): 0; held back by the cap: 1.
    const double past = horizon_ticks - static_cast<double>(core::to_u64(prediction_->predicted_tick()));
    tick_fraction_ = std::clamp(past, 0.0, 1.0);
}

void GameClient::set_events_enabled(bool enabled) noexcept {
    events_enabled_ = enabled;
    if (prediction_ != nullptr) prediction_->set_confirmed_events_enabled(enabled);
}

std::vector<sim::SimEvent> GameClient::drain_events() {
    return prediction_ != nullptr ? prediction_->drain_confirmed_events() : std::vector<sim::SimEvent>{};
}

std::optional<core::SimTick> GameClient::issue_command(const sim::Command& command) {
    if (state_ != ClientState::Joined || prediction_ == nullptr || waiting_for_players_) return std::nullopt;

    const core::SimTick target = prediction_->predicted_tick() + config_.input_delay_ticks;
    if (!channel_.send_reliable(encode(ClientCommandMsg{core::to_u64(target), command}))) {
        return std::nullopt;  // window full: the server is not acking
    }
    // A spawn is NOT predicted: the new entity's id is assigned by the server's world, and
    // guessing it would let later orders on the guess hit a different unit. The unit simply
    // appears once the server's record reaches the spawn tick (about one round trip).
    // Requests the server must complete (stats, footprint, owner) are not predicted.
    if (command.type != sim::Command::Type::SpawnUnit && command.type != sim::Command::Type::PlaceBuilding) {
        prediction_->issue_command(target, command);
    }
    return target;
}

void GameClient::disconnect(double now) {
    if (state_ == ClientState::Joined || state_ == ClientState::Connecting) {
        (void)channel_.send_reliable(encode_goodbye());
        channel_.update(now);  // flush the Goodbye right away
    }
    state_ = ClientState::Disconnected;
}

void GameClient::compare_state_hashes() {
    // A tick both sides hashed is checked once and forgotten; the first difference is kept for good.
    for (auto own = own_hashes_.begin(); own != own_hashes_.end();) {
        const auto server = server_hashes_.find(own->first);
        if (server == server_hashes_.end()) {
            ++own;
            continue;
        }
        if (server->second != own->second && !desync_tick_) {
            desync_tick_ = own->first;
            // Tell the server (it logs it next to its own hash): the cause is found from both sides.
            (void)channel_.send_reliable(encode(DesyncReportMsg{own->first, own->second}));
        }
        ++hashes_checked_;
        server_hashes_.erase(server);
        own = own_hashes_.erase(own);
    }
    // The server sends every hash, so an own hash waits at most a round trip; cap both against a misbehaving peer.
    constexpr std::size_t kMaxPending = 4096;
    while (own_hashes_.size() > kMaxPending) own_hashes_.erase(own_hashes_.begin());
    while (server_hashes_.size() > kMaxPending) server_hashes_.erase(server_hashes_.begin());
}

sim::ReplayRecording GameClient::export_replay() const {
    sim::ReplayRecording rec;
    if (prediction_ == nullptr) return rec;
    const std::uint64_t confirmed = core::to_u64(prediction_->confirmed_tick());
    rec.seed = rng_seed_;
    rec.tick_duration_seconds = tick_duration_;
    rec.total_ticks = confirmed;
    rec.final_checksum = sim::world_checksum(prediction_->confirmed_world());
    rec.checkpoint_interval = 0;
    rec.nav_map = config_.nav_map;
    rec.game_data = config_.game_data ? config_.game_data : sim::GameData::builtin();
    for (const std::uint64_t tick : authoritative_log_.ticks()) {
        if (tick >= confirmed) break;  // received but not simulated yet
        const std::vector<sim::Command>* commands = authoritative_log_.commands_at(tick);
        if (commands == nullptr) continue;  // (never: ticks() lists recorded ticks; guards GCC's null analysis)
        for (const sim::Command& command : *commands) rec.commands.add(tick, command);
    }
    return rec;
}

}  // namespace thalassa::net
