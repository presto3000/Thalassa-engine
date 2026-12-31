// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ThalassaTest : ModuleRules
{
	public ThalassaTest(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"EnhancedInput",
			"AIModule",
			"NavigationSystem",
			"StateTreeModule",
			"GameplayStateTreeModule",
			"Niagara",
			"UMG",
			"Slate"
		});

		PrivateDependencyModuleNames.AddRange(new string[] { });

		PublicIncludePaths.AddRange(new string[] {
			"ThalassaTest",
			"ThalassaTest/Variant_Strategy",
			"ThalassaTest/Variant_Strategy/UI",
			"ThalassaTest/Variant_TwinStick",
			"ThalassaTest/Variant_TwinStick/AI",
			"ThalassaTest/Variant_TwinStick/Gameplay",
			"ThalassaTest/Variant_TwinStick/UI"
		});

		// Uncomment if you are using Slate UI
		// PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore" });

		// Uncomment if you are using online features
		// PrivateDependencyModuleNames.Add("OnlineSubsystem");

		// To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
	}
}
