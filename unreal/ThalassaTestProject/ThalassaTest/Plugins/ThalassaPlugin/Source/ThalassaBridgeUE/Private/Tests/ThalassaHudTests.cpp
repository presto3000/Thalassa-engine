// Unreal automation tests for the match HUD (docs/hud.md): the slot / number rules (Presentation/ThalassaHudView.h),
// the native widget without any asset, and the configured Widget Blueprint (Scripts/create_thalassa_hud.py) showing a
// local match: pools, abilities (levels, "+", cooldown sweep), items and backpack, buffs, the clock, a unit that may not
// be commanded. Clicks and drags need a window and are covered through the player controller's API in
// ThalassaSandbox/Private/Tests. Run:
//   UnrealEditor-Cmd.exe <project>.uproject -ExecCmds="Automation RunTests Thalassa; Quit" -unattended -nullrhi -nosound

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ThalassaTestFlags.h"
#include "Tests/ThalassaTestWorld.h"

#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"

#include "Framework/ThalassaPlayerControllerBase.h"
#include "Local/ThalassaWorldSubsystem.h"
#include "Presentation/ThalassaHudSlotWidget.h"
#include "Presentation/ThalassaHudTooltipWidget.h"
#include "Presentation/ThalassaHudView.h"
#include "Presentation/ThalassaHudWidget.h"
#include "Presentation/ThalassaShopView.h"
#include "Presentation/ThalassaShopWidget.h"
#include "Presentation/ThalassaSpellbookWidget.h"

namespace ThalassaHudTestIds
{
	// GameData ids (thalassa/sim/game_data.hpp, modifiers.hpp).
	constexpr int32 kBeast = 101;  // the footman row, drawn as the Beast
	constexpr int32 kSavageRoar = 210;
	constexpr int32 kHealingPotion = 301;
	constexpr int32 kShortBlade = 302;
	constexpr int32 kSpellCloak = 304;
	constexpr int32 kStunRod = 311;
	constexpr int32 kVitalityGem = 305;
	constexpr int32 kRegenRing = 307;
	constexpr int32 kModStun = 3;
	constexpr int32 kLevel3Xp = 640;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHudViewRulesTest, "Thalassa.Hud.ViewRules", kThalassaTestFlags)
bool FThalassaHudViewRulesTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaHud;
	TestEqual(TEXT("cooldown: whole seconds, rounded up"), FormatCooldown(11.2f), FString(TEXT("12")));
	TestEqual(TEXT("cooldown: under a second shows 1"), FormatCooldown(0.1f), FString(TEXT("1")));
	TestEqual(TEXT("cooldown: ready shows nothing"), FormatCooldown(0.0f), FString());
	TestEqual(TEXT("sweep fraction"), CooldownFraction(3.0f, 12.0f), 0.25f);
	TestEqual(TEXT("sweep clamped"), CooldownFraction(20.0f, 12.0f), 1.0f);
	TestEqual(TEXT("no total: no sweep"), CooldownFraction(3.0f, 0.0f), 0.0f);
	TestEqual(TEXT("pool"), FormatPool(819.2f, 1000.0f), FString(TEXT("820 / 1000")));
	TestEqual(TEXT("pool at a sliver of health"), FormatPool(0.3f, 500.0f), FString(TEXT("1 / 500")));
	TestEqual(TEXT("regeneration"), FormatRegen(2.0f), FString(TEXT("+2.0")));
	TestEqual(TEXT("no regeneration"), FormatRegen(0.0f), FString());
	TestEqual(TEXT("clock"), FormatClock(65.9), FString(TEXT("01:05")));
	TestEqual(TEXT("clock past an hour"), FormatClock(3725.0), FString(TEXT("1:02:05")));
	TestEqual(TEXT("initials of two words"), Initials(TEXT("savage roar")), FString(TEXT("SR")));
	TestEqual(TEXT("initials of one word"), Initials(TEXT("hammer")), FString(TEXT("HA")));
	TestEqual(TEXT("title case"), TitleCase(TEXT("rending fury")), FString(TEXT("Rending Fury")));
	TestEqual(TEXT("XP bar"), XpFraction(440, 240, 640), 0.5f);
	TestEqual(TEXT("XP bar at max level"), XpFraction(64000, 63900, 0), 1.0f);

	// Abilities.
	FThalassaAbilityStatus Ability;
	TestTrue(TEXT("empty ability slot"), MakeAbilitySlot(Ability, 100.0f, TEXT("Q"), true).IsEmpty());
	Ability.AbilityId = 210;
	Ability.Name = TEXT("savage roar");
	Ability.MaxLevel = 4;
	Ability.ManaCost = 74.5f;
	Ability.CooldownSeconds = 12.0f;
	Ability.bLearnable = true;
	FThalassaHudSlotView View = MakeAbilitySlot(Ability, 500.0f, TEXT("Q"), true);
	TestTrue(TEXT("unlearned: shaded, not clickable, learnable"),
	         View.Shade == EThalassaHudSlotShade::Unlearned && !View.bClickable && View.bLearnable);
	TestEqual(TEXT("mana cost in the corner, rounded up"), View.CornerText, FString(TEXT("75")));
	TestEqual(TEXT("hotkey"), View.Hotkey, FString(TEXT("Q")));
	TestFalse(TEXT("an enemy's ability: no learn button"), MakeAbilitySlot(Ability, 500.0f, TEXT("Q"), false).bLearnable);
	Ability.Level = 2;
	Ability.bLearnable = false;
	Ability.bCastable = true;
	View = MakeAbilitySlot(Ability, 500.0f, TEXT("Q"), true);
	TestTrue(TEXT("ready: plain and clickable"), View.Shade == EThalassaHudSlotShade::None && View.bClickable &&
	         View.CooldownText.IsEmpty() && View.Level == 2 && View.MaxLevel == 4);
	TestFalse(TEXT("not commandable: not clickable"), MakeAbilitySlot(Ability, 500.0f, TEXT("Q"), false).bClickable);
	Ability.bCastable = false;
	TestTrue(TEXT("short of mana: blue"), MakeAbilitySlot(Ability, 50.0f, TEXT("Q"), true).Shade == EThalassaHudSlotShade::NoMana);
	TestTrue(TEXT("silenced: grey"), MakeAbilitySlot(Ability, 500.0f, TEXT("Q"), true).Shade == EThalassaHudSlotShade::Disabled);
	Ability.CooldownRemainingSeconds = 3.0f;
	View = MakeAbilitySlot(Ability, 500.0f, TEXT("Q"), true);
	TestTrue(TEXT("cooling down: seconds and a quarter sweep, no shade"), View.CooldownText == TEXT("3") &&
	         View.CooldownFraction == 0.25f && View.Shade == EThalassaHudSlotShade::None);

	// Items.
	FThalassaItemStatus Item;
	TestTrue(TEXT("empty item slot"), MakeItemSlot(Item, 0, true).IsEmpty());
	Item.ItemId = 301;
	Item.Name = TEXT("healing potion");
	Item.Charges = 2;
	Item.bHasActive = true;
	Item.bActive = true;
	Item.bUsable = true;
	Item.CooldownSeconds = 1.0f;
	Item.ReadySeconds = 6.0f;
	View = MakeItemSlot(Item, 0, true);
	TestTrue(TEXT("usable consumable: clickable, draggable, charges"), View.bClickable && View.bDraggable &&
	         View.CornerText == TEXT("2") && View.Shade == EThalassaHudSlotShade::None);
	View = MakeItemSlot(Item, 6, true);
	TestTrue(TEXT("backpack: dim, not usable, still movable"), View.Shade == EThalassaHudSlotShade::Inactive &&
	         !View.bClickable && View.bDraggable);
	Item.ReadyRemainingSeconds = 3.0f;
	View = MakeItemSlot(Item, 2, true);
	TestTrue(TEXT("back from the backpack: dim with the wait as a sweep"), View.Shade == EThalassaHudSlotShade::Inactive &&
	         View.CooldownText == TEXT("3") && View.CooldownFraction == 0.5f);
	Item.ReadyRemainingSeconds = 0.0f;
	Item.bUsable = false;
	TestTrue(TEXT("stunned: grey"), MakeItemSlot(Item, 2, true).Shade == EThalassaHudSlotShade::Disabled);
	Item.bHasActive = false;
	TestFalse(TEXT("a passive item is not clickable"), MakeItemSlot(Item, 2, true).bClickable);
	TestFalse(TEXT("an enemy's item does not move"), MakeItemSlot(Item, 2, false).bDraggable);

	// Change detection.
	FThalassaHudSlotView A = MakeItemSlot(Item, 2, true);
	FThalassaHudSlotView B = A;
	TestTrue(TEXT("same view"), A.SameAs(B));
	B.CornerText = TEXT("3");
	TestFalse(TEXT("a changed text is a change"), A.SameAs(B));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHudNativeWidgetTest, "Thalassa.Hud.NativeWidget", kThalassaTestFlags)
bool FThalassaHudNativeWidgetTest::RunTest(const FString& Parameters)
{
	// The C++ class alone (no Widget Blueprint, no assets) builds its whole tree and shows a unit.
	FThalassaTestWorld Test(TEXT("ThalassaHudNativeWidgetTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	UThalassaHudWidget* Hud = CreateWidget<UThalassaHudWidget>(Test.World, UThalassaHudWidget::StaticClass());
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("native HUD"), Hud))
	{
		return false;
	}
	if (!TestTrue(TEXT("4 ability and 9 item slots, without a player"), Hud->GetAbilitySlot(3) && !Hud->GetAbilitySlot(4) &&
	              Hud->GetItemSlot(8) && !Hud->GetItemSlot(9)))
	{
		return false;
	}
	Hud->Refresh(nullptr);
	TestFalse(TEXT("no simulation: no panel"), Hud->IsPanelVisible());
	TestEqual(TEXT("no simulation: the clock at zero"), Hud->GetClockText().ToString(), FString(TEXT("00:00")));

	Sim->StartMatch(3);
	const FThalassaEntityHandle Creep = Sim->SpawnUnitFromDef(104, FVector::ZeroVector, Sim->GetLocalPlayerId(), Sim->GetLocalTeam());
	Hud->SetShownUnit(Creep, true);
	Hud->Refresh(Sim);
	TestTrue(TEXT("a creep is shown"), Hud->IsPanelVisible());
	const FThalassaEntityInfo& Info = Hud->GetShownInfo();
	TestEqual(TEXT("its pool"), Hud->GetHealthText().ToString(), ThalassaHud::FormatPool(Info.Health, Info.MaxHealth));
	TestTrue(TEXT("no abilities, items or level"), Info.Abilities.Num() == 0 && Info.Items.Num() == 0 && Info.Level == 0);
	const UThalassaHudSlotWidget* FirstSlot = Hud->GetAbilitySlot(0);
	TestTrue(TEXT("no icon without a Blueprint"), FirstSlot && !FirstSlot->GetIcon());

	Hud->SetShownUnit(FThalassaEntityHandle(), false);
	Hud->Refresh(Sim);
	TestFalse(TEXT("nothing to show: the panel hides"), Hud->IsPanelVisible());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHudConfiguredWidgetTest, "Thalassa.Hud.ConfiguredWidget", kThalassaTestFlags)
bool FThalassaHudConfiguredWidgetTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaHudTestIds;
	// The project's HUD (Config/DefaultGame.ini -> the generated Widget Blueprint), also for controller subclasses.
	UClass* HudClass = GetDefault<AThalassaPlayerControllerBase>()->HudWidgetClass.LoadSynchronous();
	if (!TestNotNull(TEXT("HudWidgetClass is configured and loads"), HudClass) ||
	    !TestTrue(TEXT("a Widget Blueprint of UThalassaHudWidget"), HudClass != UThalassaHudWidget::StaticClass() &&
	              HudClass->IsChildOf(UThalassaHudWidget::StaticClass())))
	{
		return false;
	}
	const UThalassaHudWidget* Defaults = GetDefault<UThalassaHudWidget>(HudClass);
	TestNotNull(TEXT("cooldown material set"), Defaults->CooldownMaterial.Get());
	TestTrue(TEXT("the Beast's four abilities have icons"), Defaults->AbilityIcons.Contains(210) && Defaults->AbilityIcons.Contains(211) &&
	         Defaults->AbilityIcons.Contains(212) && Defaults->AbilityIcons.Contains(213));
	TestTrue(TEXT("looks are textures from the UI pack"), Defaults->Style.AbilitySlot.Frame.GetResourceObject() != nullptr &&
	         Defaults->Style.PanelBackground.GetResourceObject() != nullptr);

	FThalassaTestWorld Test(TEXT("ThalassaHudConfiguredWidgetTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	UThalassaHudWidget* Hud = CreateWidget<UThalassaHudWidget>(Test.World, HudClass);
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("HUD widget"), Hud))
	{
		return false;
	}
	Sim->StartMatch(11);
	// Every GameData item has its icon (drawn by Scripts/generate_item_icons.py, imported as T_Item_<id>).
	for (const FThalassaItemDefInfo& Item : ThalassaSimQueries::GetItemDefs(Sim->GetPresentedSim()))
	{
		const TObjectPtr<UTexture2D>* Icon = Defaults->ItemIcons.Find(Item.ItemId);
		TestTrue(FString::Printf(TEXT("item %d (%s) has an icon"), Item.ItemId, *Item.Name), Icon && Icon->Get() != nullptr);
	}
	const int32 Player = Sim->GetLocalPlayerId();
	const FThalassaEntityHandle Beast = Sim->SpawnUnitFromDef(kBeast, FVector::ZeroVector, Player, Sim->GetLocalTeam());
	(void)Sim->SpawnShop(FVector(200.0f, 0.0f, 0.0f), 3, 700.0f, -1);
	Sim->GrantExperience(Beast, kLevel3Xp);  // hero level 3: three skill points
	Sim->LearnAbility(Beast, 0);
	Sim->BuyItem(Beast, kHealingPotion);
	Sim->BuyItem(Beast, kHealingPotion);
	Sim->BuyItem(Beast, kRegenRing);
	Sim->MoveItem(Beast, 1, 6);
	Hud->SetShownUnit(Beast, true);
	Hud->Refresh(Sim);
	if (!TestTrue(TEXT("the Beast is shown"), Hud->IsPanelVisible()))
	{
		return false;
	}
	const FThalassaEntityInfo& Info = Hud->GetShownInfo();
	TestEqual(TEXT("health text"), Hud->GetHealthText().ToString(), ThalassaHud::FormatPool(Info.Health, Info.MaxHealth));
	TestEqual(TEXT("mana text"), Hud->GetManaText().ToString(), ThalassaHud::FormatPool(Info.Mana, Info.MaxMana));
	TestEqual(TEXT("gold of the viewer"), Hud->GetGoldText().ToString(), FString::FromInt(Sim->GetPlayerStatus(Player).Gold));

	UThalassaHudSlotWidget* Roar = Hud->GetAbilitySlot(0);
	UThalassaHudSlotWidget* Fury = Hud->GetAbilitySlot(1);
	UThalassaHudSlotWidget* Ultimate = Hud->GetAbilitySlot(3);
	if (!TestTrue(TEXT("ability slots"), Roar && Fury && Ultimate))
	{
		return false;
	}
	TestEqual(TEXT("Q is savage roar"), Roar->GetView().Id, kSavageRoar);
	TestEqual(TEXT("hotkey Q"), Roar->GetView().Hotkey, FString(TEXT("Q")));
	TestNotNull(TEXT("with its icon"), Roar->GetIcon());
	TestEqual(TEXT("one pip per level"), Roar->GetShownPipCount(), Roar->GetView().MaxLevel);
	TestTrue(TEXT("learned level 1, level 2 learnable at hero level 3: '+'"), Roar->GetView().Level == 1 && Roar->IsLearnButtonShown());
	TestTrue(TEXT("W not learned: shaded"), Fury->GetView().Shade == EThalassaHudSlotShade::Unlearned && !Fury->GetView().bClickable);
	TestFalse(TEXT("the ultimate needs hero level 6: no '+'"), Ultimate->IsLearnButtonShown());

	UThalassaHudSlotWidget* Potion = Hud->GetItemSlot(0);
	UThalassaHudSlotWidget* Ring = Hud->GetItemSlot(6);
	if (!TestTrue(TEXT("item slots"), Potion && Ring))
	{
		return false;
	}
	TestTrue(TEXT("potion: two charges, usable"), Potion->GetView().Id == kHealingPotion &&
	         Potion->GetCornerText().ToString() == TEXT("2") && Potion->GetView().bClickable);
	TestTrue(TEXT("ring in the backpack: dim, not usable"), Ring->GetView().Id == kRegenRing &&
	         Ring->GetView().Shade == EThalassaHudSlotShade::Inactive && !Ring->GetView().bClickable);
	TestTrue(TEXT("the slot it left is empty"), Hud->GetItemSlot(1) && Hud->GetItemSlot(1)->GetView().IsEmpty());

	// A cast: the sweep's material gets the fraction left; the seconds are shown.
	Sim->CastAbility(Beast, 0, FThalassaEntityHandle(), FVector::ZeroVector);
	Sim->StepTicks(60);
	Hud->Refresh(Sim);
	const FThalassaHudSlotView& Cooling = Roar->GetView();
	TestTrue(TEXT("on cooldown"), !Cooling.CooldownText.IsEmpty() && Cooling.CooldownFraction > 0.0f && Cooling.CooldownFraction < 1.0f);
	TestEqual(TEXT("seconds shown"), Roar->GetCooldownText().ToString(), Cooling.CooldownText);
	if (UMaterialInstanceDynamic* Sweep = Roar->GetCooldownMaterial(); TestNotNull(TEXT("sweep material"), Sweep))
	{
		TestEqual(TEXT("sweep progress"), Sweep->K2_GetScalarParameterValue(TEXT("Progress")), Cooling.CooldownFraction);
	}
	TestEqual(TEXT("clock after a second"), Hud->GetClockText().ToString(), FString(TEXT("00:01")));

	// A debuff shows above the panel.
	Sim->ApplyModifier(Beast, kModStun, FThalassaEntityHandle());
	Sim->StepTicks(1);
	Hud->Refresh(Sim);
	TestEqual(TEXT("one modifier chip"), Hud->GetShownModifierCount(), 1);

	// The same unit seen by someone who may not command it: nothing to click, learn or move.
	Hud->SetShownUnit(Beast, false);
	Hud->Refresh(Sim);
	TestFalse(TEXT("no learn button"), Roar->IsLearnButtonShown());
	TestFalse(TEXT("ability not clickable"), Roar->GetView().bClickable);
	TestFalse(TEXT("item not movable"), Potion->GetView().bDraggable);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHudGoldPopupRulesTest, "Thalassa.Hud.GoldPopupRules", kThalassaTestFlags)
bool FThalassaHudGoldPopupRulesTest::RunTest(const FString& Parameters)
{
	// Dota shows a kill's "+38" to its killer only; respawn countdowns round up.
	FThalassaSimEvent Gold;
	Gold.Type = EThalassaSimEventType::GoldEarned;
	Gold.Source.Index = 4;  // a killer
	Gold.Source.Generation = 1;
	Gold.Value = 38.0f;
	Gold.Value2 = 1.0f;
	TestTrue(TEXT("the viewer's last hit"), ThalassaHud::IsGoldPopupFor(Gold, 1));
	TestFalse(TEXT("another player's"), ThalassaHud::IsGoldPopupFor(Gold, 2));
	TestFalse(TEXT("no viewer (replay overview)"), ThalassaHud::IsGoldPopupFor(Gold, -1));
	FThalassaSimEvent Share = Gold;
	Share.Source = FThalassaEntityHandle();
	TestFalse(TEXT("a team share (no killer)"), ThalassaHud::IsGoldPopupFor(Share, 1));
	FThalassaSimEvent Other = Gold;
	Other.Type = EThalassaSimEventType::XpGained;
	TestFalse(TEXT("not gold"), ThalassaHud::IsGoldPopupFor(Other, 1));

	TestEqual(TEXT("+38"), ThalassaHud::FormatGoldPopup(38), FString(TEXT("+38")));
	TestEqual(TEXT("rounded up"), ThalassaHud::FormatRespawn(22.2f), FString(TEXT("RESPAWN IN 23")));
	TestEqual(TEXT("whole seconds stay"), ThalassaHud::FormatRespawn(6.0f), FString(TEXT("RESPAWN IN 6")));
	TestEqual(TEXT("never negative"), ThalassaHud::FormatRespawn(-1.0f), FString(TEXT("RESPAWN IN 0")));
	FThalassaPlayerStatus Dead;
	Dead.BuybackCost = 246;
	Dead.Gold = 212;
	TestEqual(TEXT("the price"), ThalassaHud::FormatBuyback(Dead), FString(TEXT("BUYBACK 246")));
	TestEqual(TEXT("what is missing"), ThalassaHud::FormatBuybackHint(Dead), FString(TEXT("34 GOLD SHORT")));
	Dead.Gold = 246;
	TestEqual(TEXT("nothing in the way"), ThalassaHud::FormatBuybackHint(Dead), FString(TEXT("READY")));
	Dead.BuybackCooldownSeconds = 464.2f;
	TestEqual(TEXT("on cooldown, rounded up"), ThalassaHud::FormatBuybackHint(Dead), FString(TEXT("READY IN 07:45")));
	// The courier button's line (docs/courier.md).
	TestEqual(TEXT("courier idle"), ThalassaHud::FormatCourierState(EThalassaCourierState::Idle, false, 0.0f), FString(TEXT("AT BASE")));
	TestEqual(TEXT("courier delivering"), ThalassaHud::FormatCourierState(EThalassaCourierState::ToHero, false, 0.0f), FString(TEXT("DELIVERING")));
	TestEqual(TEXT("courier returning"), ThalassaHud::FormatCourierState(EThalassaCourierState::Returning, false, 0.0f), FString(TEXT("RETURNING")));
	TestEqual(TEXT("courier picking up"), ThalassaHud::FormatCourierState(EThalassaCourierState::Collect, false, 0.0f), FString(TEXT("PICKING UP")));
	TestEqual(TEXT("courier dead: seconds rounded up"), ThalassaHud::FormatCourierState(EThalassaCourierState::Idle, true, 44.2f), FString(TEXT("DEAD 45")));

	// Misses (uphill, high ground): the viewer's own attacks and attacks on the viewer's units.
	FThalassaSimEvent Miss;
	Miss.Type = EThalassaSimEventType::AttackMissed;
	TestTrue(TEXT("the viewer's attack missed"), ThalassaHud::IsMissPopupFor(Miss, 1, 2, 1));
	TestTrue(TEXT("an attack on the viewer missed"), ThalassaHud::IsMissPopupFor(Miss, 2, 1, 1));
	TestFalse(TEXT("two others"), ThalassaHud::IsMissPopupFor(Miss, 2, 3, 1));
	TestFalse(TEXT("no viewer"), ThalassaHud::IsMissPopupFor(Miss, -1, -1, -1));
	TestFalse(TEXT("not a miss"), ThalassaHud::IsMissPopupFor(Gold, 1, 1, 1));

	float Rise = 0.0f, Opacity = 0.0f;
	ThalassaHud::PopupMotion(0.0f, 2.0f, Rise, Opacity);
	TestTrue(TEXT("starts in place, opaque"), Rise == 0.0f && Opacity == 1.0f);
	ThalassaHud::PopupMotion(1.5f, 2.0f, Rise, Opacity);
	TestTrue(TEXT("risen, fading"), Rise > 0.5f && Rise < 1.0f && Opacity > 0.0f && Opacity < 1.0f);
	ThalassaHud::PopupMotion(2.0f, 2.0f, Rise, Opacity);
	TestEqual(TEXT("over"), Opacity, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHudGoldPopupWidgetTest, "Thalassa.Hud.GoldPopupWidget", kThalassaTestFlags)
bool FThalassaHudGoldPopupWidgetTest::RunTest(const FString& Parameters)
{
	FThalassaTestWorld Test(TEXT("ThalassaHudGoldPopupWidgetTest"));
	UThalassaHudWidget* Hud = CreateWidget<UThalassaHudWidget>(Test.World, UThalassaHudWidget::StaticClass());
	if (!TestNotNull(TEXT("native HUD"), Hud))
	{
		return false;
	}
	const float Lifetime = Hud->Style.GoldPopupSeconds;
	Hud->ShowGoldPopup(FVector(100.0, 0.0, 0.0), 38);
	TestEqual(TEXT("one popup"), Hud->GetActivePopupCount(), 1);
	TestEqual(TEXT("its text"), Hud->GetPopupText(0).ToString(), FString(TEXT("+38")));
	Hud->TickPopups(Lifetime * 0.5f);
	Hud->ShowGoldPopup(FVector(0.0, 100.0, 0.0), 45);
	TestEqual(TEXT("two at once"), Hud->GetActivePopupCount(), 2);
	Hud->TickPopups(Lifetime * 0.6f);
	TestEqual(TEXT("the first is over"), Hud->GetActivePopupCount(), 1);
	Hud->ShowGoldPopup(FVector::ZeroVector, 52);
	TestEqual(TEXT("its widget is reused"), Hud->GetPopupText(0).ToString(), FString(TEXT("+52")));
	Hud->TickPopups(Lifetime);
	TestEqual(TEXT("all over"), Hud->GetActivePopupCount(), 0);
	Hud->ShowMissPopup(FVector::ZeroVector);
	TestEqual(TEXT("a miss uses the same pool"), Hud->GetActivePopupCount(), 1);
	TestEqual(TEXT("its text"), Hud->GetPopupText(0).ToString(), Hud->Style.MissText.ToString());
	Hud->ShowGoldPopup(FVector::ZeroVector, 7);
	TestEqual(TEXT("then gold again"), Hud->GetPopupText(1).ToString(), FString(TEXT("+7")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHudRespawnTest, "Thalassa.Hud.Respawn", kThalassaTestFlags)
bool FThalassaHudRespawnTest::RunTest(const FString& Parameters)
{
	// The viewer's hero dies among enemy creeps: the countdown shows under the clock until it is back (docs/respawn.md).
	FThalassaTestWorld Test(TEXT("ThalassaHudRespawnTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	UThalassaHudWidget* Hud = CreateWidget<UThalassaHudWidget>(Test.World, UThalassaHudWidget::StaticClass());
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("native HUD"), Hud))
	{
		return false;
	}
	Sim->StartMatch(5);
	const int32 Player = Sim->GetLocalPlayerId();
	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(101, FVector::ZeroVector, Player, Sim->GetLocalTeam());
	for (int32 I = 0; I < 4; ++I)
	{
		const FVector Around(150.0 * FMath::Cos(I * UE_HALF_PI), 150.0 * FMath::Sin(I * UE_HALF_PI), 0.0);
		(void)Sim->SpawnUnitFromDef(104, Around, 9, 1 - Sim->GetLocalTeam());
	}
	Hud->Refresh(Sim);
	TestFalse(TEXT("alive: no countdown"), Hud->IsRespawnShown());

	int32 Steps = 0;
	while (!Sim->GetPlayerStatus(Player).bHeroDead && Steps++ < 600)
	{
		Sim->StepTicks(1);
	}
	const FThalassaPlayerStatus Dead = Sim->GetPlayerStatus(Player);
	if (!TestTrue(TEXT("the hero died"), Dead.bHeroDead))
	{
		return false;
	}
	TestTrue(TEXT("same hero, off the map"), Dead.Hero == Hero && !Dead.bHeroAlive);
	Hud->Refresh(Sim);
	TestTrue(TEXT("countdown shown"), Hud->IsRespawnShown());
	TestEqual(TEXT("level 1: 6 s"), Hud->GetRespawnText().ToString(), FString(TEXT("RESPAWN IN 6")));
	Sim->StepTicks(61);
	Hud->Refresh(Sim);
	TestEqual(TEXT("counts down"), Hud->GetRespawnText().ToString(), FString(TEXT("RESPAWN IN 5")));

	Steps = 0;
	while (Sim->GetPlayerStatus(Player).bHeroDead && Steps++ < 600)
	{
		Sim->StepTicks(1);
	}
	TestTrue(TEXT("back"), Sim->GetPlayerStatus(Player).bHeroAlive);
	Hud->Refresh(Sim);
	TestFalse(TEXT("countdown gone"), Hud->IsRespawnShown());

	// The creeps at its home kill it again: this time it buys back, then cannot for 8 minutes.
	const auto WaitForDeath = [Sim, Player, Hud]
	{
		for (int32 I = 0; I < 1200 && !Sim->GetPlayerStatus(Player).bHeroDead; ++I)
		{
			Sim->StepTicks(1);
		}
		Hud->Refresh(Sim);
		return Sim->GetPlayerStatus(Player).bHeroDead;
	};
	if (!TestTrue(TEXT("dead again"), WaitForDeath()))
	{
		return false;
	}
	const int32 Cost = Sim->GetPlayerStatus(Player).BuybackCost;
	TestTrue(TEXT("200 + net worth / 13"), Cost > 240 && Cost < 260);
	TestEqual(TEXT("the button names the price"), Hud->GetBuybackText().ToString(), FString::Printf(TEXT("BUYBACK %d"), Cost));
	TestTrue(TEXT("affordable: the button works"), Hud->IsBuybackEnabled() && Hud->GetBuybackHint().ToString() == TEXT("READY"));
	const int32 GoldBefore = Sim->GetPlayerStatus(Player).Gold;
	Sim->BuyBack(Hero);
	Sim->StepTicks(1);
	Hud->Refresh(Sim);
	TestTrue(TEXT("bought back"), Sim->GetPlayerStatus(Player).bHeroAlive && !Hud->IsRespawnShown());
	TestTrue(TEXT("paid"), FMath::Abs(Sim->GetPlayerStatus(Player).Gold - (GoldBefore - Cost)) <= 1);
	TestTrue(TEXT("and dies once more"), WaitForDeath());
	TestFalse(TEXT("on cooldown: the button is off"), Hud->IsBuybackEnabled());
	TestTrue(TEXT("and says when"), Hud->GetBuybackHint().ToString().StartsWith(TEXT("READY IN 07:")));
	return true;
}

namespace ThalassaHudTooltipTestHelpers
{
	// "DAMAGE: 40 / [65] / 90 / 115" (the current value in brackets), to compare rows as one string.
	FString RowText(const FThalassaTooltipRow& Row)
	{
		TArray<FString> Values;
		for (int32 I = 0; I < Row.Values.Num(); ++I)
		{
			Values.Add(I == Row.Current ? FString::Printf(TEXT("[%s]"), *Row.Values[I]) : Row.Values[I]);
		}
		return Row.Label + TEXT(": ") + FString::Join(Values, TEXT(" / "));
	}

	FString RowsText(const TArray<FThalassaTooltipRow>& Rows)
	{
		TArray<FString> Lines;
		for (const FThalassaTooltipRow& Row : Rows)
		{
			Lines.Add(RowText(Row));
		}
		return FString::Join(Lines, TEXT(" | "));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHudCourierTest, "Thalassa.Hud.Courier", kThalassaTestFlags)
bool FThalassaHudCourierTest::RunTest(const FString& Parameters)
{
	// The courier strip (docs/courier.md): shown once the viewer has a courier, its state line, the stash's items.
	FThalassaTestWorld Test(TEXT("ThalassaHudCourierTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	UThalassaHudWidget* Hud = CreateWidget<UThalassaHudWidget>(Test.World, UThalassaHudWidget::StaticClass());
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("native HUD"), Hud))
	{
		return false;
	}
	Sim->StartMatch(9);
	const int32 Player = Sim->GetLocalPlayerId();
	Hud->Refresh(Sim);
	TestFalse(TEXT("no courier: no strip"), Hud->IsCourierStripShown());
	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(106, FVector::ZeroVector, Player, Sim->GetLocalTeam());
	Hud->Refresh(Sim);
	TestTrue(TEXT("strip shown"), Hud->IsCourierStripShown());
	TestEqual(TEXT("at base"), Hud->GetCourierStateText().ToString(), FString(TEXT("AT BASE")));
	TestFalse(TEXT("an empty stash is not shown"), Hud->IsStashShown());

	Sim->MoveUnitTo(Hero, FVector(0.0, 3000.0, 0.0), 600.0f);
	Sim->StepTicks(6 * UThalassaWorldSubsystem::kTicksPerSecond);
	Sim->BuyItem(Hero, 301);  // away from any shop: the stash
	Hud->Refresh(Sim);
	TestTrue(TEXT("stash shown"), Hud->IsStashShown());
	const UThalassaHudSlotWidget* First = Hud->GetStashSlot(0);
	TestTrue(TEXT("the potion in the stash's first slot, not clickable or draggable"),
	         First && First->GetView().Id == 301 && !First->GetView().bClickable && !First->GetView().bDraggable);
	Hud->SetCanTrade(true);
	Hud->Refresh(Sim);
	TestTrue(TEXT("a player who trades drags it (onto the shop, to sell it)"), First && First->GetView().bDraggable);

	Sim->OrderCourier(Sim->GetPlayerStatus(Player).Courier, EThalassaCourierOrder::Deliver);
	Sim->StepTicks(2);
	Hud->Refresh(Sim);
	TestEqual(TEXT("delivering"), Hud->GetCourierStateText().ToString(), FString(TEXT("DELIVERING")));
	TestFalse(TEXT("the stash was emptied"), Hud->IsStashShown());

	// The hero gives the potion back to the courier (it comes for it): the courier's panel shows it greyed, no use, no
	// drag, no item menu (docs/courier.md).
	const FThalassaEntityHandle Courier = Sim->GetPlayerStatus(Player).Courier;
	int32 Steps = 0;
	while (Sim->GetEntityInfo(Hero).Items[0].ItemId != 301 && Steps++ < 15 * UThalassaWorldSubsystem::kTicksPerSecond)
	{
		Sim->StepTicks(1);
	}
	Sim->GiveItem(Hero, 0, Courier);
	Steps = 0;
	while (Sim->GetPlayerStatus(Player).CourierItems[0].ItemId != 301 && Steps++ < 15 * UThalassaWorldSubsystem::kTicksPerSecond)
	{
		Sim->StepTicks(1);
	}
	TestEqual(TEXT("the courier took it"), Sim->GetPlayerStatus(Player).CourierItems[0].ItemId, 301);
	Hud->SetShownUnit(Courier, true);
	Hud->Refresh(Sim);
	const UThalassaHudSlotWidget* Carried = Hud->GetItemSlot(0);
	TestTrue(TEXT("the courier's panel shows its item greyed, not usable or draggable"),
	         Carried && Carried->GetView().Id == 301 && Carried->GetView().Shade == EThalassaHudSlotShade::Inactive &&
	         !Carried->GetView().bClickable && !Carried->GetView().bDraggable);
	Hud->OpenItemMenu(*Carried);
	TestFalse(TEXT("no item menu on a courier's item"), Hud->IsItemMenuOpen());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHudTooltipRulesTest, "Thalassa.Hud.TooltipRules", kThalassaTestFlags)
bool FThalassaHudTooltipRulesTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaHud;
	using namespace ThalassaHudTooltipTestHelpers;
	TestEqual(TEXT("whole numbers"), FormatTooltipNumber(150.0f), FString(TEXT("150")));
	TestEqual(TEXT("one decimal"), FormatTooltipNumber(2.5f), FString(TEXT("2.5")));
	TestEqual(TEXT("per level, current highlighted"), RowText(MakeTooltipRow(TEXT("DAMAGE"), {40.0f, 65.0f, 90.0f}, 2)),
	          FString(TEXT("DAMAGE: 40 / [65] / 90")));
	TestEqual(TEXT("one value when constant"), RowText(MakeTooltipRow(TEXT("RADIUS"), {600.0f, 600.0f}, 1)),
	          FString(TEXT("RADIUS: [600]")));
	TestEqual(TEXT("not learned: nothing highlighted"), RowText(MakeTooltipRow(TEXT("DAMAGE"), {1.0f, 2.0f}, 0)),
	          FString(TEXT("DAMAGE: 1 / 2")));
	TestEqual(TEXT("all zero: left out"), MakeTooltipRow(TEXT("HEAL"), {0.0f, 0.0f}, 1).Values.Num(), 0);

	// The built-in rows through the bridge's query (the numbers per level come from the library's ability_numbers).
	FThalassaTestWorld Test(TEXT("ThalassaHudTooltipRulesTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Sim))
	{
		return false;
	}
	TestFalse(TEXT("no match: no row"), ThalassaSimQueries::GetAbilityDefInfo(nullptr, 210).bValid);
	Sim->StartMatch(1);
	const thalassa::sim::SimWorld* World = Sim->GetPresentedSim();
	TestFalse(TEXT("unknown id: no row"), ThalassaSimQueries::GetAbilityDefInfo(World, 9999).bValid);

	const FThalassaTooltipView Roar =
		MakeAbilityTooltip(ThalassaSimQueries::GetAbilityDefInfo(World, 210), 2, 3, TEXT("The Beast roars."));
	TestEqual(TEXT("title"), Roar.Title, FString(TEXT("SAVAGE ROAR")));
	TestEqual(TEXT("level"), Roar.HeaderText, FString(TEXT("LEVEL 2 / 4")));
	TestEqual(TEXT("properties"), RowsText(Roar.Properties),
	          FString(TEXT("ABILITY: No Target | AFFECTS: Enemy Units | DAMAGE TYPE: Magical")));
	TestEqual(TEXT("values per level"), RowsText(Roar.Values),
	          FString(TEXT("DAMAGE: 40 / [65] / 90 / 115 | SLOW DURATION: 2 / [2.5] / 3 / 3.5 | RADIUS: [600] | CAST POINT: [0.4]")));
	TestEqual(TEXT("cooldown"), RowText(Roar.Cooldown), FString(TEXT("COOLDOWN: 14 / [13] / 12 / 11")));
	TestEqual(TEXT("mana"), RowText(Roar.Mana), FString(TEXT("MANA: 40 / [45] / 50 / 55")));
	TestEqual(TEXT("description"), Roar.Description, FString(TEXT("The Beast roars.")));
	TestEqual(TEXT("level 3 needs hero level 5"), Roar.FooterText, FString(TEXT("NEXT LEVEL AT HERO LEVEL 5")));

	const FThalassaTooltipView Frenzy = MakeAbilityTooltip(ThalassaSimQueries::GetAbilityDefInfo(World, 213), 0, 1, FString());
	TestTrue(TEXT("ultimate not learned"), Frenzy.HeaderText == TEXT("NOT LEARNED") && Frenzy.bHeaderWarning);
	TestEqual(TEXT("a buff on itself"), RowsText(Frenzy.Properties), FString(TEXT("ABILITY: No Target | AFFECTS: Self")));
	TestEqual(TEXT("its stacks per level"), RowsText(Frenzy.Values),
	          FString(TEXT("FRENZY DURATION: 10 | FRENZY STACKS: 1 / 2 / 3 | CAST POINT: 0.3")));
	TestEqual(TEXT("ultimates from hero level 6"), Frenzy.FooterText, FString(TEXT("NEXT LEVEL AT HERO LEVEL 6")));

	const FThalassaTooltipView Blink = MakeAbilityTooltip(ThalassaSimQueries::GetAbilityDefInfo(World, 216), 1, 1, FString());
	TestEqual(TEXT("a leap that hits nothing affects nobody"), RowsText(Blink.Properties), FString(TEXT("ABILITY: Point Target")));
	TestEqual(TEXT("its range"), RowsText(Blink.Values), FString(TEXT("LEAP RANGE: [1000] | CAST POINT: [0.1]")));

	const FThalassaTooltipView Meteor = MakeAbilityTooltip(ThalassaSimQueries::GetAbilityDefInfo(World, 206), 1, 6, FString());
	TestTrue(TEXT("cuts trees"), RowsText(Meteor.Properties).Contains(TEXT("TREES: Destroyed")));
	TestEqual(TEXT("level 2 needs hero level 12"), Meteor.FooterText, FString(TEXT("NEXT LEVEL AT HERO LEVEL 12")));
	TestTrue(TEXT("no such line while the hero may learn the next level"),
	         MakeAbilityTooltip(ThalassaSimQueries::GetAbilityDefInfo(World, 210), 1, 3, FString()).FooterText.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHudTooltipWidgetTest, "Thalassa.Hud.TooltipWidget", kThalassaTestFlags)
bool FThalassaHudTooltipWidgetTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaHudTestIds;
	// The native HUD on a local match: the Beast's Q tooltip shows, follows learning a level, and hides.
	FThalassaTestWorld Test(TEXT("ThalassaHudTooltipWidgetTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	UThalassaHudWidget* Hud = CreateWidget<UThalassaHudWidget>(Test.World, UThalassaHudWidget::StaticClass());
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("native HUD"), Hud))
	{
		return false;
	}
	Sim->StartMatch(4);
	const FThalassaEntityHandle Beast = Sim->SpawnUnitFromDef(kBeast, FVector::ZeroVector, Sim->GetLocalPlayerId(), Sim->GetLocalTeam());
	Hud->AbilityDescriptions.Add(kSavageRoar, FText::FromString(TEXT("The Beast roars.")));
	Hud->SetShownUnit(Beast, true);
	Hud->Refresh(Sim);
	TestFalse(TEXT("hidden until a button is hovered"), Hud->IsTooltipShown());

	Hud->ShowAbilityTooltip(0);
	Hud->Refresh(Sim);
	if (!TestTrue(TEXT("Q's tooltip shown"), Hud->IsTooltipShown()))
	{
		return false;
	}
	TestEqual(TEXT("its ability"), Hud->GetTooltipView().Title, FString(TEXT("SAVAGE ROAR")));
	TestEqual(TEXT("not learned yet"), Hud->GetTooltipView().HeaderText, FString(TEXT("NOT LEARNED")));
	TestEqual(TEXT("with its description"), Hud->GetTooltipView().Description, FString(TEXT("The Beast roars.")));

	Sim->LearnAbility(Beast, 0);
	Hud->Refresh(Sim);
	const FThalassaTooltipView& Learned = Hud->GetTooltipView();
	TestEqual(TEXT("follows the learned level"), Learned.HeaderText, FString(TEXT("LEVEL 1 / 4")));
	TestTrue(TEXT("level 1 highlighted"), Learned.Values.Num() > 0 && Learned.Values[0].Current == 0);

	Hud->ShowAbilityTooltip(-1);
	TestFalse(TEXT("hidden again"), Hud->IsTooltipShown());
	Hud->ShowAbilityTooltip(2);
	Hud->SetShownUnit(FThalassaEntityHandle(), false);
	Hud->Refresh(Sim);
	TestFalse(TEXT("no unit shown: no tooltip"), Hud->IsTooltipShown());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHudShopRulesTest, "Thalassa.Hud.ShopRules", kThalassaTestFlags)
bool FThalassaHudShopRulesTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaHudTestIds;
	using namespace ThalassaHudTooltipTestHelpers;
	// Sections: the categories in their order (unknown ids and repeats skipped, an empty category left out), the rest
	// last by cost; no categories: everything by cost.
	TArray<FThalassaItemDefInfo> Defs;
	const auto AddDef = [&Defs](int32 Id, int32 Cost, int32 Shops)
	{
		FThalassaItemDefInfo Def;
		Def.ItemId = Id;
		Def.Name = FString::Printf(TEXT("item %d"), Id);
		Def.Cost = Cost;
		Def.Shops = Shops;
		Defs.Add(Def);
	};
	AddDef(1, 500, ThalassaShops::Base);
	AddDef(2, 100, ThalassaShops::Base | ThalassaShops::Npc);
	AddDef(3, 2000, ThalassaShops::Npc);
	AddDef(4, 300, ThalassaShops::Base);
	const auto MakeCategory = [](const TCHAR* Name, const TArray<int32>& Ids)
	{
		FThalassaShopCategory Category;
		Category.Name = Name;
		Category.ItemIds = Ids;
		return Category;
	};
	TArray<FThalassaShopCategory> Categories;
	Categories.Add(MakeCategory(TEXT("Consumables"), {2, 99, 2}));
	Categories.Add(MakeCategory(TEXT("Empty"), {98}));
	TArray<FThalassaShopSectionView> Sections = ThalassaShop::MakeSections(Defs, Categories);
	if (!TestEqual(TEXT("two sections"), Sections.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("the category first, upper case, its known item once"),
	         Sections[0].Title == TEXT("CONSUMABLES") && Sections[0].Items.Num() == 1 && Sections[0].Items[0].ItemId == 2);
	TestTrue(TEXT("then OTHER by cost"), Sections[1].Title == TEXT("OTHER") && Sections[1].Items.Num() == 3 &&
	         Sections[1].Items[0].ItemId == 4 && Sections[1].Items[1].ItemId == 1 && Sections[1].Items[2].ItemId == 3);
	Sections = ThalassaShop::MakeSections(Defs, {});
	TestTrue(TEXT("no categories: ITEMS by cost"), Sections.Num() == 1 && Sections[0].Title == TEXT("ITEMS") &&
	         Sections[0].Items.Num() == 4 && Sections[0].Items[0].ItemId == 2);

	// Where the hero shops from.
	FThalassaPlayerStatus Viewer;
	TestTrue(TEXT("no hero"), ThalassaShop::Locate(Viewer) == EThalassaShopLocation::NoHero);
	Viewer.Hero.Index = 1;
	Viewer.Hero.Generation = 1;
	TestTrue(TEXT("away"), ThalassaShop::Locate(Viewer) == EThalassaShopLocation::Away);
	Viewer.ShopsInRange = ThalassaShops::Npc;
	TestTrue(TEXT("side shop"), ThalassaShop::Locate(Viewer) == EThalassaShopLocation::SideShop);
	Viewer.ShopsInRange = ThalassaShops::Npc | ThalassaShops::Base;
	TestTrue(TEXT("the base shop wins"), ThalassaShop::Locate(Viewer) == EThalassaShopLocation::BaseShop);
	Viewer.bHeroDead = true;
	TestTrue(TEXT("dead"), ThalassaShop::Locate(Viewer) == EThalassaShopLocation::Dead);
	TestEqual(TEXT("dead: into the stash"), ThalassaShop::DescribeLocation(EThalassaShopLocation::Dead),
	          FString(TEXT("DEAD: ITEMS GO TO THE STASH")));

	// Tiles and footers.
	FThalassaShopItemView Item;
	Item.ItemId = 3;
	Item.Name = TEXT("stun rod");
	Item.Cost = 2000;
	Item.Shops = ThalassaShops::Npc;
	Item.Result = EThalassaItemResult::NotEnoughGold;
	FThalassaHudSlotView Tile = ThalassaShop::MakeTile(Item);
	TestTrue(TEXT("tile: cost, side shop marker, dimmed, not clickable"), Tile.CornerText == TEXT("2000") &&
	         Tile.Hotkey == TEXT("S") && Tile.Shade == EThalassaHudSlotShade::Inactive && !Tile.bClickable);
	bool bWarning = false;
	TestEqual(TEXT("short of gold"), ThalassaShop::BuyFooter(Item, 1880, bWarning), FString(TEXT("NOT ENOUGH GOLD: 120 MORE")));
	TestTrue(TEXT("... a warning"), bWarning);
	Item.Result = EThalassaItemResult::NoShop;
	TestEqual(TEXT("side shop only"), ThalassaShop::BuyFooter(Item, 5000, bWarning), FString(TEXT("ONLY AT A SIDE SHOP")));
	Item.Result = EThalassaItemResult::Ok;
	Item.bToStash = true;
	Tile = ThalassaShop::MakeTile(Item);
	TestTrue(TEXT("buyable: plain and clickable"), Tile.Shade == EThalassaHudSlotShade::None && Tile.bClickable);
	TestEqual(TEXT("into the stash"), ThalassaShop::BuyFooter(Item, 5000, bWarning), FString(TEXT("RIGHT CLICK TO BUY - INTO THE STASH")));
	TestFalse(TEXT("... a hint"), bWarning);
	Item.Shops = ThalassaShops::Base;
	TestTrue(TEXT("a base shop item has no marker"), ThalassaShop::MakeTile(Item).Hotkey.IsEmpty());
	TestEqual(TEXT("sell at a shop"), ThalassaShop::SellFooter(275, false, true), FString(TEXT("SELLS FOR 275: RIGHT CLICK TO SELL")));
	TestEqual(TEXT("away from a shop"), ThalassaShop::SellFooter(275, false, false), FString(TEXT("SELLS FOR 275 AT A SHOP")));
	TestEqual(TEXT("the stash sells anywhere"), ThalassaShop::SellFooter(55, true, false), FString(TEXT("SELLS FOR 55: RIGHT CLICK TO SELL")));

	// The item menu (a right click on an item).
	FThalassaItemStatus Owned;
	TestTrue(TEXT("no menu for an empty slot"), ThalassaShop::MakeItemMenu(Owned, false, true, true).IsEmpty());
	Owned.ItemId = 302;
	Owned.SellValue = 225;
	TArray<FThalassaItemMenuEntry> Menu = ThalassaShop::MakeItemMenu(Owned, /*bStash=*/false, /*bAtShop=*/true, /*bCourierReady=*/true);
	TestTrue(TEXT("hero slot at a shop: sell, drop, give"), Menu.Num() == 3 && Menu[0].Action == EThalassaItemAction::Sell &&
	         Menu[0].Label == TEXT("SELL (225)") && Menu[0].bEnabled && Menu[1].Action == EThalassaItemAction::Drop &&
	         Menu[1].bEnabled && Menu[2].Action == EThalassaItemAction::GiveToCourier && Menu[2].bEnabled);
	Menu = ThalassaShop::MakeItemMenu(Owned, false, /*bAtShop=*/false, /*bCourierReady=*/false);
	TestTrue(TEXT("away, no courier: sell and give disabled with why"), Menu.Num() == 3 && !Menu[0].bEnabled &&
	         Menu[0].Label == TEXT("SELL (225): AT A SHOP") && Menu[1].bEnabled && !Menu[2].bEnabled &&
	         Menu[2].Label == TEXT("GIVE TO COURIER: NO COURIER"));
	Menu = ThalassaShop::MakeItemMenu(Owned, /*bStash=*/true, false, true);
	TestTrue(TEXT("stash: only sell, from anywhere"), Menu.Num() == 1 && Menu[0].bEnabled);
	TestEqual(TEXT("sell slots: hero"), ThalassaShop::SellSlot(false, 4), 4);
	TestEqual(TEXT("sell slots: stash"), ThalassaShop::SellSlot(true, 2), 11);

	// Item tooltips from the built-in GameData, and the simulation's buying rule through the bridge.
	FThalassaTestWorld Test(TEXT("ThalassaHudShopRulesTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	if (!TestNotNull(TEXT("world subsystem"), Sim))
	{
		return false;
	}
	Sim->StartMatch(5);
	const thalassa::sim::SimWorld* World = Sim->GetPresentedSim();
	TestEqual(TEXT("twelve built-in items"), ThalassaSimQueries::GetItemDefs(World).Num(), 12);
	TestEqual(TEXT("unknown item: no row"), ThalassaSimQueries::GetItemDefInfo(World, 9999).ItemId, 0);
	const auto ItemTooltip = [World](int32 Id)
	{
		const FThalassaItemDefInfo Info = ThalassaSimQueries::GetItemDefInfo(World, Id);
		return ThalassaHud::MakeItemTooltip(Info, ThalassaSimQueries::GetAbilityDefInfo(World, Info.AbilityId), FString());
	};
	const FThalassaTooltipView Blade = ItemTooltip(kShortBlade);
	TestTrue(TEXT("blade: title and price"), Blade.Title == TEXT("SHORT BLADE") && Blade.HeaderText == TEXT("450 GOLD"));
	TestEqual(TEXT("blade: sold at the base"), RowsText(Blade.Properties), FString(TEXT("SOLD AT: Base Shop")));
	TestEqual(TEXT("blade: its bonus"), RowsText(Blade.Values), FString(TEXT("DAMAGE: [+10]")));
	TestTrue(TEXT("blade: no active, no costs"), Blade.Cooldown.Values.IsEmpty() && Blade.Mana.Values.IsEmpty());
	TestEqual(TEXT("cloak: a percentage"), RowsText(ItemTooltip(kSpellCloak).Values), FString(TEXT("MAGIC RESISTANCE: [+15%]")));
	const FThalassaTooltipView Rod = ItemTooltip(kStunRod);
	TestEqual(TEXT("rod: side shop, active"), RowsText(Rod.Properties), FString(TEXT("SOLD AT: Side Shop | ACTIVE: Unit Target")));
	TestTrue(TEXT("rod: bonus first, then the active's numbers"), RowsText(Rod.Values).StartsWith(TEXT("DAMAGE: [+6] | STUN DURATION: [1.5]")));
	TestTrue(TEXT("rod: its cooldown and mana"), RowText(Rod.Cooldown) == TEXT("COOLDOWN: [18]") && RowText(Rod.Mana) == TEXT("MANA: [50]"));
	const FThalassaTooltipView Potion = ItemTooltip(kHealingPotion);
	TestEqual(TEXT("potion: both shops, a consumable, no target"), RowsText(Potion.Properties),
	          FString(TEXT("SOLD AT: Base Shop, Side Shop | CONSUMABLE: 1 charge | ACTIVE: No Target")));
	TestEqual(TEXT("potion: its heal"), RowsText(Potion.Values), FString(TEXT("HEAL: [250]")));

	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(kBeast, FVector::ZeroVector, Sim->GetLocalPlayerId(), Sim->GetLocalTeam());
	bool bToStash = true;
	TestTrue(TEXT("no shop near: a base item goes to the stash"),
	         ThalassaSimQueries::CanBuyItem(World, Hero, kShortBlade, bToStash) == EThalassaItemResult::Ok && bToStash);
	TestTrue(TEXT("a side shop item needs its shop"),
	         ThalassaSimQueries::CanBuyItem(World, Hero, kStunRod, bToStash) == EThalassaItemResult::NoShop && !bToStash);
	TestTrue(TEXT("unknown item"), ThalassaSimQueries::CanBuyItem(World, Hero, 9999, bToStash) == EThalassaItemResult::UnknownItem);
	(void)Sim->SpawnShop(FVector::ZeroVector, ThalassaShops::Base, 700.0f, Sim->GetLocalTeam());
	TestTrue(TEXT("at the shop: into the hero's slots"),
	         ThalassaSimQueries::CanBuyItem(World, Hero, kShortBlade, bToStash) == EThalassaItemResult::Ok && !bToStash);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHudShopWidgetTest, "Thalassa.Hud.ShopWidget", kThalassaTestFlags)
bool FThalassaHudShopWidgetTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaHudTestIds;
	// The native HUD's shop window on a local match: opened only for a player who trades, its sections and tiles, the
	// location line, the tooltips of shop and stash items. (Buying and selling through it: Thalassa.Sandbox.ShopOrders.)
	FThalassaTestWorld Test(TEXT("ThalassaHudShopWidgetTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	UThalassaHudWidget* Hud = CreateWidget<UThalassaHudWidget>(Test.World, UThalassaHudWidget::StaticClass());
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("native HUD"), Hud))
	{
		return false;
	}
	Sim->StartMatch(7);
	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(kBeast, FVector::ZeroVector, Sim->GetLocalPlayerId(), Sim->GetLocalTeam());
	(void)Sim->SpawnShop(FVector::ZeroVector, ThalassaShops::Base, 700.0f, Sim->GetLocalTeam());
	FThalassaShopCategory Consumables;
	Consumables.Name = TEXT("Consumables");
	Consumables.ItemIds = {kHealingPotion};
	Hud->ShopCategories.Add(Consumables);
	Hud->SetShownUnit(Hero, true);

	Hud->ToggleShop();
	Hud->Refresh(Sim);
	TestTrue(TEXT("open"), Hud->IsShopOpen());
	TestFalse(TEXT("not shown to a player who does not trade (a replay)"), Hud->IsShopShown());
	Hud->SetCanTrade(true);
	Hud->Refresh(Sim);
	UThalassaShopWidget* Shop = Hud->GetShopWidget();
	if (!TestTrue(TEXT("shown"), Hud->IsShopShown()) || !TestNotNull(TEXT("its widget"), Shop))
	{
		return false;
	}
	TestEqual(TEXT("a tile per item"), Shop->GetTileCount(), 12);
	TestTrue(TEXT("CONSUMABLES first, then OTHER"), Shop->GetView().Sections.Num() == 2 &&
	         Shop->GetView().Sections[0].Title == TEXT("CONSUMABLES") && Shop->GetView().Sections[1].Title == TEXT("OTHER"));
	TestEqual(TEXT("at the base shop"), Shop->GetLocationText().ToString(), FString(TEXT("BASE SHOP")));
	const UThalassaHudSlotWidget* Blade = Shop->FindTile(kShortBlade);
	const UThalassaHudSlotWidget* Rod = Shop->FindTile(kStunRod);
	if (!TestNotNull(TEXT("blade tile"), Blade) || !TestNotNull(TEXT("rod tile"), Rod))
	{
		return false;
	}
	TestTrue(TEXT("600 gold: the blade can be bought"), Blade->GetView().bClickable && Blade->GetView().CornerText == TEXT("450"));
	TestFalse(TEXT("the rod needs a side shop"), Rod->GetView().bClickable);

	Hud->ShowSlotTooltip(Blade);
	Hud->Refresh(Sim);
	TestTrue(TEXT("shop tooltip shown"), Hud->IsTooltipShown());
	TestEqual(TEXT("its item"), Hud->GetTooltipView().Title, FString(TEXT("SHORT BLADE")));
	TestEqual(TEXT("what a right click does"), Hud->GetTooltipView().FooterText, FString(TEXT("RIGHT CLICK TO BUY")));
	Hud->ShowSlotTooltip(Rod);
	Hud->Refresh(Sim);
	TestTrue(TEXT("the rod: why not"), Hud->GetTooltipView().FooterText == TEXT("ONLY AT A SIDE SHOP") &&
	         Hud->GetTooltipView().bFooterWarning);

	// Short of gold, the footer counts down with the income without rebuilding the panel (it blinked on every change).
	Hud->ShowSlotTooltip(Shop->FindTile(kVitalityGem));
	Hud->Refresh(Sim);
	const FString Missing = Hud->GetTooltipView().FooterText;
	TestTrue(TEXT("short of gold"), Missing.StartsWith(TEXT("NOT ENOUGH GOLD")) && Hud->GetTooltipView().bHeaderWarning);
	const int32 Rebuilds = Hud->GetTooltipWidget()->GetRebuildCount();
	Sim->StepTicks(2 * UThalassaWorldSubsystem::kTicksPerSecond);  // passive income
	Hud->Refresh(Sim);
	TestTrue(TEXT("less gold missing"), Hud->GetTooltipView().FooterText != Missing &&
	         Hud->GetTooltipView().FooterText.StartsWith(TEXT("NOT ENOUGH GOLD")));
	TestEqual(TEXT("the footer changed in place"), Hud->GetTooltipWidget()->GetRebuildCount(), Rebuilds);

	// The hero buys and walks away: the inventory item's tooltip says where it sells, the window goes "away".
	Sim->BuyItem(Hero, kShortBlade);
	Sim->MoveUnitTo(Hero, FVector(0.0, 3000.0, 0.0), 600.0f);
	Sim->StepTicks(6 * UThalassaWorldSubsystem::kTicksPerSecond);
	Sim->BuyItem(Hero, kHealingPotion);  // into the stash
	Hud->Refresh(Sim);
	TestEqual(TEXT("away"), Shop->GetLocationText().ToString(), FString(TEXT("AWAY FROM A SHOP: ITEMS GO TO THE STASH")));
	Hud->ShowSlotTooltip(Hud->GetItemSlot(0));
	Hud->Refresh(Sim);
	TestTrue(TEXT("inventory item: sells at a shop (still all of it, within 10 s of buying)"), Hud->IsTooltipShown() &&
	         Hud->GetTooltipView().FooterText == TEXT("SELLS FOR 450 AT A SHOP"));
	Hud->ShowSlotTooltip(Hud->GetStashSlot(0));
	Hud->Refresh(Sim);
	TestTrue(TEXT("stash item: sells anywhere"), Hud->IsTooltipShown() && Hud->GetTooltipView().Title == TEXT("HEALING POTION") &&
	         Hud->GetTooltipView().FooterText == TEXT("SELLS FOR 110: RIGHT CLICK TO SELL"));

	// A right click on an item: its menu (and no tooltip meanwhile); away from a shop selling is disabled.
	Hud->OpenItemMenu(*Hud->GetItemSlot(0));
	TestTrue(TEXT("item menu open"), Hud->IsItemMenuOpen() && Hud->GetItemMenuEntries().Num() == 3);
	TestTrue(TEXT("away: sell disabled, drop enabled"), Hud->GetItemMenuEntries().Num() == 3 &&
	         !Hud->GetItemMenuEntries()[0].bEnabled && Hud->GetItemMenuEntries()[1].bEnabled);
	TestTrue(TEXT("the courier is alive: give enabled"), Hud->GetItemMenuEntries().Num() == 3 && Hud->GetItemMenuEntries()[2].bEnabled);
	Hud->ShowSlotTooltip(Hud->GetItemSlot(1));
	Hud->Refresh(Sim);
	TestFalse(TEXT("no tooltip over the menu"), Hud->IsTooltipShown());
	Hud->ChooseItemMenuEntry(0);
	TestFalse(TEXT("a disabled line only closes it"), Hud->IsItemMenuOpen());
	Hud->OpenItemMenu(*Hud->GetStashSlot(0));
	TestTrue(TEXT("stash menu: sell"), Hud->IsItemMenuOpen() && Hud->GetItemMenuEntries().Num() == 1 &&
	         Hud->GetItemMenuEntries()[0].bEnabled);
	Hud->CloseItemMenu();
	TestFalse(TEXT("closed"), Hud->IsItemMenuOpen());
	Hud->OpenItemMenu(*Hud->GetItemSlot(5));
	TestFalse(TEXT("an empty slot has no menu"), Hud->IsItemMenuOpen());
	Hud->ShowSlotTooltip(nullptr);
	TestFalse(TEXT("no slot: no tooltip"), Hud->IsTooltipShown());

	Hud->SetShopOpen(false);
	TestFalse(TEXT("closed at once"), Hud->IsShopShown());
	Hud->Refresh(Sim);
	TestFalse(TEXT("stays closed"), Hud->IsShopShown());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHudSpellbookRulesTest, "Thalassa.Hud.SpellbookRules", kThalassaTestFlags)
bool FThalassaHudSpellbookRulesTest::RunTest(const FString& Parameters)
{
	// The book panel's rules (docs/arcanist_abilities.md): which loadout "put this spell into that slot" sends, and the
	// tiles. A book like the Arcanist's: six basics (fit Q W E), two ultimates (fit R); slots hold 0, 1, 2 and 7.
	const auto Pack = [](int32 Q, int32 W, int32 E, int32 R) { return Q | W << 4 | E << 8 | R << 12; };
	FThalassaSpellbookStatus Book;
	Book.bValid = true;
	Book.Loadout = Pack(0, 1, 2, 7);
	for (int32 I = 0; I < 8; ++I)
	{
		FThalassaSpellbookSpell& Spell = Book.Spells.AddDefaulted_GetRef();
		Spell.AbilityId = 223 + I;
		Spell.Name = FString::Printf(TEXT("spell %d"), I);
		Spell.FitsSlots = I < 6 ? 0b0111 : 0b1000;
		Spell.Slot = I < 3 ? I : (I == 7 ? 3 : -1);
	}
	int32 Packed = -1;
	TestTrue(TEXT("a book spell into Q"), ThalassaSpellbook::LoadoutWithSpellInSlot(Book, 3, 0, Packed) && Packed == Pack(3, 1, 2, 7));
	TestTrue(TEXT("a slotted spell into another slot: they trade places"),
	         ThalassaSpellbook::LoadoutWithSpellInSlot(Book, 1, 0, Packed) && Packed == Pack(1, 0, 2, 7));
	TestTrue(TEXT("the other ultimate into R"), ThalassaSpellbook::LoadoutWithSpellInSlot(Book, 6, 3, Packed) && Packed == Pack(0, 1, 2, 6));
	Packed = -1;
	TestFalse(TEXT("an ultimate never into Q"), ThalassaSpellbook::LoadoutWithSpellInSlot(Book, 6, 0, Packed));
	TestFalse(TEXT("a basic never into R"), ThalassaSpellbook::LoadoutWithSpellInSlot(Book, 3, 3, Packed));
	TestFalse(TEXT("R's ultimate cannot trade into Q"), ThalassaSpellbook::LoadoutWithSpellInSlot(Book, 7, 0, Packed));
	TestFalse(TEXT("already there: nothing to send"), ThalassaSpellbook::LoadoutWithSpellInSlot(Book, 0, 0, Packed));
	TestFalse(TEXT("past the book"), ThalassaSpellbook::LoadoutWithSpellInSlot(Book, 8, 0, Packed));
	TestEqual(TEXT("refusals leave the output alone"), Packed, -1);
	// Changes away from the base add up: the next one starts from the queued loadout.
	Book.bQueued = true;
	Book.QueuedLoadout = Pack(3, 1, 2, 7);
	TestTrue(TEXT("from the queued loadout"), ThalassaSpellbook::LoadoutWithSpellInSlot(Book, 4, 1, Packed) && Packed == Pack(3, 4, 2, 7));
	TestTrue(TEXT("back to the current loadout (cancels the queue in the simulation)"),
	         ThalassaSpellbook::LoadoutWithSpellInSlot(Book, 0, 0, Packed) && Packed == Pack(0, 1, 2, 7));

	// Tiles: the slot's hotkey, dimmed in the book only, where the queued loadout moves it.
	const TArray<FString> Keys = {TEXT("Q"), TEXT("W"), TEXT("E"), TEXT("R")};
	FThalassaSpellbookSpell Ward = Book.Spells[3];
	Ward.QueuedSlot = 0;
	const FThalassaHudSlotView WardTile = ThalassaHud::MakeSpellbookTile(Ward, /*bQueued=*/true, Keys, true);
	TestTrue(TEXT("in the book: no hotkey, dimmed, moves to Q"), WardTile.Hotkey.IsEmpty() &&
	         WardTile.Shade == EThalassaHudSlotShade::Inactive && WardTile.CornerText == TEXT(">Q") && WardTile.bDraggable);
	FThalassaSpellbookSpell Missile = Book.Spells[0];
	Missile.CooldownRemainingSeconds = 3.2f;
	const FThalassaHudSlotView MissileTile = ThalassaHud::MakeSpellbookTile(Missile, /*bQueued=*/true, Keys, false);
	TestTrue(TEXT("slotted: its hotkey; leaving the bar: \"-\"; its cooldown; not draggable for a viewer"),
	         MissileTile.Hotkey == TEXT("Q") && MissileTile.Shade == EThalassaHudSlotShade::None && MissileTile.CornerText == TEXT("-") &&
	         MissileTile.CooldownText == TEXT("4") && !MissileTile.bDraggable);
	TestEqual(TEXT("no queue: no corner"), ThalassaHud::MakeSpellbookTile(Missile, false, Keys, true).CornerText, FString());
	FThalassaSpellbookStatus InBase;
	InBase.bValid = true;
	InBase.bCanChangeNow = true;
	TestEqual(TEXT("state in the base"), ThalassaHud::DescribeSpellbookState(InBase), FString(TEXT("IN BASE: CHANGES APPLY AT ONCE")));
	TestEqual(TEXT("state with a queue"), ThalassaHud::DescribeSpellbookState(Book),
	          FString(TEXT("QUEUED: APPLIES WHEN YOU REACH THE BASE")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThalassaHudSpellbookPanelTest, "Thalassa.Hud.SpellbookPanel", kThalassaTestFlags)
bool FThalassaHudSpellbookPanelTest::RunTest(const FString& Parameters)
{
	using namespace ThalassaHudTestIds;
	// The native HUD's book panel on a local match (docs/arcanist_abilities.md): the BOOK button only for a spellbook
	// hero the player commands, the panel's eight tiles, the tooltips, the state line, a queued change. (Putting spells
	// in slots through the controller: Thalassa.Sandbox.SpellbookOrders.)
	constexpr int32 kArcanist = 108;
	FThalassaTestWorld Test(TEXT("ThalassaHudSpellbookPanelTest"));
	UThalassaWorldSubsystem* Sim = Test.World->GetSubsystem<UThalassaWorldSubsystem>();
	UThalassaHudWidget* Hud = CreateWidget<UThalassaHudWidget>(Test.World, UThalassaHudWidget::StaticClass());
	if (!TestNotNull(TEXT("world subsystem"), Sim) || !TestNotNull(TEXT("native HUD"), Hud))
	{
		return false;
	}
	Sim->StartMatch(7);
	const FThalassaEntityHandle Beast = Sim->SpawnUnitFromDef(kBeast, FVector(0.0, 600.0, 0.0), Sim->GetLocalPlayerId(), Sim->GetLocalTeam());
	const FThalassaEntityHandle Hero = Sim->SpawnUnitFromDef(kArcanist, FVector::ZeroVector, Sim->GetLocalPlayerId(), Sim->GetLocalTeam());
	(void)Sim->SpawnShop(FVector::ZeroVector, ThalassaShops::Base, 700.0f, Sim->GetLocalTeam());

	Hud->SetShownUnit(Beast, true);
	Hud->Refresh(Sim);
	TestFalse(TEXT("no BOOK button for a hero without a book"), Hud->IsSpellbookButtonShown());
	Hud->SetShownUnit(Hero, false);
	Hud->Refresh(Sim);
	TestFalse(TEXT("... nor for one the player only inspects"), Hud->IsSpellbookButtonShown());
	Hud->SetShownUnit(Hero, true);
	Hud->Refresh(Sim);
	TestTrue(TEXT("the Arcanist has it"), Hud->IsSpellbookButtonShown());
	TestFalse(TEXT("the panel starts closed"), Hud->IsSpellbookShown());

	Hud->ToggleSpellbook();
	Hud->Refresh(Sim);
	UThalassaSpellbookWidget* Book = Hud->GetSpellbookWidget();
	if (!TestTrue(TEXT("open"), Hud->IsSpellbookShown()) || !TestNotNull(TEXT("its widget"), Book))
	{
		return false;
	}
	TestEqual(TEXT("eight tiles"), Book->GetTileCount(), 8);
	TestEqual(TEXT("at the base shop"), Book->GetStateText().ToString(), FString(TEXT("IN BASE: CHANGES APPLY AT ONCE")));
	const UThalassaHudSlotWidget* Missile = Book->GetTile(0);
	const UThalassaHudSlotWidget* Ward = Book->GetTile(3);
	const UThalassaHudSlotWidget* Starfall = Book->GetTile(7);
	if (!TestNotNull(TEXT("tiles"), Missile) || !Ward || !Starfall)
	{
		return false;
	}
	TestTrue(TEXT("the starting spells show their slot: Q ... R"), Missile->GetView().Hotkey == TEXT("Q") &&
	         Starfall->GetView().Hotkey == TEXT("R") && Missile->GetView().Id == 223 && Starfall->GetView().Id == 230);
	TestTrue(TEXT("a spell in the book only is dimmed"), Ward->GetView().Hotkey.IsEmpty() &&
	         Ward->GetView().Shade == EThalassaHudSlotShade::Inactive && Ward->GetView().bDraggable);

	Hud->ShowSlotTooltip(Ward);
	Hud->Refresh(Sim);
	TestTrue(TEXT("a book spell's tooltip says how to slot it"), Hud->IsTooltipShown() &&
	         Hud->GetTooltipView().Title == TEXT("ARCANE WARD") &&
	         Hud->GetTooltipView().FooterText == TEXT("IN THE BOOK: HOVER IT AND PRESS Q W E R TO SLOT IT"));
	Hud->ShowSlotTooltip(Missile);
	Hud->Refresh(Sim);
	TestEqual(TEXT("a slotted one says where it is"), Hud->GetTooltipView().FooterText, FString(TEXT("IN SLOT Q")));
	Hud->ShowSlotTooltip(nullptr);

	// Away from the base a change is queued: the state line and the tiles say so; the bar keeps its spells.
	Sim->MoveUnitTo(Hero, FVector(0.0, -3000.0, 0.0), 600.0f);
	Sim->StepTicks(6 * UThalassaWorldSubsystem::kTicksPerSecond);
	Sim->SetLoadout(Hero, 3 | 1 << 4 | 2 << 8 | 7 << 12);  // the ward into Q
	Sim->StepTicks(1);
	Hud->Refresh(Sim);
	TestEqual(TEXT("queued"), Book->GetStateText().ToString(), FString(TEXT("QUEUED: APPLIES WHEN YOU REACH THE BASE")));
	TestTrue(TEXT("the ward moves to Q, the missile leaves the bar"), Ward->GetView().CornerText == TEXT(">Q") &&
	         Missile->GetView().CornerText == TEXT("-") && Missile->GetView().Hotkey == TEXT("Q"));

	Hud->SetShownUnit(Beast, true);
	Hud->Refresh(Sim);
	TestFalse(TEXT("another hero: the panel hides (it stays open for the next spellbook hero)"),
	          Hud->IsSpellbookShown() || Hud->IsSpellbookButtonShown());
	TestTrue(TEXT("still open"), Hud->IsSpellbookOpen());
	Hud->SetSpellbookOpen(false);
	Hud->SetShownUnit(Hero, true);
	Hud->Refresh(Sim);
	TestFalse(TEXT("closed"), Hud->IsSpellbookShown());
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
