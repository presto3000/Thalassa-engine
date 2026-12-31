#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaNavMapBake.h"
#include "Framework/ThalassaGameModeBase.h"
#include "FrontEnd/ThalassaFrontEndTypes.h"

#include "ThalassaMatchGameMode.generated.h"

class UThalassaWorldSubsystem;
struct FThalassaMapContent;

// AThalassaMatchGameMode: a match started from the lobby (docs/front_end.md), played LOCALLY on the match map (the
// Dota map; the front end opens it with ?game=<this class>). It reads the lobby's FThalassaMatchSetup from
// UThalassaFrontEndSubsystem and turns it into ordinary commands of a recorded local match:
//   - the nav map baked from the level, the level's map content (trees, towers, ancients, shops, camps),
//   - every lobby player's hero at its team's start (level 1, the starting gold; Dota),
//   - the level's lanes, whose creep waves the simulation sends (thalassa/sim/systems/lane_waves.hpp).
// You command only your own units (AThalassaLocalPlayerController); there are no sandbox keys or time controls.
// The match ends when an ancient falls (Victory / Defeat, after EndScreenSeconds of match time so the fall can be seen)
// or when the player leaves (F10: Abandoned). Then the replay is saved under Saved/Replays with its summary
// (ThalassaReplayIndex) and the front end shows the statistics in the menu level.
// Opened without a lobby (e.g. Play in the editor with this game mode) it plays Solo with DefaultHeroDefId.
//
// Command line: -ThalassaLeaveMatchAfter=<seconds> leaves the match after that much match time (scripted runs).
// Console: thalassa.map.export [Path] writes the open level's map file (ExportMapFile).
// Command line: -ThalassaExportMap[=<path>] does the same when the match starts (headless: open the match map with
// ?game=/Script/ThalassaBridgeUE.ThalassaMatchGameMode and add -ThalassaAutoQuit=1; docs/map_file.md).
UCLASS()
class THALASSABRIDGEUE_API AThalassaMatchGameMode : public AThalassaGameModeBase
{
	GENERATED_BODY()

public:
	AThalassaMatchGameMode();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaTime) override;
	virtual void GetStatusLines(TArray<FString>& OutLines) const override;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Match")
	FThalassaNavBakeSettings NavBake;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Match")
	float TreeRadiusCm = 60.0f;

	// Heroes of one team stand this far apart around their start (the fountain), in lobby order.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Match")
	float HeroSpacingCm = 200.0f;

	// Match time between the ancient's fall and the statistics screen.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Match")
	float EndScreenSeconds = 5.0f;

	// The hero of a match opened without a lobby (a GameData UnitDef; 107 = the Assassin).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Match")
	int32 DefaultHeroDefId = 107;

	// Ends the match now as Abandoned (F10): replay, statistics, back to the menu level.
	UFUNCTION(BlueprintCallable, Category = "Thalassa Match")
	void LeaveMatch();

	// Writes World's map file for the dedicated server's --map (UThalassaWorldSubsystem::ExportMapFile; docs/map_file.md)
	// with the nav bake and tree size of a match on it: this game mode's when World runs one, else the class defaults (what
	// the front end opens the match map with). Empty Path: DefaultMapFilePath. Console: thalassa.map.export [Path].
	static bool ExportMapFile(UWorld& World, const FString& Path = FString());

	// Saved/Thalassa/Maps/<level name>.tmap
	static FString DefaultMapFilePath(const UWorld& World);

	UFUNCTION(BlueprintPure, Category = "Thalassa Match")
	const FThalassaMatchSetup& GetSetup() const { return Setup; }

	// The statistics of the match so far (what FinishMatch reports). Public for tests.
	FThalassaMatchSummary BuildSummary(EThalassaMatchOutcome Outcome, int32 WinnerTeam) const;

	// Spawns Setup's heroes on the level's hero starts into Sim (the match must be started). Public for tests.
	static void SpawnHeroes(UThalassaWorldSubsystem& Sim, const FThalassaMatchSetup& InSetup,
	                        const FThalassaMapContent& Content, float SpacingCm);

private:
	UThalassaWorldSubsystem* GetSim() const;
	void HandleSimTicked(int64 Tick);
	void FinishMatch(EThalassaMatchOutcome Outcome, int32 WinnerTeam);
	void BindKeys();

	FThalassaMatchSetup Setup;
	FDelegateHandle SimTickedHandle;
	int64 DecidedAtTick = -1;  // the tick the match result appeared (-1: undecided)
	float LeaveAfterSeconds = 0.0f;  // -ThalassaLeaveMatchAfter
	bool bFinished = false;
};
