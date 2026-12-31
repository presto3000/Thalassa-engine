#include "Presentation/ThalassaSelectionBoxWidget.h"

#include "Rendering/DrawElements.h"

void UThalassaSelectionBoxWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	SetVisibility(ESlateVisibility::HitTestInvisible);  // an overlay: clicks go through to the world / minimap
}

void UThalassaSelectionBoxWidget::ShowBox(const FBox2D& ScreenBox, const FVector2D& ViewportSize)
{
	if (bBoxShown && ScreenBoxPixels == ScreenBox && ViewportPixels == ViewportSize)
	{
		return;
	}
	ScreenBoxPixels = ScreenBox;
	ViewportPixels = ViewportSize;
	bBoxShown = true;
	Invalidate(EInvalidateWidgetReason::Paint);
}

void UThalassaSelectionBoxWidget::HideBox()
{
	if (!bBoxShown)
	{
		return;
	}
	bBoxShown = false;
	Invalidate(EInvalidateWidgetReason::Paint);
}

FBox2D UThalassaSelectionBoxWidget::ViewportToLocal(const FBox2D& PixelBox, const FVector2D& ViewportSize,
                                                    const FVector2D& LocalSize)
{
	if (!PixelBox.bIsValid || !(ViewportSize.X > 0.0) || !(ViewportSize.Y > 0.0))
	{
		return FBox2D(ForceInit);
	}
	const FVector2D Scale = LocalSize / ViewportSize;
	return FBox2D(PixelBox.Min * Scale, PixelBox.Max * Scale);
}

int32 UThalassaSelectionBoxWidget::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
                                               const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
                                               int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	int32 Layer = Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	if (!bBoxShown)
	{
		return Layer;
	}
	const FBox2D Box = ViewportToLocal(ScreenBoxPixels, ViewportPixels, AllottedGeometry.GetLocalSize());
	if (!Box.bIsValid)
	{
		return Layer;
	}
	const FLinearColor Tint = InWidgetStyle.GetColorAndOpacityTint();
	const auto DrawRect = [&](int32 RectLayer, const FVector2D& Min, const FVector2D& Size, const FLinearColor& Color)
	{
		FSlateDrawElement::MakeBox(OutDrawElements, RectLayer,
		                           AllottedGeometry.ToPaintGeometry(FVector2f(Size), FSlateLayoutTransform(FVector2f(Min))),
		                           &WhiteBrush, ESlateDrawEffect::None, Color * Tint);
	};
	const FVector2D Size = Box.GetSize();
	DrawRect(++Layer, Box.Min, Size, FillColor);

	// The frame as four pixel-snapped strips inside the box: full-width top and bottom, sides between them, so the
	// corners are closed (an antialiased closed polyline left a gap at its start / end corner).
	const double T = FMath::Min(static_cast<double>(BorderThickness), FMath::Min(Size.X, Size.Y) * 0.5);
	if (T > 0.0)
	{
		++Layer;
		DrawRect(Layer, Box.Min, FVector2D(Size.X, T), BorderColor);
		DrawRect(Layer, FVector2D(Box.Min.X, Box.Max.Y - T), FVector2D(Size.X, T), BorderColor);
		DrawRect(Layer, FVector2D(Box.Min.X, Box.Min.Y + T), FVector2D(T, Size.Y - 2.0 * T), BorderColor);
		DrawRect(Layer, FVector2D(Box.Max.X - T, Box.Min.Y + T), FVector2D(T, Size.Y - 2.0 * T), BorderColor);
	}
	return Layer;
}
