#pragma once

#include "CoreMinimal.h"

#include "FrontEnd/ThalassaFrontEndTypes.h"
#include "Net/ThalassaNetGameMode.h"

#include "ThalassaNetMatchGameMode.generated.h"

class UThalassaFrontEndSubsystem;
class UThalassaNetClientSubsystem;

// AThalassaNetMatchGameMode: an ONLINE match on the map level (the Dota map; docs/online_match.md), the online
// counterpart of AThalassaMatchGameMode. Like AThalassaNetGameMode it joins a dedicated server and renders the predicted
// world; on top of it:
//   - the map: the client presents the open level's map hash (ToThalassaMapDef) and its nav map, made with
//     AThalassaMatchGameMode's NavBake / TreeRadiusCm (the settings thalassa.map.export uses), so the server must host
//     the map file exported from this same level (thalassa_headless_server --map), else the join is refused.
//   - the hero: once joined it asks the server for HeroDefId (a GameData hero-pool def; -ThalassaHero=<id>); the server
//     puts it on the team's hero start (server::ClientHeroPolicy). The camera starts there.
//   - from a lobby (the front end's pending online match; docs/matchmaking.md): the server, match and seat come from it,
//     the hero is already on the map (nothing to ask for), and the match stands still until everybody has loaded. If the
//     match cannot be joined, the menu says why (UThalassaFrontEndSubsystem::ReportMatchFailed).
//   - the end: when an ancient falls in the CONFIRMED world (what the server decided), Victory / Defeat after
//     AThalassaMatchGameMode's EndScreenSeconds; F10 (or -ThalassaLeaveMatchAfter=<seconds since joining>) leaves as
//     Abandoned. The server's MatchEnded ends it too, with the server's verdict (a decided match after its grace time,
//     or Abandoned when everyone left).
//     Either way the client's own replay of the match is saved with its summary and the front end shows the
//     statistics in the menu level (UThalassaFrontEndSubsystem::FinishMatch), like a local match.
//   - desync detection runs in UThalassaNetClientSubsystem (state hashes every second, a desync is reported to the
//     server, logged as an error and shown in the status line).
//
// Open: <the Dota map>?game=/Script/ThalassaBridgeUE.ThalassaNetMatchGameMode -ThalassaServer=<host:port>
//       [-ThalassaHero=<UnitDef id>] [-ThalassaMatch=<id>]
UCLASS()
class THALASSABRIDGEUE_API AThalassaNetMatchGameMode : public AThalassaNetGameMode
{
	GENERATED_BODY()

public:
	AThalassaNetMatchGameMode();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;
	virtual void GetStatusLines(TArray<FString>& OutLines) const override;

	// The hero to ask for (107 = the Assassin, 106 = the Wizard); -ThalassaHero=<id> overrides it.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Net Match")
	int32 HeroDefId = 107;

	// Ends the match now as Abandoned (F10): replay, statistics, back to the menu level (the server keeps the match).
	UFUNCTION(BlueprintCallable, Category = "Thalassa Net Match")
	void LeaveMatch();

	// The statistics of the match so far from the confirmed world: every player with a hero. Public for tests.
	static FThalassaMatchSummary BuildSummary(const UThalassaNetClientSubsystem& Net, EThalassaMatchOutcome Outcome, int32 WinnerTeam);

protected:
	virtual FServerTarget ResolveServer() const override;
	virtual bool PrepareConnection(UThalassaNetClientSubsystem& Net) override;

private:
	UThalassaNetClientSubsystem* GetNet() const;
	UThalassaFrontEndSubsystem* GetFrontEnd() const;
	const FThalassaMatchSetup* GetLobby() const;  // the online match the front end sent us to, else null
	void FinishMatch(EThalassaMatchOutcome Outcome, int32 WinnerTeam);

	bool bHeroRequested = false;
	bool bCameraPlaced = false;
	bool bFinished = false;
	double JoinedAtSeconds = -1.0;  // real time when the client joined (-1: not yet)
	int64 DecidedAtTick = -1;  // the confirmed tick the match result appeared (-1: undecided)
	float LeaveAfterSeconds = 0.0f;  // -ThalassaLeaveMatchAfter (real seconds since joining)
};
