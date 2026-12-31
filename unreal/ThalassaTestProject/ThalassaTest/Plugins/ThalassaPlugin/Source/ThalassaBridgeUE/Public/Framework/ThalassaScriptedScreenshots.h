#pragma once

#include "CoreMinimal.h"

class UWorld;

// FThalassaScriptedScreenshots: -ThalassaScreenshot=<seconds>[,<seconds>...] for scripted windowed runs: one screenshot
// of the window (with the UI) at each moment of play time, to Saved/Screenshots/<platform>/ThalassaScreenshot.png
// (several: ThalassaScreenshot_<seconds>.png). Until the last one the mouse cursor is held in the middle of the window,
// so edge panning does not move the camera. Every Thalassa game mode with a view uses it (AThalassaGameModeBase, the
// front end's AThalassaFrontEndGameMode). Not a UObject: owned by value.
class THALASSABRIDGEUE_API FThalassaScriptedScreenshots
{
public:
	// Reads the command line (call from BeginPlay).
	void Parse();
	// Takes the shots that are due (call every frame).
	void Tick(UWorld& World);
	[[nodiscard]] bool IsPending() const { return !Seconds.IsEmpty(); }

private:
	TArray<float> Seconds;  // ascending; taken ones are removed
	bool bNamed = false;    // more than one requested: the file names carry the moment
};
