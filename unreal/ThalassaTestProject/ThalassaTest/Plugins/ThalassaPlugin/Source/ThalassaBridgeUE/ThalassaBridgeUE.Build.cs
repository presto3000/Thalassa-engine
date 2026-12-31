using UnrealBuildTool;

// ThalassaBridgeUE: the Unreal runtime of Thalassa (ships with a game): simulation sources (local match, net client,
// replay), shared queries, presentation, game mode / controller bases, nav debug. Domain folders and their
// dependency order: docs/unreal_sandbox.md. The test level lives in the separate ThalassaSandbox module (not
// built for Shipping). Depends on ThalassaEngine for the Thalassa libraries themselves.
public class ThalassaBridgeUE : ModuleRules
{
	public ThalassaBridgeUE(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		bEnableExceptions = false;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"ThalassaEngine",
			"UMG",        // public: ThalassaReplayWidget.h / ThalassaMinimapWidget.h derive from UUserWidget
			"SlateCore",  // public: FSlateBrush / FMargin in the minimap headers
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Slate",      // FSlateApplication (minimap cursor position)
			"Niagara",    // the ping marker (AThalassaPlayerControllerBase::PingEffect)
			"Sockets",    // FThalassaUeUdpTransport (FSocket / ISocketSubsystem)
			"Networking",
			"RenderCore", // GGameThreadTime / GRenderThreadTime for the -ThalassaAutoQuit frame timings
			"RHI",        // RHIGetGPUFrameCycles, same
			"Json",           // the replay sidecar files (FrontEnd/ThalassaReplayIndex)
			"JsonUtilities",  // FJsonObjectConverter: USTRUCT <-> JSON
			"EngineSettings", // UGameMapsSettings: the Rts match leaves to the game's default map
			"ProceduralMeshComponent", // AThalassaTerrain draws its height field
		});
	}
}
