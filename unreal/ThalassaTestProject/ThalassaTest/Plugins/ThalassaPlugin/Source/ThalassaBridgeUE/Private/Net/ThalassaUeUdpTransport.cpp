#include "Net/ThalassaUeUdpTransport.h"

#include "IPAddress.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

FThalassaUeUdpTransport::~FThalassaUeUdpTransport()
{
	Close();
}

bool FThalassaUeUdpTransport::Open(const FString& Host, int32 Port, FString& OutError)
{
	Close();

	Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!Sockets)
	{
		OutError = TEXT("no socket subsystem");
		return false;
	}

	// Resolve the server first: numeric address, else a (blocking) name lookup.
	ServerAddress = Sockets->CreateInternetAddr();
	bool bIsValid = false;
	ServerAddress->SetIp(*Host, bIsValid);
	if (!bIsValid)
	{
		// IPv4 only: the dedicated server (thalassa_net UdpTransport) binds an AF_INET socket,
		// so "localhost" must not resolve to ::1.
		const FAddressInfoResult Resolved = Sockets->GetAddressInfo(
			*Host, nullptr, EAddressInfoFlags::Default, FNetworkProtocolTypes::IPv4, ESocketType::SOCKTYPE_Datagram);
		if (Resolved.ReturnCode != SE_NO_ERROR || Resolved.Results.Num() == 0)
		{
			OutError = FString::Printf(TEXT("cannot resolve '%s'"), *Host);
			ServerAddress.Reset();
			return false;
		}
		ServerAddress = Resolved.Results[0].Address->Clone();
	}
	ServerAddress->SetPort(Port);

	Socket = Sockets->CreateSocket(NAME_DGram, TEXT("ThalassaClientUdp"), ServerAddress->GetProtocolType());
	if (!Socket)
	{
		OutError = TEXT("cannot create UDP socket");
		return false;
	}
	Socket->SetNonBlocking(true);

	// Bind to any local address/port; the OS picks the source port.
	TSharedRef<FInternetAddr> Local = Sockets->CreateInternetAddr();
	Local->SetAnyAddress();
	Local->SetPort(0);
	if (!Socket->Bind(*Local))
	{
		OutError = TEXT("cannot bind UDP socket");
		Close();
		return false;
	}

	ReceiveBuffer.SetNumUninitialized(2048);
	return true;
}

void FThalassaUeUdpTransport::Close()
{
	if (Socket)
	{
		Socket->Close();
		if (Sockets)
		{
			Sockets->DestroySocket(Socket);
		}
		Socket = nullptr;
	}
	ServerAddress.Reset();
}

bool FThalassaUeUdpTransport::send(thalassa::net::PeerId To, std::span<const std::byte> Payload)
{
	if (!Socket || !ServerAddress.IsValid() || To != kServerPeer || Payload.size() > thalassa::net::kMaxDatagramBytes)
	{
		return false;
	}
	if (SimulatedLoss > 0.0f && LossRandom.FRand() < SimulatedLoss)
	{
		return true;  // "sent" and lost, like a real network would
	}
	int32 BytesSent = 0;
	const bool bOk = Socket->SendTo(reinterpret_cast<const uint8*>(Payload.data()), static_cast<int32>(Payload.size()),
	                                BytesSent, *ServerAddress);
	return bOk && BytesSent == static_cast<int32>(Payload.size());
}

bool FThalassaUeUdpTransport::receive(thalassa::net::Datagram& Out)
{
	if (!Socket || !ServerAddress.IsValid())
	{
		return false;
	}

	TSharedRef<FInternetAddr> From = Sockets->CreateInternetAddr();
	uint32 Pending = 0;
	while (Socket->HasPendingData(Pending))
	{
		int32 BytesRead = 0;
		if (!Socket->RecvFrom(ReceiveBuffer.GetData(), ReceiveBuffer.Num(), BytesRead, *From))
		{
			return false;
		}
		if (BytesRead <= 0 || BytesRead > static_cast<int32>(thalassa::net::kMaxDatagramBytes))
		{
			continue;  // empty or oversize: not ours
		}
		if (*From != *ServerAddress)
		{
			continue;  // someone other than the server
		}
		if (SimulatedLoss > 0.0f && LossRandom.FRand() < SimulatedLoss)
		{
			continue;
		}
		Out.peer = kServerPeer;
		const std::byte* Data = reinterpret_cast<const std::byte*>(ReceiveBuffer.GetData());
		Out.payload.assign(Data, Data + BytesRead);
		return true;
	}
	return false;
}
