#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Styling/SlateBrush.h"

#include "ThalassaMinimapIconComponent.generated.h"

class UThalassaMinimapElementWidget;

// How one entity looks when the minimap paints it in bulk (UThalassaMinimapWidget, docs/minimap.md): units without an
// icon widget (creeps, buildings; heroes only when no hero widget class is set). The minimap has one per unit kind; a
// UThalassaMinimapIconComponent on a unit actor Blueprint overrides it for that actor. Sizes are in Slate units at a 256-unit minimap and scale with the minimap. Selection and outline
// are the icon's own shape drawn larger behind it, so they follow any brush (circle, square, portrait).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaMinimapIcon
{
	GENERATED_BODY()

	// Shape or image. The default (no image) is a plain square, the cheapest: all such icons are one draw batch.
	// A rounded box with "Half Height Radius" is a circle; a texture or material is a portrait.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap")
	FSlateBrush Brush;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap", meta = (ClampMin = "1"))
	float Size = 6.0f;

	// Multiply the brush by the relation color (own / ally / enemy / neutral, observers: team). Off for portraits
	// that should keep their colors (the outline can carry the relation instead: bOutlineByRelation).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap")
	bool bTintByRelation = true;

	// Outline behind the icon (width 0: none). bOutlineByRelation: in the relation color instead of OutlineColor.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap", meta = (ClampMin = "0"))
	float OutlineWidth = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap")
	FLinearColor OutlineColor = FLinearColor(0.0f, 0.0f, 0.0f, 0.9f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap")
	bool bOutlineByRelation = false;

	// Drawn behind the icon (and its outline) while the actor is selected (width 0: selection not shown).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap", meta = (ClampMin = "0"))
	float SelectionWidth = 1.5f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap")
	FLinearColor SelectionColor = FLinearColor::White;

	// Higher is drawn on top (defaults: units 0, buildings 1, heroes 2), like Dota drawing heroes above creeps.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap", meta = (ClampMin = "0", ClampMax = "7"))
	int32 DrawOrder = 0;

	// The default looks (no assets): heroes a larger outlined circle on top, units a small square, buildings an
	// outlined square.
	static FThalassaMinimapIcon MakeHero();
	static FThalassaMinimapIcon MakeUnit();
	static FThalassaMinimapIcon MakeBuilding();
};

// UThalassaMinimapIconComponent: add it to a unit actor Blueprint (e.g. a hero's, mapped in the presenter's
// UnitActorClasses) to give that actor its own minimap look: its own icon widget and selection frame widget (e.g. a
// portrait Widget Blueprint), the painted icon used when it has no widget, or to hide it from the minimap.
// Data only: no tick, nothing simulated. AThalassaUnitActor finds it once when its components are initialized.
UCLASS(ClassGroup = (Thalassa), meta = (BlueprintSpawnableComponent))
class THALASSABRIDGEUE_API UThalassaMinimapIconComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UThalassaMinimapIconComponent();

	// Off: the actor is not drawn on the minimap.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap")
	bool bShowOnMinimap = true;

	// This actor's icon as a widget of its own (unset: the minimap's HeroWidgetClass for heroes, else painted).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap")
	TSubclassOf<UThalassaMinimapElementWidget> IconWidgetClass;

	// Shown behind the icon widget while the actor is selected (unset: the minimap's SelectionWidgetClass).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap")
	TSubclassOf<UThalassaMinimapElementWidget> SelectionWidgetClass;

	// The painted look when no icon widget applies. Starts as the default hero look (FThalassaMinimapIcon::MakeHero).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap")
	FThalassaMinimapIcon Icon;
};
