#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Styling/SlateBrush.h"

#include "Core/ThalassaEntityHandle.h"

#include "ThalassaMinimapElementWidget.generated.h"

class UTexture2D;

// UThalassaMinimapElementWidget: one minimap element that is a widget of its own instead of being painted in bulk:
// a hero icon, the selection frame behind it, the minimap's border, a ping ring (docs/minimap.md). Make Widget
// Blueprints of it; the generated ones are /ThalassaPlugin/UI/WBP_ThalassaMinimapHero, ..Selection, ..Border and
// ..Ping (Scripts/create_thalassa_assets.py), set as the defaults of WBP_ThalassaMinimap. UThalassaMinimapWidget creates,
// sizes and moves them; this class paints Brush over its whole area, above the widgets added in its own designer
// (level text ...), then the unit's portrait (a hero's head, AThalassaUnitActor::Portrait) over the brush, and tells
// the Blueprint when its unit's state changes (OnMinimapStateChanged), so it can restyle or animate. It never takes
// mouse input: the minimap under it does.
UCLASS(Blueprintable)
class THALASSABRIDGEUE_API UThalassaMinimapElementWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	UThalassaMinimapElementWidget(const FObjectInitializer& ObjectInitializer);

	// Painted over the whole widget. "No Draw Type" paints nothing (when the designer content is the look).
	// A rounded box's outline keeps its own color; the relation tint only colors the fill.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap")
	FSlateBrush Brush;

	// Multiply the brush's fill by the unit's relation color (own / ally / enemy / neutral; observers: team).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap")
	bool bTintByRelation = true;

	// Draw the unit's portrait over the brush, over the whole widget (the generated hero icon: the head on its
	// relation-colored disc, like Dota). Off, or a look without a portrait: the brush alone.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap")
	bool bShowPortrait = true;

	// Side in Slate units on a 256-unit minimap (scales with the minimap). Ignored by the border, which covers the map.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Minimap", meta = (ClampMin = "1"))
	float Size = 11.0f;

	// What this element shows (no entity for the border and pings).
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Minimap")
	FThalassaEntityHandle Entity;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Minimap")
	FLinearColor RelationColor = FLinearColor::White;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Minimap")
	bool bSelected = false;
	// The unit look's portrait (AThalassaUnitActor::Portrait; null: none). Only icons get one, not selection frames.
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa|Minimap")
	TObjectPtr<UTexture2D> Portrait;

	// Called by the minimap when it refreshes the units; fires OnMinimapStateChanged only when something changed.
	void SetMinimapState(const FThalassaEntityHandle& InEntity, const FLinearColor& InRelationColor, bool bInSelected,
	                     UTexture2D* InPortrait = nullptr);

	// The unit, its relation color, its selection or its portrait changed (and once after creation): restyle here.
	UFUNCTION(BlueprintImplementableEvent, Category = "Thalassa|Minimap")
	void OnMinimapStateChanged();

protected:
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	                          FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
	                          bool bParentEnabled) const override;

private:
	// Portrait as a brush (set with it). Transient: rebuilt from Portrait.
	UPROPERTY(Transient)
	FSlateBrush PortraitBrush;
	bool bStateSet = false;
};
