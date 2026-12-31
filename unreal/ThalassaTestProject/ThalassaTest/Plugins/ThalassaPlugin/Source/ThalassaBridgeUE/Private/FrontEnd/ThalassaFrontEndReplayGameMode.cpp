#include "FrontEnd/ThalassaFrontEndReplayGameMode.h"

#include "Components/InputComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"

#include "FrontEnd/ThalassaFrontEndSubsystem.h"

void AThalassaFrontEndReplayGameMode::BeginPlay()
{
	Super::BeginPlay();  // loads the replay and binds the viewer's keys (on this game mode's input component)
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		EnableInput(PC);
		if (InputComponent)
		{
			InputComponent->BindKey(EKeys::F10, IE_Pressed, this, &AThalassaFrontEndReplayGameMode::BackToMenu);
		}
	}
}

FString AThalassaFrontEndReplayGameMode::ResolveReplayPath() const
{
	const UThalassaFrontEndSubsystem* FrontEnd = GetGameInstance() ? GetGameInstance()->GetSubsystem<UThalassaFrontEndSubsystem>() : nullptr;
	const FString Pending = FrontEnd ? FrontEnd->GetPendingReplayPath() : FString();
	return Pending.IsEmpty() ? Super::ResolveReplayPath() : Pending;
}

void AThalassaFrontEndReplayGameMode::BackToMenu()
{
	if (UThalassaFrontEndSubsystem* FrontEnd = GetGameInstance() ? GetGameInstance()->GetSubsystem<UThalassaFrontEndSubsystem>() : nullptr)
	{
		FrontEnd->ExitReplay();
	}
}

void AThalassaFrontEndReplayGameMode::GetStatusLines(TArray<FString>& OutLines) const
{
	Super::GetStatusLines(OutLines);
	OutLines.Add(TEXT("F10 back to the menu"));
}
