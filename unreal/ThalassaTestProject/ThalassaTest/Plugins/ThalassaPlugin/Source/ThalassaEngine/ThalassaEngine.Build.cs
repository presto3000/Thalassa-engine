using System;
using System.IO;
using UnrealBuildTool;

// ThalassaEngine: exposes the Thalassa core/sim/net/bridge libraries to
// the rest of this plugin (and to game code) by linking the STATIC
// LIBRARIES this repo's own CMake build already produces, rather than
// asking UnrealBuildTool to recompile that source itself. See
// docs/milestone4_ue5_integration_design.md ("Why prebuilt-and-linked,
// not recompiled-under-UBT") in the Thalassa repository for the reasoning.
//
// SETUP REQUIRED: build the Thalassa repo with CMake first —
//     cmake --preset <preset> && cmake --build --preset <preset>
// — then set ThalassaRepoRoot/ThalassaBuildPreset below to match. This
// class deliberately throws a clear, specific exception rather than
// silently producing a confusing linker error if the expected library
// files aren't where it looks.
public class ThalassaEngine : ModuleRules
{
	public ThalassaEngine(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;
		bEnableExceptions = false; // matches the Thalassa coding standard: no exceptions in hot paths

		// --- Configure these two for your setup -----------------------
		// The Thalassa repo root is found automatically: the environment
		// variable THALASSA_REPO_ROOT if set, else the first directory above
		// this module that holds CMakePresets.json and libs/thalassa_core
		// (works for the plugin anywhere inside the repo, e.g.
		// unreal/<Project>/Plugins/ThalassaPlugin).
		string ThalassaRepoRoot = FindThalassaRepoRoot(ModuleDirectory);
		// Must match the preset you actually built (see this repo's CMakePresets.json). Always a release
		// preset: UE links the release CRT (/MD) in every configuration, a Debug (/MDd) build would not link.
		string ThalassaBuildPreset = Target.Platform == UnrealTargetPlatform.Win64 ? "windows-release" : "linux-release";
		// ----------------------------------------------------------------

		string BuildDir = Path.Combine(ThalassaRepoRoot, "build", ThalassaBuildPreset);
		string LibExtension = Target.Platform == UnrealTargetPlatform.Win64 ? ".lib" : ".a";
		string LibPrefix = Target.Platform == UnrealTargetPlatform.Win64 ? "" : "lib";

		// (public include path, library subdirectory, library base name)
		var Components = new (string IncludeDir, string LibSubDir, string LibName)[]
		{
			("thalassa_core",   "libs/thalassa_core",   "thalassa_core"),
			("thalassa_sim",    "libs/thalassa_sim",    "thalassa_sim"),
			("thalassa_net",    "libs/thalassa_net",    "thalassa_net"),
			("thalassa_bridge", "libs/thalassa_bridge", "thalassa_bridge"),
		};

		foreach (var Component in Components)
		{
			string IncludePath = Path.Combine(ThalassaRepoRoot, "libs", Component.IncludeDir, "include");
			string LibPath = Path.Combine(BuildDir, Component.LibSubDir, LibPrefix + Component.LibName + LibExtension);

			if (!Directory.Exists(IncludePath))
			{
				throw new BuildException(
					"ThalassaEngine: expected Thalassa headers at '" + IncludePath + "' but that directory " +
					"doesn't exist. Check ThalassaRepoRoot in ThalassaEngine.Build.cs.");
			}
			if (!File.Exists(LibPath))
			{
				throw new BuildException(
					"ThalassaEngine: expected a built Thalassa library at '" + LibPath + "' but that file " +
					"doesn't exist. Build the Thalassa repo with CMake first (cmake --preset " +
					ThalassaBuildPreset + " && cmake --build --preset " + ThalassaBuildPreset +
					"), or check ThalassaRepoRoot/ThalassaBuildPreset in ThalassaEngine.Build.cs.");
			}

			PublicIncludePaths.Add(IncludePath);
			PublicAdditionalLibraries.Add(LibPath);
		}

		// {fmt}, a transitive dependency of thalassa_core's logging (see
		// docs/milestone4_ue5_integration_design.md, "The {fmt} dependency").
		// FetchContent names its build output directory `fmt-build`; the
		// static library itself is named libfmt(d).a / fmt(d).lib
		// depending on config, matching how the CMake build produces it.
		// The preset above is always a release build, so the library is always fmt (never the debug fmtd).
		string FmtLibName = "fmt";
		string FmtLibPath = Path.Combine(BuildDir, "_deps", "fmt-build", LibPrefix + FmtLibName + LibExtension);
		if (!File.Exists(FmtLibPath))
		{
			throw new BuildException(
				"ThalassaEngine: expected a built {fmt} library at '" + FmtLibPath + "' — this is produced " +
				"automatically by the Thalassa CMake build (via FetchContent). Build the Thalassa repo first.");
		}
		PublicAdditionalLibraries.Add(FmtLibPath);
		// thalassa/core/log.hpp (a public header) includes <fmt/format.h>, so the headers are needed too.
		string FmtIncludePath = Path.Combine(BuildDir, "_deps", "fmt-src", "include");
		if (!Directory.Exists(FmtIncludePath))
		{
			throw new BuildException(
				"ThalassaEngine: expected {fmt} headers at '" + FmtIncludePath + "' — FetchContent puts them there " +
				"during the Thalassa CMake configure step. Build the Thalassa repo first.");
		}
		PublicIncludePaths.Add(FmtIncludePath);

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
		});
	}

	private static string FindThalassaRepoRoot(string StartDirectory)
	{
		string FromEnvironment = Environment.GetEnvironmentVariable("THALASSA_REPO_ROOT");
		if (!string.IsNullOrEmpty(FromEnvironment))
		{
			return Path.GetFullPath(FromEnvironment);
		}
		for (DirectoryInfo Dir = new DirectoryInfo(StartDirectory); Dir != null; Dir = Dir.Parent)
		{
			if (File.Exists(Path.Combine(Dir.FullName, "CMakePresets.json")) &&
			    Directory.Exists(Path.Combine(Dir.FullName, "libs", "thalassa_core", "include")))
			{
				return Dir.FullName;
			}
		}
		throw new BuildException(
			"ThalassaEngine: could not find the Thalassa repo (a directory with CMakePresets.json and " +
			"libs/thalassa_core) above '" + StartDirectory + "'. Set the THALASSA_REPO_ROOT environment variable.");
	}
}
