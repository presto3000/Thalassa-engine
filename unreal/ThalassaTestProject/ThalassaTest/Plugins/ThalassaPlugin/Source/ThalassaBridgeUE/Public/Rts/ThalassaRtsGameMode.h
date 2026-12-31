#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaEntityHandle.h"
#include "Core/ThalassaNavMapBake.h"
#include "Framework/ThalassaGameModeBase.h"

#include "ThalassaRtsGameMode.generated.h"

class UThalassaWorldSubsystem;
struct FThalassaMapContent;

// One side of a local Rts match.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaRtsSide
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Rts") int32 PlayerId = 1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Rts") int32 Team = 0;
};

// AThalassaRtsGameMode: a local 1v1 match under the Rts rule set (docs/rts.md; StarCraft 2 style) on a level with Rts
// map content (Lvl_ThalassaRts1v1 from Scripts/create_thalassa_levels.py): the nav map baked from the level, its
// resource fields (map markers of kind Resource), and for each side the rules' starting base on its team's start
// marker (a headquarters and 12 workers that go to work at once). You play the first side with
// AThalassaRtsPlayerController; F6 (bAllowSideSwitch) hands the controls and the fog of war to the other side, so one
// person can test both (there is no computer opponent yet). The match ends when a side has no buildings left: the HUD
// shows VICTORY / DEFEAT, the match keeps running until F10 leaves to the game's default map (the start menu).
//
// Command line: -ThalassaRtsSide=<n> starts on side n (0 or 1). -ThalassaAutoQuit / -ThalassaScreenshot as in every
// Thalassa mode.
UCLASS()
class THALASSABRIDGEUE_API AThalassaRtsGameMode : public AThalassaGameModeBase
{
	GENERATED_BODY()

public:
	AThalassaRtsGameMode();

	virtual void BeginPlay() override;
	virtual void GetStatusLines(TArray<FString>& OutLines) const override;
	virtual void LogSummary() const override;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Rts")
	FThalassaNavBakeSettings NavBake;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Rts")
	int64 Seed = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Rts")
	TArray<FThalassaRtsSide> Sides;

	// F6 switches the side you play (testing both sides of a 1v1 alone).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa Rts")
	bool bAllowSideSwitch = true;

	// Plays side Index (its player and fog of war; the camera goes to its start).
	UFUNCTION(BlueprintCallable, Category = "Thalassa Rts")
	void PlaySide(int32 Index);

	UFUNCTION(BlueprintPure, Category = "Thalassa Rts")
	int32 GetPlayedSide() const { return PlayedSide; }

	// Leaves the match to the game's default map (F10).
	UFUNCTION(BlueprintCallable, Category = "Thalassa Rts")
	void LeaveMatch();

	// Starts every side's base on its team's start marker into Sim (the match must be started; the rule set Rts).
	// Returns the bases' buildings in side order (invalid: the level has no start for that team). Public for tests.
	static TArray<FThalassaEntityHandle> StartSides(UThalassaWorldSubsystem& Sim, const TArray<FThalassaRtsSide>& InSides,
	                                                const FThalassaMapContent& Content);

private:
	UThalassaWorldSubsystem* GetSim() const;
	void BindKeys();
	void SwitchSide() { PlaySide((PlayedSide + 1) % FMath::Max(1, Sides.Num())); }

	TArray<FVector> Starts;  // per side
	int32 PlayedSide = 0;
};
