#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"

#include "Core/ThalassaSimEvents.h"

#include "ThalassaSimSource.generated.h"

class UWorld;
namespace thalassa::sim { class SimWorld; }

// Something that has a Thalassa simulation Unreal should DRAW: the local match (UThalassaWorldSubsystem), the
// network client's predicted world (UThalassaNetClientSubsystem) or a replay being played back
// (UThalassaReplaySubsystem). Presentation code (UThalassaPresenterComponent, HUDs, the nav debug overlay) talks to
// this interface only, so it works the same in every mode. Read-only by design: "Unreal only renders".
UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UThalassaSimSource : public UInterface
{
	GENERATED_BODY()
};

class THALASSABRIDGEUE_API IThalassaSimSource
{
	GENERATED_BODY()

public:
	// The world to draw; null while this source is inactive (no match, not joined, no replay loaded).
	virtual const thalassa::sim::SimWorld* GetPresentedSim() const = 0;

	// Simulation events (animations, VFX, logs) since the last call, oldest first. Exactly one consumer should
	// drain a source; UThalassaPresenterComponent does and re-broadcasts them (OnSimEvent).
	virtual TArray<FThalassaSimEvent> DrainPresentationEvents() = 0;

	// Whose eyes the view uses, for colors and HUDs: -1 = neutral observer (replays).
	virtual int32 GetViewerPlayerId() const { return -1; }
	virtual int32 GetViewerTeam() const { return -1; }

	// Whose fog of war the view draws (docs/fog_of_war.md): what this team does not see is not drawn (unit actors,
	// health bars, minimap, simulation events). -1 (ThalassaSimQueries::kVisionAll) shows everything. Default: the
	// viewer's team, so a player sees with their team and an observer sees everything; the local match and replays
	// can switch it (SetVisionTeam). Presentation only: the simulation's fog rules do not depend on it.
	virtual int32 GetVisionTeam() const { return GetViewerTeam(); }

	// Where between the previous tick and the presented one to draw moving entities, 0..1 (fixed-step interpolation,
	// docs/unit_motion.md). A source driven by real time returns how much of the next tick that time already covers:
	// frames then move units smoothly, one tick (1/60 s) behind the simulation. 1 (default): draw the presented tick
	// as is (paused, stepped by hand, nothing to interpolate).
	virtual float GetTickAlpha() const { return 1.0f; }

	// When several sources of one world are active, the highest priority is drawn (see the kSourcePriority* values).
	virtual int32 GetSourcePriority() const = 0;

	static constexpr int32 kSourcePriorityLocal = 100;
	static constexpr int32 kSourcePriorityReplay = 200;
	static constexpr int32 kSourcePriorityNet = 300;
};

namespace ThalassaSimSource
{
	// The active source of World with the highest priority (any UWorldSubsystem implementing IThalassaSimSource, so
	// Core does not need to know the concrete sources). Null if none is active.
	THALASSABRIDGEUE_API IThalassaSimSource* FindActive(const UWorld* World);

	// FindActive(World)->GetPresentedSim(), or null.
	THALASSABRIDGEUE_API const thalassa::sim::SimWorld* FindActiveSim(const UWorld* World);
}
