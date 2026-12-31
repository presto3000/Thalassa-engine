#include "Framework/ThalassaScriptedScreenshots.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

#include "Core/ThalassaLog.h"

void FThalassaScriptedScreenshots::Parse()
{
	Seconds.Reset();
	FString Shots;
	if (FParse::Value(FCommandLine::Get(), TEXT("ThalassaScreenshot="), Shots, /*bShouldStopOnSeparator=*/false))
	{
		TArray<FString> Moments;
		Shots.ParseIntoArray(Moments, TEXT(","));
		for (const FString& Moment : Moments)
		{
			const float At = FCString::Atof(*Moment);
			if (At > 0.0f)
			{
				Seconds.Add(At);
			}
		}
		Seconds.Sort();
	}
	bNamed = Seconds.Num() > 1;
}

void FThalassaScriptedScreenshots::Tick(UWorld& World)
{
	if (Seconds.IsEmpty())
	{
		return;
	}
	// Nobody moves the mouse in a scripted run: the cursor would sit on the window's edge and pan the camera off the
	// map. Keep it in the middle until the shot.
	if (APlayerController* PC = World.GetFirstPlayerController())
	{
		int32 SizeX = 0;
		int32 SizeY = 0;
		PC->GetViewportSize(SizeX, SizeY);
		PC->SetMouseLocation(SizeX / 2, SizeY / 2);
	}
	if (World.GetTimeSeconds() < static_cast<double>(Seconds[0]))
	{
		return;
	}
	const FString Name = bNamed ? FString::Printf(TEXT("ThalassaScreenshot_%g.png"), Seconds[0]) : FString(TEXT("ThalassaScreenshot.png"));
	Seconds.RemoveAt(0);
	const FString Path = FPaths::ScreenShotDir() / Name;
	FScreenshotRequest::RequestScreenshot(Path, /*bShowUI=*/true, /*bAddFilenameSuffix=*/false);
	UE_LOG(LogThalassa, Display, TEXT("Screenshot requested: %s"), *FPaths::ConvertRelativePathToFull(Path));
}
