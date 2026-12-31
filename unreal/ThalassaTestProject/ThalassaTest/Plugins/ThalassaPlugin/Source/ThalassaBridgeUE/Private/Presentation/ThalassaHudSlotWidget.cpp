#include "Presentation/ThalassaHudSlotWidget.h"

#include "Blueprint/DragDropOperation.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"

#include "Presentation/ThalassaHudWidget.h"

namespace ThalassaHudSlotLayout
{
	// The cooldown material's parameters (docs/hud.md).
	const FName ProgressParameter(TEXT("Progress"));
	const FName ColorParameter(TEXT("Color"));

	UOverlaySlot* AddToOverlay(UOverlay* Overlay, UWidget* Child, EHorizontalAlignment H, EVerticalAlignment V,
	                           const FMargin& Padding = FMargin(0.0f))
	{
		UOverlaySlot* Added = Overlay->AddChildToOverlay(Child);
		Added->SetHorizontalAlignment(H);
		Added->SetVerticalAlignment(V);
		Added->SetPadding(Padding);
		return Added;
	}
}

void UThalassaHudSlotWidget::Setup(UThalassaHudWidget* InOwner, EThalassaHudSlotKind InKind, int32 InSlotIndex,
                                   const FThalassaHudSlotStyle& InStyle, const FThalassaHudStyle& HudStyle,
                                   UMaterialInterface* CooldownMaterial)
{
	using namespace ThalassaHudSlotLayout;
	HudOwner = InOwner;
	Kind = InKind;
	SlotIndex = InSlotIndex;
	Style = InStyle;
	Shades[static_cast<int32>(EThalassaHudSlotShade::None)] = FLinearColor::Transparent;
	Shades[static_cast<int32>(EThalassaHudSlotShade::Unlearned)] = HudStyle.UnlearnedShade;
	Shades[static_cast<int32>(EThalassaHudSlotShade::NoMana)] = HudStyle.NoManaShade;
	Shades[static_cast<int32>(EThalassaHudSlotShade::Disabled)] = HudStyle.DisabledShade;
	Shades[static_cast<int32>(EThalassaHudSlotShade::Inactive)] = HudStyle.InactiveShade;
	CooldownShade = HudStyle.CooldownShade;
	SetIsFocusable(false);
	if (!WidgetTree || WidgetTree->RootWidget)
	{
		return;  // already built
	}
	const bool bAbility = Kind == EThalassaHudSlotKind::Ability;

	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("SlotColumn"));
	WidgetTree->RootWidget = Column;

	// The learn button's row is kept (hidden) while there is nothing to learn, so the slots never jump.
	LearnBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LearnBox"));
	LearnBox->SetHeightOverride(Style.LearnButtonSize.Y + 2.0f);
	LearnImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Learn"));
	LearnImage->SetBrush(ThalassaHudBrushes::Sized(Style.LearnButton, Style.LearnButtonSize));
	LearnImage->SetVisibility(ESlateVisibility::Hidden);
	LearnBox->AddChild(LearnImage);
	if (UVerticalBoxSlot* LearnSlot = Column->AddChildToVerticalBox(LearnBox))
	{
		LearnSlot->SetHorizontalAlignment(HAlign_Center);
	}
	LearnBox->SetVisibility(bAbility ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);

	USizeBox* Square = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("Square"));
	Square->SetWidthOverride(Style.Size.X);
	Square->SetHeightOverride(Style.Size.Y);
	if (UVerticalBoxSlot* SquareSlot = Column->AddChildToVerticalBox(Square))
	{
		SquareSlot->SetHorizontalAlignment(HAlign_Center);
	}
	UOverlay* Layers = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("Layers"));
	Square->AddChild(Layers);

	FrameImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Frame"));
	FrameImage->SetBrush(Style.EmptyFrame);
	FrameImage->SetVisibility(ESlateVisibility::Visible);  // takes the clicks for the whole square
	AddToOverlay(Layers, FrameImage, HAlign_Fill, VAlign_Fill);

	IconImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Icon"));
	IconImage->SetVisibility(ESlateVisibility::Collapsed);
	AddToOverlay(Layers, IconImage, HAlign_Fill, VAlign_Fill, Style.IconPadding);

	InitialsText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("Initials"));
	InitialsText->SetFont(Style.InitialsFont);
	InitialsText->SetColorAndOpacity(FSlateColor(Style.InitialsColor));
	InitialsText->SetVisibility(ESlateVisibility::Collapsed);
	AddToOverlay(Layers, InitialsText, HAlign_Center, VAlign_Center);

	ShadeImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Shade"));
	ShadeImage->SetVisibility(ESlateVisibility::Collapsed);
	AddToOverlay(Layers, ShadeImage, HAlign_Fill, VAlign_Fill, Style.IconPadding);

	CooldownImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Cooldown"));
	CooldownImage->SetVisibility(ESlateVisibility::Collapsed);
	if (CooldownMaterial)
	{
		CooldownInstance = UMaterialInstanceDynamic::Create(CooldownMaterial, this);
		CooldownInstance->SetVectorParameterValue(ColorParameter, CooldownShade);
		CooldownImage->SetBrushFromMaterial(CooldownInstance);
	}
	else
	{
		CooldownImage->SetColorAndOpacity(CooldownShade);
	}
	AddToOverlay(Layers, CooldownImage, HAlign_Fill, VAlign_Fill, Style.IconPadding);

	HoverImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Hover"));
	HoverImage->SetBrush(Style.HoverFrame);
	HoverImage->SetVisibility(ESlateVisibility::Collapsed);
	AddToOverlay(Layers, HoverImage, HAlign_Fill, VAlign_Fill);

	CooldownText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("CooldownText"));
	CooldownText->SetFont(Style.CooldownFont);
	CooldownText->SetShadowOffset(FVector2D(1.0, 1.0));
	CooldownText->SetShadowColorAndOpacity(FLinearColor::Black);
	AddToOverlay(Layers, CooldownText, HAlign_Center, VAlign_Center);

	HotkeyText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("Hotkey"));
	HotkeyText->SetFont(Style.SmallFont);
	HotkeyText->SetColorAndOpacity(FSlateColor(Style.HotkeyColor));
	HotkeyText->SetShadowOffset(FVector2D(1.0, 1.0));
	HotkeyText->SetShadowColorAndOpacity(FLinearColor::Black);
	AddToOverlay(Layers, HotkeyText, HAlign_Left, VAlign_Top, FMargin(Style.IconPadding.Left + 1.0f, Style.IconPadding.Top));

	CornerText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("Corner"));
	CornerText->SetFont(Style.SmallFont);
	CornerText->SetColorAndOpacity(FSlateColor(Style.CornerColor));
	CornerText->SetShadowOffset(FVector2D(1.0, 1.0));
	CornerText->SetShadowColorAndOpacity(FLinearColor::Black);
	AddToOverlay(Layers, CornerText, HAlign_Right, VAlign_Bottom,
	             FMargin(0.0f, 0.0f, Style.IconPadding.Right + 1.0f, Style.IconPadding.Bottom));

	PipRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("Pips"));
	if (UVerticalBoxSlot* PipSlot = Column->AddChildToVerticalBox(PipRow))
	{
		PipSlot->SetHorizontalAlignment(HAlign_Center);
		PipSlot->SetPadding(FMargin(0.0f, 3.0f, 0.0f, 0.0f));
	}
	PipRow->SetVisibility(bAbility ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	if (bAbility)
	{
		// One invisible pip keeps the row's height while the slot is empty.
		USizeBox* Spacer = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PipSpacer"));
		Spacer->SetHeightOverride(Style.LevelPipSize.Y);
		PipRow->AddChildToHorizontalBox(Spacer);
	}
	for (UWidget* Layer : {static_cast<UWidget*>(IconImage), static_cast<UWidget*>(InitialsText), static_cast<UWidget*>(ShadeImage),
	                       static_cast<UWidget*>(CooldownImage), static_cast<UWidget*>(HoverImage),
	                       static_cast<UWidget*>(CooldownText), static_cast<UWidget*>(HotkeyText), static_cast<UWidget*>(CornerText)})
	{
		if (Layer->GetVisibility() != ESlateVisibility::Collapsed)
		{
			Layer->SetVisibility(ESlateVisibility::HitTestInvisible);
		}
	}
}

void UThalassaHudSlotWidget::SetView(const FThalassaHudSlotView& NewView, UTexture2D* Icon)
{
	if (!FrameImage || (bHasView && View.SameAs(NewView) && Icon == IconTexture))
	{
		return;
	}
	const bool bIdentityChanged = !bHasView || View.Id != NewView.Id || Icon != IconTexture;
	View = NewView;
	bHasView = true;
	if (bIdentityChanged)
	{
		IconTexture = View.IsEmpty() ? nullptr : Icon;
		FrameImage->SetBrush(View.IsEmpty() ? Style.EmptyFrame : Style.Frame);
		if (IconTexture)
		{
			IconImage->SetBrushFromTexture(IconTexture);
		}
		IconImage->SetVisibility(IconTexture ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
		InitialsText->SetText(FText::FromString(ThalassaHud::Initials(View.Name)));
		InitialsText->SetVisibility(!View.IsEmpty() && !IconTexture ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
	HotkeyText->SetText(FText::FromString(View.Hotkey));
	CornerText->SetText(FText::FromString(View.CornerText));
	CornerText->SetVisibility(View.CornerText.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	LearnImage->SetVisibility(View.bLearnable ? ESlateVisibility::Visible : ESlateVisibility::Hidden);
	ApplyShade();
	ApplyCooldown();
	ApplyPips();
	ApplyHover();
}

void UThalassaHudSlotWidget::ApplyShade()
{
	const FLinearColor Shade = Shades[static_cast<int32>(View.Shade)];
	ShadeImage->SetColorAndOpacity(Shade);
	ShadeImage->SetVisibility(Shade.A > 0.0f ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UThalassaHudSlotWidget::ApplyCooldown()
{
	const bool bCooling = View.CooldownFraction > 0.0f;
	if (CooldownInstance)
	{
		CooldownInstance->SetScalarParameterValue(ThalassaHudSlotLayout::ProgressParameter, View.CooldownFraction);
	}
	CooldownImage->SetVisibility(bCooling ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	CooldownText->SetText(FText::FromString(View.CooldownText));
	CooldownText->SetVisibility(View.CooldownText.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}

void UThalassaHudSlotWidget::ApplyPips()
{
	if (Kind != EThalassaHudSlotKind::Ability || !WidgetTree)
	{
		return;
	}
	const int32 Wanted = FMath::Max(View.MaxLevel, 0);
	while (Pips.Num() < Wanted)
	{
		UImage* Pip = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
		if (UHorizontalBoxSlot* PipSlot = PipRow->AddChildToHorizontalBox(Pip))
		{
			PipSlot->SetPadding(FMargin(Style.LevelPipSpacing * 0.5f, 0.0f));
			PipSlot->SetVerticalAlignment(VAlign_Center);
		}
		Pips.Add(Pip);
	}
	for (int32 I = 0; I < Pips.Num(); ++I)
	{
		UImage* Pip = Pips[I];
		Pip->SetVisibility(I < Wanted ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
		Pip->SetBrush(ThalassaHudBrushes::Sized(I < View.Level ? Style.LevelPipOn : Style.LevelPipOff, Style.LevelPipSize));
	}
}

void UThalassaHudSlotWidget::ApplyHover()
{
	if (HoverImage)
	{
		const bool bShow = bHovered && (View.bClickable || View.bDraggable);
		HoverImage->SetVisibility(bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
}

bool UThalassaHudSlotWidget::IsOverLearnButton(const FPointerEvent& MouseEvent) const
{
	return LearnImage && LearnImage->GetVisibility() == ESlateVisibility::Visible &&
		LearnImage->GetCachedGeometry().IsUnderLocation(MouseEvent.GetScreenSpacePosition());
}

bool UThalassaHudSlotWidget::IsLearnButtonShown() const
{
	return LearnImage && LearnImage->GetVisibility() == ESlateVisibility::Visible;
}

FText UThalassaHudSlotWidget::GetCooldownText() const
{
	return CooldownText ? CooldownText->GetText() : FText::GetEmpty();
}

FText UThalassaHudSlotWidget::GetCornerText() const
{
	return CornerText ? CornerText->GetText() : FText::GetEmpty();
}

int32 UThalassaHudSlotWidget::GetShownPipCount() const
{
	int32 Count = 0;
	for (const TObjectPtr<UImage>& Pip : Pips)
	{
		Count += Pip->GetVisibility() != ESlateVisibility::Collapsed ? 1 : 0;
	}
	return Count;
}

FReply UThalassaHudSlotWidget::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton && Kind == EThalassaHudSlotKind::Shop)
	{
		if (UThalassaHudWidget* Hud = HudOwner.Get(); Hud && View.bClickable)
		{
			Hud->HandleShopItemBought(*this);  // Dota: a right click buys
		}
		return FReply::Handled();
	}
	if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton &&
	    (Kind == EThalassaHudSlotKind::Item || Kind == EThalassaHudSlotKind::Stash))
	{
		if (UThalassaHudWidget* Hud = HudOwner.Get(); Hud && !View.IsEmpty())
		{
			Hud->OpenItemMenu(*this);  // Dota: a right click on an item opens its menu
		}
		return FReply::Handled();
	}
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Handled();  // a right click on the HUD orders nothing in the world under it
	}
	if (View.bLearnable && IsOverLearnButton(InMouseEvent))
	{
		if (UThalassaHudWidget* Hud = HudOwner.Get())
		{
			Hud->HandleLearnClicked(*this);
		}
		return FReply::Handled();
	}
	bPressed = true;
	if (View.bDraggable)
	{
		return FReply::Handled().DetectDrag(TakeWidget(), EKeys::LeftMouseButton);
	}
	return FReply::Handled();
}

FReply UThalassaHudSlotWidget::NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && bPressed)
	{
		bPressed = false;
		if (View.bClickable)
		{
			if (UThalassaHudWidget* Hud = HudOwner.Get())
			{
				Hud->HandleSlotClicked(*this);
			}
		}
	}
	return FReply::Handled();
}

FReply UThalassaHudSlotWidget::NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && Kind == EThalassaHudSlotKind::Shop && View.bClickable)
	{
		if (UThalassaHudWidget* Hud = HudOwner.Get())
		{
			Hud->HandleShopItemBought(*this);
		}
	}
	return FReply::Handled();
}

void UThalassaHudSlotWidget::NativeOnMouseEnter(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	Super::NativeOnMouseEnter(InGeometry, InMouseEvent);
	bHovered = true;
	ApplyHover();
	if (UThalassaHudWidget* Hud = HudOwner.Get())
	{
		Hud->HandleSlotHovered(*this, true);
	}
}

void UThalassaHudSlotWidget::NativeOnMouseLeave(const FPointerEvent& InMouseEvent)
{
	Super::NativeOnMouseLeave(InMouseEvent);
	bHovered = false;
	bPressed = false;
	ApplyHover();
	if (UThalassaHudWidget* Hud = HudOwner.Get())
	{
		Hud->HandleSlotHovered(*this, false);
	}
}

void UThalassaHudSlotWidget::NativeOnDragDetected(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent,
                                                  UDragDropOperation*& OutOperation)
{
	bPressed = false;  // a drag, not a click
	if (!View.bDraggable || !WidgetTree)
	{
		return;
	}
	UDragDropOperation* Operation = NewObject<UDragDropOperation>(this);
	Operation->Payload = this;
	Operation->Pivot = EDragPivot::CenterCenter;
	UImage* Visual = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
	FSlateBrush VisualBrush = Style.Frame;
	if (IconTexture)
	{
		VisualBrush = FSlateBrush();
		VisualBrush.SetResourceObject(IconTexture);
	}
	Visual->SetBrush(ThalassaHudBrushes::Sized(VisualBrush, Style.Size));
	Visual->SetRenderOpacity(0.8f);
	Operation->DefaultDragVisual = Visual;
	OutOperation = Operation;
}

void UThalassaHudSlotWidget::NativeOnDragCancelled(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	Super::NativeOnDragCancelled(InDragDropEvent, InOperation);
	if (Kind != EThalassaHudSlotKind::Item || !InOperation || InOperation->Payload != this)
	{
		return;
	}
	if (UThalassaHudWidget* Hud = HudOwner.Get())
	{
		Hud->HandleItemDraggedToWorld(*this, InDragDropEvent.GetScreenSpacePosition());
	}
}

bool UThalassaHudSlotWidget::NativeOnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
                                          UDragDropOperation* InOperation)
{
	const UThalassaHudSlotWidget* From = InOperation ? Cast<UThalassaHudSlotWidget>(InOperation->Payload) : nullptr;
	if (From && From->Kind == EThalassaHudSlotKind::Spellbook && Kind == EThalassaHudSlotKind::Ability)
	{
		if (UThalassaHudWidget* Hud = HudOwner.Get())
		{
			Hud->HandleSpellDropped(*From, *this);  // a book spell onto an ability button: into that slot
		}
		return true;
	}
	if (!From || From == this || From->Kind != EThalassaHudSlotKind::Item || Kind != EThalassaHudSlotKind::Item)
	{
		return false;
	}
	if (UThalassaHudWidget* Hud = HudOwner.Get())
	{
		Hud->HandleItemDropped(*From, *this);
	}
	return true;
}
