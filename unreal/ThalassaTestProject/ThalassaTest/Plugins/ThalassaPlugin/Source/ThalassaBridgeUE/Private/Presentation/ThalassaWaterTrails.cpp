#include "Presentation/ThalassaWaterTrails.h"

#include "CanvasItem.h"
#include "Components/SceneComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Misc/App.h"
#include "TextureResource.h"

#include "Core/ThalassaStats.h"
#include "Presentation/ThalassaPresenterComponent.h"
#include "Presentation/ThalassaUnitActor.h"

DECLARE_CYCLE_STAT(TEXT("Water trails"), STAT_ThalassaWaterTrails, STATGROUP_Thalassa);

AThalassaWaterTrails::AThalassaWaterTrails()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;  // after the presenter moved the unit actors
	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Static);
	SetRootComponent(Root);
}

void AThalassaWaterTrails::BeginPlay()
{
	Super::BeginPlay();
	if (!FApp::CanEverRender() || !TrailTarget || !StampTexture || !GetWorldBox().bIsValid)
	{
		SetActorTickEnabled(false);  // nothing to draw into (dedicated server, -nullrhi) or not set up
		return;
	}
	UKismetRenderingLibrary::ClearRenderTarget2D(this, TrailTarget, FLinearColor::Black);  // no trails of a last session
}

void AThalassaWaterTrails::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (FApp::CanEverRender() && TrailTarget)
	{
		UKismetRenderingLibrary::ClearRenderTarget2D(this, TrailTarget, FLinearColor::Black);  // the editor shows it too
	}
	States.Reset();
	Super::EndPlay(EndPlayReason);
}

void AThalassaWaterTrails::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	SCOPE_CYCLE_COUNTER(STAT_ThalassaWaterTrails);
	++Frame;
	CollectStamps();
	DrawFrame(DeltaSeconds);
}

FBox2D AThalassaWaterTrails::GetWorldBox() const
{
	if (SizeCm.X <= 0.0 || SizeCm.Y <= 0.0)
	{
		return FBox2D(ForceInit);
	}
	const FVector2D Center(GetActorLocation());
	return FBox2D(Center - SizeCm * 0.5, Center + SizeCm * 0.5);
}

FVector2D AThalassaWaterTrails::WorldToTarget(const FBox2D& Box, const FVector2D& TargetSize, const FVector2D& World)
{
	return (World - Box.Min) / Box.GetSize() * TargetSize;
}

float AThalassaWaterTrails::FadeAlpha(float DeltaSeconds, float FadeSeconds)
{
	return DeltaSeconds <= 0.0f ? 0.0f : 1.0f - FMath::Exp(-DeltaSeconds / FMath::Max(FadeSeconds, 0.001f));
}

double AThalassaWaterTrails::PlaceStamps(const FVector2D& From, const FVector2D& To, double Spacing, double Carry,
                                         TArray<FVector2D>& OutCenters)
{
	const double Length = FVector2D::Distance(From, To);
	if (Spacing <= 0.0 || Length <= 0.0)
	{
		return Carry;
	}
	const FVector2D Direction = (To - From) / Length;
	double At = Spacing - Carry;  // the next stamp's distance from From
	for (; At <= Length; At += Spacing)
	{
		OutCenters.Add(From + Direction * At);
	}
	return Length - (At - Spacing);
}

void AThalassaWaterTrails::CollectStamps()
{
	StampCenters.Reset();
	StampRadii.Reset();
	const UThalassaPresenterComponent* Presenter = UThalassaPresenterComponent::FindInWorld(GetWorld());
	if (Presenter)
	{
		Presenter->ForEachVisibleActor([this](AThalassaUnitActor& Actor)
		{
			if (Actor.bIsProjectile || !TrailKinds.Contains(Actor.UnitKind))
			{
				return;
			}
			const FVector2D Location(Actor.GetActorLocation());
			const float Radius = FMath::Clamp(static_cast<float>(Actor.GetSelectionRadius()) * StampRadiusScale,
			                                  MinStampRadiusCm, FMath::Max(MinStampRadiusCm, MaxStampRadiusCm));
			FTrailState& State = States.FindOrAdd(TObjectKey<AThalassaUnitActor>(&Actor));
			const bool bContinuous = State.SeenFrame + 1 == Frame && FVector2D::Distance(State.Last, Location) <= MaxStepCm;
			if (bContinuous)
			{
				State.Carry = PlaceStamps(State.Last, Location, Radius * StampSpacingScale, State.Carry, StampCenters);
				while (StampRadii.Num() < StampCenters.Num())
				{
					StampRadii.Add(Radius);
				}
			}
			else
			{
				State.Carry = 0.0;  // appeared, came out of the fog or jumped: the trail starts here
			}
			State.Last = Location;
			State.SeenFrame = Frame;
		});
	}
	for (auto It = States.CreateIterator(); It; ++It)
	{
		if (It.Value().SeenFrame != Frame)
		{
			It.RemoveCurrent();  // gone or fogged
		}
	}
}

void AThalassaWaterTrails::DrawFrame(float DeltaSeconds)
{
	const float Fade = FadeAlpha(DeltaSeconds, FadeSeconds);
	const FTextureResource* Stamp = StampTexture ? StampTexture->GetResource() : nullptr;
	if (!TrailTarget || !Stamp || (Fade <= 0.0f && StampCenters.IsEmpty()))
	{
		return;
	}
	UCanvas* Canvas = nullptr;
	FVector2D Size = FVector2D::ZeroVector;
	FDrawToRenderTargetContext Context;
	UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(this, TrailTarget, Canvas, Size, Context);
	if (!Canvas)
	{
		return;
	}
	// The fade: black over everything at Fade opacity keeps (1 - Fade) of every trail.
	FCanvasTileItem Fader(FVector2D::ZeroVector, GWhiteTexture, Size, FLinearColor(0.0f, 0.0f, 0.0f, Fade));
	Fader.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Fader);
	const FBox2D Box = GetWorldBox();
	const FVector2D PixelsPerCm = Size / Box.GetSize();
	const FLinearColor Strength(StampStrength, StampStrength, StampStrength, 1.0f);
	for (int32 I = 0; I < StampCenters.Num(); ++I)
	{
		const FVector2D RadiusPx = PixelsPerCm * StampRadii[I];
		const FVector2D Center = WorldToTarget(Box, Size, StampCenters[I]);
		FCanvasTileItem Item(Center - RadiusPx, Stamp, RadiusPx * 2.0, Strength);
		Item.BlendMode = SE_BLEND_Additive;
		Canvas->DrawItem(Item);
	}
	UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(this, Context);
}
