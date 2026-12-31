#pragma once

#include "CoreMinimal.h"

#include "thalassa/net/transport.hpp"

class FSocket;
class FInternetAddr;
class ISocketSubsystem;

// FThalassaUeUdpTransport: thalassa::net::ITransport over Unreal's own socket
// layer (FSocket / ISocketSubsystem), so it works on every platform Unreal
// ships on (the POSIX UdpTransport in thalassa_net is for the dedicated server).
//
// CLIENT-ONLY by design: it talks to exactly one remote address, the game
// server, which is PeerId 1 (kServerPeer). Datagrams from any other address are
// dropped on receive (cheap protection against strangers spraying the client's
// port). Non-blocking, polled from the owner's tick, no threads.
//
// Compiles with UE 5.8 but not yet run in play.
class THALASSABRIDGEUE_API FThalassaUeUdpTransport final : public thalassa::net::ITransport
{
public:
	static constexpr thalassa::net::PeerId kServerPeer = 1;

	FThalassaUeUdpTransport() = default;
	virtual ~FThalassaUeUdpTransport() override;

	FThalassaUeUdpTransport(const FThalassaUeUdpTransport&) = delete;
	FThalassaUeUdpTransport& operator=(const FThalassaUeUdpTransport&) = delete;

	// Creates the socket and resolves `Host` (numeric IPv4 or a host name; a
	// name lookup can block briefly). False + OutError on failure.
	bool Open(const FString& Host, int32 Port, FString& OutError);
	void Close();
	bool IsOpen() const { return Socket != nullptr; }

	// Test aid: drops this fraction (0..1) of outgoing AND incoming datagrams, to see
	// prediction/reconciliation under bad network conditions without leaving the editor.
	void SetSimulatedLoss(float LossProbability) { SimulatedLoss = FMath::Clamp(LossProbability, 0.0f, 1.0f); }

	// --- thalassa::net::ITransport ---------------------------------------
	virtual thalassa::net::PeerId local_id() const noexcept override { return 0; }
	virtual bool send(thalassa::net::PeerId To, std::span<const std::byte> Payload) override;
	virtual bool receive(thalassa::net::Datagram& Out) override;

private:
	ISocketSubsystem* Sockets = nullptr;
	FSocket* Socket = nullptr;
	TSharedPtr<FInternetAddr> ServerAddress;
	TArray<uint8> ReceiveBuffer;
	float SimulatedLoss = 0.0f;
	FRandomStream LossRandom{0x7A1A55A};
};
