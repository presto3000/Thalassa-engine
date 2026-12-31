#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaEntityHandle.h"

// Where the presentation draws the entities this frame. UThalassaPresenterComponent draws moving units between the
// last two simulation ticks (docs/unit_motion.md), so a drawn location is not the simulated one; whatever is drawn on
// a unit (AThalassaHealthBars) asks this instead of the simulation, so it moves with the unit.
class IThalassaDrawnLocations
{
public:
	virtual ~IThalassaDrawnLocations() = default;

	// Entity's drawn ground point (Unreal units); false (OutLocation untouched) if it is not drawn (no actor yet, gone,
	// in the fog).
	virtual bool FindDrawnLocation(const FThalassaEntityHandle& Entity, FVector& OutLocation) const = 0;

	// Changes whenever a drawn location changes: a cache can skip the frames in which nothing moved.
	virtual uint64 GetDrawnLocationsVersion() const = 0;
};
