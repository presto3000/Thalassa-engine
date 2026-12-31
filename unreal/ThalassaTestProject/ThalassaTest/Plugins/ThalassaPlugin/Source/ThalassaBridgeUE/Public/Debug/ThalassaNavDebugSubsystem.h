#pragma once

#include <memory>

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Tickable.h"

#include "thalassa/sim/nav/nav_debug.hpp"

#include "ThalassaNavDebugSubsystem.generated.h"

namespace thalassa::sim { class SimWorld; }

// UThalassaNavDebugSubsystem: switchable on-screen pathfinding debug. PRESENTATION ONLY: it reads
// the simulation through const references (thalassa/sim/nav/nav_debug.hpp) and never changes it,
// so turning it on cannot desync anything. It finds whatever simulation is active in this world:
// the networked client's predicted world, the replay viewer's world, or the local world subsystem.
//
// Switches (the logic lives in thalassa::sim::nav::debug::NavDebugSettings and is unit-tested):
//   master            one switch for everything; when off nothing is drawn (Tick returns early)
//   layers            grid, coords, paths, destinations, partial, explored, inflated, smoothing, panel, radii, stalled, chase, obstacles
//
// Ways to flip them:
//   console           thalassa.nav.debug [0|1]            master (no argument = toggle)
//                     thalassa.nav.debug.<layer> [0|1]    one layer, e.g. thalassa.nav.debug.grid 1
//                     thalassa.nav.debug.all [0|1]        every layer
//                     thalassa.nav.probe X1 Y1 X2 Y2 [RadiusCm]   run an A* query between two Unreal
//                                                          positions (feeds explored / smoothing)
//                     thalassa.nav.probe.clear
//   keys (hotkeys)    F9 = master on/off (also the panic switch); Ctrl+1 ... Ctrl+9, Ctrl+0, Ctrl+-, Ctrl+=, Ctrl+[
//                     = layers 1..13 in the order of the on-screen checklist. Ctrl is required so the digits keep
//                     working as unit-spawn keys in the net demo.
//   Blueprint / C++   the functions below.
//
// Nothing is drawn without a nav map in the active simulation (the panel then says so).
// Compiles with UE 5.8; drawing has not been checked in a rendered window yet.
UCLASS()
class THALASSABRIDGEUE_API UThalassaNavDebugSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override { return true; }  // hotkeys must work while the master is off

	// --- switches --------------------------------------------------------------------------
	UFUNCTION(BlueprintCallable, Category = "Thalassa|NavDebug")
	void SetMasterEnabled(bool bEnabled);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|NavDebug")
	void ToggleMaster();
	UFUNCTION(BlueprintPure, Category = "Thalassa|NavDebug")
	bool IsMasterEnabled() const { return Settings.master(); }

	// LayerName is one of: grid coords paths destinations partial explored inflated smoothing panel
	// (or "all"). Returns false for an unknown name.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|NavDebug")
	bool SetLayerEnabled(const FString& LayerName, bool bEnabled);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|NavDebug")
	bool ToggleLayer(const FString& LayerName);

	// Switches the master off (layers keep their state).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|NavDebug")
	void KillAll();

	// --- probe (explored cells, raw vs smoothed path) ----------------------------------------
	// Runs the planner's A* between two Unreal-space positions for a unit of RadiusCm. Re-run
	// automatically when the map changes. It does not move any unit.
	UFUNCTION(BlueprintCallable, Category = "Thalassa|NavDebug")
	void SetProbe(FVector FromUnreal, FVector ToUnreal, float RadiusCm = 0.0f);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|NavDebug")
	void ClearProbe();

	// --- tuning ----------------------------------------------------------------------------
	// Lift drawings this far above the ground plane (cm) to avoid z-fighting with the floor.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|NavDebug")
	float GroundOffsetCm = 8.0f;
	// Skip drawing blocked cells beyond this many boxes (very large maps).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|NavDebug")
	int32 MaxCellBoxes = 6000;
	// Cell coordinate text is only drawn this close to the camera (cm), at most MaxCoordLabels.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|NavDebug")
	float CoordLabelRadiusCm = 2500.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|NavDebug")
	int32 MaxCoordLabels = 300;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|NavDebug")
	bool bShowChecklist = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|NavDebug")
	bool bHotkeysEnabled = true;

private:
	const thalassa::sim::SimWorld* FindActiveSim() const;
	void PollHotkeys();
	void DrawAll(const thalassa::sim::SimWorld& Sim);
	void DrawBlockedRuns(const TArray<FIntVector>& Runs, const thalassa::sim::nav::NavGrid& Grid, const FColor& Color);
	void DrawChecklistAndPanel(const thalassa::sim::SimWorld& Sim);
	void RebuildCaches(const thalassa::sim::nav::NavWorld& Nav);
	void RunProbe(const thalassa::sim::nav::NavWorld& Nav);

	thalassa::sim::nav::debug::NavDebugSettings Settings;

	// Caches, rebuilt when the map hash changes.
	uint64 CachedMapHash = 0;
	uint64 CachedRevision = 0;
	bool bCachesValid = false;
	TArray<FIntVector> BlockedRuns;                 // (y, x_begin, x_end)
	TArray<TArray<FIntVector>> InflatedRunsByClass;  // index = size class

	// Probe request + result.
	bool bProbeActive = false;
	FVector ProbeFrom = FVector::ZeroVector;
	FVector ProbeTo = FVector::ZeroVector;
	float ProbeRadiusCm = 0.0f;
	bool bProbeDirty = false;
	thalassa::sim::nav::PathResult ProbeResult;
};
