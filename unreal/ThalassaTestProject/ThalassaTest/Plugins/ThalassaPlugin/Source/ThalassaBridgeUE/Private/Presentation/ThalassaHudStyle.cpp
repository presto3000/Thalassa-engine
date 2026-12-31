#include "Presentation/ThalassaHudStyle.h"

#include "Styling/CoreStyle.h"

// Asset-free defaults: rounded boxes in flat colors and the engine font. The generated Widget Blueprint replaces them
// with the UI pack's textures and the project font (Scripts/create_thalassa_hud.py).
namespace ThalassaHudStyleDefaults
{
	using ThalassaHudBrushes::RoundedBox;
	using ThalassaHudBrushes::Solid;

	FProgressBarStyle BarStyle(const FLinearColor& Background)
	{
		FProgressBarStyle Out;
		Out.SetBackgroundImage(Solid(Background));
		Out.SetFillImage(Solid(FLinearColor::White));  // tinted with the bar's color
		Out.SetMarqueeImage(Solid(FLinearColor::White));
		return Out;
	}
}

FThalassaHudSlotStyle::FThalassaHudSlotStyle()
{
	using namespace ThalassaHudStyleDefaults;
	Frame = RoundedBox(FLinearColor(0.02f, 0.08f, 0.1f, 0.95f), FLinearColor(0.1f, 0.8f, 0.9f), 2.0f, 4.0f);
	EmptyFrame = RoundedBox(FLinearColor(0.02f, 0.04f, 0.05f, 0.8f), FLinearColor(0.1f, 0.3f, 0.35f), 1.0f, 4.0f);
	HoverFrame = RoundedBox(FLinearColor(1.0f, 1.0f, 1.0f, 0.12f), FLinearColor(0.6f, 1.0f, 1.0f), 2.0f, 4.0f);
	CooldownFont = FCoreStyle::GetDefaultFontStyle("Bold", 20);
	InitialsFont = FCoreStyle::GetDefaultFontStyle("Bold", 18);
	SmallFont = FCoreStyle::GetDefaultFontStyle("Bold", 10);
	LearnButton = RoundedBox(FLinearColor(0.9f, 0.75f, 0.1f), FLinearColor(1.0f, 1.0f, 0.6f), 1.0f, 3.0f);
	LevelPipOn = Solid(FLinearColor(1.0f, 0.8f, 0.2f));
	LevelPipOff = Solid(FLinearColor(0.15f, 0.15f, 0.15f, 0.9f));
}

FThalassaHudStyle::FThalassaHudStyle()
{
	using namespace ThalassaHudStyleDefaults;
	PanelBackground = RoundedBox(FLinearColor(0.01f, 0.03f, 0.04f, 0.88f), FLinearColor(0.1f, 0.6f, 0.7f), 2.0f, 6.0f);
	PortraitFrame = RoundedBox(FLinearColor(0.02f, 0.1f, 0.12f), FLinearColor(0.1f, 0.8f, 0.9f), 2.0f, 4.0f);
	LevelBadge = RoundedBox(FLinearColor(0.85f, 0.5f, 0.05f), FLinearColor(1.0f, 0.8f, 0.3f), 1.0f, 6.0f);
	HealthBar = BarStyle(FLinearColor(0.05f, 0.08f, 0.05f, 0.95f));
	ManaBar = BarStyle(FLinearColor(0.03f, 0.05f, 0.1f, 0.95f));
	XpBar = BarStyle(FLinearColor(0.08f, 0.06f, 0.02f, 0.95f));
	GoldBackground = RoundedBox(FLinearColor(0.02f, 0.04f, 0.05f, 0.9f), FLinearColor(0.5f, 0.4f, 0.1f), 1.0f, 4.0f);
	GoldIcon = RoundedBox(FLinearColor(1.0f, 0.8f, 0.2f), FLinearColor(0.6f, 0.4f, 0.0f), 1.0f, 11.0f);
	ModifierFrame = RoundedBox(FLinearColor(0.02f, 0.03f, 0.04f, 0.9f), FLinearColor::White, 2.0f, 4.0f);
	ClockBackground = RoundedBox(FLinearColor(0.01f, 0.03f, 0.04f, 0.85f), FLinearColor(0.1f, 0.6f, 0.7f), 1.0f, 6.0f);
	TitleFont = FCoreStyle::GetDefaultFontStyle("Bold", 14);
	TextFont = FCoreStyle::GetDefaultFontStyle("Bold", 11);
	SmallFont = FCoreStyle::GetDefaultFontStyle("Regular", 9);
	ClockFont = FCoreStyle::GetDefaultFontStyle("Bold", 22);
	RespawnBackground = RoundedBox(FLinearColor(0.08f, 0.01f, 0.01f, 0.85f), FLinearColor(0.7f, 0.15f, 0.1f), 1.0f, 6.0f);
	RespawnFont = FCoreStyle::GetDefaultFontStyle("Bold", 18);
	GoldPopupFont = FCoreStyle::GetDefaultFontStyle("Bold", 16);
	TooltipBackground = RoundedBox(FLinearColor(0.02f, 0.025f, 0.03f, 0.96f), FLinearColor(0.15f, 0.2f, 0.22f), 1.0f, 4.0f);
	TooltipHeaderBackground = Solid(FLinearColor(0.07f, 0.09f, 0.1f, 1.0f));
	TooltipTitleFont = FCoreStyle::GetDefaultFontStyle("Bold", 15);
	TooltipFont = FCoreStyle::GetDefaultFontStyle("Bold", 10);
	TooltipDescriptionFont = FCoreStyle::GetDefaultFontStyle("Regular", 10);

	ItemSlot.Size = FVector2D(56.0, 44.0);
	ItemSlot.IconPadding = FMargin(4.0f);
	ItemSlot.CooldownFont = FCoreStyle::GetDefaultFontStyle("Bold", 16);
	ItemSlot.InitialsFont = FCoreStyle::GetDefaultFontStyle("Bold", 14);
	BackpackSlot = ItemSlot;
	BackpackSlot.Size = FVector2D(44.0, 34.0);
	BackpackSlot.IconPadding = FMargin(3.0f);
	BackpackSlot.InitialsFont = FCoreStyle::GetDefaultFontStyle("Bold", 11);
	BackpackSlot.Frame = RoundedBox(FLinearColor(0.02f, 0.05f, 0.06f, 0.9f), FLinearColor(0.2f, 0.4f, 0.45f), 1.0f, 3.0f);
	ShopSlot = ItemSlot;
	ShopSlot.Size = FVector2D(60.0, 46.0);
	ShopSlot.CornerColor = GoldColor;

	ShopBackground = PanelBackground;
	ShopSellBackground = RoundedBox(FLinearColor(0.05f, 0.03f, 0.01f, 0.9f), FLinearColor(0.5f, 0.4f, 0.1f), 1.0f, 4.0f);
}
