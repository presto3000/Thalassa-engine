#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaSimQueries.h"

#include "ThalassaRelationColors.generated.h"

// One color per relation between an entity and the viewer (ThalassaSimQueries::GetViewerRelation): players see Own /
// Ally / Enemy; observers (replays, viewer -1) see Teams[team index]; entities without a team, and teams without an
// entry, get Neutral. Linear colors. Used by the minimap, the health bars and the hover outline (the unit materials
// have the same rule with materials: FThalassaRelationMaterials). Your team is green (own and allied units alike, as
// in StarCraft / Dota's creeps), enemies red (owner's decision, 2026-11-08; allies were blue before).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaRelationColors
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Looks")
	FLinearColor Own = FLinearColor(0.2f, 1.0f, 0.25f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Looks")
	FLinearColor Ally = FLinearColor(0.2f, 1.0f, 0.25f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Looks")
	FLinearColor Enemy = FLinearColor(1.0f, 0.2f, 0.15f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Looks")
	FLinearColor Neutral = FLinearColor(1.0f, 0.85f, 0.2f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Looks")
	TArray<FLinearColor> Teams = {FLinearColor(0.25f, 0.55f, 1.0f), FLinearColor(1.0f, 0.2f, 0.15f)};

	[[nodiscard]] FLinearColor Choose(EThalassaViewerRelation Relation, int32 Team) const
	{
		switch (Relation)
		{
		case EThalassaViewerRelation::Own: return Own;
		case EThalassaViewerRelation::Ally: return Ally;
		case EThalassaViewerRelation::Enemy: return Enemy;
		case EThalassaViewerRelation::ObservedTeam: return Teams.IsValidIndex(Team) ? Teams[Team] : Neutral;
		case EThalassaViewerRelation::Neutral: break;
		}
		return Neutral;
	}
};
