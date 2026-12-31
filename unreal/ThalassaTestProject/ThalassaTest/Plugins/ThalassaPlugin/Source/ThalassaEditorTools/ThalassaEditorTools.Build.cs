using UnrealBuildTool;

// ThalassaEditorTools: editor-only helpers for the asset scripts of the test project
// (Scripts/create_thalassa_assets.py, create_thalassa_heroes.py). Python cannot reach every property the plugin's generated assets need (for
// example the modules of a Niagara lightweight emitter: their types are not exported to scripting), so this module
// gives the scripts a reflection-based way to read and write any editable property as text. Editor only: nothing
// at runtime depends on it. See docs/unreal_sandbox.md.
public class ThalassaEditorTools : ModuleRules
{
	public ThalassaEditorTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		bEnableExceptions = false;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
		});

		// Skeletal mesh sections (the hero budget) and Niagara systems (choosing ability effects) for the scripts.
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Niagara",
			"NiagaraCore",
			"UnrealEd",
		});
	}
}
