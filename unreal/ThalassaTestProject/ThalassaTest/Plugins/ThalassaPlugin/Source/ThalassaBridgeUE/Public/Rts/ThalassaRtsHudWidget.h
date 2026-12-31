#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Components/Button.h"
#include "Fonts/SlateFontInfo.h"

#include "Core/ThalassaRtsQueries.h"
#include "Rts/ThalassaRtsCommandCard.h"

#include "ThalassaRtsHudWidget.generated.h"

class UBorder;
class UHorizontalBox;
class UProgressBar;
class UTextBlock;
class UVerticalBox;
class UThalassaRtsHudWidget;

// What the RTS HUD shows this frame (built by AThalassaRtsPlayerController from the presented simulation).
struct THALASSABRIDGEUE_API FThalassaRtsHudView
{
	FThalassaRtsPlayerStatus Player;
	FText SelectionTitle;           // "worker x12", "barracks"; empty: nothing selected
	TArray<FText> SelectionLines;   // health, queue, what it carries ...
	bool bShowProgress = false;     // a building in production / under construction
	float Progress = 0.0f;          // 0..1
	FText ProgressLabel;
	TArray<FThalassaRtsCardEntry> Card;
	FText Banner;                   // VICTORY / DEFEAT; empty: none
};

// A command card button: tells the HUD which slot was clicked.
UCLASS()
class THALASSABRIDGEUE_API UThalassaRtsCardButton : public UButton
{
	GENERATED_BODY()

public:
	void Setup(UThalassaRtsHudWidget* InHud, int32 InSlot);

private:
	UFUNCTION()
	void HandleClicked();

	TWeakObjectPtr<UThalassaRtsHudWidget> Hud;
	int32 CardSlot = 0;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FThalassaRtsCardClickedSignature, int32, Slot);

// UThalassaRtsHudWidget: StarCraft 2's HUD for an Rts match (docs/rts.md), a widget tree built in C++ (like the front
// end): resources and supply at the top right ("Crystals 350  Gas 0  Supply 14 / 15"), the selection panel at the
// bottom (name, health, a building's queue with a progress bar), the command card to its right (Q W E R T: name, cost;
// a click is OnCardClicked), a line for refusals ("Not enough crystals.") and the end banner. It keeps clear of the
// minimap in the bottom right corner (MinimapClearance). The controller calls Refresh every frame.
UCLASS()
class THALASSABRIDGEUE_API UThalassaRtsHudWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	virtual bool Initialize() override;

	void Refresh(const FThalassaRtsHudView& View);

	// A message above the selection panel for Seconds (a refused order).
	void ShowMessage(const FText& Text, float Seconds = 2.5f);

	// Whether the cursor is over the selection panel or the command card (clicks there are not world clicks).
	bool IsCursorOverHud() const;

	UPROPERTY(BlueprintAssignable, Category = "Thalassa|Rts")
	FThalassaRtsCardClickedSignature OnCardClicked;

	// Look (a Widget Blueprint child may change them).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Rts")
	FSlateFontInfo Font;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Rts")
	FSlateFontInfo TitleFont;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Rts")
	FSlateFontInfo BannerFont;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Rts")
	FLinearColor PanelColor = FLinearColor(0.02f, 0.04f, 0.06f, 0.82f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Rts")
	FLinearColor TextColor = FLinearColor(0.85f, 0.95f, 1.0f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Rts")
	FLinearColor CrystalColor = FLinearColor(0.35f, 0.75f, 1.0f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Rts")
	FLinearColor WarningColor = FLinearColor(1.0f, 0.75f, 0.2f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Rts")
	FLinearColor DisabledColor = FLinearColor(0.45f, 0.45f, 0.45f);
	// Space kept free at the bottom right for the minimap (Slate units).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Rts")
	float MinimapClearance = 300.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Rts")
	FVector2D CardButtonSize = FVector2D(96.0, 72.0);

	// For tests and scripted checks.
	FText GetResourcesText() const;
	FText GetSelectionTitle() const;
	FText GetMessageText() const;
	FText GetBannerText() const;
	int32 GetVisibleCardButtons() const;
	FText GetCardButtonText(int32 Index) const;
	void ClickCardButton(int32 Index);

protected:
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	void BuildTree();
	UTextBlock* MakeText(const FSlateFontInfo& InFont, const FLinearColor& Color);
	UBorder* MakePanel(UWidget* Content);

	bool bBuilt = false;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ResourcesText;
	UPROPERTY(Transient) TObjectPtr<UBorder> SelectionPanel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TitleText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LinesText;
	UPROPERTY(Transient) TObjectPtr<UProgressBar> ProgressBar;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ProgressText;
	UPROPERTY(Transient) TObjectPtr<UBorder> CardPanel;
	UPROPERTY(Transient) TArray<TObjectPtr<UThalassaRtsCardButton>> CardButtons;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> CardTexts;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> MessageText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BannerText;
	float MessageSecondsLeft = 0.0f;
};
