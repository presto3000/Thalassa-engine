#include "Debug/ThalassaNavDebugSubsystem.h"

#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"

#include "Core/ThalassaConversions.h"
#include "Core/ThalassaLog.h"
#include "Core/ThalassaSimSource.h"
#include "Core/ThalassaTerrain.h"
#include "thalassa/bridge/coordinate_conversion.hpp"
#include "thalassa/sim/sim_world.hpp"

namespace nav = thalassa::sim::nav;
namespace navdbg = thalassa::sim::nav::debug;

namespace
{
// A simulation point drawn ZOffsetCm above the level's ground (Terrain: high ground; null on a flat level).
FVector ToUE(const AThalassaTerrain* Terrain, const thalassa::core::math::Vec3& P, float ZOffsetCm = 0.0f)
{
	const FVector Ground = ThalassaConvert::ToUnreal(P);
	return (Terrain ? Terrain->Lift(Ground) : Ground) + FVector(0.0, 0.0, ZOffsetCm);
}

// 1 = on, 0 = off, anything else / nothing = toggle.
int32 ParseSwitch(const TArray<FString>& Args)
{
	if (Args.Num() > 0)
	{
		if (Args[0] == TEXT("1") || Args[0].Equals(TEXT("on"), ESearchCase::IgnoreCase)) return 1;
		if (Args[0] == TEXT("0") || Args[0].Equals(TEXT("off"), ESearchCase::IgnoreCase)) return 0;
	}
	return -1;
}

UThalassaNavDebugSubsystem* GetDebug(UWorld* World)
{
	return World ? World->GetSubsystem<UThalassaNavDebugSubsystem>() : nullptr;
}

// UE 5.7's UE_LOG format checker does not compile inside a lambda in a member initializer (C2971), so log here.
void LogProbeUsage()
{
	UE_LOG(LogThalassa, Warning, TEXT("usage: thalassa.nav.probe X1 Y1 X2 Y2 [RadiusCm]"));
}

// Console commands. Registered once at module load; they act on the world they are run in.
struct FNavDebugConsole
{
	FAutoConsoleCommandWithWorldAndArgs Master{
		TEXT("thalassa.nav.debug"), TEXT("thalassa.nav.debug [0|1] - nav debug master switch (no argument toggles)"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				if (UThalassaNavDebugSubsystem* D = GetDebug(World))
				{
					const int32 S = ParseSwitch(Args);
					if (S < 0) D->ToggleMaster();
					else D->SetMasterEnabled(S == 1);
				}
			})};

	FAutoConsoleCommandWithWorldAndArgs All{
		TEXT("thalassa.nav.debug.all"), TEXT("thalassa.nav.debug.all [0|1] - every nav debug layer"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				if (UThalassaNavDebugSubsystem* D = GetDebug(World))
				{
					const int32 S = ParseSwitch(Args);
					D->SetLayerEnabled(TEXT("all"), S != 0);
				}
			})};

	FAutoConsoleCommandWithWorldAndArgs Probe{
		TEXT("thalassa.nav.probe"),
		TEXT("thalassa.nav.probe X1 Y1 X2 Y2 [RadiusCm] - run an A* query between two world positions (cm) and show it"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UThalassaNavDebugSubsystem* D = GetDebug(World);
				if (!D || Args.Num() < 4)
				{
					LogProbeUsage();
					return;
				}
				const float Radius = Args.Num() > 4 ? FCString::Atof(*Args[4]) : 0.0f;
				D->SetProbe(FVector(FCString::Atof(*Args[0]), FCString::Atof(*Args[1]), 0.0),
				            FVector(FCString::Atof(*Args[2]), FCString::Atof(*Args[3]), 0.0), Radius);
			})};

	FAutoConsoleCommandWithWorldAndArgs ProbeClear{
		TEXT("thalassa.nav.probe.clear"), TEXT("thalassa.nav.probe.clear - remove the A* probe"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>&, UWorld* World)
			{
				if (UThalassaNavDebugSubsystem* D = GetDebug(World)) D->ClearProbe();
			})};

	// thalassa.nav.debug.<layer> for every layer, so each shows up in console auto-complete.
	TArray<TUniquePtr<FAutoConsoleCommandWithWorldAndArgs>> PerLayer;

	FNavDebugConsole()
	{
		for (size_t I = 0; I < navdbg::kLayerCount; ++I)
		{
			const FString Name(UTF8_TO_TCHAR(std::string(navdbg::layer_name(static_cast<navdbg::Layer>(I))).c_str()));
			PerLayer.Add(MakeUnique<FAutoConsoleCommandWithWorldAndArgs>(
				*FString::Printf(TEXT("thalassa.nav.debug.%s"), *Name),
				*FString::Printf(TEXT("thalassa.nav.debug.%s [0|1] - nav debug layer '%s' (no argument toggles)"), *Name, *Name),
				FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
					[Name](const TArray<FString>& Args, UWorld* World)
					{
						if (UThalassaNavDebugSubsystem* D = GetDebug(World))
						{
							const int32 S = ParseSwitch(Args);
							if (S < 0) D->ToggleLayer(Name);
							else D->SetLayerEnabled(Name, S == 1);
						}
					})));
		}
	}
};
FNavDebugConsole GNavDebugConsole;

constexpr int32 kScreenKeyBase = 71000;  // AddOnScreenDebugMessage keys (one per line)
}  // namespace

bool UThalassaNavDebugSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (const UWorld* World = Cast<UWorld>(Outer))
	{
		return World->IsGameWorld();
	}
	return false;
}

TStatId UThalassaNavDebugSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UThalassaNavDebugSubsystem, STATGROUP_Tickables);
}

// --- switches ---------------------------------------------------------------------------------

void UThalassaNavDebugSubsystem::SetMasterEnabled(bool bEnabled) { Settings.set_master(bEnabled); }
void UThalassaNavDebugSubsystem::ToggleMaster() { Settings.set_master(!Settings.master()); }
void UThalassaNavDebugSubsystem::KillAll() { Settings.kill(); }

bool UThalassaNavDebugSubsystem::SetLayerEnabled(const FString& LayerName, bool bEnabled)
{
	return Settings.set_by_name(std::string(TCHAR_TO_UTF8(*LayerName.ToLower())), bEnabled);
}

bool UThalassaNavDebugSubsystem::ToggleLayer(const FString& LayerName)
{
	return Settings.toggle_by_name(std::string(TCHAR_TO_UTF8(*LayerName.ToLower())));
}

void UThalassaNavDebugSubsystem::SetProbe(FVector FromUnreal, FVector ToUnreal, float RadiusCm)
{
	ProbeFrom = FromUnreal;
	ProbeTo = ToUnreal;
	ProbeRadiusCm = RadiusCm;
	bProbeActive = true;
	bProbeDirty = true;
}

void UThalassaNavDebugSubsystem::ClearProbe()
{
	bProbeActive = false;
	bProbeDirty = false;
	ProbeResult = nav::PathResult{};
}

// --- finding the simulation ----------------------------------------------------------------------

const thalassa::sim::SimWorld* UThalassaNavDebugSubsystem::FindActiveSim() const
{
	return ThalassaSimSource::FindActiveSim(GetWorld());
}

// --- hotkeys --------------------------------------------------------------------------------------

void UThalassaNavDebugSubsystem::PollHotkeys()
{
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!PC) return;

	if (PC->WasInputKeyJustPressed(EKeys::F9))
	{
		ToggleMaster();  // doubles as the panic switch: one key hides everything
	}
	if (!PC->IsInputKeyDown(EKeys::LeftControl) && !PC->IsInputKeyDown(EKeys::RightControl)) return;

	// Layers 1..9 = digits 1..9, layer 10 = 0, layer 11 = minus.
	static const FKey Digits[] = {EKeys::One,  EKeys::Two,   EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six,
	                              EKeys::Seven, EKeys::Eight, EKeys::Nine,  EKeys::Zero, EKeys::Hyphen, EKeys::Equals, EKeys::LeftBracket};
	for (size_t I = 0; I < navdbg::kLayerCount && I < UE_ARRAY_COUNT(Digits); ++I)
	{
		if (PC->WasInputKeyJustPressed(Digits[I]))
		{
			Settings.toggle_layer(static_cast<navdbg::Layer>(I));
			if (!Settings.master()) Settings.set_master(true);  // pressing a layer key implies "show me"
		}
	}
}

// --- tick -----------------------------------------------------------------------------------------

void UThalassaNavDebugSubsystem::Tick(float /*DeltaTime*/)
{
	if (bHotkeysEnabled) PollHotkeys();

	// The master switch short-circuits everything below: nothing is read or drawn.
	if (!Settings.any()) return;

	const thalassa::sim::SimWorld* Sim = FindActiveSim();
	if (!Sim) return;
	DrawAll(*Sim);
	DrawChecklistAndPanel(*Sim);
}

void UThalassaNavDebugSubsystem::RebuildCaches(const nav::NavWorld& Nav)
{
	BlockedRuns.Reset();
	for (const navdbg::CellRun& R : navdbg::blocked_runs(Nav, 0))
	{
		BlockedRuns.Add(FIntVector(R.y, R.x_begin, R.x_end));
	}
	InflatedRunsByClass.Reset();
	for (size_t Cls = 0; Cls < Nav.class_count(); ++Cls)
	{
		TArray<FIntVector>& Out = InflatedRunsByClass.AddDefaulted_GetRef();
		for (const navdbg::CellRun& R : navdbg::inflated_runs(Nav, Cls))
		{
			Out.Add(FIntVector(R.y, R.x_begin, R.x_end));
		}
	}
	CachedMapHash = Nav.map().hash();
	CachedRevision = Nav.revision();
	bCachesValid = true;
	bProbeDirty = bProbeActive;  // a new map invalidates the probe
}

void UThalassaNavDebugSubsystem::RunProbe(const nav::NavWorld& Nav)
{
	ProbeResult = navdbg::probe_path(Nav, ThalassaConvert::ToSim(ProbeFrom), ThalassaConvert::ToSim(ProbeTo), thalassa::bridge::unreal_units_to_meters(ProbeRadiusCm));
	bProbeDirty = false;
}

void UThalassaNavDebugSubsystem::DrawBlockedRuns(const TArray<FIntVector>& Runs, const nav::NavGrid& Grid, const FColor& Color)
{
	UWorld* World = GetWorld();
	const AThalassaTerrain* Terrain = AThalassaTerrain::Find(World);
	const double Cell = Grid.cell_size();
	const float HalfCm = static_cast<float>(Cell * 50.0);
	int32 Drawn = 0;
	for (const FIntVector& R : Runs)  // X = row y, Y = x_begin, Z = x_end
	{
		if (++Drawn > MaxCellBoxes) break;
		const int32 Y = R.X;
		const int32 XBegin = R.Y;
		const int32 XEnd = R.Z;
		// Run centre in Thalassa space, then converted (the Y axis flips).
		const thalassa::core::math::Vec3 Lo = Grid.cell_center(nav::Cell{XBegin, Y});
		const thalassa::core::math::Vec3 Hi = Grid.cell_center(nav::Cell{XEnd - 1, Y});
		const thalassa::core::math::Vec3 Mid{(Lo.x + Hi.x) * 0.5, Lo.y, 0.0};
		const float HalfLenCm = static_cast<float>((XEnd - XBegin) * Cell * 50.0);
		DrawDebugBox(World, ToUE(Terrain, Mid, GroundOffsetCm), FVector(HalfLenCm, HalfCm, 2.0f), Color, false, -1.0f, SDPG_World, 2.0f);
	}
}

void UThalassaNavDebugSubsystem::DrawAll(const thalassa::sim::SimWorld& Sim)
{
	UWorld* World = GetWorld();
	const AThalassaTerrain* Terrain = AThalassaTerrain::Find(World);
	const nav::NavWorld* MapPtr = Sim.nav_world();  // terrain + dynamic obstacles (null without a map)

	if (MapPtr)
	{
		const nav::NavWorld& Map = *MapPtr;
		if (!bCachesValid || CachedMapHash != Map.map().hash() || CachedRevision != Map.revision()) RebuildCaches(Map);
		if (bProbeDirty && bProbeActive) RunProbe(Map);

		if (Settings.enabled(navdbg::Layer::Grid))
		{
			DrawBlockedRuns(BlockedRuns, Map.grid(0), FColor(220, 60, 60));
		}
		if (Settings.enabled(navdbg::Layer::Inflated))
		{
			for (int32 Cls = 1; Cls < InflatedRunsByClass.Num(); ++Cls)
			{
				const uint8 Shade = static_cast<uint8>(FMath::Max(90, 200 - Cls * 30));
				DrawBlockedRuns(InflatedRunsByClass[Cls], Map.grid(static_cast<size_t>(Cls)), FColor(255, Shade, 40));
			}
		}
		if (Settings.enabled(navdbg::Layer::CellCoords))
		{
			FVector Cam = FVector::ZeroVector;
			FRotator CamRot;
			if (APlayerController* PC = World->GetFirstPlayerController()) PC->GetPlayerViewPoint(Cam, CamRot);
			const nav::NavGrid& G = Map.grid(0);
			int32 Labels = 0;
			for (int32 Y = 0; Y < G.height() && Labels < MaxCoordLabels; ++Y)
			{
				for (int32 X = 0; X < G.width() && Labels < MaxCoordLabels; ++X)
				{
					const FVector P = ToUE(Terrain, G.cell_center(nav::Cell{X, Y}), GroundOffsetCm);
					if (FVector::DistSquared2D(P, Cam) > CoordLabelRadiusCm * CoordLabelRadiusCm) continue;
					DrawDebugString(World, P, FString::Printf(TEXT("%d,%d"), X, Y), nullptr, FColor::White, 0.0f, false, 0.8f);
					++Labels;
				}
			}
		}
	}

	// Probe: explored cells + raw/smoothed path.
	if (MapPtr && bProbeActive && !bProbeDirty)
	{
		const nav::NavGrid& G = MapPtr->grid(MapPtr->map().class_for_radius(thalassa::bridge::unreal_units_to_meters(ProbeRadiusCm)));
		const float HalfCm = static_cast<float>(G.cell_size() * 50.0 * 0.8);
		if (Settings.enabled(navdbg::Layer::Explored))
		{
			const int32 Total = static_cast<int32>(ProbeResult.explored.size());
			for (int32 I = 0; I < Total; ++I)
			{
				// Fade from dark (expanded first) to bright cyan (expanded last): shows the search front.
				const uint8 Level = static_cast<uint8>(80 + (175 * I) / FMath::Max(1, Total));
				DrawDebugBox(World, ToUE(Terrain, G.cell_center(ProbeResult.explored[I]), GroundOffsetCm * 0.5f),
				             FVector(HalfCm, HalfCm, 1.0f), FColor(0, Level, Level), false, -1.0f, SDPG_World, 1.0f);
			}
		}
		if (Settings.enabled(navdbg::Layer::Smoothing))
		{
			const float Z = GroundOffsetCm * 2.0f;
			auto Draw = [&](const std::vector<thalassa::core::math::Vec3>& Pts, const FColor& C, float Thick)
			{
				FVector Prev = ProbeFrom;
				Prev.Z = Z;
				for (const auto& W : Pts)
				{
					const FVector Next = ToUE(Terrain, W, Z);
					DrawDebugLine(World, Prev, Next, C, false, -1.0f, SDPG_World, Thick);
					DrawDebugPoint(World, Next, Thick * 3.0f, C, false, -1.0f, SDPG_World);
					Prev = Next;
				}
			};
			Draw(ProbeResult.raw_waypoints, FColor(255, 220, 0), 1.0f);  // raw grid path: yellow, thin
			Draw(ProbeResult.waypoints, FColor(60, 255, 60), 4.0f);      // smoothed: green, thick
		}
	}

	// Crowd layers: separation circles, stalled units.
	const bool bRadii = Settings.enabled(navdbg::Layer::Radii);
	const bool bStalled = Settings.enabled(navdbg::Layer::Stalled);
	if (bRadii || bStalled)
	{
		for (const navdbg::AgentInfo& A : navdbg::collect_agents(Sim))
		{
			const FVector P = ToUE(Terrain, A.position, GroundOffsetCm * 2.0f);
			const float RadiusCm = static_cast<float>(thalassa::bridge::meters_to_unreal_units(A.radius));
			if (bRadii)
			{
				DrawDebugCircle(World, P, RadiusCm, 20, A.has_order ? FColor(120, 220, 120) : FColor(150, 150, 150), false, -1.0f,
				                SDPG_World, 1.5f, FVector(1, 0, 0), FVector(0, 1, 0), false);
			}
			if (bStalled && A.stalled_windows > 0)
			{
				// Yellow -> red with every stalled window; a unit at the "far" limit is about to give up.
				const uint8 G = static_cast<uint8>(FMath::Max(0, 220 - 60 * static_cast<int32>(A.stalled_windows)));
				DrawDebugCircle(World, P + FVector(0, 0, 4.0f), RadiusCm * 1.4f, 20, FColor(255, G, 0), false, -1.0f, SDPG_World,
				                4.0f, FVector(1, 0, 0), FVector(0, 1, 0), false);
			}
		}
	}

	// Obstacles: true footprints (buildings/towers/trees), cyan; destructible ones (with Health) magenta.
	if (Settings.enabled(navdbg::Layer::Obstacles))
	{
		for (const navdbg::ObstacleInfo& O : navdbg::collect_obstacles(Sim))
		{
			const FColor C = O.destructible ? FColor(255, 60, 255) : FColor(0, 220, 255);
			const FVector Center = ToUE(Terrain, O.position, GroundOffsetCm * 2.0f);
			const float HalfX = static_cast<float>(thalassa::bridge::meters_to_unreal_units(O.half_x));
			const float HalfY = static_cast<float>(thalassa::bridge::meters_to_unreal_units(O.half_y));
			if (O.is_box)
			{
				DrawDebugBox(World, Center + FVector(0, 0, 30.0f), FVector(HalfX, HalfY, 30.0f), C, false, -1.0f, SDPG_World, 3.0f);
			}
			else
			{
				DrawDebugCylinder(World, Center, Center + FVector(0, 0, 60.0f), HalfX, 16, C, false, -1.0f, SDPG_World, 3.0f);
			}
		}
	}

	// Attack orders: line from each chaser to its target (orange while walking, red once in reach).
	if (Settings.enabled(navdbg::Layer::Chase))
	{
		for (const navdbg::ChaseLink& L : navdbg::collect_chases(Sim))
		{
			const FColor C = L.in_reach ? FColor::Red : FColor(255, 150, 0);
			const FVector From = ToUE(Terrain, L.attacker_position, GroundOffsetCm * 4.0f);
			const FVector To = ToUE(Terrain, L.target_position, GroundOffsetCm * 4.0f);
			DrawDebugLine(World, From, To, C, false, -1.0f, SDPG_World, 2.0f);
			DrawDebugSphere(World, To, 25.0f, 8, C, false, -1.0f, SDPG_World, 2.0f);
		}
	}

	// Per-unit routes.
	const bool bPaths = Settings.enabled(navdbg::Layer::Paths);
	const bool bDest = Settings.enabled(navdbg::Layer::Destinations);
	const bool bPartial = Settings.enabled(navdbg::Layer::PartialPaths);
	if (bPaths || bDest || bPartial)
	{
		for (const navdbg::UnitRoute& R : navdbg::collect_routes(Sim))
		{
			const float Z = GroundOffsetCm * 3.0f;
			const FColor RouteColor = R.partial ? FColor(255, 140, 0) : FColor(80, 200, 255);
			if (bPaths && !R.waypoints.empty())
			{
				FVector Prev = ToUE(Terrain, R.position, Z);
				for (const auto& Wp : R.waypoints)
				{
					const FVector Next = ToUE(Terrain, Wp, Z);
					DrawDebugLine(World, Prev, Next, RouteColor, false, -1.0f, SDPG_World, 2.0f);
					DrawDebugSphere(World, Next, 12.0f, 6, RouteColor, false, -1.0f, SDPG_World, 1.0f);
					Prev = Next;
				}
				if (R.truncated)  // more legs will be planned when these run out
				{
					DrawDebugString(World, Prev + FVector(0, 0, 30), TEXT("..."), nullptr, RouteColor, 0.0f, false, 1.0f);
				}
			}
			if (bDest && R.has_destination)
			{
				const FVector D = ToUE(Terrain, R.destination, Z);
				DrawDebugLine(World, D, D + FVector(0, 0, 120.0f), FColor::Green, false, -1.0f, SDPG_World, 2.0f);
				DrawDebugSphere(World, D + FVector(0, 0, 120.0f), 18.0f, 8, FColor::Green, false, -1.0f, SDPG_World, 1.5f);
			}
			if (bPartial && R.partial && !R.waypoints.empty())
			{
				// The route ends short of the goal: red marker where it stops, dashed-looking line to the goal.
				const FVector End = ToUE(Terrain, R.waypoints.back(), Z);
				DrawDebugSphere(World, End, 30.0f, 8, FColor::Red, false, -1.0f, SDPG_World, 3.0f);
				if (R.has_destination)
				{
					DrawDebugLine(World, End, ToUE(Terrain, R.destination, Z), FColor::Red, false, -1.0f, SDPG_World, 1.0f);
				}
			}
		}
	}
}

void UThalassaNavDebugSubsystem::DrawChecklistAndPanel(const thalassa::sim::SimWorld& Sim)
{
	if (!GEngine) return;
	int32 Key = kScreenKeyBase;
	if (bShowChecklist)
	{
		GEngine->AddOnScreenDebugMessage(Key++, 0.0f, FColor::Yellow, TEXT("Thalassa nav debug  (F9 master, Ctrl+1..9, 0, -, =, [ layers)"));
		for (const std::string& Line : Settings.checklist())
		{
			GEngine->AddOnScreenDebugMessage(Key++, 0.0f, FColor::White, UTF8_TO_TCHAR(Line.c_str()));
		}
	}
	if (Settings.enabled(navdbg::Layer::Panel))
	{
		const navdbg::NavDebugSummary Summary = navdbg::summarize(Sim, bProbeActive && !bProbeDirty ? &ProbeResult : nullptr);
		Key = kScreenKeyBase + 40;
		for (const std::string& Line : navdbg::summary_lines(Summary))
		{
			GEngine->AddOnScreenDebugMessage(Key++, 0.0f, FColor::Cyan, UTF8_TO_TCHAR(Line.c_str()));
		}
	}
}
