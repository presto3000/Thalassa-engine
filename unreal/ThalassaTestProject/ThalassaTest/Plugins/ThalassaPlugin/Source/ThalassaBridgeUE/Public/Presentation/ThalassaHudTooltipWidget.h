#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"

#include "Presentation/ThalassaHudStyle.h"
#include "Presentation/ThalassaHudView.h"

#include "ThalassaHudTooltipWidget.generated.h"

class UHorizontalBox;
class UTextBlock;
class UVerticalBox;
class UWrapBox;

// Dota's tooltip (docs/hud.md): a panel the HUD shows next to a hovered ability button, item slot or shop item. Made and
// styled by UThalassaHudWidget (Setup builds the tree: UE's Python cannot); it shows an FThalassaTooltipView (an
// ability's below; an item's has its price in the header, its bonuses as values and what a click / drag does last):
//   [ SAVAGE ROAR                  LEVEL 2 / 4 ]   header
//   ABILITY: No Target  AFFECTS: Enemy Units  DAMAGE TYPE: Magical
//   ---------------------------------------------
//   description (wrapped)
//   DAMAGE: 60 / 90 / 120 / 150                    the current level's value bright, the others grey
//   SLOW DURATION: 2 / 2.5 / 3 / 3.5
//   ---------------------------------------------
//   COOLDOWN: 14 / 13 / 12 / 11   MANA: 75 / 90 / 105 / 120
//   NEXT LEVEL AT HERO LEVEL 6                     the footer: a warning (red) or a hint
// Rows are rebuilt only when the view changes, and every line wraps at the panel's fixed inner width (Style.TooltipWidth
// minus its padding), so the text never reflows while the tooltip is shown. Never hit-testable: it does not steal the
// hover from the button.
UCLASS(NotBlueprintable)
class THALASSABRIDGEUE_API UThalassaHudTooltipWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	void Setup(const FThalassaHudStyle& HudStyle);
	// Shows View (cheap when it did not change). Only the header / footer changed (the gold still missing, a cooldown):
	// those texts change in place; anything else rebuilds the rows, laid out at once (no frame without a size).
	void SetView(const FThalassaTooltipView& View);
	[[nodiscard]] const FThalassaTooltipView& GetView() const { return Shown; }
	// How often the rows were rebuilt (tests: a footer change must not rebuild them).
	[[nodiscard]] int32 GetRebuildCount() const { return RebuildCount; }

private:
	UTextBlock* MakeText(const FSlateFontInfo& Font, const FLinearColor& Color, const FString& Text) const;
	UWidget* MakeSeparator() const;
	// "LABEL: a / b / c" with Row.Current in the current color; LabelColor / ValueColor override the style's.
	UWidget* MakeRow(const FThalassaTooltipRow& Row, const FLinearColor& LabelColor, const FLinearColor& ValueColor) const;
	void Rebuild();
	void ApplyHeader();
	void ApplyFooter();
	// The width the rows wrap at: the panel's width minus its padding.
	float ContentWidth() const;
	UWrapBox* MakeWrapBox(const FVector2D& InnerPadding) const;

	FThalassaHudStyle Style;
	FThalassaTooltipView Shown;
	bool bHasView = false;
	int32 RebuildCount = 0;

	UPROPERTY(Transient) TObjectPtr<UTextBlock> TitleText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LevelText;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> Body;  // everything under the header, rebuilt on a change
	UPROPERTY(Transient) TObjectPtr<UTextBlock> FooterBlock;  // the last line (in Body; null without a footer)
};
