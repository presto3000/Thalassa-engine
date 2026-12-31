#pragma once

#include <memory>

#include "CoreMinimal.h"

#include "ThalassaServerStatusProbe.generated.h"

class FThalassaUeUdpTransport;
namespace thalassa::net { class ServerProbe; }

// What the start menu shows about the Thalassa server (docs/front_end.md).
UENUM(BlueprintType)
enum class EThalassaServerState : uint8
{
	Unknown,       // not asked yet
	Online,        // answered with our protocol version and GameData: a join would be accepted
	Incompatible,  // answered, but another protocol version or other GameData (rebuild / update one side)
	Offline,       // no answer within the timeout (down, unreachable, firewall, or older than protocol 19)
};

USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaServerStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Server") EThalassaServerState State = EThalassaServerState::Unknown;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Server") FString Address;  // host:port asked
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Server") float PingMs = 0.0f;  // round trip of the last answer
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Server") int32 ServerProtocol = 0;  // 0 until answered
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Server") int32 ClientProtocol = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Server") bool bSameGameData = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Server") int32 Players = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Server") int32 Matches = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Server") int32 MaxClients = 0;
	// Players per team of the server's matchmaking (0: it has none) and how many are searching.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Server") int32 TeamSize = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Server") int32 Searching = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Server") float UptimeSeconds = 0.0f;
	// Checks finished so far (answered or timed out): the menu can tell a fresh result from the first "Unknown".
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Server") int32 Checks = 0;
	// Why the last check could not even be sent (unresolvable host, no socket); empty otherwise.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Server") FString Error;

	[[nodiscard]] bool IsOnline() const { return State == EThalassaServerState::Online; }
};

// FThalassaServerStatusProbe: asks the server at Host:Port how it is every IntervalSeconds (thalassa::net::ServerProbe
// over FThalassaUeUdpTransport; a fresh socket per check, since the server keeps per-peer channel state) and keeps the
// last answer. Polled from its owner's tick (the front-end subsystem), no threads. A host NAME is resolved with a
// blocking lookup on every check: use a numeric address for a smooth menu. Not a UObject.
class THALASSABRIDGEUE_API FThalassaServerStatusProbe
{
public:
	FThalassaServerStatusProbe();
	~FThalassaServerStatusProbe();
	FThalassaServerStatusProbe(const FThalassaServerStatusProbe&) = delete;
	FThalassaServerStatusProbe& operator=(const FThalassaServerStatusProbe&) = delete;

	// Where to ask and how often; a change of address forgets the last status and asks at once.
	void Configure(const FString& InHost, int32 InPort, float InIntervalSeconds, float InTimeoutSeconds = 2.0f);

	// Starts a check when due, advances the one in flight. NowSeconds: any monotonic clock (FPlatformTime::Seconds()).
	void Tick(double NowSeconds);

	// Asks again on the next Tick (e.g. a "refresh" click).
	void CheckNow() { NextCheckSeconds = 0.0; }

	[[nodiscard]] const FThalassaServerStatus& GetStatus() const { return Status; }
	[[nodiscard]] bool IsChecking() const { return Probe != nullptr; }

private:
	void StartCheck(double NowSeconds);
	void FinishCheck();

	FString Host = TEXT("127.0.0.1");
	int32 Port = 27015;
	float IntervalSeconds = 5.0f;
	float TimeoutSeconds = 2.0f;
	double NextCheckSeconds = 0.0;
	double CheckStartedSeconds = 0.0;
	FThalassaServerStatus Status;
	// Declaration order matters: the probe must be destroyed BEFORE its transport.
	std::unique_ptr<FThalassaUeUdpTransport> Transport;
	std::unique_ptr<thalassa::net::ServerProbe> Probe;
};
