#include "Presentation/ThalassaFogOfWar.h"

#include "Components/PostProcessComponent.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TextureResource.h"

#include "Core/ThalassaSimQueries.h"
#include "Core/ThalassaSimSource.h"
#include "Core/ThalassaStats.h"
#include "thalassa/bridge/coordinate_conversion.hpp"
#include "thalassa/sim/sim_world.hpp"
#include "thalassa/sim/vision.hpp"

DECLARE_CYCLE_STAT(TEXT("Fog of war update"), STAT_ThalassaFogOfWar, STATGROUP_Thalassa);

const FName AThalassaFogOfWar::TextureParameterName(TEXT("FogTexture"));
const FName AThalassaFogOfWar::WorldBoxParameterName(TEXT("FogWorldBox"));

namespace ThalassaFog
{
	FBox2D GetVisionGridBounds(const thalassa::sim::VisionGridView& Grid)
	{
		using thalassa::bridge::meters_to_unreal_units;
		const double MinX = meters_to_unreal_units(Grid.origin_x);
		const double MaxX = meters_to_unreal_units(Grid.origin_x + Grid.cell_size * Grid.width);
		// Thalassa Y is Unreal -Y: the grid's Y range flips.
		const double MinY = -meters_to_unreal_units(Grid.origin_y + Grid.cell_size * Grid.height);
		const double MaxY = -meters_to_unreal_units(Grid.origin_y);
		return FBox2D(FVector2D(MinX, MinY), FVector2D(MaxX, MaxY));
	}

	void RasterizeVisionGrid(const thalassa::sim::VisionGridView& Grid, TArray<uint8>& OutPixels, int32& OutWidth,
	                         int32& OutHeight)
	{
		// Column c = grid row (height - 1 - c) (Unreal Y grows as Thalassa Y shrinks); row r = grid column
		// (width - 1 - r) (row 0 is the largest X, the top of the minimap).
		OutWidth = Grid.height;
		OutHeight = Grid.width;
		OutPixels.SetNumUninitialized(OutWidth * OutHeight);
		const uint8* Cells = Grid.cells.data();
		for (int32 Row = 0; Row < OutHeight; ++Row)
		{
			const int32 CellX = Grid.width - 1 - Row;
			uint8* Out = OutPixels.GetData() + static_cast<int64>(Row) * OutWidth;
			for (int32 Col = 0; Col < OutWidth; ++Col)
			{
				const int32 CellY = Grid.height - 1 - Col;
				Out[Col] = Cells[static_cast<int64>(CellY) * Grid.width + CellX] != 0 ? 255 : 0;
			}
		}
	}

	// One box blur along a line of N values Stride apart (running sum; outside the line counts as 0).
	void BoxBlurLine(const uint8* In, uint8* Out, int32 N, int64 Stride, int32 Radius)
	{
		const int32 Window = 2 * Radius + 1;
		int32 Sum = 0;
		for (int32 I = 0; I < FMath::Min(Radius, N); ++I)
		{
			Sum += In[I * Stride];
		}
		for (int32 X = 0; X < N; ++X)
		{
			if (X + Radius < N)
			{
				Sum += In[(X + Radius) * Stride];
			}
			Out[X * Stride] = static_cast<uint8>((Sum + Window / 2) / Window);
			if (X - Radius >= 0)
			{
				Sum -= In[(X - Radius) * Stride];
			}
		}
	}

	void BlurImage(TArray<uint8>& Pixels, int32 Width, int32 Height, int32 Radius, TArray<uint8>& Scratch)
	{
		check(Pixels.Num() == Width * Height);
		if (Radius <= 0 || Pixels.Num() == 0)
		{
			return;
		}
		Scratch.SetNumUninitialized(Pixels.Num(), EAllowShrinking::No);
		uint8* Image = Pixels.GetData();
		uint8* Temp = Scratch.GetData();
		for (int32 Pass = 0; Pass < 2; ++Pass)  // two box blurs: a tent-shaped falloff, no visible band edges
		{
			for (int32 Row = 0; Row < Height; ++Row)
			{
				const int64 Offset = static_cast<int64>(Row) * Width;
				BoxBlurLine(Image + Offset, Temp + Offset, Width, 1, Radius);
			}
			for (int32 Col = 0; Col < Width; ++Col)
			{
				BoxBlurLine(Temp + Col, Image + Col, Height, Width, Radius);
			}
		}
	}

	bool FadeTowards(TArray<float>& Current, const TArray<uint8>& Target, float Alpha)
	{
		check(Current.Num() == Target.Num());
		bool bMoving = false;
		float* Out = Current.GetData();
		const uint8* Goal = Target.GetData();
		for (int32 I = 0, N = Current.Num(); I < N; ++I)
		{
			const float To = static_cast<float>(Goal[I]);
			if (Out[I] == To)
			{
				continue;
			}
			const float Value = Out[I] + (To - Out[I]) * Alpha;
			if (FMath::Abs(To - Value) <= 1.0f)
			{
				Out[I] = To;  // what is left is less than one level of the texture: done
				continue;
			}
			Out[I] = Value;
			bMoving = true;
		}
		return bMoving;
	}
}

AThalassaFogOfWar::AThalassaFogOfWar()
{
	PrimaryActorTick.bCanEverTick = false;  // updated by the presenter
	SetCanBeDamaged(false);

	PostProcess = CreateDefaultSubobject<UPostProcessComponent>(TEXT("PostProcess"));
	SetRootComponent(PostProcess);
	PostProcess->bUnbound = true;   // the whole level, wherever the camera is
	PostProcess->bEnabled = false;  // until there is fog to draw
}

UTexture2D* AThalassaFogOfWar::GetFogTexture() const
{
	return bShown ? Texture.Get() : nullptr;
}

FBox2D AThalassaFogOfWar::GetFogWorldBounds() const
{
	return bShown ? Bounds : FBox2D(ForceInit);
}

float AThalassaFogOfWar::GetVisibilityAt(const FVector& Location) const
{
	if (!bShown)
	{
		return 1.0f;
	}
	// Minimap orientation: columns along +Y, rows along -X.
	const FVector2D Size = Bounds.GetSize();
	const int32 Col = FMath::FloorToInt32((Location.Y - Bounds.Min.Y) / Size.Y * Width);
	const int32 Row = FMath::FloorToInt32((Bounds.Max.X - Location.X) / Size.X * Height);
	if (Col < 0 || Col >= Width || Row < 0 || Row >= Height)
	{
		return 0.0f;
	}
	return Current[Row * Width + Col] / 255.0f;
}

void AThalassaFogOfWar::SnapToTarget()
{
	Current.SetNumUninitialized(Target.Num(), EAllowShrinking::No);
	for (int32 I = 0, N = Target.Num(); I < N; ++I)
	{
		Current[I] = static_cast<float>(Target[I]);
	}
	bFading = false;
}

bool AThalassaFogOfWar::UpdateFog(const IThalassaSimSource* Source, double NowSeconds)
{
	const thalassa::sim::SimWorld* Sim = Source ? Source->GetPresentedSim() : nullptr;
	const int32 VisionTeam = Source ? Source->GetVisionTeam() : ThalassaSimQueries::kVisionAll;
	if (!Sim || VisionTeam < 0 || !ThalassaSimQueries::IsFogActive(Sim))
	{
		HideFog();
		return false;
	}
	const uint64 SimTick = Sim->ticks_simulated();
	const bool bViewChanged = !bShown || Sim != LastSim || VisionTeam != LastVisionTeam;
	const bool bTickChanged = SimTick != LastSimTick;
	// The picture changes only with the simulation, the view or while fading (moving units: nearly always). Optionally at
	// most MaxUpdatesPerSecond times per second; several ticks between two updates are folded into one rebuild.
	if (!bViewChanged && !bTickChanged && !bFading)
	{
		return false;
	}
	if (!bViewChanged && MaxUpdatesPerSecond > 0.0f &&
	    NowSeconds - LastUploadSeconds < 1.0 / static_cast<double>(MaxUpdatesPerSecond))
	{
		return false;
	}
	SCOPE_CYCLE_COUNTER(STAT_ThalassaFogOfWar);
	if (bViewChanged || bTickChanged)
	{
		const int32 OldWidth = Width;
		const int32 OldHeight = Height;
		const FBox2D OldBounds = Bounds;
		if (!RebuildTarget(*Source, VisionTeam))
		{
			HideFog();
			return false;
		}
		LastSim = Sim;
		LastSimTick = SimTick;
		LastVisionTeam = VisionTeam;
		const bool bResized = Width != OldWidth || Height != OldHeight || !Texture || !(Bounds == OldBounds);
		if (bResized)
		{
			PrepareTexture();
		}
		if (bViewChanged || bResized)
		{
			// Another view (or a new map): show it at once, no fade from the old picture.
			SnapToTarget();
			bShown = true;
			PostProcess->bEnabled = Material != nullptr;
			LastFadeSeconds = NowSeconds;
			Upload(NowSeconds);
			return true;
		}
		if (!bFading)
		{
			LastFadeSeconds = NowSeconds;  // a fade starts now, not when the last one ended
		}
		bFading = true;
	}
	// Every cell eases towards its target (exponentially: 95 % of the way after FadeSeconds). The simulation's vision
	// jumps by whole cells as units walk; easing every frame turns those jumps into a gliding edge.
	const double Elapsed = NowSeconds - LastFadeSeconds;
	if (Elapsed <= 0.0)
	{
		return false;
	}
	LastFadeSeconds = NowSeconds;
	const float Alpha = FadeSeconds > 0.0f
		? static_cast<float>(1.0 - FMath::Exp(-3.0 * Elapsed / static_cast<double>(FadeSeconds)))
		: 1.0f;
	bFading = ThalassaFog::FadeTowards(Current, Target, Alpha);
	Upload(NowSeconds);
	return true;
}

bool AThalassaFogOfWar::RebuildTarget(const IThalassaSimSource& Source, int32 VisionTeam)
{
	const thalassa::sim::Vision& Vision = Source.GetPresentedSim()->vision();
	std::optional<thalassa::sim::VisionGridView> Grid = Vision.grid(VisionTeam);
	bool bSeesNothing = false;
	if (!Grid)
	{
		// The team has no vision source (all its units are dead): everything is fog. Any other team's grid gives the
		// size; all grids cover the same area.
		for (const std::int32_t Other : Vision.teams())
		{
			Grid = Vision.grid(Other);
			if (Grid)
			{
				bSeesNothing = true;
				break;
			}
		}
	}
	if (!Grid)
	{
		return false;
	}
	ThalassaFog::RasterizeVisionGrid(*Grid, Target, Width, Height);
	Bounds = ThalassaFog::GetVisionGridBounds(*Grid);
	if (bSeesNothing)
	{
		FMemory::Memzero(Target.GetData(), Target.Num());
	}
	else
	{
		// Soft edges: the cells' stair steps blurred into a gradient about 2 x EdgeSoftness wide.
		const double CellSize = Bounds.GetSize().X / static_cast<double>(Height);  // rows run along X
		const int32 Radius = CellSize > 0.0 ? FMath::Clamp(FMath::RoundToInt32(EdgeSoftness / CellSize), 0, kMaxBlurRadius) : 0;
		ThalassaFog::BlurImage(Target, Width, Height, Radius, BlurScratch);
	}
	if (Current.Num() != Target.Num())
	{
		SnapToTarget();
	}
	return true;
}

void AThalassaFogOfWar::PrepareTexture()
{
	Texture = UTexture2D::CreateTransient(Width, Height, PF_G8);
	if (Texture)
	{
		Texture->SRGB = false;  // visibility, not a color
		Texture->Filter = TF_Bilinear;  // soft edges between cells
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;
		Texture->UpdateResource();
	}
	if (FogMaterial && !Material)
	{
		Material = UMaterialInstanceDynamic::Create(FogMaterial, this);
		PostProcess->Settings.WeightedBlendables.Array.Add(FWeightedBlendable(1.0f, Material));
	}
	if (Material)
	{
		Material->SetTextureParameterValue(TextureParameterName, Texture);
		Material->SetVectorParameterValue(WorldBoxParameterName,
		                                  FLinearColor(static_cast<float>(Bounds.Min.X), static_cast<float>(Bounds.Min.Y),
		                                               static_cast<float>(Bounds.Max.X), static_cast<float>(Bounds.Max.Y)));
	}
}

void AThalassaFogOfWar::Upload(double NowSeconds)
{
	LastUploadSeconds = NowSeconds;
	// UpdateTextureRegions frees the data only when it has a texture resource to write to: check first.
	FTextureResource* Resource = Texture ? Texture->GetResource() : nullptr;
	if (!Resource || !Resource->GetTexture2DResource() || Current.Num() != Width * Height)
	{
		return;
	}
	// The render thread copies the bytes later: hand it its own copy (rounded to bytes) and the region, freed when it
	// is done.
	uint8* Copy = static_cast<uint8*>(FMemory::Malloc(Current.Num()));
	for (int32 I = 0, N = Current.Num(); I < N; ++I)
	{
		Copy[I] = static_cast<uint8>(Current[I] + 0.5f);  // 0..255 by construction
	}
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, static_cast<uint32>(Width), static_cast<uint32>(Height));
	Texture->UpdateTextureRegions(0, 1, Region, static_cast<uint32>(Width), 1, Copy,
	                              [](uint8* Data, const FUpdateTextureRegion2D* Regions)
	                              {
		                              FMemory::Free(Data);
		                              delete Regions;
	                              });
}

void AThalassaFogOfWar::HideFog()
{
	bShown = false;
	bFading = false;
	LastSim = nullptr;
	PostProcess->bEnabled = false;
}
