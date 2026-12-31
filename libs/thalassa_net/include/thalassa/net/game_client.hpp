#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "thalassa/core/types.hpp"
#include "thalassa/net/predicted_client.hpp"
#include "thalassa/net/protocol.hpp"
#include "thalassa/net/reliable_channel.hpp"
#include "thalassa/net/transport.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/player_view.hpp"
#include "thalassa/sim/nav/nav_map.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/replay_recording.hpp"

// GameClient: the client end of a networked match. Joins a GameServer over
// any ITransport, receives the authoritative command stream, and keeps two
// simulations (via PredictedClient):
//   - confirmed_world(): exactly what the server has finalized, tick for tick
//   - predicted_world(): confirmed + this player's own still-unconfirmed
//     commands, run ahead so input feels instant (draw THIS one)
// When the server's record differs from the prediction (another player's
// command, a rejected or re-timed command) the next batch corrects it.
//
// Pacing: the client estimates the server's tick from the Welcome message and
// its own clock, and predicts up to "server tick + one round trip + margin" so
// that a command issued now lands on the server just before it simulates the
// tick it targets. Prediction never runs more than max_prediction_ticks past
// the last confirmed tick (if the server goes quiet, prediction stalls
// instead of running away).
//
// Like everything here it is poll-driven and takes time explicitly:
//   client.update(now);   // every frame/tick
//
// Spawning: a client asks for a unit with Command::request_spawn(unit_type, position);
// the server (if its ClientSpawnPolicy allows it) picks the stats and owner. Spawns are
// NOT predicted (entity ids come from the server's world), so the unit appears when the
// server's record reaches the spawn tick, about one round trip after the request.

namespace thalassa::net {

struct ClientConfig {
    ChannelConfig channel;
    std::uint32_t input_delay_ticks = 2;      // extra ticks between "now" and a command's target tick
    std::uint32_t max_prediction_ticks = 90;  // 1.5 s at 60 Hz
    double safety_margin_seconds = 0.03;      // jitter allowance added to the prediction horizon
    double connect_timeout_seconds = 5.0;
    // Most authoritative ticks the confirmed world catches up per update(). A late joiner replays the whole history
    // (minutes of a Dota match): in one frame that would freeze the game long enough for the server to drop it as silent,
    // so it catches up over several frames instead (600 ticks: ~150 ms on the Dota map).
    std::uint32_t max_catchup_ticks_per_update = 600;
    // The match's navigation map (null = none). Its hash goes in Hello; the server
    // rejects the join with NavMismatch if it differs from the match's.
    std::shared_ptr<const sim::nav::NavMap> nav_map;
    // The game's content (null = GameData::builtin()). Its hash goes in Hello; the server rejects the join with
    // DataMismatch if it differs from the server's.
    std::shared_ptr<const sim::GameData> game_data;
    // The hash of the map content the client draws (sim::map_hash of its level or map file; 0 = none). Goes in Hello;
    // the server rejects the join with MapMismatch if it differs from the match's (docs/map_file.md).
    std::uint64_t map_hash = 0;
    // A match made by matchmaking: our seat in it (SessionClient::match_start; docs/matchmaking.md). The same token joins
    // again after a lost connection, as the same player.
    std::uint64_t seat_token = 0;
};

enum class ClientState : std::uint8_t {
    Connecting,    // Hello sent, waiting for Welcome
    Joined,        // playing
    Rejected,      // server refused (see reject_reason())
    Disconnected,  // timed out, or incompatible server
};

class GameClient {
public:
    GameClient(ITransport& transport, PeerId server, std::uint32_t match_id, double now, ClientConfig config = {});

    // Pumps the network and advances prediction. Call every frame.
    void update(double now);

    // Issues a player command: predicted locally right away and sent to the
    // server. The target tick is chosen automatically (predicted_tick +
    // input_delay_ticks) and returned. nullopt if not joined, or the send
    // window is full.
    std::optional<core::SimTick> issue_command(const sim::Command& command);

    // Presentation events (attack started, projectile launched, died...) for
    // animations/VFX. Off by default; may be switched on before or after joining.
    // Events come from the confirmed world, so each is delivered exactly once, in
    // tick order, about one round trip after the predicted view shows its cause.
    void set_events_enabled(bool enabled) noexcept;
    [[nodiscard]] std::vector<sim::SimEvent> drain_events();

    // Leaves politely (the server also drops silent clients on its own).
    void disconnect(double now);

    [[nodiscard]] ClientState state() const noexcept { return state_; }
    [[nodiscard]] std::optional<RejectReason> reject_reason() const noexcept { return reject_reason_; }
    [[nodiscard]] core::PlayerId player_id() const noexcept { return player_id_; }
    [[nodiscard]] std::int32_t team() const noexcept { return team_; }

    // Whether the client has match state (it was welcomed): the worlds, ticks and export_replay are then valid, also after
    // the link was lost.
    [[nodiscard]] bool has_match_state() const noexcept { return prediction_ != nullptr; }

    // Valid once joined().
    [[nodiscard]] bool joined() const noexcept { return state_ == ClientState::Joined; }
    [[nodiscard]] const sim::SimWorld& predicted_world() const { return prediction_->predicted_world(); }
    [[nodiscard]] const sim::SimWorld& confirmed_world() const { return prediction_->confirmed_world(); }
    // HUD / scoreboard queries (see sim/player_view.hpp). The local player's status comes from the PREDICTED world
    // (own actions show instantly); the scoreboard from the CONFIRMED one (exactly what the server finalized).
    [[nodiscard]] sim::PlayerStatus local_status() const {
        return sim::player_status(predicted_world().world(), *predicted_world().game_data(), player_id_,
                                  predicted_world().tick_duration_seconds());
    }
    [[nodiscard]] std::vector<sim::PlayerStatus> scoreboard() const {
        return sim::all_player_status(confirmed_world().world(), *confirmed_world().game_data(),
                                      confirmed_world().tick_duration_seconds());
    }

    // Joined, but the match stands at tick 0 until the other players have loaded: nothing to predict or order yet.
    [[nodiscard]] bool waiting_for_players() const noexcept { return state_ == ClientState::Joined && waiting_for_players_; }

    [[nodiscard]] core::SimTick confirmed_tick() const { return prediction_->confirmed_tick(); }
    [[nodiscard]] core::SimTick predicted_tick() const { return prediction_->predicted_tick(); }
    // How much of the next predicted tick the clock already covers, in [0, 1] (1: prediction is held back by
    // max_prediction_ticks, or not joined). Presentation-only: frames interpolate between the last two predicted ticks.
    [[nodiscard]] double tick_fraction() const noexcept { return tick_fraction_; }

    // Desync detection (docs/online_match.md): the server's state hash (every kStateHashIntervalTicks ticks) against
    // this client's confirmed world at the same tick. desync_tick: the first tick where they differed (nullopt: none so
    // far). After a desync the client keeps playing what it computes; nothing is repaired.
    [[nodiscard]] std::optional<std::uint64_t> desync_tick() const noexcept { return desync_tick_; }
    [[nodiscard]] std::uint64_t state_hashes_checked() const noexcept { return hashes_checked_; }

    // The match so far as a replay: what the confirmed world ran (seed, the authoritative commands of every confirmed
    // tick, nav map, GameData), ending at confirmed_tick() with its checksum. Equal to the server's replay of the same
    // ticks when there was no desync. Empty before Welcome.
    [[nodiscard]] sim::ReplayRecording export_replay() const;

    // The server ended the match (MatchEnded: decided or abandoned). Reported once the confirmed world has caught up to
    // end_tick (a late joiner may still be catching up when the message arrives), so it then shows the end. The server
    // drops this client after sending it (state() turns Disconnected when the link goes quiet).
    [[nodiscard]] std::optional<MatchEndedMsg> match_end() const {
        if (!match_end_ || prediction_ == nullptr || core::to_u64(prediction_->confirmed_tick()) < match_end_->end_tick) return std::nullopt;
        return match_end_;
    }

    [[nodiscard]] double smoothed_rtt_seconds() const noexcept { return channel_.stats().smoothed_rtt_seconds; }
    [[nodiscard]] const ChannelStats& channel_stats() const noexcept { return channel_.stats(); }

private:
    void handle_message(const ChannelMessage& message, double now);
    void advance_prediction(double now);
    void compare_state_hashes();
    [[nodiscard]] std::uint64_t own_data_hash() const {
        return config_.game_data ? config_.game_data->hash() : sim::GameData::builtin()->hash();
    }

    ITransport& transport_;
    PeerId server_;
    std::uint32_t match_id_;
    ClientConfig config_;
    ReliableChannel channel_;
    double started_at_;

    ClientState state_ = ClientState::Connecting;
    std::optional<RejectReason> reject_reason_;
    core::PlayerId player_id_{};
    std::int32_t team_ = 0;

    std::unique_ptr<PredictedClient> prediction_;
    sim::CommandLog authoritative_log_;
    std::uint64_t authoritative_up_to_ = 0;
    bool reconcile_needed_ = false;

    // Desync detection: hashes by tick, waiting for the other side's.
    std::map<std::uint64_t, std::uint64_t> own_hashes_;
    std::map<std::uint64_t, std::uint64_t> server_hashes_;
    std::optional<std::uint64_t> desync_tick_;
    std::uint64_t hashes_checked_ = 0;
    std::uint64_t rng_seed_ = 0;  // from Welcome (export_replay)
    std::optional<MatchEndedMsg> match_end_;

    // Clock model, set at Welcome.
    std::uint64_t welcome_tick_ = 0;
    double welcome_time_ = 0.0;
    bool waiting_for_players_ = false;  // the clock starts with the first Batch that has ticks
    double tick_duration_ = 1.0 / 60.0;
    double tick_fraction_ = 1.0;  // see tick_fraction(); set by advance_prediction
    bool events_enabled_ = false;
};

}  // namespace thalassa::net
