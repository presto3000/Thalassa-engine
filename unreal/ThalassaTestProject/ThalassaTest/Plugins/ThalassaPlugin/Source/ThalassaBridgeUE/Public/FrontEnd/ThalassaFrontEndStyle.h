#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"
#include "Layout/Margin.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateTypes.h"

#include "ThalassaFrontEndStyle.generated.h"

// The looks of the start menu, lobby and post-match screens (UThalassaFrontEndWidget, docs/front_end.md). Set in the
// Class Defaults of the Widget Blueprint that Scripts/create_thalassa_front_end.py generates from the project's UI pack;
// the C++ defaults are plain colored boxes and the engine font, so the native widget works without any asset.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaFrontEndStyle
{
	GENERATED_BODY()

	FThalassaFrontEndStyle();

	// Behind everything (full screen) and behind each panel.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FSlateBrush Background;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FSlateBrush Panel;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FMargin PanelPadding = FMargin(20.0f, 16.0f);
	// Space between the screen edge and the panels.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") float ScreenMargin = 40.0f;

	// Buttons: ordinary, the big call to action (PLAY, START), and a chosen option (the mode, the picked hero).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FButtonStyle Button;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FButtonStyle PrimaryButton;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FButtonStyle SelectedButton;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FVector2D PlayButtonSize = FVector2D(360.0, 84.0);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FVector2D ModeButtonSize = FVector2D(176.0, 52.0);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FVector2D HeroCardSize = FVector2D(180.0, 230.0);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") float SidePanelWidth = 440.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") float ReplayListHeight = 420.0f;

	// Text.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FSlateFontInfo TitleFont;    // THALASSA, VICTORY
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FSlateFontInfo HeadingFont;  // panel titles
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FSlateFontInfo ButtonFont;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FSlateFontInfo TextFont;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FSlateFontInfo SmallFont;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FLinearColor TextColor = FLinearColor::White;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FLinearColor LabelColor = FLinearColor(0.55f, 0.75f, 0.8f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FLinearColor AccentColor = FLinearColor(0.05f, 0.85f, 1.0f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FLinearColor WarningColor = FLinearColor(1.0f, 0.7f, 0.2f);

	// Server state (online / incompatible / offline or unknown).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FLinearColor OnlineColor = FLinearColor(0.2f, 0.9f, 0.3f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FLinearColor IncompatibleColor = FLinearColor(1.0f, 0.7f, 0.2f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FLinearColor OfflineColor = FLinearColor(1.0f, 0.3f, 0.25f);

	// Outcomes and teams (Dota's Radiant green / Dire red).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FLinearColor VictoryColor = FLinearColor(0.3f, 1.0f, 0.4f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") FLinearColor DefeatColor = FLinearColor(1.0f, 0.3f, 0.25f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|FrontEnd") TArray<FLinearColor> TeamColors = {
		FLinearColor(0.3f, 0.9f, 0.35f), FLinearColor(1.0f, 0.3f, 0.25f)};
};
