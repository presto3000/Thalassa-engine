#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "ThalassaFogOfWar.generated.h"

class IThalassaSimSource;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPostProcessComponent;
class UTexture2D;
namespace thalassa::sim { struct VisionGridView; }

// The fog of war as an image (docs/fog_of_war.md, stage F2b). Pure functions, shared by AThalassaFogOfWar and tests.
namespace ThalassaFog
{
	// The XY box (Unreal cm) a vision grid covers.
	THALASSABRIDGEUE_API FBox2D GetVisionGridBounds(const thalassa::sim::VisionGridView& Grid);

	// The grid as an image in minimap orientation (like ThalassaMinimap::RasterizeNavGrid: row 0 = largest world X,
	// column 0 = smallest world Y), one byte per cell, row-major: 255 = visible, 0 = fog. OutWidth = grid height (cells
	// along Thalassa Y), OutHeight = grid width. Draw it over GetVisionGridBounds(Grid).
	THALASSABRIDGEUE_API void RasterizeVisionGrid(const thalassa::sim::VisionGridView& Grid, TArray<uint8>& OutPixels,
	                                              int32& OutWidth, int32& OutHeight);

	// Moves every value of Current (0..255, fractional) the fraction Alpha (0..1) of the way to the same index of Target
	// (same size); a value within one level of its target lands on it. True while some value is still on its way.
	THALASSABRIDGEUE_API bool FadeTowards(TArray<float>& Current, const TArray<uint8>& Target, float Alpha);

	// Blurs a Width x Height image in place with two box blurs of Radius pixels (separable running sums: the cost does not
	// grow with the radius). Outside the image counts as 0 (fog). Radius 0: unchanged. Scratch is a reused work buffer.
	THALASSABRIDGEUE_API void BlurImage(TArray<uint8>& Pixels, int32 Width, int32 Height, int32 Radius, TArray<uint8>& Scratch);
}

// AThalassaFogOfWar: draws the fog of war of the view's team (IThalassaSimSource::GetVisionTeam) as one transient
// texture built from the simulation's vision grid (one byte per vision cell, R = visibility, 255 = seen). The world
// gets it through a post-process material (FogMaterial on an unbound post-process component: what the team does not
// see is darkened); the minimap draws the same texture over its terrain (UThalassaMinimapWidget). Cells fade between
// fog and vision over FadeSeconds, like Dota (eased every frame, so the edge glides while units walk although the
// simulation's vision moves in whole cells), and the edge is blurred over about 2 x EdgeSoftness instead of following
// the cells' stair steps. Nothing is drawn without fog (no nav map), for the "everything" view
// (ThalassaSimQueries::kVisionAll) or before the first update.
//
// UThalassaPresenterComponent spawns it (FogOfWarClass, set in Config/DefaultGame.ini:
// /ThalassaPlugin/Blueprints/BP_ThalassaFogOfWar) and calls UpdateFog every frame. The look is content: the material
// (M_ThalassaFogOfWar) receives the parameters FogTexture (the texture) and FogWorldBox (MinX, MinY, MaxX, MaxY of the
// area in Unreal units; texture U runs along +Y, V along -X, like the minimap).
//
// Cost: per simulation tick a rebuild (a raster pass and the blur, a few passes over the vision cells: 57 600 on the nav
// grid level, 102 400 on a Dota-sized map); per frame while cells fade (while units walk: nearly always) one fade
// pass and an upload of one byte per cell. MaxUpdatesPerSecond can cap it. `stat Thalassa` shows "Fog of war
// update". Presentation only: reads the simulation, never changes it.
UCLASS(Blueprintable)
class THALASSABRIDGEUE_API AThalassaFogOfWar : public AActor
{
	GENERATED_BODY()

public:
	AThalassaFogOfWar();

	static const FName TextureParameterName;   // "FogTexture"
	static const FName WorldBoxParameterName;  // "FogWorldBox"

	// Post-process material that darkens the fog in the world (see the class comment). Unset: no fog in the world; the
	// texture is still built for the minimap.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Fog of war")
	TObjectPtr<UMaterialInterface> FogMaterial;

	// Seconds a cell takes to fade from fog to vision or back (eased: 95 % of the way after this time; 0: at once). It
	// also smooths the edge's whole-cell jumps while units walk: longer = smoother but lagging behind. A switch of the
	// view is always at once.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Fog of war", meta = (ClampMin = "0"))
	float FadeSeconds = 0.4f;

	// Softness of the edge between vision and fog (Unreal units): the image is blurred with a radius of this many units
	// (rounded to vision cells, at most kMaxBlurRadius cells), so the edge fades over about twice this distance. 0: the
	// cells' hard stair steps.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Fog of war", meta = (ClampMin = "0"))
	float EdgeSoftness = 100.0f;
	static constexpr int32 kMaxBlurRadius = 16;

	// At most this many updates per second (0: every frame, the smoothest). Fades are timed by the real time, so a cap
	// only makes them coarser; for slow machines.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Fog of war", meta = (ClampMin = "0"))
	float MaxUpdatesPerSecond = 0.0f;

	// Brings the fog up to date with Source's simulation and view at the real time NowSeconds (call it every frame);
	// true if the texture was rewritten. Source null: nothing is drawn.
	bool UpdateFog(const IThalassaSimSource* Source, double NowSeconds);

	// The fog texture while fog is drawn (R = visibility, minimap orientation, see ThalassaFog::RasterizeVisionGrid);
	// null otherwise.
	[[nodiscard]] UTexture2D* GetFogTexture() const;
	// The world XY box (Unreal cm) the texture covers; invalid while no fog is drawn.
	[[nodiscard]] FBox2D GetFogWorldBounds() const;
	[[nodiscard]] bool IsFogShown() const { return bShown; }
	// Visibility 0..1 at Location as drawn now (fades included); 1 while no fog is drawn, 0 outside the covered area.
	[[nodiscard]] float GetVisibilityAt(const FVector& Location) const;
	[[nodiscard]] UPostProcessComponent* GetPostProcess() const { return PostProcess; }

private:
	// Rebuilds Target from the view team's vision grid (a team without a grid sees nothing). False if the vision has no
	// grid at all.
	bool RebuildTarget(const IThalassaSimSource& Source, int32 VisionTeam);
	// (Re)creates the texture and the material instance for the current size and bounds.
	void PrepareTexture();
	void Upload(double NowSeconds);
	void HideFog();
	// Current = Target, no fade in progress.
	void SnapToTarget();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Thalassa|Fog of war", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UPostProcessComponent> PostProcess;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> Texture;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Material;

	// Kept between updates (no allocation once the size is known).
	TArray<uint8> Target;   // what the team sees now
	TArray<float> Current;  // what is drawn, 0..255 (fading towards Target; fractional so slow fades do not stall)
	TArray<uint8> BlurScratch;
	int32 Width = 0;
	int32 Height = 0;
	FBox2D Bounds = FBox2D(ForceInit);

	bool bShown = false;
	bool bFading = false;
	const void* LastSim = nullptr;  // identity only, never dereferenced
	uint64 LastSimTick = 0;
	int32 LastVisionTeam = -1;
	double LastFadeSeconds = 0.0;
	double LastUploadSeconds = -1.0;
};
