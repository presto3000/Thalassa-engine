#include "Net/ThalassaServerStatusProbe.h"

#include "Net/ThalassaUeUdpTransport.h"
#include "thalassa/net/protocol.hpp"
#include "thalassa/net/server_probe.hpp"
#include "thalassa/sim/game_data.hpp"

FThalassaServerStatusProbe::FThalassaServerStatusProbe()
{
	Status.ClientProtocol = static_cast<int32>(thalassa::net::kProtocolVersion);
	Status.Address = FString::Printf(TEXT("%s:%d"), *Host, Port);
}

FThalassaServerStatusProbe::~FThalassaServerStatusProbe()
{
	Probe.reset();  // the probe first,
	Transport.reset();  // then its transport
}

void FThalassaServerStatusProbe::Configure(const FString& InHost, int32 InPort, float InIntervalSeconds, float InTimeoutSeconds)
{
	IntervalSeconds = FMath::Max(InIntervalSeconds, 0.5f);
	TimeoutSeconds = FMath::Max(InTimeoutSeconds, 0.1f);
	if (InHost == Host && InPort == Port)
	{
		return;
	}
	Host = InHost;
	Port = InPort;
	FinishCheck();
	Status = FThalassaServerStatus();
	Status.ClientProtocol = static_cast<int32>(thalassa::net::kProtocolVersion);
	Status.Address = FString::Printf(TEXT("%s:%d"), *Host, Port);
	NextCheckSeconds = 0.0;
}

void FThalassaServerStatusProbe::Tick(double NowSeconds)
{
	if (!Probe)
	{
		if (NowSeconds >= NextCheckSeconds)
		{
			StartCheck(NowSeconds);
		}
		return;
	}
	Probe->update(NowSeconds - CheckStartedSeconds);
	switch (Probe->state())
	{
	case thalassa::net::ProbeState::Pending:
		return;
	case thalassa::net::ProbeState::Answered:
	{
		const thalassa::net::ServerInfoMsg& Info = Probe->info();
		Status.State = Probe->compatible() ? EThalassaServerState::Online : EThalassaServerState::Incompatible;
		Status.ServerProtocol = static_cast<int32>(Info.version);
		Status.bSameGameData = Info.version == thalassa::net::kProtocolVersion &&
			Info.data_hash == thalassa::sim::GameData::builtin()->hash();
		Status.PingMs = static_cast<float>(Probe->round_trip_seconds() * 1000.0);
		Status.Players = static_cast<int32>(Info.players);
		Status.Matches = static_cast<int32>(Info.matches);
		Status.MaxClients = static_cast<int32>(Info.max_clients);
		Status.TeamSize = static_cast<int32>(Info.team_size);
		Status.Searching = static_cast<int32>(Info.searching);
		Status.UptimeSeconds = static_cast<float>(Info.uptime_seconds);
		break;
	}
	case thalassa::net::ProbeState::TimedOut:
		Status.State = EThalassaServerState::Offline;
		Status.PingMs = 0.0f;
		break;
	}
	++Status.Checks;
	FinishCheck();
	NextCheckSeconds = NowSeconds + IntervalSeconds;
}

void FThalassaServerStatusProbe::StartCheck(double NowSeconds)
{
	auto NewTransport = std::make_unique<FThalassaUeUdpTransport>();
	FString OpenError;
	if (!NewTransport->Open(Host, Port, OpenError))
	{
		Status.State = EThalassaServerState::Offline;
		Status.Error = OpenError;
		++Status.Checks;
		NextCheckSeconds = NowSeconds + IntervalSeconds;
		return;
	}
	Status.Error.Reset();
	Transport = std::move(NewTransport);
	CheckStartedSeconds = NowSeconds;
	// The local GameData is the built-in one (what local matches and the net client play with).
	Probe = std::make_unique<thalassa::net::ServerProbe>(*Transport, FThalassaUeUdpTransport::kServerPeer, 0.0,
	                                                     thalassa::sim::GameData::builtin()->hash(),
	                                                     static_cast<double>(TimeoutSeconds));
}

void FThalassaServerStatusProbe::FinishCheck()
{
	Probe.reset();
	Transport.reset();
}
