#include "FrontEnd/ThalassaFrontEndGameMode.h"

#include "Blueprint/UserWidget.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include "Core/ThalassaLog.h"
#include "FrontEnd/ThalassaFrontEndSubsystem.h"
#include "FrontEnd/ThalassaFrontEndWidget.h"

AThalassaFrontEndGameMode::AThalassaFrontEndGameMode()
{
	PrimaryActorTick.bCanEverTick = true;
	DefaultPawnClass = nullptr;  // a menu: nothing to move
	HUDClass = AHUD::StaticClass();
}

void AThalassaFrontEndGameMode::BeginPlay()
{
	Super::BeginPlay();
	Screenshots.Parse();
	FParse::Value(FCommandLine::Get(), TEXT("ThalassaAutoQuit="), AutoQuitSeconds);
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (PC)
	{
		TSubclassOf<UThalassaFrontEndWidget> Class = FrontEndWidgetClass.LoadSynchronous();
		if (!Class)
		{
			if (!FrontEndWidgetClass.IsNull())
			{
				UE_LOG(LogThalassa, Warning, TEXT("FrontEnd: %s does not load; showing the native widget"),
				       *FrontEndWidgetClass.ToString());
			}
			Class = UThalassaFrontEndWidget::StaticClass();
		}
		Widget = CreateWidget<UThalassaFrontEndWidget>(PC, Class);
		if (Widget)
		{
			Widget->AddToViewport();
			FInputModeUIOnly Mode;
			Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
			PC->SetInputMode(Mode);
			PC->SetShowMouseCursor(true);
		}
	}
	if (UThalassaFrontEndSubsystem* FrontEnd = GetGameInstance() ? GetGameInstance()->GetSubsystem<UThalassaFrontEndSubsystem>() : nullptr)
	{
		FrontEnd->OnMenuShown();
	}
}

void AThalassaFrontEndGameMode::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	Screenshots.Tick(*GetWorld());
	if (!bQuitRequested && AutoQuitSeconds > 0.0f && GetWorld()->GetTimeSeconds() >= static_cast<double>(AutoQuitSeconds))
	{
		bQuitRequested = true;
		if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
		{
			PC->ConsoleCommand(TEXT("quit"));
		}
	}
}
