#pragma once

#include "CoreMinimal.h"

#include "FrontEnd/ThalassaFrontEndTypes.h"

// The player's replays (docs/front_end.md): every .thr file in a folder (default Saved/Replays, where the sandbox and
// the front end save), newest first, with the match summary of a front-end replay read from its sidecar file
// (<name>.json, FThalassaReplaySidecar). The .thr files themselves are not opened: listing stays cheap.
namespace ThalassaReplayIndex
{
	// <Project>/Saved/Replays (UThalassaReplaySubsystem::GetDefaultReplayPath's folder).
	THALASSABRIDGEUE_API FString GetDefaultFolder();

	// "match_20261111_153012": a replay name from the moment a match ended (local time).
	THALASSABRIDGEUE_API FString MakeMatchReplayName(const FDateTime& EndedAt);

	// The replays in Folder, newest first, at most MaxEntries (0 = all).
	THALASSABRIDGEUE_API TArray<FThalassaReplayEntry> List(const FString& Folder, int32 MaxEntries = 0);

	// Writes the sidecar of ReplayPath (<name>.thr -> <name>.json). False if it cannot be written.
	THALASSABRIDGEUE_API bool WriteSidecar(const FString& ReplayPath, const FString& MapPackage, const FThalassaMatchSummary& Summary);

	// Reads the sidecar of ReplayPath. False if there is none, it is unreadable or of another version.
	THALASSABRIDGEUE_API bool ReadSidecar(const FString& ReplayPath, FThalassaReplaySidecar& OutSidecar);
}
