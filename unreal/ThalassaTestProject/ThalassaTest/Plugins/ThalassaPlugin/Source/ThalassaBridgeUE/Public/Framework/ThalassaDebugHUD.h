#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"

#include "Core/ThalassaSimEvents.h"

#include "ThalassaDebugHUD.generated.h"

// AThalassaDebugHUD: a content-free developer HUD drawn on the canvas (no UMG assets needed), the default HUD of
// every AThalassaGameModeBase mode. It shows, from the active simulation (IThalassaSimSource):
//   - the game mode's status lines (mode, tick, speed, connection ...),
//   - the viewer's player status (gold, level, XP, skill points),
//   - the first selected unit: stats, abilities with level / cooldown / mana, active modifiers,
//   - a log of the latest simulation events (casts, failures with the reason, kills, gold, levels ...),
//   - the controller's key help (H toggles it), bottom left (right of the minimap widget when it sits there).
// The minimap is a UMG widget of its own (UThalassaMinimapWidget, created by the player controller) and the health bars
// are world geometry (AThalassaHealthBars, drawn by the presenter); neither is drawn here.
// Presentation only: reads the simulation, never changes it. A real game HUD would be UMG; this one is for testing.
UCLASS()
class THALASSABRIDGEUE_API AThalassaDebugHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void BeginPlay() override;
	virtual void DrawHUD() override;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|HUD")
	bool bShowEventLog = true;

	// Attack started / projectile launched / XP events are frequent; off keeps the log readable.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|HUD")
	bool bLogFrequentEvents = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|HUD")
	int32 MaxEventLines = 14;

private:
	UFUNCTION()
	void HandleSimEvent(const FThalassaSimEvent& Event);

	void DrawLines(const TArray<FString>& Lines, float X, float& InOutY, const FLinearColor& Color);
	void DrawPanels();

	struct FLogLine
	{
		FString Text;
		FLinearColor Color;
	};
	TArray<FLogLine> EventLog;
	bool bSubscribed = false;
};
