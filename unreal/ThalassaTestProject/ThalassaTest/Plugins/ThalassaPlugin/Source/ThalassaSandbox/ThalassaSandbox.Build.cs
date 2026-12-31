using UnrealBuildTool;

// ThalassaSandbox: the test level (AThalassaSandboxGameMode, its controller, UThalassaSandboxScenario and the
// built-in scenarios, AThalassaRecordedMatchGameMode). Developer tooling on top of ThalassaBridgeUE: it adds no
// runtime feature of its own and is not built for Shipping (see ThalassaPlugin.uplugin). See docs/unreal_sandbox.md.
public class ThalassaSandbox : ModuleRules
{
	public ThalassaSandbox(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		bEnableExceptions = false;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"ThalassaBridgeUE",  // public: the sandbox classes derive from its game mode / controller bases
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"InputCore",  // EKeys
		});
	}
}
