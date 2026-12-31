#include "Core/ThalassaSimSource.h"

#include "Engine/World.h"
#include "Subsystems/WorldSubsystem.h"

namespace ThalassaSimSource
{
	IThalassaSimSource* FindActive(const UWorld* World)
	{
		if (!World)
		{
			return nullptr;
		}
		// Called several times per frame (presenter, HUD, minimap): iterate in place, no array copy.
		IThalassaSimSource* Best = nullptr;
		World->ForEachSubsystem<UWorldSubsystem>([&Best](UWorldSubsystem* Subsystem)
		{
			IThalassaSimSource* Source = Cast<IThalassaSimSource>(Subsystem);
			if (Source && Source->GetPresentedSim() &&
			    (!Best || Source->GetSourcePriority() > Best->GetSourcePriority()))
			{
				Best = Source;
			}
		});
		return Best;
	}

	const thalassa::sim::SimWorld* FindActiveSim(const UWorld* World)
	{
		const IThalassaSimSource* Source = FindActive(World);
		return Source ? Source->GetPresentedSim() : nullptr;
	}
}
