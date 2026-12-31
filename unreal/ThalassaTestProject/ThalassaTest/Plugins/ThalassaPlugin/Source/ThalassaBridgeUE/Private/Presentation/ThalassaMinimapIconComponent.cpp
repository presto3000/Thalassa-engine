#include "Presentation/ThalassaMinimapIconComponent.h"

FThalassaMinimapIcon FThalassaMinimapIcon::MakeHero()
{
	FThalassaMinimapIcon Icon;
	Icon.Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
	Icon.Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::HalfHeightRadius;  // a circle
	Icon.Size = 11.0f;
	Icon.OutlineWidth = 1.5f;
	Icon.DrawOrder = 2;
	return Icon;
}

FThalassaMinimapIcon FThalassaMinimapIcon::MakeUnit()
{
	return FThalassaMinimapIcon();  // plain 6-unit square, no outline
}

FThalassaMinimapIcon FThalassaMinimapIcon::MakeBuilding()
{
	FThalassaMinimapIcon Icon;
	Icon.Size = 9.0f;
	Icon.OutlineWidth = 1.0f;
	Icon.DrawOrder = 1;
	return Icon;
}

UThalassaMinimapIconComponent::UThalassaMinimapIconComponent()
	: Icon(FThalassaMinimapIcon::MakeHero())
{
	PrimaryComponentTick.bCanEverTick = false;
}
