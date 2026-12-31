#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Components/Button.h"

#include "FrontEnd/ThalassaFrontEndStyle.h"
#include "FrontEnd/ThalassaFrontEndTypes.h"

#include "ThalassaFrontEndWidget.generated.h"

class UHorizontalBox;
class UImage;
class UScrollBox;
class UTextBlock;
class UTexture2D;
class UThalassaFrontEndSubsystem;
class UVerticalBox;
class UWidget;
class UWidgetSwitcher;

// A button that runs a C++ handler when clicked (the front end's buttons are built in code, many per list).
UCLASS()
class THALASSABRIDGEUE_API UThalassaFrontEndButton : public UButton
{
	GENERATED_BODY()

public:
	void SetHandler(TFunction<void()> InHandler);
	// What a click does (tests press buttons this way).
	void Press() const;

private:
	UFUNCTION()
	void HandleClicked();

	TFunction<void()> Handler;
};

// Which screen the front end shows (follows UThalassaFrontEndSubsystem's state).
UENUM(BlueprintType)
enum class EThalassaFrontEndPage : uint8
{
	Menu,       // Menu and Searching
	Lobby,
	PostMatch,
};

// The start menu, lobby and post-match screens in one widget (docs/front_end.md), Dota 2 style:
//   Menu       title; top right the server panel (online / incompatible / offline, ping, players, matches, protocol)
//              and the replays box (newest first, WATCH plays one on its map); bottom center the mode choice
//              (SOLO / 5v5) and the one big button (FIND MATCH; while searching it shows the time and cancels)
//   Lobby      the hero pool as cards (portrait, name), the players of both teams with their picks, START MATCH once
//              your hero is picked, LEAVE
//   PostMatch  VICTORY / DEFEAT / MATCH ABANDONED, mode and duration, the scoreboard (hero, level, K / D, last hits,
//              denies, gold), CONTINUE back to the menu
// It reads UThalassaFrontEndSubsystem every frame and calls it on clicks; all flow logic lives there. Like the match
// HUD its tree is built in C++ and everything it looks like is Style + the hero maps below, set in the Class Defaults
// of the Widget Blueprint that Scripts/create_thalassa_front_end.py generates (WBP_ThalassaFrontEnd). The native class
// works without any asset.
UCLASS(Blueprintable)
class THALASSABRIDGEUE_API UThalassaFrontEndWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	// --- Looks (Class Defaults of the Widget Blueprint) ------------------------------------------------------------
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|FrontEnd")
	FThalassaFrontEndStyle Style;
	// Portraits and display names by UnitDef id (the Beast for the footman row); missing: the GameData name's initials.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|FrontEnd")
	TMap<int32, TObjectPtr<UTexture2D>> HeroPortraits;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|FrontEnd")
	TMap<int32, FText> HeroDisplayNames;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|FrontEnd")
	FText Title = NSLOCTEXT("ThalassaFrontEnd", "Title", "THALASSA");
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|FrontEnd")
	FText Subtitle = NSLOCTEXT("ThalassaFrontEnd", "Subtitle", "Dota 2 rules on a deterministic engine");

	// Builds the tree (here rather than in NativeOnInitialized, which UUserWidget skips for a native class without a
	// player: tests).
	virtual bool Initialize() override;

	// Re-reads FrontEnd (null: nothing changes) and updates every element; NativeTick calls it with the game instance's
	// subsystem. Public for tests.
	void Refresh(const UThalassaFrontEndSubsystem* FrontEnd);
	// The subsystem the widget drives (default: its game instance's). Tests set their own.
	void SetFrontEnd(UThalassaFrontEndSubsystem* InFrontEnd) { FrontEndOverride = InFrontEnd; }

	// --- What it shows (tests) -------------------------------------------------------------------------------------
	[[nodiscard]] EThalassaFrontEndPage GetPage() const { return Page; }
	[[nodiscard]] FText GetPlayButtonText() const;
	[[nodiscard]] FText GetServerStateText() const;
	[[nodiscard]] FText GetMessageText() const;
	[[nodiscard]] int32 GetReplayRowCount() const { return ReplayButtons.Num(); }
	[[nodiscard]] int32 GetHeroCardCount() const { return HeroCards.Num(); }
	[[nodiscard]] FText GetOutcomeText() const;
	[[nodiscard]] int32 GetScoreboardRowCount() const { return ScoreboardRows; }
	[[nodiscard]] bool IsStartEnabled() const;
	[[nodiscard]] FText GetStartButtonText() const;
	// The hero name the widget shows for a UnitDef (HeroDisplayNames, else the GameData name).
	[[nodiscard]] FText GetHeroName(int32 HeroDefId) const;

	// --- Clicks (what the buttons do; tests call them) ---------------------------------------------------------------
	void ClickMode(EThalassaMatchMode Mode);
	void ClickPlay();
	void ClickHero(int32 HeroDefId);
	void ClickStart();
	void ClickLeaveLobby();
	void ClickContinue();
	void ClickWatch(int32 ReplayIndex);

protected:
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	UThalassaFrontEndSubsystem* GetFrontEnd() const;

	void BuildTree();
	UWidget* BuildMenuPage();
	UWidget* BuildLobbyPage();
	UWidget* BuildPostMatchPage();
	UWidget* BuildServerPanel();
	UWidget* BuildReplayPanel();
	UTextBlock* MakeText(const FSlateFontInfo& Font, const FLinearColor& Color, const FText& Text = FText::GetEmpty());
	UThalassaFrontEndButton* MakeButton(const FButtonStyle& ButtonStyle, UWidget* Content, TFunction<void()> Handler);
	UThalassaFrontEndButton* MakeTextButton(const FButtonStyle& ButtonStyle, const FText& Label, TFunction<void()> Handler,
	                                        UTextBlock** OutLabel = nullptr);
	UWidget* MakePanel(UWidget* Content, float Width = 0.0f);

	void RefreshMenu(const UThalassaFrontEndSubsystem& FrontEnd);
	void RefreshServer(const UThalassaFrontEndSubsystem& FrontEnd);
	void RefreshReplays(const UThalassaFrontEndSubsystem& FrontEnd);
	void RefreshLobby(const UThalassaFrontEndSubsystem& FrontEnd);
	void RefreshPostMatch(const UThalassaFrontEndSubsystem& FrontEnd);
	void RebuildHeroCards(const UThalassaFrontEndSubsystem& FrontEnd);
	void RebuildScoreboard(const FThalassaMatchSummary& Summary);
	UWidget* MakeScoreboardRow(const TArray<FText>& Cells, const FLinearColor& Color, const FSlateFontInfo& Font);
	FLinearColor TeamColor(int32 Team) const;

	bool bBuilt = false;
	EThalassaFrontEndPage Page = EThalassaFrontEndPage::Menu;
	TWeakObjectPtr<UThalassaFrontEndSubsystem> FrontEndOverride;

	UPROPERTY(Transient) TObjectPtr<UWidgetSwitcher> Pages;
	// Menu.
	UPROPERTY(Transient) TObjectPtr<UThalassaFrontEndButton> SoloButton;
	UPROPERTY(Transient) TObjectPtr<UThalassaFrontEndButton> FiveVsFiveButton;
	UPROPERTY(Transient) TObjectPtr<UThalassaFrontEndButton> PlayButton;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PlayLabel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> MessageText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ServerStateText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ServerDetailText;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> ReplayList;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> NoReplaysText;
	UPROPERTY(Transient) TArray<TObjectPtr<UThalassaFrontEndButton>> ReplayButtons;
	TArray<FString> ShownReplayNames;  // what the replay list was built from
	int32 ShownModeLook = -1;  // the mode buttons' look as last set (bit 0 Solo chosen, bit 1 searching)
	// Lobby.
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LobbyModeText;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> HeroCardRow;
	UPROPERTY(Transient) TArray<TObjectPtr<UThalassaFrontEndButton>> HeroCards;
	TArray<int32> HeroCardIds;
	FString ShownLobby;  // the lobby (mode, seats, picks) the page shows
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> TeamTexts;
	UPROPERTY(Transient) TObjectPtr<UThalassaFrontEndButton> StartButton;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StartLabel;
	// Post match.
	UPROPERTY(Transient) TObjectPtr<UTextBlock> OutcomeText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> OutcomeDetailText;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> Scoreboard;
	int32 ScoreboardRows = 0;
	FDateTime ShownSummaryTime;  // the summary the scoreboard was built from
};
