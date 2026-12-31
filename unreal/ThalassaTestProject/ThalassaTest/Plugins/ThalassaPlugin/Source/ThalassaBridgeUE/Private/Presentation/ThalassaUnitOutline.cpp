#include "Presentation/ThalassaUnitOutline.h"

#include "Components/PostProcessComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

#include "Core/ThalassaLog.h"
#include "Presentation/ThalassaUnitActor.h"

const FName AThalassaUnitOutline::ColorParameterName(TEXT("OutlineColor"));
const FName AThalassaUnitOutline::StencilParameterName(TEXT("OutlineStencil"));
const FName AThalassaUnitOutline::WidthParameterName(TEXT("OutlineWidth"));
const FName AThalassaUnitOutline::RectParameterName(TEXT("OutlineRect"));

namespace ThalassaOutline
{
	// r.CustomDepth: 3 = enabled with stencil (the only mode with a stencil to read).
	constexpr int32 kCustomDepthWithStencil = 3;
	// Extra screen box margin (viewport pixels) beyond the glow: the box is projected during the player tick, before
	// the camera and the units take this frame's last step, so a panning camera or a fast unit must not cut the glow.
	constexpr double kRectSlackPixels = 32.0;

	FLinearColor ViewportRect(TConstArrayView<FVector2D> ScreenPoints, bool bAllProjected, const FVector2D& ViewportSize,
	                          double MarginPixels)
	{
		const FLinearColor Whole(0.0f, 0.0f, 1.0f, 1.0f);
		if (!bAllProjected || ScreenPoints.Num() == 0 || ViewportSize.X <= 0.0 || ViewportSize.Y <= 0.0)
		{
			return Whole;
		}
		FBox2D Box(ForceInit);
		for (const FVector2D& Point : ScreenPoints)
		{
			Box += Point;
		}
		Box = Box.ExpandBy(FMath::Max(MarginPixels, 0.0));
		const auto ToUv = [](double Pixels, double Size) { return static_cast<float>(FMath::Clamp(Pixels / Size, 0.0, 1.0)); };
		return FLinearColor(ToUv(Box.Min.X, ViewportSize.X), ToUv(Box.Min.Y, ViewportSize.Y), ToUv(Box.Max.X, ViewportSize.X),
		                    ToUv(Box.Max.Y, ViewportSize.Y));
	}
}

AThalassaUnitOutline::AThalassaUnitOutline()
{
	PrimaryActorTick.bCanEverTick = false;  // driven by the player controller
	SetCanBeDamaged(false);

	PostProcess = CreateDefaultSubobject<UPostProcessComponent>(TEXT("PostProcess"));
	SetRootComponent(PostProcess);
	PostProcess->bUnbound = true;   // wherever the camera is
	PostProcess->bEnabled = false;  // until something is outlined

	// Your team glows green (own and allied units alike), enemies red: a little more saturated than the minimap's
	// colors, as the glow is laid over the scene.
	OutlineColors.Own = FLinearColor(0.15f, 1.0f, 0.2f);
	OutlineColors.Ally = OutlineColors.Own;
	OutlineColors.Enemy = FLinearColor(1.0f, 0.12f, 0.08f);
}

void AThalassaUnitOutline::PrepareMaterial()
{
	if (Material || !OutlineMaterial)
	{
		return;
	}
	Material = UMaterialInstanceDynamic::Create(OutlineMaterial, this);
	Material->SetScalarParameterValue(StencilParameterName, static_cast<float>(kStencilValue));
	PostProcess->Settings.WeightedBlendables.Array.Add(FWeightedBlendable(1.0f, Material));
}

void AThalassaUnitOutline::CheckCustomDepthStencil()
{
	if (bCheckedCustomDepth)
	{
		return;
	}
	bCheckedCustomDepth = true;
	const IConsoleVariable* CustomDepth = IConsoleManager::Get().FindConsoleVariable(TEXT("r.CustomDepth"));
	if (CustomDepth && CustomDepth->GetInt() != ThalassaOutline::kCustomDepthWithStencil)
	{
		UE_LOG(LogThalassa, Warning,
		       TEXT("r.CustomDepth is %d: the unit outline needs the custom depth pass with stencil (Project Settings > "
		            "Rendering > Custom Depth-Stencil Pass = Enabled with Stencil, r.CustomDepth=3)"),
		       CustomDepth->GetInt());
	}
}

void AThalassaUnitOutline::ShowOutline(AThalassaUnitActor& Unit, EThalassaViewerRelation Relation, int32 Team,
                                       const APlayerController& Viewer)
{
	AThalassaUnitActor* Previous = OutlinedUnit.Get();
	if (Previous != &Unit)
	{
		if (Previous)
		{
			Previous->SetOutlined(false, kStencilValue);
		}
		Unit.SetOutlined(true, kStencilValue);
		OutlinedUnit = &Unit;
		CheckCustomDepthStencil();
		UE_LOG(LogThalassa, Verbose, TEXT("Outline: %s (relation %d)"), *Unit.GetName(), static_cast<int32>(Relation));
	}
	OutlineColor = OutlineColors.Choose(Relation, Team);

	// The screen box: the projected corners of the outlined meshes' bounds, widened by the glow.
	const FBox Bounds = Unit.GetOutlineBounds();
	TArray<FVector2D, TInlineAllocator<8>> Corners;
	bool bAllProjected = Bounds.IsValid != 0;
	if (bAllProjected)
	{
		FVector Points[8];
		Bounds.GetVertices(Points);
		for (const FVector& Point : Points)
		{
			FVector2D Screen;
			bAllProjected &= Viewer.ProjectWorldLocationToScreen(Point, Screen, /*bPlayerViewportRelative=*/false);
			Corners.Add(Screen);
		}
	}
	int32 Width = 0;
	int32 Height = 0;
	Viewer.GetViewportSize(Width, Height);
	OutlineRect = ThalassaOutline::ViewportRect(Corners, bAllProjected, FVector2D(Width, Height),
	                                            static_cast<double>(GlowWidthPixels) + ThalassaOutline::kRectSlackPixels);

	PrepareMaterial();
	if (Material)
	{
		Material->SetVectorParameterValue(ColorParameterName, OutlineColor);
		Material->SetScalarParameterValue(WidthParameterName, GlowWidthPixels);
		Material->SetVectorParameterValue(RectParameterName, OutlineRect);
	}
	PostProcess->bEnabled = Material != nullptr;
}

void AThalassaUnitOutline::HideOutline()
{
	if (AThalassaUnitActor* Previous = OutlinedUnit.Get())
	{
		Previous->SetOutlined(false, kStencilValue);
		UE_LOG(LogThalassa, Verbose, TEXT("Outline: none (was %s)"), *Previous->GetName());
	}
	OutlinedUnit.Reset();
	PostProcess->bEnabled = false;
}

void AThalassaUnitOutline::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	HideOutline();  // the unit actor may outlive this one (its meshes would keep drawing into custom depth)
	Super::EndPlay(EndPlayReason);
}
