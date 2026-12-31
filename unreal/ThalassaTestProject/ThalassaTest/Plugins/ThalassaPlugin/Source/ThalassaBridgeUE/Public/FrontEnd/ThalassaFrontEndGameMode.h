#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"

#include "Framework/ThalassaScriptedScreenshots.h"

#include "ThalassaFrontEndGameMode.generated.h"

class UThalassaFrontEndWidget;

// AThalassaFrontEndGameMode: the start menu's level (/Game/Thalassa/Maps/Lvl_ThalassaMenu, the game's default map;
// docs/front_end.md). No simulation, no pawn: it shows the front end's widget (start menu, lobby, post-match
// statistics; UThalassaFrontEndWidget) with the mouse cursor and UI input, and tells UThalassaFrontEndSubsystem that
// the menu is up. Which Widget Blueprint is shown is configuration: FrontEndWidgetClass in DefaultGame.ini (the native
// class, plain boxes, if unset). For scripted windowed runs -ThalassaScreenshot (FThalassaScriptedScreenshots) and
// -ThalassaAutoQuit=<seconds> (quit after that much time in the menu) work here as in a match.
UCLASS(Config = Game)
class THALASSABRIDGEUE_API AThalassaFrontEndGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AThalassaFrontEndGameMode();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Thalassa|FrontEnd")
	TSoftClassPtr<UThalassaFrontEndWidget> FrontEndWidgetClass;

	UFUNCTION(BlueprintPure, Category = "Thalassa|FrontEnd")
	UThalassaFrontEndWidget* GetWidget() const { return Widget; }

private:
	UPROPERTY(Transient)
	TObjectPtr<UThalassaFrontEndWidget> Widget;
	FThalassaScriptedScreenshots Screenshots;  // -ThalassaScreenshot, as in a match
	float AutoQuitSeconds = 0.0f;  // -ThalassaAutoQuit
	bool bQuitRequested = false;
};
