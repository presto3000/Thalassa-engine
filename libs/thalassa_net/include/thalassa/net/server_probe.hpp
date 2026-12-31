#pragma once

#include <cstdint>
#include <optional>

#include "thalassa/net/protocol.hpp"
#include "thalassa/net/reliable_channel.hpp"
#include "thalassa/net/transport.hpp"

// ServerProbe: one status query to a game server (the start menu's "connected to the server?" panel; docs/front_end.md).
// It sends a ServerInfoRequest over its own ReliableChannel and waits for the ServerInfo answer, measuring the round
// trip from the send to the answer. One probe = one question: make a new one (on a fresh transport / port, since the
// server keeps per-peer channel state) for the next check.
//
//   ServerProbe probe(transport, server_peer, now, data_hash);
//   every frame: probe.update(now);  until probe.state() != Pending
//
// Results: Answered (info(), compatible(), round_trip_seconds()) or TimedOut (nothing came back within the timeout:
// server down, unreachable, or a server older than protocol 19, which ignores the request). Polling, no threads.
namespace thalassa::net {

enum class ProbeState : std::uint8_t { Pending, Answered, TimedOut };

class ServerProbe {
public:
    // `data_hash`: the asker's GameData hash, so compatible() can tell whether a join would be accepted.
    ServerProbe(ITransport& transport, PeerId server, double now, std::uint64_t data_hash, double timeout_seconds = 2.0,
                ChannelConfig channel = {});

    void update(double now);

    [[nodiscard]] ProbeState state() const noexcept { return state_; }
    // Valid once Answered. Another protocol version answers with only its version filled.
    [[nodiscard]] const ServerInfoMsg& info() const noexcept { return info_; }
    // Answered with our protocol version and our GameData: a join would pass the handshake checks.
    [[nodiscard]] bool compatible() const noexcept {
        return state_ == ProbeState::Answered && info_.version == kProtocolVersion && info_.data_hash == data_hash_;
    }
    [[nodiscard]] double round_trip_seconds() const noexcept { return round_trip_seconds_; }

private:
    ITransport& transport_;
    PeerId server_;
    std::uint64_t data_hash_;
    double timeout_seconds_;
    double sent_at_;
    ReliableChannel channel_;
    ProbeState state_ = ProbeState::Pending;
    ServerInfoMsg info_;
    double round_trip_seconds_ = 0.0;
};

}  // namespace thalassa::net
