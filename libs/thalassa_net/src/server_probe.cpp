#include "thalassa/net/server_probe.hpp"

namespace thalassa::net {

ServerProbe::ServerProbe(ITransport& transport, PeerId server, double now, std::uint64_t data_hash,
                         double timeout_seconds, ChannelConfig channel)
    : transport_(transport),
      server_(server),
      data_hash_(data_hash),
      timeout_seconds_(timeout_seconds),
      sent_at_(now),
      channel_(transport, server, now, channel) {
    (void)channel_.send_reliable(encode(ServerInfoRequestMsg{kProtocolVersion, data_hash_}));
    channel_.update(now);  // out right away: the round trip is measured from here
}

void ServerProbe::update(double now) {
    if (state_ != ProbeState::Pending) return;

    Datagram d;
    while (transport_.receive(d)) {
        if (d.peer == server_) channel_.on_datagram(d.payload, now);
    }
    ChannelMessage m;
    while (channel_.receive(m)) {
        if (peek_type(m.payload) != MessageType::ServerInfo) continue;
        const auto info = decode_server_info(m.payload);
        if (!info) continue;  // malformed: keep waiting until the timeout
        info_ = *info;
        round_trip_seconds_ = now - sent_at_;
        state_ = ProbeState::Answered;
        channel_.update(now);  // acknowledge the answer, so the server can let this peer go
        return;
    }
    channel_.update(now);
    if (now - sent_at_ > timeout_seconds_) state_ = ProbeState::TimedOut;
}

}  // namespace thalassa::net
