#pragma once

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"

#include "Presentation/ThalassaMinimapWidget.h"

// The painted layer of UThalassaMinimapWidget (terrain, units without a widget, camera frame): a Slate leaf hosted
// first in the minimap's canvas, so the element widgets (heroes, selection frames, pings, border) are drawn above it.
// It only forwards painting to its owner (UThalassaMinimapWidget::PaintMap); input goes to the owner too.
class SThalassaMinimapView : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SThalassaMinimapView) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UThalassaMinimapWidget* InOwner)
	{
		Owner = InOwner;
		SetVisibility(EVisibility::HitTestInvisible);
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	                      FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
	                      bool bParentEnabled) const override
	{
		const UThalassaMinimapWidget* Minimap = Owner.Get();
		return Minimap ? Minimap->PaintMap(AllottedGeometry, OutDrawElements, LayerId, InWidgetStyle) : LayerId;
	}

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
	{
		const UThalassaMinimapWidget* Minimap = Owner.Get();
		const double Side = Minimap ? static_cast<double>(Minimap->Size) : 256.0;
		return FVector2D(Side, Side);
	}

private:
	TWeakObjectPtr<UThalassaMinimapWidget> Owner;
};
