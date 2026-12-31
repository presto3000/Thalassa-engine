#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Fonts/SlateFontInfo.h"
#include "Styling/SlateBrush.h"

#include "Presentation/ThalassaAnnouncerView.h"
#include "Presentation/ThalassaRelationColors.h"

#include "ThalassaAnnouncerWidget.generated.h"

class IThalassaSimSource;
class UBorder;
class UCanvasPanel;
class USoundBase;
class UTextBlock;

// How one call-out looks and sounds.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaAnnouncementLook
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	FText Title;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	FLinearColor Color = FLinearColor::White;
	// Played (2D) when the banner shows; unset: silent.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	TObjectPtr<USoundBase> Sound;
};

// Everything the banner looks like apart from the per-call looks. The native defaults work without assets.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaAnnouncerStyle
{
	GENERATED_BODY()

	FThalassaAnnouncerStyle();

	// Behind the title and names (default: a translucent dark plate).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	FSlateBrush Background;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	FMargin Padding = FMargin(40.0f, 10.0f, 40.0f, 14.0f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	FSlateFontInfo TitleFont;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	FSlateFontInfo NameFont;
	// Between the killer and the victim (first blood, shutdown).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	FText Separator;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	FLinearColor SeparatorColor = FLinearColor(0.75f, 0.75f, 0.75f);
	// Hero names by their relation to the viewer (your team green, enemies red).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	FThalassaRelationColors NameColors;
	// The banner's center, as a fraction of the screen height from the top (under the clock).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	float TopFraction = 0.22f;
	// A banner's life: it pops in (PopScale -> 1 over PopSeconds), stays and fades over FadeSeconds. It lasts
	// BannerSeconds, or QueuedBannerSeconds while further calls wait.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	float BannerSeconds = 2.8f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	float QueuedBannerSeconds = 1.5f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	float PopSeconds = 0.18f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	float FadeSeconds = 0.45f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	float PopScale = 1.8f;
	// Calls waiting beyond this many drop the oldest waiting one (a team fight's flood).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|Announcer")
	int32 MaxQueued = 6;
};

// Dota's announcer banner (docs/kill_streaks.md): "FIRST BLOOD", "DOUBLE KILL" ... "RAMPAGE", "KILLING SPREE" ...
// "BEYOND GODLIKE", "SHUT DOWN", big in the upper middle of the screen with the hero names under it, popping in and
// fading out one after the other. Every player sees every call (it is not hidden by the fog of war).
// The player controller passes it the presenter's events (HandleSimEvent); the calls come from the simulation's kill
// streak events through ThalassaAnnouncer::AnnouncementsFor. Presentation only.
// Like the HUD, its tree is built in C++; its looks (Style, Looks per call, display names) are the Class Defaults of
// the Widget Blueprint Scripts/create_thalassa_hud.py generates, and the native class works without any asset.
UCLASS(Blueprintable)
class THALASSABRIDGEUE_API UThalassaAnnouncerWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	UThalassaAnnouncerWidget(const FObjectInitializer& ObjectInitializer);

	// --- Looks (Class Defaults of the Widget Blueprint) ------------------------------------------------------------
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Announcer")
	FThalassaAnnouncerStyle Style;
	// Title, color and sound per call (every call has a native default: Dota's English title).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Announcer")
	TMap<EThalassaAnnouncement, FThalassaAnnouncementLook> Looks;
	// Display names by UnitDef id ("Beast" for the footman row that draws it); missing: the GameData name.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|Announcer")
	TMap<int32, FText> UnitDisplayNames;

	// --- Calls -----------------------------------------------------------------------------------------------------
	// Queues the calls Event earns (none for most events), naming the heroes from Source's simulation and coloring them
	// by their relation to Source's viewer (a null Source: no names).
	void HandleSimEvent(const FThalassaSimEvent& Event, const IThalassaSimSource* Source);
	// Queues one call with the given names (an empty VictimName shows the killer only).
	UFUNCTION(BlueprintCallable, Category = "Thalassa|Announcer")
	void Announce(EThalassaAnnouncement Kind, FText KillerName, FLinearColor KillerColor, FText VictimName,
	              FLinearColor VictimColor);

	// Ages the banner by DeltaSeconds, shows the next waiting call when it is over (NativeTick calls it). Public for
	// tests.
	void TickBanner(float DeltaSeconds);

	[[nodiscard]] bool IsBannerShown() const { return bShowing; }
	[[nodiscard]] EThalassaAnnouncement GetShownKind() const { return Shown.Kind; }
	[[nodiscard]] FText GetBannerTitle() const;
	[[nodiscard]] FText GetBannerKiller() const;
	[[nodiscard]] FText GetBannerVictim() const;  // empty when the victim is not named
	[[nodiscard]] int32 GetQueuedCount() const { return Queue.Num(); }
	// The title and the killer's name as drawn (the call's color, the name by relation).
	[[nodiscard]] FLinearColor GetBannerTitleColor() const;
	[[nodiscard]] FLinearColor GetBannerKillerColor() const;

	// The look of Kind: its Looks entry, else the native default.
	[[nodiscard]] FThalassaAnnouncementLook GetLook(EThalassaAnnouncement Kind) const;

	// Builds the tree (see UThalassaHudWidget::Initialize: also without a player).
	virtual bool Initialize() override;

protected:
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	struct FCall
	{
		EThalassaAnnouncement Kind = EThalassaAnnouncement::FirstBlood;
		FText Killer;
		FLinearColor KillerColor = FLinearColor::White;
		FText Victim;
		FLinearColor VictimColor = FLinearColor::White;
	};

	void BuildTree();
	void Enqueue(FCall&& Call);
	void ShowNext();
	void ApplyMotion();
	UTextBlock* MakeText(const FSlateFontInfo& Font) const;

	UPROPERTY(Transient)
	TObjectPtr<UCanvasPanel> Root;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> Banner;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TitleText;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> KillerText;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> SeparatorText;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> VictimText;

	TArray<FCall> Queue;  // waiting, oldest first
	FCall Shown;
	bool bShowing = false;
	bool bBuilt = false;
	float Age = 0.0f;
	float Lifetime = 0.0f;
};
