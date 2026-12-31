#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Styling/SlateBrush.h"

#include "ThalassaSelectionBoxWidget.generated.h"

// UThalassaSelectionBoxWidget: the Dota-style drag selection rectangle (thin bright green frame over a faint green
// fill), drawn while the player drags with the left mouse button. A full-viewport overlay that is hit-test invisible
// (never takes a click) and paints nothing while no box is shown. Created by AThalassaPlayerControllerBase from its
// SelectionBoxWidgetClass (default: this class; a Blueprint subclass can restyle it, no asset is needed). Which units
// the box selects is decided by the controller (Framework/ThalassaSelection.h, docs/selection.md).
UCLASS()
class THALASSABRIDGEUE_API UThalassaSelectionBoxWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	// Linear colors (Slate): about sRGB (80, 230, 80) for the frame, like Dota's.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Selection")
	FLinearColor BorderColor = FLinearColor(0.08f, 0.79f, 0.08f, 0.95f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Selection")
	FLinearColor FillColor = FLinearColor(0.05f, 0.6f, 0.05f, 0.12f);
	// Slate units, drawn inside the box as pixel-snapped strips: keep it whole so all four sides come out equally wide.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Selection", meta = (ClampMin = "0"))
	float BorderThickness = 2.0f;

	// Shows the box. ScreenBox and ViewportSize are viewport pixels (APlayerController::GetMousePosition /
	// GetViewportSize), the widget converts them to its own Slate units (DPI scale) when painting.
	void ShowBox(const FBox2D& ScreenBox, const FVector2D& ViewportSize);
	void HideBox();

	[[nodiscard]] bool IsBoxShown() const { return bBoxShown; }
	[[nodiscard]] const FBox2D& GetScreenBox() const { return ScreenBoxPixels; }

	// Viewport pixels -> this widget's local space, for a widget of LocalSize that covers a viewport of ViewportSize.
	// Invalid box for an empty viewport.
	static FBox2D ViewportToLocal(const FBox2D& PixelBox, const FVector2D& ViewportSize, const FVector2D& LocalSize);

protected:
	virtual void NativeOnInitialized() override;
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	                          FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
	                          bool bParentEnabled) const override;

private:
	FSlateBrush WhiteBrush;  // plain quad for the fill (no resource: solid white, tinted)
	FBox2D ScreenBoxPixels = FBox2D(ForceInit);
	FVector2D ViewportPixels = FVector2D::ZeroVector;
	bool bBoxShown = false;
};
