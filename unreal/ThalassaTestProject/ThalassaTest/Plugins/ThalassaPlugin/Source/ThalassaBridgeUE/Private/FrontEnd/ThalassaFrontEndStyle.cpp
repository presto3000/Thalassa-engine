#include "FrontEnd/ThalassaFrontEndStyle.h"

#include "Styling/CoreStyle.h"

#include "Presentation/ThalassaHudStyle.h"

// Asset-free defaults in the HUD's colors; the generated Widget Blueprint replaces them with the UI pack's textures and
// the project font (Scripts/create_thalassa_front_end.py).
FThalassaFrontEndStyle::FThalassaFrontEndStyle()
{
	using ThalassaHudBrushes::RoundedBox;
	using ThalassaHudBrushes::Solid;
	Background = Solid(FLinearColor(0.005f, 0.015f, 0.02f, 1.0f));
	Panel = RoundedBox(FLinearColor(0.01f, 0.03f, 0.04f, 0.9f), FLinearColor(0.1f, 0.6f, 0.7f), 2.0f, 6.0f);

	const auto MakeButton = [](const FLinearColor& Fill, const FLinearColor& Outline)
	{
		FButtonStyle Style;
		Style.SetNormal(RoundedBox(Fill, Outline, 2.0f, 4.0f));
		Style.SetHovered(RoundedBox(Fill * 1.6f, FLinearColor::White, 2.0f, 4.0f));
		Style.SetPressed(RoundedBox(Fill * 0.7f, Outline, 2.0f, 4.0f));
		Style.SetDisabled(RoundedBox(FLinearColor(0.05f, 0.05f, 0.05f, 0.8f), FLinearColor(0.2f, 0.2f, 0.2f), 1.0f, 4.0f));
		Style.SetNormalPadding(FMargin(12.0f, 6.0f));
		Style.SetPressedPadding(FMargin(12.0f, 7.0f, 12.0f, 5.0f));
		return Style;
	};
	Button = MakeButton(FLinearColor(0.02f, 0.08f, 0.1f, 0.95f), FLinearColor(0.1f, 0.6f, 0.7f));
	PrimaryButton = MakeButton(FLinearColor(0.02f, 0.3f, 0.12f, 0.95f), FLinearColor(0.3f, 1.0f, 0.5f));
	SelectedButton = MakeButton(FLinearColor(0.05f, 0.35f, 0.45f, 0.95f), FLinearColor(0.5f, 1.0f, 1.0f));

	TitleFont = FCoreStyle::GetDefaultFontStyle("Bold", 44);
	HeadingFont = FCoreStyle::GetDefaultFontStyle("Bold", 18);
	ButtonFont = FCoreStyle::GetDefaultFontStyle("Bold", 16);
	TextFont = FCoreStyle::GetDefaultFontStyle("Regular", 13);
	SmallFont = FCoreStyle::GetDefaultFontStyle("Regular", 10);
}
