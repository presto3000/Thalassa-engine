#include "Presentation/ThalassaMinimapElementWidget.h"

#include "Engine/Texture2D.h"
#include "Rendering/DrawElements.h"

UThalassaMinimapElementWidget::UThalassaMinimapElementWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SetVisibilityInternal(ESlateVisibility::HitTestInvisible);  // clicks go to the minimap under it
}

void UThalassaMinimapElementWidget::SetMinimapState(const FThalassaEntityHandle& InEntity, const FLinearColor& InRelationColor,
                                                    bool bInSelected, UTexture2D* InPortrait)
{
	if (bStateSet && Entity == InEntity && RelationColor.Equals(InRelationColor) && bSelected == bInSelected &&
	    Portrait == InPortrait)
	{
		return;
	}
	bStateSet = true;
	Entity = InEntity;
	RelationColor = InRelationColor;
	bSelected = bInSelected;
	if (Portrait != InPortrait)
	{
		Portrait = InPortrait;
		PortraitBrush = FSlateBrush();
		PortraitBrush.DrawAs = ESlateBrushDrawType::Image;
		PortraitBrush.SetResourceObject(InPortrait);
	}
	OnMinimapStateChanged();
}

int32 UThalassaMinimapElementWidget::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
                                                 const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
                                                 int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	int32 Layer = Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	// The widget's opacity (render opacity: ping fade-out) is in the style tint.
	const FLinearColor WidgetTint = InWidgetStyle.GetColorAndOpacityTint();
	if (Brush.DrawAs != ESlateBrushDrawType::NoDrawType)
	{
		++Layer;
		// A rounded box's outline color does not follow the tint, so a fading outline gets a faded copy of the brush
		// (pings only: a few small copies).
		const FLinearColor Fill = Brush.TintColor.GetSpecifiedColor() * (bTintByRelation ? RelationColor : FLinearColor::White) * WidgetTint;
		const bool bFadeOutline = WidgetTint.A < 1.0f && Brush.DrawAs == ESlateBrushDrawType::RoundedBox &&
		                          Brush.OutlineSettings.Width > 0.0f;
		if (!bFadeOutline)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(), &Brush, ESlateDrawEffect::None, Fill);
		}
		else
		{
			FSlateBrush Faded = Brush;
			const FLinearColor Outline = Brush.OutlineSettings.Color.GetSpecifiedColor();
			Faded.OutlineSettings.Color = FSlateColor(Outline.CopyWithNewOpacity(Outline.A * WidgetTint.A));
			FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(), &Faded, ESlateDrawEffect::None, Fill);
		}
	}
	if (bShowPortrait && Portrait)
	{
		++Layer;
		FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(), &PortraitBrush,
		                           ESlateDrawEffect::None, WidgetTint);
	}
	return Layer;
}
