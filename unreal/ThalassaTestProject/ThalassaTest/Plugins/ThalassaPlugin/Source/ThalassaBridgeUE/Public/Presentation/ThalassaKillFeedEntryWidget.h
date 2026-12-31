#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"

#include "ThalassaKillFeedEntryWidget.generated.h"

class UTextBlock;

// One line of the kill feed: who killed which hero (docs/kill_feed.md). Names are what players see, colored by their
// relation to the viewer; a killer that is gone already (it died in the same tick) has an empty name.
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaKillFeedEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|KillFeed") FText KillerName;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|KillFeed") FLinearColor KillerColor = FLinearColor::White;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|KillFeed") FText VictimName;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|KillFeed") FLinearColor VictimColor = FLinearColor::White;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa|KillFeed") bool bDenied = false;
};

// The look of one kill feed line. Abstract: its layout is the designer tree of a Widget Blueprint
// (WBP_ThalassaKillFeedEntry, built by Scripts/create_thalassa_kill_feed.py with Epic's UMG toolset), which must have
// the bound widgets below by name; C++ only fills them. OnEntrySet lets the Blueprint add its own touches.
UCLASS(Abstract, Blueprintable)
class THALASSABRIDGEUE_API UThalassaKillFeedEntryWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	// "killed" / "denied" / "died" (a killer that is gone) between the names, and their colors.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|KillFeed")
	FText KilledText;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|KillFeed")
	FText DeniedText;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|KillFeed")
	FText DiedText;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|KillFeed")
	FLinearColor ActionColor = FLinearColor(0.7f, 0.7f, 0.7f);
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|KillFeed")
	FLinearColor DeniedColor = FLinearColor(1.0f, 0.75f, 0.3f);

	UThalassaKillFeedEntryWidget(const FObjectInitializer& ObjectInitializer);

	UFUNCTION(BlueprintCallable, Category = "Thalassa|KillFeed")
	void SetEntry(const FThalassaKillFeedEntry& InEntry);
	UFUNCTION(BlueprintPure, Category = "Thalassa|KillFeed")
	const FThalassaKillFeedEntry& GetEntry() const { return Entry; }
	// The text between the names as shown (tests).
	[[nodiscard]] FText GetActionText() const;

protected:
	// After SetEntry filled the bound widgets.
	UFUNCTION(BlueprintImplementableEvent, Category = "Thalassa|KillFeed")
	void OnEntrySet(const FThalassaKillFeedEntry& InEntry);

	UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> KillerText;
	UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> VictimText;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UTextBlock> ActionText;

private:
	FThalassaKillFeedEntry Entry;
};
