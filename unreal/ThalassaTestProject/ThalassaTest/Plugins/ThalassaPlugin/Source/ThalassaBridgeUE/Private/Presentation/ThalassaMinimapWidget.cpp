#include "Presentation/ThalassaMinimapWidget.h"

#include "Blueprint/GameViewportSubsystem.h"
#include "Blueprint/SlateBlueprintLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/NativeWidgetHost.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Rendering/DrawElements.h"

#include "Core/ThalassaLog.h"
#include "Core/ThalassaSimSource.h"
#include "Core/ThalassaStats.h"
#include "Presentation/SThalassaMinimapView.h"
#include "Presentation/ThalassaCameraPawn.h"
#include "Presentation/ThalassaFogOfWar.h"
#include "Presentation/ThalassaMinimapBackground.h"
#include "Presentation/ThalassaPresenterComponent.h"
#include "Presentation/ThalassaUnitActor.h"
#include "thalassa/sim/nav/nav_world.hpp"
#include "thalassa/sim/sim_world.hpp"

DECLARE_CYCLE_STAT(TEXT("Minimap tick"), STAT_ThalassaMinimapTick, STATGROUP_Thalassa);
DECLARE_CYCLE_STAT(TEXT("Minimap unit refresh"), STAT_ThalassaMinimapUnits, STATGROUP_Thalassa);
DECLARE_CYCLE_STAT(TEXT("Minimap paint"), STAT_ThalassaMinimapPaint, STATGROUP_Thalassa);
DECLARE_CYCLE_STAT(TEXT("Minimap terrain rebuild"), STAT_ThalassaMinimapTerrain, STATGROUP_Thalassa);

namespace
{
	// Icon sizes are for a map square of this many Slate units.
	constexpr double kMinimapIconReferenceSize = 256.0;
	// While the simulation stands still (paused, replay paused) units are re-read only this often, which is enough
	// for selection changes.
	constexpr double kMinimapIdleRefreshSeconds = 0.25;
	// Slate layers per icon draw order: selection, outline, fill.
	constexpr int32 kMinimapLayersPerDrawOrder = 3;
	constexpr int32 kMinimapMaxDrawOrder = 7;
	// Z orders in the minimap's canvas: the painted map, then the element widgets.
	constexpr int32 kMinimapMapZ = 0;
	constexpr int32 kMinimapSelectionZ = 10;
	constexpr int32 kMinimapUnitWidgetZ = 20;
	constexpr int32 kMinimapPingZ = 30;
	constexpr int32 kMinimapBorderZ = 40;
	// A ping ring grows from this fraction of its size to the full size during each pulse.
	constexpr float kMinimapPingStartScale = 0.2f;

	uint64 MinimapEntityKey(const FThalassaEntityHandle& Entity)
	{
		return (static_cast<uint64>(static_cast<uint32>(Entity.Generation)) << 32) | static_cast<uint64>(static_cast<uint32>(Entity.Index));
	}

	// Sizes and moves an element widget in the minimap's canvas: the slot keeps its size, the position is a render
	// translation (no layout pass), each set only when it changed.
	void PlaceMinimapElement(UThalassaMinimapElementWidget& Element, const FVector2D& TopLeft, const FVector2D& ElementSize)
	{
		if (UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(Element.Slot))
		{
			if (!CanvasSlot->GetSize().Equals(ElementSize, 0.01))
			{
				CanvasSlot->SetSize(ElementSize);
			}
		}
		if (!Element.GetRenderTransform().Translation.Equals(TopLeft, 0.01))
		{
			Element.SetRenderTranslation(TopLeft);
		}
	}

	void SetMinimapElementShown(UThalassaMinimapElementWidget& Element, bool bShown)
	{
		const ESlateVisibility Wanted = bShown ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
		if (Element.GetVisibility() != Wanted)
		{
			Element.SetVisibility(Wanted);
		}
	}

	FBox2D MinimapWorldBoxToUV(const FThalassaMinimapProjection& Projection, const FBox2D& World)
	{
		if (!World.bIsValid || !Projection.IsValid())
		{
			return FBox2D(ForceInit);
		}
		return FBox2D(Projection.WorldToUV(FVector(World.Max.X, World.Min.Y, 0.0)),
		              Projection.WorldToUV(FVector(World.Min.X, World.Max.Y, 0.0)));
	}
}

UThalassaMinimapWidget::UThalassaMinimapWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, HeroIcon(FThalassaMinimapIcon::MakeHero())
	, UnitIcon(FThalassaMinimapIcon::MakeUnit())
	, BuildingIcon(FThalassaMinimapIcon::MakeBuilding())
{
	SetVisibilityInternal(ESlateVisibility::Visible);  // takes mouse input (user widgets default to hit-test invisible)
	TerrainBrush.DrawAs = ESlateBrushDrawType::Image;
	BackgroundBrush.DrawAs = ESlateBrushDrawType::Image;
	FogBrush.DrawAs = ESlateBrushDrawType::Image;
}

// --- Layout -------------------------------------------------------------------------------------------------------

void UThalassaMinimapWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (!MinimapLayer && WidgetTree)
	{
		if (WidgetTree->RootWidget)
		{
			UE_LOG(LogThalassa, Warning, TEXT("%s: its designer tree has no Canvas Panel named MinimapLayer: the minimap "
			                                  "has nowhere to draw"), *GetClass()->GetName());
			return;
		}
		// The generated Widget Blueprint has an empty designer tree (UE's Python cannot build one): make the layer here.
		MinimapLayer = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("MinimapLayer"));
		WidgetTree->RootWidget = MinimapLayer;
	}
	if (!MinimapLayer)
	{
		return;
	}
	UNativeWidgetHost* MapHost = WidgetTree->ConstructWidget<UNativeWidgetHost>(UNativeWidgetHost::StaticClass(), TEXT("MinimapMap"));
	MapHost->SetContent(SNew(SThalassaMinimapView, this));
	MapHost->SetVisibility(ESlateVisibility::HitTestInvisible);
	UCanvasPanelSlot* MapSlot = MinimapLayer->AddChildToCanvas(MapHost);
	MapSlot->SetAnchors(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
	MapSlot->SetOffsets(FMargin(0.0f));
	MapSlot->SetZOrder(kMinimapMapZ);
	BorderWidget = CreateElement(BorderWidgetClass, kMinimapBorderZ);
}

void UThalassaMinimapWidget::NativePreConstruct()
{
	Super::NativePreConstruct();
	SetMinimumDesiredSize(FVector2D(Size, Size));  // also sizes it inside other widgets and in the designer preview
}

void UThalassaMinimapWidget::SetMinimapSize(float NewSize)
{
	Size = FMath::Max(32.0f, NewSize);
	SetMinimumDesiredSize(FVector2D(Size, Size));
	ApplyScreenLayout();
}

void UThalassaMinimapWidget::ShowOnPlayerScreen(int32 ZOrder)
{
	if (!IsInViewport())
	{
		AddToPlayerScreen(ZOrder);
	}
	ApplyScreenLayout();
}

void UThalassaMinimapWidget::ApplyScreenLayout()
{
	if (!IsInViewport())
	{
		return;  // placed inside another widget: its parent decides
	}
	const bool bRight = ScreenCorner == EThalassaMinimapCorner::BottomRight || ScreenCorner == EThalassaMinimapCorner::TopRight;
	const bool bBottom = ScreenCorner == EThalassaMinimapCorner::BottomLeft || ScreenCorner == EThalassaMinimapCorner::BottomRight;
	UGameViewportSubsystem* Viewport = UGameViewportSubsystem::Get();
	if (!Viewport)
	{
		return;
	}
	// The whole slot at once: UUserWidget::SetPositionInViewport / SetDesiredSizeInViewport reset the anchors to the
	// top-left corner (UE 5.8), which put a bottom-anchored minimap above the screen.
	const float AnchorX = bRight ? 1.0f : 0.0f;
	const float AnchorY = bBottom ? 1.0f : 0.0f;
	FGameViewportWidgetSlot ViewportSlot = Viewport->GetWidgetSlot(this);
	ViewportSlot.Anchors = FAnchors(AnchorX, AnchorY);
	ViewportSlot.Alignment = FVector2D(AnchorX, AnchorY);
	ViewportSlot.Offsets = FMargin(bRight ? -ScreenMargin : ScreenMargin, bBottom ? -ScreenMargin : ScreenMargin, Size, Size);
	Viewport->SetWidgetSlot(this, ViewportSlot);
}

bool UThalassaMinimapWidget::GetViewportPixelRect(FBox2D& OutRect)
{
	const FGeometry& Geometry = GetCachedGeometry();
	if (Geometry.GetLocalSize().IsNearlyZero())
	{
		return false;
	}
	FVector2D PixelMin, PixelMax, ViewportPosition;
	USlateBlueprintLibrary::LocalToViewport(this, Geometry, FVector2D::ZeroVector, PixelMin, ViewportPosition);
	USlateBlueprintLibrary::LocalToViewport(this, Geometry, Geometry.GetLocalSize(), PixelMax, ViewportPosition);
	OutRect = FBox2D(PixelMin, PixelMax);
	return true;
}

// --- Data ---------------------------------------------------------------------------------------------------------

const FThalassaMinimapProjection& UThalassaMinimapWidget::RefreshProjection()
{
	return RefreshProjectionFor(ThalassaSimSource::FindActiveSim(GetWorld()));
}

const FThalassaMinimapProjection& UThalassaMinimapWidget::RefreshProjectionFor(const thalassa::sim::SimWorld* Sim)
{
	const uint64 NavHash = Sim ? Sim->nav_hash() : 0;
	if (!bBoundsResolved || NavHash != BoundsNavHash)
	{
		ResolvedBounds = ThalassaMinimap::ResolveWorldBounds(GetWorld(), Sim, BoundsTag, FallbackWorldBounds, BoundsSource);
		Projection = FThalassaMinimapProjection::FromBounds(ResolvedBounds);
		// Without a nav map the walkable color goes over the level's tagged bounds (not over the fallback box, a guess).
		PlayableUV = BoundsSource == ThalassaMinimap::EBoundsSource::TaggedActors
			? MinimapWorldBoxToUV(Projection, ResolvedBounds) : FBox2D(ForceInit);
		const AThalassaMinimapBackground* Painted = AThalassaMinimapBackground::FindInWorld(GetWorld());
		BackgroundImage = Painted ? Painted->Image.Get() : nullptr;
		BackgroundUV = Painted ? MinimapWorldBoxToUV(Projection, Painted->GetWorldBox()) : FBox2D(ForceInit);
		BackgroundBrush.SetResourceObject(BackgroundImage);
		BackgroundBrush.ImageSize = BackgroundImage ? FVector2D(BackgroundImage->GetSizeX(), BackgroundImage->GetSizeY()) : FVector2D::ZeroVector;
		BoundsNavHash = NavHash;
		bBoundsResolved = true;
	}
	return Projection;
}

void UThalassaMinimapWidget::RefreshTerrain(const thalassa::sim::SimWorld* Sim)
{
	const thalassa::sim::nav::NavWorld* Nav = Sim ? Sim->nav_world() : nullptr;
	if (!Nav)
	{
		TerrainTexture = nullptr;
		TerrainBrush.SetResourceObject(nullptr);
		TerrainNavHash = 0;
		return;
	}
	// The working grid of the smallest size class: terrain plus dynamic obstacles / buildings, without the unit-size
	// margin. It changes when obstacles do (revision).
	if (TerrainTexture && TerrainNavHash == Nav->map().hash() && TerrainNavRevision == Nav->revision())
	{
		return;
	}
	SCOPE_CYCLE_COUNTER(STAT_ThalassaMinimapTerrain);
	// A mask (blocked = opaque white, walkable = transparent), tinted when drawn: a texture's own colors come out
	// darker on screen (verified in a window: an sRGB (28, 58, 32) showed as (8, 24, 10)), while white times a linear
	// tint gives exactly the tint, like every other minimap color. Style changes also apply without a rebuild.
	const thalassa::sim::nav::NavGrid& Grid = Nav->grid(0);
	TArray<FColor> Pixels;
	int32 Width = 0;
	int32 Height = 0;
	ThalassaMinimap::RasterizeNavGrid(Grid, FColor(0, 0, 0, 0), FColor::White, Pixels, Width, Height);
	const TConstArrayView64<uint8> Bytes(reinterpret_cast<const uint8*>(Pixels.GetData()),
	                                     static_cast<int64>(Pixels.Num()) * static_cast<int64>(sizeof(FColor)));
	TerrainTexture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8, NAME_None, Bytes);
	if (TerrainTexture)
	{
		TerrainTexture->Filter = TF_Nearest;  // crisp cells, no blur across walls
		TerrainTexture->UpdateResource();
	}
	TerrainBrush.SetResourceObject(TerrainTexture);
	TerrainBrush.ImageSize = FVector2D(Width, Height);
	TerrainUV = MinimapWorldBoxToUV(Projection, ThalassaMinimap::GetNavGridBounds(Grid));
	TerrainNavHash = Nav->map().hash();
	TerrainNavRevision = Nav->revision();
}

bool UThalassaMinimapWidget::RefreshFog()
{
	const UThalassaPresenterComponent* Presenter = UThalassaPresenterComponent::FindInWorld(GetWorld());
	return RefreshFogFrom(Presenter ? Presenter->GetFogOfWar() : nullptr);
}

bool UThalassaMinimapWidget::RefreshFogFrom(const AThalassaFogOfWar* FogOfWar)
{
	UTexture2D* Texture = FogOfWar ? FogOfWar->GetFogTexture() : nullptr;
	if (!Texture || !FogMaterial || !Projection.IsValid())
	{
		FogUV = FBox2D(ForceInit);
		return false;
	}
	if (!FogMaterialInstance)
	{
		FogMaterialInstance = UMaterialInstanceDynamic::Create(FogMaterial, this);
		FogBrush.SetResourceObject(FogMaterialInstance);
	}
	if (FogTextureSet != TObjectKey<UTexture2D>(Texture))  // the fog actor makes a new texture only for a new map
	{
		FogMaterialInstance->SetTextureParameterValue(AThalassaFogOfWar::TextureParameterName, Texture);
		FogTextureSet = Texture;
	}
	FogUV = MinimapWorldBoxToUV(Projection, FogOfWar->GetFogWorldBounds());
	return FogUV.bIsValid;
}

bool UThalassaMinimapWidget::RefreshUnits(double NowSeconds)
{
	const IThalassaSimSource* Source = ThalassaSimSource::FindActive(GetWorld());
	RefreshProjectionFor(Source ? Source->GetPresentedSim() : nullptr);
	return RefreshUnitsFrom(Source, NowSeconds);
}

bool UThalassaMinimapWidget::RefreshUnitsFrom(const IThalassaSimSource* Source, double NowSeconds)
{
	const thalassa::sim::SimWorld* Sim = Source ? Source->GetPresentedSim() : nullptr;
	const uint64 SimTick = Sim ? Sim->ticks_simulated() : 0;
	const double Since = NowSeconds - LastUnitRefreshSeconds;
	const double Interval = UnitRefreshRate > 0.0f ? 1.0 / static_cast<double>(UnitRefreshRate) : 0.0;
	const int32 VisionTeam = Source ? Source->GetVisionTeam() : ThalassaSimQueries::kVisionAll;
	if (LastUnitRefreshSeconds >= 0.0 && Sim == LastSim && VisionTeam == LastVisionTeam &&
	    (Since < Interval || (SimTick == LastSimTick && Since < kMinimapIdleRefreshSeconds)))
	{
		return false;
	}
	SCOPE_CYCLE_COUNTER(STAT_ThalassaMinimapUnits);
	LastUnitRefreshSeconds = NowSeconds;
	LastSim = Sim;
	LastSimTick = SimTick;
	LastVisionTeam = VisionTeam;
	Blips.Reset();
	ActorIcons.Reset();
	ActorIconSources.Reset();
	++RefreshStamp;
	ThalassaSimQueries::GetUnitMarkers(Sim, VisionTeam, Markers);  // fog of war: only what the view's team sees
	const bool bCanPlace = Sim && Projection.IsValid();
	const int32 ViewerPlayer = Source ? Source->GetViewerPlayerId() : -1;
	const int32 ViewerTeam = Source ? Source->GetViewerTeam() : -1;
	const UThalassaPresenterComponent* Presenter = UThalassaPresenterComponent::FindInWorld(GetWorld());
	for (const FThalassaUnitMarker& Marker : Markers)
	{
		if (!bCanPlace)
		{
			break;
		}
		const FVector2D UV = Projection.WorldToUV(Marker.Location);
		if (UV.X < 0.0 || UV.X > 1.0 || UV.Y < 0.0 || UV.Y > 1.0)
		{
			continue;
		}
		const AThalassaUnitActor* Actor = Presenter ? Presenter->FindActor(Marker.Entity) : nullptr;
		const UThalassaMinimapIconComponent* ActorIcon = Actor ? Actor->GetMinimapIcon() : nullptr;
		int32 IconIndex = kUnitIconIndex;
		if (ActorIcon)
		{
			if (!ActorIcon->bShowOnMinimap)
			{
				continue;
			}
			IconIndex = AddActorIcon(*ActorIcon);
		}
		else if (Marker.Kind == EThalassaUnitKind::Hero)
		{
			IconIndex = kHeroIconIndex;
		}
		else if (Marker.bIsObstacle || Marker.Kind == EThalassaUnitKind::Building)
		{
			IconIndex = kBuildingIconIndex;
		}

		FThalassaMinimapBlip& Blip = Blips.AddDefaulted_GetRef();
		Blip.UV = FVector2f(UV);
		Blip.Entity = Marker.Entity;
		Blip.Icon = IconIndex;
		Blip.bSelected = Actor && Actor->IsSelected();
		const FThalassaMinimapIcon& Icon = GetBlipIcon(Blip);
		const FLinearColor Relation = Style.Relations.Choose(
			ThalassaSimQueries::GetViewerRelation(Marker.OwnerPlayer, Marker.Team, ViewerPlayer, ViewerTeam), Marker.Team);
		const FLinearColor BrushTint = Icon.Brush.TintColor.GetSpecifiedColor();
		Blip.Fill = Icon.bTintByRelation ? BrushTint * Relation : BrushTint;
		Blip.Outline = Icon.bOutlineByRelation ? Relation : Icon.OutlineColor;

		// A widget of its own: the actor's icon component decides, else heroes get HeroWidgetClass.
		const TSubclassOf<UThalassaMinimapElementWidget> IconClass = ActorIcon && ActorIcon->IconWidgetClass
			? ActorIcon->IconWidgetClass
			: (Marker.Kind == EThalassaUnitKind::Hero ? HeroWidgetClass : nullptr);
		if (IconClass && MinimapLayer)
		{
			const TSubclassOf<UThalassaMinimapElementWidget> SelectionClass =
				ActorIcon && ActorIcon->SelectionWidgetClass ? ActorIcon->SelectionWidgetClass : SelectionWidgetClass;
			SyncUnitWidgets(Marker.Entity, Blip.UV, Actor ? Actor->Portrait.Get() : nullptr, IconClass, SelectionClass,
			                Relation, Blip.bSelected);
			Blip.bWidget = true;
		}
	}
	// Units gone (or off the map): their widgets go.
	for (auto It = UnitWidgets.CreateIterator(); It; ++It)
	{
		if (It->Value.RefreshStamp != RefreshStamp)
		{
			RemoveElement(It->Value.Icon);
			RemoveElement(It->Value.Selection);
			It.RemoveCurrent();
		}
	}
	return true;
}

void UThalassaMinimapWidget::SyncUnitWidgets(const FThalassaEntityHandle& Entity, const FVector2f& UV, UTexture2D* Portrait,
                                             TSubclassOf<UThalassaMinimapElementWidget> IconClass,
                                             TSubclassOf<UThalassaMinimapElementWidget> SelectionClass,
                                             const FLinearColor& Relation, bool bSelected)
{
	FThalassaMinimapUnitWidgets& Widgets = UnitWidgets.FindOrAdd(MinimapEntityKey(Entity));
	if (!Widgets.Icon || Widgets.Icon->GetClass() != IconClass.Get())
	{
		RemoveElement(Widgets.Icon);
		Widgets.Icon = CreateElement(IconClass, kMinimapUnitWidgetZ);
	}
	if (Widgets.Selection ? Widgets.Selection->GetClass() != SelectionClass.Get() : SelectionClass.Get() != nullptr)
	{
		RemoveElement(Widgets.Selection);
		Widgets.Selection = CreateElement(SelectionClass, kMinimapSelectionZ);
	}
	Widgets.UV = UV;
	Widgets.RefreshStamp = RefreshStamp;
	if (Widgets.Icon)
	{
		Widgets.Icon->SetMinimapState(Entity, Relation, bSelected, Portrait);
	}
	if (Widgets.Selection)
	{
		Widgets.Selection->SetMinimapState(Entity, Relation, bSelected);
	}
}

UThalassaMinimapElementWidget* UThalassaMinimapWidget::CreateElement(TSubclassOf<UThalassaMinimapElementWidget> Class, int32 ZOrder)
{
	if (!Class || !MinimapLayer)
	{
		return nullptr;
	}
	UThalassaMinimapElementWidget* Element = CreateWidget<UThalassaMinimapElementWidget>(this, Class);
	if (!Element)
	{
		return nullptr;
	}
	UCanvasPanelSlot* ElementSlot = MinimapLayer->AddChildToCanvas(Element);
	ElementSlot->SetAnchors(FAnchors(0.0f, 0.0f));
	ElementSlot->SetAlignment(FVector2D::ZeroVector);
	ElementSlot->SetPosition(FVector2D::ZeroVector);  // placed by render translation (UpdateElements)
	ElementSlot->SetZOrder(ZOrder);
	Element->SetVisibility(ESlateVisibility::Collapsed);  // until UpdateElements has placed it
	return Element;
}

void UThalassaMinimapWidget::RemoveElement(TObjectPtr<UThalassaMinimapElementWidget>& Element)
{
	if (Element)
	{
		Element->RemoveFromParent();
		Element = nullptr;
	}
}

UThalassaMinimapElementWidget* UThalassaMinimapWidget::FindUnitWidget(const FThalassaEntityHandle& Entity) const
{
	const FThalassaMinimapUnitWidgets* Widgets = UnitWidgets.Find(MinimapEntityKey(Entity));
	return Widgets ? Widgets->Icon.Get() : nullptr;
}

UThalassaMinimapElementWidget* UThalassaMinimapWidget::FindSelectionWidget(const FThalassaEntityHandle& Entity) const
{
	const FThalassaMinimapUnitWidgets* Widgets = UnitWidgets.Find(MinimapEntityKey(Entity));
	return Widgets ? Widgets->Selection.Get() : nullptr;
}

void UThalassaMinimapWidget::AddPing(FVector WorldLocation)
{
	WorldLocation.Z = 0.0;
	if (Pings.Num() >= FMath::Max(1, MaxPings))
	{
		RemoveElement(Pings[0].Widget);
		Pings.RemoveAt(0);
	}
	FThalassaMinimapPing& Ping = Pings.AddDefaulted_GetRef();
	Ping.World = WorldLocation;
	Ping.StartSeconds = FPlatformTime::Seconds();
	Ping.Widget = CreateElement(PingWidgetClass, kMinimapPingZ);
	OnPing(WorldLocation);
	OnPingAdded.Broadcast(WorldLocation);
}

void UThalassaMinimapWidget::UpdateElements(double NowSeconds, const FVector2D& LocalSize)
{
	// Pings end after PingDurationSeconds, also when nothing can be drawn.
	const double Duration = static_cast<double>(PingDurationSeconds);
	for (int32 I = Pings.Num() - 1; I >= 0; --I)
	{
		if (NowSeconds - Pings[I].StartSeconds >= Duration)
		{
			RemoveElement(Pings[I].Widget);
			Pings.RemoveAt(I);
		}
	}
	const FBox2D Rect = ThalassaMinimap::GetMapRect(LocalSize, MapPadding);
	if (!Rect.bIsValid || !Projection.IsValid())
	{
		return;
	}
	const FVector2D Side = Rect.GetSize();
	const double Scale = Side.X / kMinimapIconReferenceSize;
	const auto ElementSide = [Scale](const UThalassaMinimapElementWidget& Element)
	{
		return FVector2D(static_cast<double>(Element.Size) * Scale);
	};

	for (TPair<uint64, FThalassaMinimapUnitWidgets>& Pair : UnitWidgets)
	{
		const FThalassaMinimapUnitWidgets& Widgets = Pair.Value;
		const FVector2D Center = Rect.Min + FVector2D(Widgets.UV) * Side;
		if (UThalassaMinimapElementWidget* Icon = Widgets.Icon)
		{
			const FVector2D IconSize = ElementSide(*Icon);
			PlaceMinimapElement(*Icon, Center - IconSize * 0.5, IconSize);
			SetMinimapElementShown(*Icon, true);
		}
		if (UThalassaMinimapElementWidget* Selection = Widgets.Selection)
		{
			const FVector2D FrameSize = ElementSide(*Selection);
			PlaceMinimapElement(*Selection, Center - FrameSize * 0.5, FrameSize);
			SetMinimapElementShown(*Selection, Selection->bSelected);
		}
	}

	// Pings: the ring grows over each pulse and fades towards its end; the last pulse also fades the whole ping out.
	const double Pulse = FMath::Max(0.1, static_cast<double>(PingPulseSeconds));
	for (const FThalassaMinimapPing& Ping : Pings)
	{
		UThalassaMinimapElementWidget* Ring = Ping.Widget;
		if (!Ring)
		{
			continue;
		}
		const double Age = NowSeconds - Ping.StartSeconds;
		const float Phase = static_cast<float>(FMath::Fmod(Age, Pulse) / Pulse);
		const float Remaining = static_cast<float>(FMath::Clamp((Duration - Age) / Pulse, 0.0, 1.0));
		// The size grows (not a render scale, which would thin the ring's outline too); a few pings at most, so the
		// layout pass this costs only runs while one is shown.
		const FVector2D RingSize = ElementSide(*Ring) * static_cast<double>(FMath::Lerp(kMinimapPingStartScale, 1.0f, Phase));
		PlaceMinimapElement(*Ring, Rect.Min + Projection.WorldToUV(Ping.World) * Side - RingSize * 0.5, RingSize);
		Ring->SetRenderOpacity((1.0f - Phase) * Remaining);
		SetMinimapElementShown(*Ring, true);
	}

	if (BorderWidget)
	{
		PlaceMinimapElement(*BorderWidget, Rect.Min, Side);
		SetMinimapElementShown(*BorderWidget, true);
	}
}

int32 UThalassaMinimapWidget::AddActorIcon(const UThalassaMinimapIconComponent& Component)
{
	const TObjectKey<UThalassaMinimapIconComponent> Key(&Component);
	int32 Index = ActorIconSources.IndexOfByKey(Key);  // a handful of heroes: a linear search is the fastest
	if (Index == INDEX_NONE)
	{
		Index = ActorIcons.Add(Component.Icon);
		ActorIconSources.Add(Key);
	}
	return kFirstActorIconIndex + Index;
}

const FThalassaMinimapIcon& UThalassaMinimapWidget::GetBlipIcon(const FThalassaMinimapBlip& Blip) const
{
	switch (Blip.Icon)
	{
	case kHeroIconIndex: return HeroIcon;
	case kBuildingIconIndex: return BuildingIcon;
	case kUnitIconIndex: return UnitIcon;
	default: break;
	}
	const int32 ActorIndex = Blip.Icon - kFirstActorIconIndex;
	return ActorIcons.IsValidIndex(ActorIndex) ? ActorIcons[ActorIndex] : UnitIcon;
}

void UThalassaMinimapWidget::RefreshCameraFrame()
{
	CameraFrameUV.Reset();
	const APlayerController* Player = GetOwningPlayer();
	if (!Player || !Projection.IsValid() ||
	    !ThalassaMinimap::GetCameraGroundFootprint(*Player, static_cast<double>(MaxCameraFrameDistance), CameraCorners))
	{
		return;
	}
	for (const FVector& Corner : CameraCorners)
	{
		CameraFrameUV.Add(FVector2f(Projection.WorldToUV(Corner)));
	}
}

void UThalassaMinimapWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	SCOPE_CYCLE_COUNTER(STAT_ThalassaMinimapTick);
	const IThalassaSimSource* Source = ThalassaSimSource::FindActive(GetWorld());
	const thalassa::sim::SimWorld* Sim = Source ? Source->GetPresentedSim() : nullptr;
	RefreshProjectionFor(Sim);
	RefreshTerrain(Sim);
	RefreshFog();
	const double Now = FPlatformTime::Seconds();
	RefreshUnitsFrom(Source, Now);
	RefreshCameraFrame();
	UpdateElements(Now, MyGeometry.GetLocalSize());
}

// --- Drawing ------------------------------------------------------------------------------------------------------

int32 UThalassaMinimapWidget::PaintMap(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements,
                                       int32 LayerId, const FWidgetStyle& InWidgetStyle) const
{
	SCOPE_CYCLE_COUNTER(STAT_ThalassaMinimapPaint);
	const int32 BaseLayer = LayerId + 1;
	const FBox2D Rect = ThalassaMinimap::GetMapRect(AllottedGeometry.GetLocalSize(), MapPadding);
	if (!Rect.bIsValid)
	{
		return BaseLayer;
	}
	const FLinearColor WidgetTint = InWidgetStyle.GetColorAndOpacityTint();
	const FVector2D Side = Rect.GetSize();
	const auto ToLocal = [&Rect, &Side](const FVector2D& UV) { return Rect.Min + UV * Side; };
	const auto DrawBox = [&](int32 Layer, const FVector2D& Min, const FVector2D& BoxSize, const FSlateBrush& Brush,
	                         const FLinearColor& Color)
	{
		FSlateDrawElement::MakeBox(OutDrawElements, Layer,
		                           AllottedGeometry.ToPaintGeometry(FVector2f(BoxSize), FSlateLayoutTransform(FVector2f(Min))),
		                           &Brush, ESlateDrawEffect::None, Color * WidgetTint);
	};
	const auto DrawUVBox = [&](int32 Layer, const FBox2D& UV, const FSlateBrush& Brush, const FLinearColor& Color)
	{
		const FVector2D Min = ToLocal(UV.Min);
		DrawBox(Layer, Min, ToLocal(UV.Max) - Min, Brush, Color);
	};

	// Background, then the playable area: the level's painted minimap if it has one, else (with a nav map) the
	// walkable color over the grid, else the walkable color over the level's tagged bounds; then the nav map's blocked
	// cells (mask) on top.
	DrawBox(BaseLayer, Rect.Min, Side, WhiteBrush, Style.Background);
	const bool bPainted = BackgroundImage && BackgroundUV.bIsValid;
	if (bPainted)
	{
		DrawUVBox(BaseLayer + 1, BackgroundUV, BackgroundBrush, FLinearColor::White);
	}
	if (TerrainTexture && TerrainUV.bIsValid)
	{
		if (!bPainted)
		{
			DrawUVBox(BaseLayer + 1, TerrainUV, WhiteBrush, Style.WalkableTerrain);
		}
		DrawUVBox(BaseLayer + 2, TerrainUV, TerrainBrush, bPainted ? Style.BlockedOnBackground : Style.BlockedTerrain);
	}
	else if (PlayableUV.bIsValid && !bPainted)
	{
		DrawUVBox(BaseLayer + 1, PlayableUV, WhiteBrush, Style.WalkableTerrain);
	}
	// Fog of war over the terrain, under the units (which are only those the view's team sees).
	if (FogUV.bIsValid)
	{
		DrawUVBox(BaseLayer + 3, FogUV, FogBrush, Style.Fog);
	}

	// Units from the last refresh that have no element widget. Each draw order has its own layers (selection,
	// outline, fill), so icons of one look batch together whatever order the units come in, and higher draw orders end
	// up on top.
	const int32 BlipLayer = BaseLayer + 4;
	const double Scale = Side.X / kMinimapIconReferenceSize;
	for (const FThalassaMinimapBlip& Blip : Blips)
	{
		if (Blip.bWidget)
		{
			continue;
		}
		const FThalassaMinimapIcon& Icon = GetBlipIcon(Blip);
		const int32 Layer = BlipLayer + FMath::Clamp(Icon.DrawOrder, 0, kMinimapMaxDrawOrder) * kMinimapLayersPerDrawOrder;
		const FVector2D Center = ToLocal(FVector2D(Blip.UV));
		const double IconSize = static_cast<double>(Icon.Size) * Scale;
		const double Outline = static_cast<double>(Icon.OutlineWidth) * Scale;
		if (Blip.bSelected && Icon.SelectionWidth > 0.0f)
		{
			const double Ring = IconSize + 2.0 * (Outline + static_cast<double>(Icon.SelectionWidth) * Scale);
			DrawBox(Layer, Center - FVector2D(Ring * 0.5), FVector2D(Ring), Icon.Brush, Icon.SelectionColor);
		}
		if (Outline > 0.0)
		{
			const double Outer = IconSize + 2.0 * Outline;
			DrawBox(Layer + 1, Center - FVector2D(Outer * 0.5), FVector2D(Outer), Icon.Brush, Blip.Outline);
		}
		DrawBox(Layer + 2, Center - FVector2D(IconSize * 0.5), FVector2D(IconSize), Icon.Brush, Blip.Fill);
	}

	// The camera's ground footprint (a trapezoid for the tilted perspective camera), clipped to the map square;
	// connected pieces go out as one polyline.
	const int32 OverlayLayer = BlipLayer + (kMinimapMaxDrawOrder + 1) * kMinimapLayersPerDrawOrder;
	TArray<FVector2f> Polyline;
	const auto FlushPolyline = [&]()
	{
		if (Polyline.Num() > 1)
		{
			FSlateDrawElement::MakeLines(OutDrawElements, OverlayLayer, AllottedGeometry.ToPaintGeometry(), MoveTemp(Polyline),
			                             ESlateDrawEffect::None, Style.CameraFrame * WidgetTint, /*bAntialias=*/true,
			                             Style.CameraFrameThickness);
		}
		Polyline.Reset();
	};
	const int32 Corners = CameraFrameUV.Num();
	for (int32 I = 0; I < Corners && Corners > 1; ++I)
	{
		FVector2D A = ToLocal(FVector2D(CameraFrameUV[I]));
		FVector2D B = ToLocal(FVector2D(CameraFrameUV[(I + 1) % Corners]));
		if (!ThalassaMinimap::ClipSegment(Rect, A, B))
		{
			FlushPolyline();
			continue;
		}
		if (Polyline.Num() == 0 || !FVector2D(Polyline.Last()).Equals(A, 0.01))
		{
			FlushPolyline();
			Polyline.Add(FVector2f(A));
		}
		Polyline.Add(FVector2f(B));
	}
	FlushPolyline();
	return OverlayLayer;
}

// --- Input --------------------------------------------------------------------------------------------------------

bool UThalassaMinimapWidget::LocalToWorld(const FVector2D& LocalPoint, const FVector2D& LocalSize, bool bClampToMap,
                                          FVector& OutWorld)
{
	const FBox2D Rect = ThalassaMinimap::GetMapRect(LocalSize, MapPadding);
	if (!Rect.bIsValid || (!bClampToMap && !Rect.IsInsideOrOn(LocalPoint)))
	{
		return false;
	}
	const FThalassaMinimapProjection& Current = RefreshProjection();
	if (!Current.IsValid())
	{
		return false;
	}
	const FVector2D Clamped(FMath::Clamp(LocalPoint.X, Rect.Min.X, Rect.Max.X), FMath::Clamp(LocalPoint.Y, Rect.Min.Y, Rect.Max.Y));
	OutWorld = Current.UVToWorld((Clamped - Rect.Min) / Rect.GetSize());
	return true;
}

bool UThalassaMinimapWidget::IsCursorOverMinimap() const
{
	return bDraggingCamera || IsHovered();
}

bool UThalassaMinimapWidget::GetWorldPointUnderCursor(FVector& OutWorld)
{
	if (!IsCursorOverMinimap() || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	const FGeometry& Geometry = GetCachedGeometry();
	return LocalToWorld(Geometry.AbsoluteToLocal(FSlateApplication::Get().GetCursorPos()), Geometry.GetLocalSize(),
	                    /*bClampToMap=*/false, OutWorld);
}

void UThalassaMinimapWidget::FocusCamera(const FVector& World, bool bSnap) const
{
	if (AThalassaCameraPawn* Camera = Cast<AThalassaCameraPawn>(GetOwningPlayerPawn()))
	{
		Camera->FocusOn(World, bSnap);
	}
}

FReply UThalassaMinimapWidget::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		// Unhandled: the click reaches the player controller, which aims at GetWorldPointUnderCursor (RMB move).
		return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
	}
	FVector World;
	if (LocalToWorld(InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()), InGeometry.GetLocalSize(),
	                 /*bClampToMap=*/false, World))
	{
		if (InMouseEvent.IsAltDown())
		{
			AddPing(World);
			return FReply::Handled();
		}
		bDraggingCamera = true;
		FocusCamera(World, /*bSnap=*/true);
		return FReply::Handled().CaptureMouse(TakeWidget());
	}
	return FReply::Handled();  // on the frame: swallowed, so it does not select or deselect units behind the minimap
}

FReply UThalassaMinimapWidget::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (!bDraggingCamera)
	{
		return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
	}
	FVector World;
	if (LocalToWorld(InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()), InGeometry.GetLocalSize(),
	                 /*bClampToMap=*/true, World))
	{
		FocusCamera(World, /*bSnap=*/true);
	}
	return FReply::Handled();
}

FReply UThalassaMinimapWidget::NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (bDraggingCamera && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bDraggingCamera = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	return Super::NativeOnMouseButtonUp(InGeometry, InMouseEvent);
}

void UThalassaMinimapWidget::NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	bDraggingCamera = false;
	Super::NativeOnMouseCaptureLost(CaptureLostEvent);
}
