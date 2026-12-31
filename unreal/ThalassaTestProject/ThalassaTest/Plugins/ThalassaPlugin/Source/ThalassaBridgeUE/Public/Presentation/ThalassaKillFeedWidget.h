#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"

#include "Core/ThalassaSimEvents.h"
#include "Presentation/ThalassaKillFeedEntryWidget.h"
#include "Presentation/ThalassaRelationColors.h"

#include "ThalassaKillFeedWidget.generated.h"

class IThalassaSimSource;
class UPanelWidget;

namespace ThalassaKillFeed
{
	// Does Event add a kill feed line? Every hero death (HeroDied: killer, deny flag), for every player (it is not
	// hidden by the fog of war, like Dota's feed).
	THALASSABRIDGEUE_API bool IsFeedEvent(const FThalassaSimEvent& Event);
	// A line's opacity at Age of Lifetime seconds: full, then fading over the last FadeSeconds; 0 once it is over.
	THALASSABRIDGEUE_API float EntryOpacity(float Age, float Lifetime, float FadeSeconds);
}

// Dota's kill feed (docs/kill_feed.md): the latest hero deaths as lines "Assassin killed Wizard" ("denied", or
// "Wizard died" when the killer is gone), newest at the bottom, each fading out after EntrySeconds; at most
// MaxEntries. Abstract: its layout is the designer tree of a Widget Blueprint (WBP_ThalassaKillFeed, built by
// Scripts/create_thalassa_kill_feed.py with Epic's UMG toolset), which must have a panel named EntryList; the lines
// are EntryClass widgets added to it. The player controller passes it the presenter's events (HandleSimEvent).
// Presentation only.
UCLASS(Abstract, Blueprintable)
class THALASSABRIDGEUE_API UThalassaKillFeedWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	// --- Looks and rules (Class Defaults of the Widget Blueprint) ---------------------------------------------------
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|KillFeed")
	TSubclassOf<UThalassaKillFeedEntryWidget> EntryClass;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|KillFeed")
	int32 MaxEntries = 5;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|KillFeed")
	float EntrySeconds = 10.0f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|KillFeed")
	float FadeSeconds = 1.0f;
	// How the lines sit in EntryList when it is a vertical box: gap under each, horizontal alignment (right: they hug
	// the screen's right edge).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|KillFeed")
	float EntrySpacing = 3.0f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|KillFeed")
	TEnumAsByte<EHorizontalAlignment> EntryAlignment = HAlign_Right;
	// Names by their relation to the viewer (your team green, enemies red).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|KillFeed")
	FThalassaRelationColors NameColors;
	// Display names by UnitDef id ("Beast" for the footman row); missing: the GameData name.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Thalassa|KillFeed")
	TMap<int32, FText> UnitDisplayNames;

	// --- Lines ------------------------------------------------------------------------------------------------------
	// Adds the line Event earns (only hero deaths), named and colored from Source (null: no names).
	void HandleSimEvent(const FThalassaSimEvent& Event, const IThalassaSimSource* Source);
	UFUNCTION(BlueprintCallable, Category = "Thalassa|KillFeed")
	void AddEntry(const FThalassaKillFeedEntry& Entry);
	// Ages the lines, fades and drops the old ones (NativeTick calls it). Public for tests.
	void TickEntries(float DeltaSeconds);

	[[nodiscard]] int32 GetEntryCount() const { return Lines.Num(); }
	// Line Index, oldest first (null if out of range).
	[[nodiscard]] UThalassaKillFeedEntryWidget* GetEntryWidget(int32 Index) const;

protected:
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

	UPROPERTY(meta = (BindWidget)) TObjectPtr<UPanelWidget> EntryList;

private:
	void RemoveOldest();

	UPROPERTY(Transient) TArray<TObjectPtr<UThalassaKillFeedEntryWidget>> Lines;  // oldest first, as in EntryList
	TArray<float> Ages;
	bool bWarnedNoEntryClass = false;
};
