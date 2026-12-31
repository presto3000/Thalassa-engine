#pragma once

#include <memory>

#include "thalassa/core/types.hpp"
#include "thalassa/sim/game_data.hpp"
#include "thalassa/sim/nav/nav_map.hpp"
#include "thalassa/sim/commands.hpp"
#include "thalassa/sim/sim_world.hpp"

// PredictedClient: the Milestone 3 "client-side prediction +
// reconciliation" deliverable. See docs/milestone3_networking_design.md
// ("Reconciliation model") for the full design rationale — in short, this
// implements command (input) reconciliation, not state reconciliation:
// the client predicts ahead using its own commands (and an implicit "no
// new command" guess for everyone/everything else, which is correct
// whenever nobody issued anything new), and rolls back + replays using
// the authoritative command log whenever the server's actual record of a
// tick turns out to differ from what was guessed.

namespace thalassa::net {

class PredictedClient {
public:
    // `rng_seed` must match the seed the authoritative match was created
    // with (out-of-band agreed at match join, e.g. sent by the server
    // alongside the first snapshot) — see SimWorld's determinism
    // requirements; two SimWorlds only stay in sync if built from the
    // same seed and fed the same commands in the same tick order.
    // `nav_map` (optional) must be the match's navigation map: both worlds are
    // built on it, since a snapshot only loads into a world with the same map.
    // `game_data` (optional, null = built-in) must be the server's: both worlds run on it.
    explicit PredictedClient(std::uint64_t rng_seed, std::shared_ptr<const sim::nav::NavMap> nav_map = nullptr,
                             std::shared_ptr<const sim::GameData> game_data = nullptr)
        : confirmed_world_(rng_seed), predicted_world_(rng_seed) {
        if (game_data != nullptr) {
            confirmed_world_.set_game_data(game_data);
            predicted_world_.set_game_data(std::move(game_data));
        }
        if (nav_map != nullptr) {
            confirmed_world_.set_nav_map(nav_map);
            predicted_world_.set_nav_map(std::move(nav_map));
        }
    }

    // Records a command the local player issued, targeting `target_tick`
    // (computed by the caller as "current tick + input delay" — see
    // docs/milestone3_networking_design.md; PredictedClient doesn't pick
    // the delay itself). Does NOT apply it immediately; it takes effect
    // the next time predict_tick() reaches target_tick, exactly like it
    // will on the server.
    void issue_command(core::SimTick target_tick, sim::Command command) {
        pending_local_.add(core::to_u64(target_tick), command);
    }

    // Advances the client's own predicted view by exactly one tick,
    // applying whatever local commands were issued for this tick (and
    // implicitly guessing "nothing new" for every other entity/player,
    // which is correct unless reconcile() later says otherwise). This is
    // what lets the client render its own actions immediately instead of
    // waiting a full round-trip.
    void predict_tick(core::SimTick tick) {
        const auto* commands = pending_local_.commands_at(core::to_u64(tick));
        if (commands != nullptr) {
            predicted_world_.tick(tick, *commands);
        } else {
            predicted_world_.tick(tick);
        }
        predicted_tick_ = tick + 1;
    }

    // Reconciles against the server's authoritative record: replays
    // `confirmed_world_` forward from its current tick through
    // `authoritative_tick` using `authoritative_log` (the true command set
    // for each of those ticks, as the server recorded it — see
    // MatchHost), then rebuilds `predicted_world_` from that corrected
    // state and re-applies the client's own still-pending commands to
    // restore its predicted-ahead position. See
    // docs/milestone3_networking_design.md for the full walkthrough.
    //
    // `authoritative_tick` must be >= this client's current confirmed
    // tick (reconciling "backwards" isn't meaningful — the server's
    // authoritative record only grows over time).
    void reconcile(core::SimTick authoritative_tick, const sim::CommandLog& authoritative_log);

    // Step 1-2 of reconcile alone: runs `confirmed_world_` forward to `authoritative_tick` with the authoritative record,
    // leaving the prediction as it is (the next reconcile rebuilds it). Lets the caller look at the confirmed world at a
    // tick boundary on the way, e.g. to hash it for desync detection (GameClient).
    void advance_confirmed(core::SimTick authoritative_tick, const sim::CommandLog& authoritative_log);

    // Presentation events (see thalassa/sim/events.hpp) come from the CONFIRMED
    // world only: it simulates each authoritative tick exactly once, so every
    // event is emitted exactly once and never has to be retracted. (The
    // predicted world is rebuilt on every reconcile and would repeat them.)
    // The price: events trail the predicted view by about one round trip.
    void set_confirmed_events_enabled(bool enabled) noexcept { confirmed_world_.set_events_enabled(enabled); }
    [[nodiscard]] std::vector<sim::SimEvent> drain_confirmed_events() { return confirmed_world_.drain_events(); }

    [[nodiscard]] const sim::SimWorld& predicted_world() const noexcept { return predicted_world_; }
    [[nodiscard]] const sim::SimWorld& confirmed_world() const noexcept { return confirmed_world_; }
    [[nodiscard]] core::SimTick confirmed_tick() const noexcept { return confirmed_tick_; }
    [[nodiscard]] core::SimTick predicted_tick() const noexcept { return predicted_tick_; }

private:
    sim::SimWorld confirmed_world_;
    sim::SimWorld predicted_world_;
    core::SimTick confirmed_tick_{0};
    core::SimTick predicted_tick_{0};

    // Commands this client has issued locally, keyed by their target tick.
    // Never pruned in Milestone 3's minimal implementation — see
    // docs/milestone3_networking_design.md for why that's an acceptable
    // simplification at this scope (bounded, small growth over a match).
    sim::CommandLog pending_local_;
};

}  // namespace thalassa::net
