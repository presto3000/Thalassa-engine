#pragma once

#include "CoreMinimal.h"

#include "Framework/ThalassaGameModeBase.h"

#include "ThalassaNetGameMode.generated.h"

class UThalassaNetClientSubsystem;

// AThalassaNetGameMode: a networked CLIENT. It joins a Thalassa dedicated server (thalassa_headless_server) through
// UThalassaNetClientSubsystem and only renders the predicted world (the presenter, camera and HUD come from
// AThalassaGameModeBase). The server owns the match; this game mode never spawns units itself.
//
// Where to connect (first match wins):
//   command line  -ThalassaServer=host:port   -ThalassaMatch=<id>
//   these properties (default 127.0.0.1:27015, match 0)
// A server hosting a map (--map, docs/map_file.md) only takes clients with the same map: -ThalassaMapFile=<the .tmap>
// (UThalassaNetClientSubsystem::SetMapFile).
//
// Two-player test: docs/networking_unreal_testing.md. Joining verified headless (two clients); input and rendering
// in a window not yet.
UCLASS()
class THALASSABRIDGEUE_API AThalassaNetGameMode : public AThalassaGameModeBase
{
	GENERATED_BODY()

public:
	AThalassaNetGameMode();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void GetStatusLines(TArray<FString>& OutLines) const override;

	UPROPERTY(EditAnywhere, Category = "Thalassa Net")
	FString ServerAddress = TEXT("127.0.0.1");

	UPROPERTY(EditAnywhere, Category = "Thalassa Net")
	int32 ServerPort = 27015;

	// The id printed by the server at startup ("match id 0").
	UPROPERTY(EditAnywhere, Category = "Thalassa Net")
	int32 MatchId = 0;

protected:
	// Where and what to join. The default: the command line, else the properties.
	struct FServerTarget
	{
		FString Host;
		int32 Port = 0;
		int32 MatchId = 0;
		int64 SeatToken = 0;  // a match made by matchmaking
	};
	virtual FServerTarget ResolveServer() const;

	// Called right before Connect: set what the client presents (map, nav map). False: do not connect (logged). The
	// default handles -ThalassaMapFile.
	virtual bool PrepareConnection(UThalassaNetClientSubsystem& Net);

	[[nodiscard]] bool WasConnectAttempted() const { return bConnectAttempted; }

private:
	bool bConnectAttempted = false;
};
