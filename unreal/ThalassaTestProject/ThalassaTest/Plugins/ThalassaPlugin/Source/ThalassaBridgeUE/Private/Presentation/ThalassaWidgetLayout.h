#pragma once

#include "CoreMinimal.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

// Slot helpers for widget trees built in C++ (the match HUD, the front end): add a child and set its alignment and
// padding in one call.
namespace ThalassaWidgetLayout
{
	inline UOverlaySlot* Overlay(UOverlay* Parent, UWidget* Child, EHorizontalAlignment H, EVerticalAlignment V,
	                             const FMargin& Padding = FMargin(0.0f))
	{
		UOverlaySlot* Added = Parent->AddChildToOverlay(Child);
		Added->SetHorizontalAlignment(H);
		Added->SetVerticalAlignment(V);
		Added->SetPadding(Padding);
		return Added;
	}

	inline UVerticalBoxSlot* Stack(UVerticalBox* Parent, UWidget* Child, EHorizontalAlignment H, const FMargin& Padding = FMargin(0.0f))
	{
		UVerticalBoxSlot* Added = Parent->AddChildToVerticalBox(Child);
		Added->SetHorizontalAlignment(H);
		Added->SetPadding(Padding);
		return Added;
	}

	inline UHorizontalBoxSlot* Row(UHorizontalBox* Parent, UWidget* Child, EVerticalAlignment V, const FMargin& Padding = FMargin(0.0f))
	{
		UHorizontalBoxSlot* Added = Parent->AddChildToHorizontalBox(Child);
		Added->SetVerticalAlignment(V);
		Added->SetPadding(Padding);
		return Added;
	}

	inline ESlateVisibility ShownIf(bool bShown, ESlateVisibility Visible = ESlateVisibility::SelfHitTestInvisible)
	{
		return bShown ? Visible : ESlateVisibility::Collapsed;
	}
}
