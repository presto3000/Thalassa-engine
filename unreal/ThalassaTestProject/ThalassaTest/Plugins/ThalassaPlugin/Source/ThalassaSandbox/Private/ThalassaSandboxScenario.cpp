#include "ThalassaSandboxScenario.h"

#include "Local/ThalassaWorldSubsystem.h"
#include "ThalassaSandboxIds.h"

using namespace ThalassaSandboxIds;

UThalassaScenario_Empty::UThalassaScenario_Empty()
{
	DisplayName = TEXT("Empty");
	Description = TEXT("nothing spawned: use 1-5 (Shift = enemy) to build a test");
	Seed = 1;
}

UThalassaScenario_AbilityLab::UThalassaScenario_AbilityLab()
{
	DisplayName = TEXT("Ability lab");
	Description = TEXT("your archer vs idle targets: Ctrl+Q..R learn, Q..R cast, T apply modifier");
	Seed = 7;
	CameraFocus = FVector(0.0f, 600.0f, 0.0f);
}

void UThalassaScenario_AbilityLab::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	(void)Sim->SpawnUnitFromDef(kArcher, FVector(0.0f, 0.0f, 0.0f), kPlayer, 0);
	(void)Sim->SpawnUnitFromDef(kMeleeCreep, FVector(400.0f, -200.0f, 0.0f), kNeutralPlayer, 0);  // ally: deny target
	for (int32 I = -1; I <= 1; ++I)
	{
		(void)Sim->SpawnUnitFromDef(kMeleeCreep, FVector(static_cast<float>(I) * 350.0f, 1100.0f, 0.0f), kNeutralPlayer, 1);
	}
	(void)Sim->SpawnUnitFromDef(kFootman, FVector(0.0f, 1700.0f, 0.0f), kEnemy, 1);
}

UThalassaScenario_Lane::UThalassaScenario_Lane()
{
	DisplayName = TEXT("Lane");
	Description = TEXT("hero per side + creep waves: last hit / deny (attack own creep < 50% HP), gold, XP");
	Seed = 11;
}

void UThalassaScenario_Lane::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	(void)Sim->SpawnUnitFromDef(kFootman, FVector(0.0f, 300.0f, 0.0f), kPlayer, 0);
	(void)Sim->SpawnUnitFromDef(kArcher, FVector(0.0f, 3700.0f, 0.0f), kEnemy, 1);
	NextWaveTick = 0;
	SpawnWave(Sim);
}

void UThalassaScenario_Lane::OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick)
{
	if (Tick >= NextWaveTick)
	{
		SpawnWave(Sim);
	}
}

void UThalassaScenario_Lane::SpawnWave(UThalassaWorldSubsystem* Sim)
{
	for (int32 Team = 0; Team < 2; ++Team)
	{
		const float BaseY = Team == 0 ? -600.0f : 4600.0f;
		const float FrontY = Team == 0 ? 1900.0f : 2100.0f;  // the waves meet in the middle
		for (int32 I = 0; I < 4; ++I)
		{
			const int32 Def = I == 3 ? kRangedCreep : kMeleeCreep;
			const float X = (static_cast<float>(I) - 1.5f) * 140.0f;
			const float Y = BaseY + (I == 3 ? (Team == 0 ? -250.0f : 250.0f) : 0.0f);  // ranged creep walks behind
			const FThalassaEntityHandle Creep = Sim->SpawnUnitFromDef(Def, FVector(X, Y, 0.0f), kNeutralPlayer, Team);
			// Creeps fight whatever they meet on the way (attack-move), like Dota's lane creeps.
			// The ranged creep stops 3 m behind the melee line: within its 5 m (Dota 500) range of the enemy front.
			Sim->AttackMoveUnitTo(Creep, FVector(X, FrontY + (I == 3 ? (Team == 0 ? -300.0f : 300.0f) : 0.0f), 0.0f), kSpeed);
		}
	}
	NextWaveTick = Sim->GetCurrentTick() +
		static_cast<int64>(WaveIntervalSeconds * static_cast<float>(UThalassaWorldSubsystem::kTicksPerSecond));
}

UThalassaScenario_TeamFight::UThalassaScenario_TeamFight()
{
	DisplayName = TEXT("Team fight");
	Description = TEXT("3 heroes per side (footman, archer, scout) walk into each other");
	Seed = 2024;
}

void UThalassaScenario_TeamFight::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	const int32 Heroes[] = {kFootman, kArcher, kScout};
	for (int32 I = 0; I < 3; ++I)
	{
		const float X = (static_cast<float>(I) - 1.0f) * 400.0f;
		const bool bMelee = Heroes[I] == kFootman;
		const FThalassaEntityHandle Mine = Sim->SpawnUnitFromDef(Heroes[I], FVector(X, 0.0f, 0.0f), kPlayer + 2 * I, 0);
		const FThalassaEntityHandle Theirs = Sim->SpawnUnitFromDef(Heroes[I], FVector(X, 4000.0f, 0.0f), kEnemy + 2 * I, 1);
		// Melee heroes run to the front line, ranged ones stop at their attack range; all fight on the way.
		Sim->AttackMoveUnitTo(Mine, FVector(X, bMelee ? 1950.0f : 1100.0f, 0.0f), kSpeed);
		Sim->AttackMoveUnitTo(Theirs, FVector(X, bMelee ? 2050.0f : 2900.0f, 0.0f), kSpeed);
	}
}

namespace ThalassaBeastScenario
{
	constexpr int32 kLevel18Xp = 17500;  // Dota's XP table: every ability can be at its last level
	constexpr int32 kSlots = 4;
	constexpr int32 kLevelsPerSlot = 4;  // more learn orders than a slot takes are refused by the simulation
	const TCHAR* const kSlotNames[kSlots] = {TEXT("Q savage roar"), TEXT("W rending fury"), TEXT("E pounce"), TEXT("R primal frenzy")};
	constexpr int32 kEnemyOrder[kSlots] = {3, 2, 1, 0};  // frenzy, pounce in, the combo, the roar
	constexpr int32 kEnemyLevels[kSlots] = {kLevelsPerSlot, kLevelsPerSlot, kLevelsPerSlot, kLevelsPerSlot};
	constexpr int32 kMyLevels[kSlots] = {4, 4, 3, 2};  // E and R one short: skill points left for the HUD's "+"

	// GameData ids (thalassa/sim/game_data.hpp): what your Beast carries, bought with the starting gold.
	constexpr int32 kShopAll = 3;  // base shop + NPC shopkeeper bits
	constexpr int32 kHealingPotion = 301;
	constexpr int32 kRegenRing = 307;
	constexpr int32 kFirstBackpackSlot = 6;

	void LevelUp(UThalassaWorldSubsystem* Sim, const FThalassaEntityHandle& Hero, const int32 (&Levels)[kSlots])
	{
		Sim->GrantExperience(Hero, kLevel18Xp);
		for (int32 Slot = 0; Slot < kSlots; ++Slot)
		{
			for (int32 Level = 0; Level < Levels[Slot]; ++Level)
			{
				Sim->LearnAbility(Hero, Slot);
			}
		}
	}
}

UThalassaScenario_Beast::UThalassaScenario_Beast()
{
	DisplayName = TEXT("Beast");
	Description = TEXT("your Beast, level 18 (Q roar, W rending fury, E pounce, R frenzy; HUD: + learns, items, backpack) vs an enemy Beast casting its kit");
	Seed = 21;
	CameraFocus = FVector(0.0f, 350.0f, 0.0f);
}

void UThalassaScenario_Beast::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	Mine = Sim->SpawnUnitFromDef(kFootman, FVector(0.0f, 0.0f, 0.0f), kPlayer, 0);
	Theirs = Sim->SpawnUnitFromDef(kFootman, FVector(0.0f, 700.0f, 0.0f), kEnemy, 1);  // in Pounce range (8 m)
	using namespace ThalassaBeastScenario;
	LevelUp(Sim, Mine, kMyLevels);
	LevelUp(Sim, Theirs, kEnemyLevels);
	// A shop where your Beast stands: two potions (one stack) and a ring, moved to the backpack.
	(void)Sim->SpawnShop(FVector(0.0f, -350.0f, 0.0f), kShopAll);
	Sim->BuyItem(Mine, kHealingPotion);
	Sim->BuyItem(Mine, kHealingPotion);
	Sim->BuyItem(Mine, kRegenRing);
	Sim->MoveItem(Mine, 1, kFirstBackpackSlot);
	NextEnemySlot = 0;
}

void UThalassaScenario_Beast::OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick)
{
	const int64 Interval = FMath::Max<int64>(1, FMath::RoundToInt64(EnemyCastInterval * 60.0f));
	if (Tick < 60 || Tick % Interval != 0 || !Sim->IsEntityAlive(Theirs) || !Sim->IsEntityAlive(Mine))
	{
		return;
	}
	using namespace ThalassaBeastScenario;
	const int32 Slot = kEnemyOrder[NextEnemySlot];
	NextEnemySlot = (NextEnemySlot + 1) % kSlots;
	// Aimed at your Beast (a refused cast, out of range or on cooldown, just fails: the next one is tried next time).
	Sim->CastAbility(Theirs, Slot, Mine, Sim->GetEntityTransform(Mine).GetLocation());
}

FString UThalassaScenario_Beast::GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const
{
	(void)Sim;
	return FString::Printf(TEXT("enemy Beast casts next: %s"), ThalassaBeastScenario::kSlotNames[ThalassaBeastScenario::kEnemyOrder[NextEnemySlot]]);
}

namespace ThalassaCourierScenario
{
	using ThalassaBeastScenario::kHealingPotion;
	using ThalassaBeastScenario::kRegenRing;
	using ThalassaBeastScenario::kShopAll;
	const FVector kFountain(0.0, 0.0, 0.0);
	const FVector kHeroGoal(0.0, 3000.0, 0.0);      // 30 m away: far from the base shop's 7 m
	const FVector kCreepSpot(300.0, 1500.0, 0.0);   // 3 m beside the courier's straight flight (ranged creep: 5 m)
	constexpr int64 kFirstBuyTick = 6 * 60;          // the hero arrived (30 m at 6 m/s)
	constexpr int64 kFirstDeliveryTick = 7 * 60;
}

UThalassaScenario_Courier::UThalassaScenario_Courier()
{
	DisplayName = TEXT("Courier");
	Description = TEXT("your Wizard buys away from the shop (stash); the drone courier delivers, past an enemy creep (F3 select, F4 deliver, Shift+F4 home)");
	Seed = 24;
	CameraFocus = FVector(0.0f, 1500.0f, 0.0f);
}

void UThalassaScenario_Courier::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	using namespace ThalassaCourierScenario;
	Mine = Sim->SpawnUnitFromDef(kWizard, kFountain, kPlayer, 0);  // brings the courier, at the fountain
	(void)Sim->SpawnShop(kFountain + FVector(0.0, -350.0, 0.0), kShopAll, 700.0f, 0);
	(void)Sim->SpawnUnitFromDef(kRangedCreep, kCreepSpot, kNeutralPlayer, 1);  // idle: shoots what comes into range
	Sim->MoveUnitTo(Mine, kHeroGoal, kSpeed);
}

void UThalassaScenario_Courier::OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick)
{
	using namespace ThalassaCourierScenario;
	if (!Sim->IsEntityAlive(Mine))
	{
		return;
	}
	const FThalassaEntityHandle Courier = Sim->GetPlayerStatus(kPlayer).Courier;
	const int64 Interval = FMath::Max<int64>(60, FMath::RoundToInt64(DeliveryInterval * 60.0f));
	if (Tick == kFirstBuyTick)
	{
		Sim->BuyItem(Mine, kHealingPotion);
		Sim->BuyItem(Mine, kRegenRing);
		Sim->BuyItem(Mine, kQuellingBlade);
	}
	else if (Tick > kFirstBuyTick && (Tick - kFirstBuyTick) % Interval == 0)
	{
		Sim->BuyItem(Mine, kHealingPotion);  // refused once the gold runs out
	}
	if (Tick >= kFirstDeliveryTick && (Tick - kFirstDeliveryTick) % Interval == 0)
	{
		Sim->OrderCourier(Courier, EThalassaCourierOrder::Deliver);  // refused with nothing to deliver
	}
}

FString UThalassaScenario_Courier::GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const
{
	const FThalassaPlayerStatus Status = Sim->GetPlayerStatus(kPlayer);
	const int32 Stash = Status.Stash.FilterByPredicate([](const FThalassaItemStatus& S) { return S.ItemId != 0; }).Num();
	const int32 Carried = Status.CourierItems.FilterByPredicate([](const FThalassaItemStatus& S) { return S.ItemId != 0; }).Num();
	const int32 Held = Status.Items.FilterByPredicate([](const FThalassaItemStatus& S) { return S.ItemId != 0; }).Num();
	static const TCHAR* const States[] = {TEXT("at base"), TEXT("to stash"), TEXT("delivering"), TEXT("returning"), TEXT("picking up")};
	static_assert(UE_ARRAY_COUNT(States) == static_cast<int32>(EThalassaCourierState::Collect) + 1, "courier state names out of sync");
	return FString::Printf(TEXT("courier %s%s | stash %d | carried %d | hero items %d"),
	                       States[static_cast<int32>(Status.CourierState)], Status.bCourierDead ? TEXT(" (dead)") : TEXT(""),
	                       Stash, Carried, Held);
}

UThalassaScenario_Shop::UThalassaScenario_Shop()
{
	DisplayName = TEXT("Shop");
	Description = TEXT("your Wizard at the base shop: B / the gold opens the shop (RMB buys, drag an item onto it sells); a side shop 20 m north; away from a shop items go to the stash (F4 courier)");
	Seed = 25;
	CameraFocus = FVector(0.0f, 600.0f, 0.0f);
}

void UThalassaScenario_Shop::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	Mine = Sim->SpawnUnitFromDef(kWizard, FVector::ZeroVector, kPlayer, 0);  // brings the courier, at the fountain
	(void)Sim->SpawnShop(FVector(0.0, -350.0, 0.0), ThalassaShops::Base, 700.0f, 0);
	(void)Sim->SpawnShop(FVector(0.0, 2000.0, 0.0), ThalassaShops::Npc, 500.0f, -1);  // the side shop: every team
	Sim->BuyItem(Mine, ThalassaBeastScenario::kHealingPotion);  // something to sell, drop and give
	Sim->BuyItem(Mine, kQuellingBlade);
	Sim->BuyItem(Mine, ThalassaBeastScenario::kRegenRing);
	Sim->DropItem(Mine, 2, FVector(300.0, 300.0, 0.0));  // the ring lies on the ground nearby (a right click picks it up)
}

void UThalassaScenario_Shop::OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick)
{
	if (Tick == 3 * UThalassaWorldSubsystem::kTicksPerSecond)
	{
		Sim->MoveUnitTo(Mine, FVector::ZeroVector, kSpeed);  // back to the shop: the ring's chest stays on the ground
	}
}

FString UThalassaScenario_Shop::GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const
{
	const FThalassaPlayerStatus Status = Sim->GetPlayerStatus(kPlayer);
	const int32 Stash = Status.Stash.FilterByPredicate([](const FThalassaItemStatus& S) { return S.ItemId != 0; }).Num();
	const int32 Held = Status.Items.FilterByPredicate([](const FThalassaItemStatus& S) { return S.ItemId != 0; }).Num();
	const TCHAR* Where = (Status.ShopsInRange & ThalassaShops::Base) != 0  ? TEXT("base shop")
	                     : (Status.ShopsInRange & ThalassaShops::Npc) != 0 ? TEXT("side shop")
	                                                                       : TEXT("away");
	return FString::Printf(TEXT("gold %d | %s | hero items %d | stash %d"), Status.Gold, Where, Held, Stash);
}

namespace ThalassaWizardScenario
{
	const TCHAR* const kSlotNames[ThalassaBeastScenario::kSlots] = {TEXT("Q lightning strike"), TEXT("W glacial burst"),
	                                                               TEXT("E blink"), TEXT("R arcane cataclysm")};
	constexpr int32 kEnemyOrder[ThalassaBeastScenario::kSlots] = {3, 1, 0, 2};  // cataclysm, burst, lightning, blink
	constexpr float kBlinkSideCm = 400.0f;  // the enemy blinks across, beside your Wizard, not onto it
}

UThalassaScenario_Wizard::UThalassaScenario_Wizard()
{
	DisplayName = TEXT("Wizard");
	Description = TEXT("your Wizard, level 18 (Q lightning, W glacial burst, E blink, R cataclysm; magic bolt attacks) vs an enemy Wizard casting its kit");
	Seed = 22;
	CameraFocus = FVector(0.0f, 350.0f, 0.0f);
}

void UThalassaScenario_Wizard::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	Mine = Sim->SpawnUnitFromDef(kWizard, FVector(0.0f, 0.0f, 0.0f), kPlayer, 0);
	Theirs = Sim->SpawnUnitFromDef(kWizard, FVector(0.0f, 700.0f, 0.0f), kEnemy, 1);  // in every cast range, out of attack range (6 m)
	using namespace ThalassaBeastScenario;
	LevelUp(Sim, Mine, kMyLevels);
	LevelUp(Sim, Theirs, kEnemyLevels);
	Sim->IssueAttack(Mine, Theirs, kSpeed);  // walks into its 6 m range and shoots bolts until you give another order
	NextEnemySlot = 0;
}

void UThalassaScenario_Wizard::OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick)
{
	const int64 Interval = FMath::Max<int64>(2, FMath::RoundToInt64(EnemyCastInterval * 60.0f));
	if (Tick < 60 || !Sim->IsEntityAlive(Theirs) || !Sim->IsEntityAlive(Mine))
	{
		return;
	}
	if (Tick % Interval == Interval / 2)
	{
		Sim->IssueAttack(Theirs, Mine, kSpeed);  // a few bolts between the casts
		return;
	}
	if (Tick % Interval != 0)
	{
		return;
	}
	using namespace ThalassaWizardScenario;
	const int32 Slot = kEnemyOrder[NextEnemySlot];
	NextEnemySlot = (NextEnemySlot + 1) % ThalassaBeastScenario::kSlots;
	const FVector Target = Sim->GetEntityTransform(Mine).GetLocation();
	// Blink lands beside your Wizard; the rest is aimed at it (a refused cast just fails: the next one is tried later).
	const FVector Aim = Slot == 2 ? Target + FVector(kBlinkSideCm, 0.0f, 0.0f) : Target;
	Sim->CastAbility(Theirs, Slot, Mine, Aim);
}

FString UThalassaScenario_Wizard::GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const
{
	(void)Sim;
	return FString::Printf(TEXT("enemy Wizard casts next: %s"), ThalassaWizardScenario::kSlotNames[ThalassaWizardScenario::kEnemyOrder[NextEnemySlot]]);
}

namespace ThalassaAssassinScenario
{
	const TCHAR* const kSlotNames[ThalassaBeastScenario::kSlots] = {TEXT("Q shadow leap"), TEXT("W venom flurry"),
	                                                               TEXT("E smoke bomb"), TEXT("R assassinate")};
	constexpr int32 kEnemyOrder[ThalassaBeastScenario::kSlots] = {2, 0, 1, 3};  // smoke, leap in, flurry, assassinate
	constexpr float kLeapShortCm = 150.0f;  // the enemy leaps to land beside your Assassin, in melee range
}

UThalassaScenario_Assassin::UThalassaScenario_Assassin()
{
	DisplayName = TEXT("Assassin");
	Description = TEXT("your Assassin, level 18, god mode (G: off) (Q shadow leap, W venom flurry, E smoke bomb, R assassinate) vs an enemy Assassin casting its kit");
	Seed = 23;
	CameraFocus = FVector(0.0f, 250.0f, 0.0f);
}

void UThalassaScenario_Assassin::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	Mine = Sim->SpawnUnitFromDef(kAssassin, FVector(0.0f, 0.0f, 0.0f), kPlayer, 0);
	Theirs = Sim->SpawnUnitFromDef(kAssassin, FVector(0.0f, 500.0f, 0.0f), kEnemy, 1);  // in leap and smoke range
	using namespace ThalassaBeastScenario;
	LevelUp(Sim, Mine, kMyLevels);
	LevelUp(Sim, Theirs, kEnemyLevels);
	// The enemy's Assassinate (pure damage) would end the show after one loop: yours takes no damage until G.
	Sim->SetCheats(Mine, /*bGodMode=*/true, /*bFreeSpells=*/false);
	NextEnemySlot = 0;
}

void UThalassaScenario_Assassin::OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick)
{
	const int64 Interval = FMath::Max<int64>(2, FMath::RoundToInt64(EnemyCastInterval * 60.0f));
	if (Tick < 60 || !Sim->IsEntityAlive(Theirs) || !Sim->IsEntityAlive(Mine))
	{
		return;
	}
	if (Tick % Interval == Interval / 2)
	{
		Sim->IssueAttack(Theirs, Mine, kSpeed);  // a few blows between the casts
		return;
	}
	if (Tick % Interval != 0)
	{
		return;
	}
	using namespace ThalassaAssassinScenario;
	const int32 Slot = kEnemyOrder[NextEnemySlot];
	NextEnemySlot = (NextEnemySlot + 1) % ThalassaBeastScenario::kSlots;
	const FVector Target = Sim->GetEntityTransform(Mine).GetLocation();
	FVector Aim = Target;
	if (Slot == 0)  // the leap lands short of your Assassin, on the enemy's side
	{
		const FVector From = Sim->GetEntityTransform(Theirs).GetLocation();
		Aim = Target + (From - Target).GetSafeNormal2D() * kLeapShortCm;
	}
	Sim->CastAbility(Theirs, Slot, Mine, Aim);
}

FString UThalassaScenario_Assassin::GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const
{
	(void)Sim;
	return FString::Printf(TEXT("enemy Assassin casts next: %s"),
	                       ThalassaAssassinScenario::kSlotNames[ThalassaAssassinScenario::kEnemyOrder[NextEnemySlot]]);
}

namespace ThalassaNeutralCampsScenario
{
	const FVector kWaspCamp(-700.0f, 1200.0f, 0.0f);
	const FVector kDinosaurCamp(900.0f, 1200.0f, 0.0f);
	constexpr float kCampRadiusCm = 300.0f;
	constexpr int64 kAttackTick = 4 * 60;  // after the walk past the camps

	// The living neutral creeps around Center.
	int32 CountNeutralsNear(const UThalassaWorldSubsystem* Sim, const FVector& Center)
	{
		int32 Count = 0;
		for (const FThalassaEntityHandle& Unit : Sim->GetEntitiesInRadius(Center, 1200.0f))
		{
			const FThalassaEntityInfo Info = Sim->GetEntityInfo(Unit);
			Count += Info.Kind == EThalassaUnitKind::NeutralCreep && Sim->IsEntityAlive(Unit) ? 1 : 0;
		}
		return Count;
	}
}

UThalassaScenario_NeutralCamps::UThalassaScenario_NeutralCamps()
{
	DisplayName = TEXT("Neutral camps");
	Description = TEXT("a wasp and a small dinosaur camp (respawn every minute while empty); your Beast, level 18, walks past (calm neutrals: no fight), then attacks the wasps; pull a camp past 8 m and it walks home");
	Seed = 31;
	CameraFocus = FVector(0.0f, 1000.0f, 0.0f);
}

void UThalassaScenario_NeutralCamps::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	using namespace ThalassaNeutralCampsScenario;
	(void)Sim->SpawnCamp(kCampWasps, kWaspCamp, kCampRadiusCm, 0.0f);  // at once, then every minute
	(void)Sim->SpawnCamp(kCampSmallDinosaurs, kDinosaurCamp, kCampRadiusCm, 0.0f);

	using namespace ThalassaBeastScenario;
	Mine = Sim->SpawnUnitFromDef(kFootman, FVector(-1500.0f, 1000.0f, 0.0f), kPlayer, 0);
	LevelUp(Sim, Mine, kMyLevels);
	Sim->AttackMoveUnitTo(Mine, FVector(400.0f, 1000.0f, 0.0f), kSpeed);  // between the camps: it walks on
	// Next to the dinosaurs, idle: neither side starts a fight.
	const FThalassaEntityHandle Theirs = Sim->SpawnUnitFromDef(kFootman, kDinosaurCamp + FVector(0.0f, 250.0f, 0.0f), kEnemy, 1);
	LevelUp(Sim, Theirs, kEnemyLevels);
}

void UThalassaScenario_NeutralCamps::OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick)
{
	if (Tick != ThalassaNeutralCampsScenario::kAttackTick || !Sim->IsEntityAlive(Mine))
	{
		return;
	}
	// The pull: an order on the nearest wasp; the whole camp answers.
	for (const FThalassaEntityHandle& Unit : Sim->GetEntitiesInRadius(ThalassaNeutralCampsScenario::kWaspCamp, 600.0f))
	{
		if (Sim->GetEntityInfo(Unit).Kind == EThalassaUnitKind::NeutralCreep)
		{
			Sim->IssueAttack(Mine, Unit, kSpeed);
			return;
		}
	}
}

FString UThalassaScenario_NeutralCamps::GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const
{
	using namespace ThalassaNeutralCampsScenario;
	return FString::Printf(TEXT("neutrals at the wasp camp %d, at the dinosaur camp %d"), CountNeutralsNear(Sim, kWaspCamp),
	                       CountNeutralsNear(Sim, kDinosaurCamp));
}

UThalassaScenario_Runes::UThalassaScenario_Runes()
{
	DisplayName = TEXT("Runes");
	Description = TEXT("haste, double damage, regeneration, arcane, bounty and water; your Wizard takes one every 5 s (or right click one); the spots behind them follow Dota's schedule");
	Seed = 61;
	CameraFocus = FVector(0.0f, 0.0f, 0.0f);
}

void UThalassaScenario_Runes::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	Runes.Reset();
	Mine = Sim->SpawnUnitFromDef(kWizard, FVector(-400.0f, -750.0f, 0.0f), kPlayer, 0);
	for (int32 Index = 0; Index < static_cast<int32>(UE_ARRAY_COUNT(kRunes)); ++Index)
	{
		Runes.Add(Sim->SpawnRune(kRunes[Index], FVector(0.0f, -750.0f + 300.0f * static_cast<float>(Index), 0.0f)));
	}
	(void)Sim->SpawnRuneSpot(2, FVector(700.0f, 0.0f, 0.0f));
	(void)Sim->SpawnRuneSpot(1, FVector(700.0f, -600.0f, 0.0f));
	(void)Sim->SpawnRuneSpot(1, FVector(700.0f, 600.0f, 0.0f));
}

void UThalassaScenario_Runes::OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick)
{
	constexpr int64 kInterval = 5 * UThalassaWorldSubsystem::kTicksPerSecond;
	const int32 Next = static_cast<int32>(Tick / kInterval) - 1;
	if (Tick % kInterval == 0 && Runes.IsValidIndex(Next) && Sim->GetEntityInfo(Runes[Next]).bValid)
	{
		Sim->PickUpItem(Mine, Runes[Next]);
	}
}

FString UThalassaScenario_Runes::GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const
{
	const int32 Left = Runes.FilterByPredicate([Sim](const FThalassaEntityHandle& Rune) { return Sim->GetEntityInfo(Rune).bValid; }).Num();
	return FString::Printf(TEXT("%d of %d runes left"), Left, Runes.Num());
}

namespace ThalassaFountainScenario
{
	const FVector kHome(0.0, 0.0, 0.0);
	const FVector kEnemyFountain(3000.0, 0.0, 0.0);
	constexpr int64 kDiveTick = 5 * UThalassaWorldSubsystem::kTicksPerSecond;   // the Beast walks in
	constexpr int64 kLeaveTick = 12 * UThalassaWorldSubsystem::kTicksPerSecond;  // the Wizard walks to the enemy's fountain
	constexpr int64 kBuybackDelay = 3 * UThalassaWorldSubsystem::kTicksPerSecond;  // it looks at the banner first
}

UThalassaScenario_Fountain::UThalassaScenario_Fountain()
{
	DisplayName = TEXT("Fountain");
	Description = TEXT("your fountain restores your Wizard and shoots an enemy Beast that walks in; at 12 s the Wizard dies at the enemy's fountain and buys back 3 s later (or click BUYBACK)");
	Seed = 62;
	CameraFocus = FVector(0.0f, 0.0f, 0.0f);
}

void UThalassaScenario_Fountain::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	using namespace ThalassaFountainScenario;
	(void)Sim->SpawnUnitFromDef(kFountainUnit, kHome + FVector(-500.0, 0.0, 0.0), kNeutralPlayer, 0);
	(void)Sim->SpawnUnitFromDef(kFountainUnit, kEnemyFountain, kNeutralPlayer, 1);
	Mine = Sim->SpawnUnitFromDef(kWizard, kHome, kPlayer, 0);
	Diver = Sim->SpawnUnitFromDef(kFootman, FVector(1600.0, 500.0, 0.0), kEnemy, 1);
}

void UThalassaScenario_Fountain::OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick)
{
	using namespace ThalassaFountainScenario;
	if (Tick == kDiveTick)
	{
		Sim->MoveUnitTo(Diver, kHome + FVector(200.0, 200.0, 0.0), kSpeed);
	}
	if (Tick == kLeaveTick)
	{
		Sim->MoveUnitTo(Mine, kEnemyFountain + FVector(-400.0, 0.0, 0.0), kSpeed);
	}
	const FThalassaPlayerStatus Player = Sim->GetPlayerStatus(kPlayer);
	if (Player.bCanBuyBack && Player.RespawnSeconds <= 6.0f - static_cast<float>(kBuybackDelay) / UThalassaWorldSubsystem::kTicksPerSecond)
	{
		Sim->BuyBack(Mine);
	}
}

FString UThalassaScenario_Fountain::GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const
{
	const FThalassaPlayerStatus Player = Sim->GetPlayerStatus(kPlayer);
	return FString::Printf(TEXT("%d gold, buyback %d, cooldown %.0f s"), Player.Gold, Player.BuybackCost, Player.BuybackCooldownSeconds);
}

UThalassaScenario_Stress::UThalassaScenario_Stress()
{
	DisplayName = TEXT("Stress");
	Description = TEXT("150 creeps per side march into each other: presentation cost at scale (-ThalassaAutoQuit logs frame times)");
	Seed = 300;
}

void UThalassaScenario_Stress::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	// Blocks 15 units wide, 100 cm apart (all on screen at the default camera), team 0 behind Y = 0 and team 1 behind
	// Y = 4000, each marching to the far side of the middle so the blocks collide and fight.
	constexpr int32 kColumns = 15;
	constexpr float kSpacing = 100.0f;
	for (int32 Team = 0; Team < 2; ++Team)
	{
		const float Front = Team == 0 ? 0.0f : 4000.0f;
		const float Back = Team == 0 ? -1.0f : 1.0f;  // rows go away from the middle
		for (int32 I = 0; I < UnitsPerSide; ++I)
		{
			const int32 Row = I / kColumns;
			const float X = (static_cast<float>(I % kColumns) - 0.5f * static_cast<float>(kColumns - 1)) * kSpacing;
			const float Y = Front + Back * static_cast<float>(Row) * kSpacing;
			const int32 Def = I % 4 == 3 ? kRangedCreep : kMeleeCreep;
			const FThalassaEntityHandle Creep = Sim->SpawnUnitFromDef(Def, FVector(X, Y, 0.0f), kNeutralPlayer, Team);
			Sim->AttackMoveUnitTo(Creep, FVector(X, Team == 0 ? 2300.0f : 1700.0f, 0.0f), kSpeed);
		}
	}
}

namespace ThalassaKillStreakScenario
{
	constexpr int32 kVictims = 5;
	constexpr float kRingCm = 300.0f;
	constexpr int64 kStartTick = 60;  // a second to look before the first kill
}

UThalassaScenario_KillStreak::UThalassaScenario_KillStreak()
{
	DisplayName = TEXT("Kill streak");
	Description = TEXT("your Assassin, level 18, god mode, kills five enemy Wizards in a row: first blood, multi-kills, kill streaks, the kill feed");
	Seed = 29;
	CameraFocus = FVector(0.0f, 0.0f, 0.0f);
}

void UThalassaScenario_KillStreak::Setup_Implementation(UThalassaWorldSubsystem* Sim)
{
	using namespace ThalassaKillStreakScenario;
	Mine = Sim->SpawnUnitFromDef(kAssassin, FVector::ZeroVector, kPlayer, 0);
	ThalassaBeastScenario::LevelUp(Sim, Mine, ThalassaBeastScenario::kMyLevels);
	Sim->SetCheats(Mine, /*bGodMode=*/true, /*bFreeSpells=*/false);
	Victims.Reset();
	for (int32 I = 0; I < kVictims; ++I)
	{
		const float Angle = UE_TWO_PI * static_cast<float>(I) / static_cast<float>(kVictims);
		const FVector Spot(kRingCm * FMath::Cos(Angle), kRingCm * FMath::Sin(Angle), 0.0f);
		Victims.Add(Sim->SpawnUnitFromDef(kWizard, Spot, kEnemy + I, 1));  // one enemy player each: five heroes
	}
	(void)Sim->SpawnUnitFromDef(kMeleeCreep, FVector(0.0f, -kRingCm, 0.0f), kNeutralPlayer, 1);
	Target = FThalassaEntityHandle();
}

void UThalassaScenario_KillStreak::OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick)
{
	if (Tick < ThalassaKillStreakScenario::kStartTick)
	{
		return;
	}
	const auto Standing = [Sim](const FThalassaEntityHandle& Unit)
	{
		const FThalassaEntityInfo Info = Sim->GetEntityInfo(Unit);
		return Info.bValid && Info.Health > 0.0f;  // a dead hero keeps its entity until it respawns
	};
	if (Standing(Target))
	{
		return;
	}
	for (const FThalassaEntityHandle& Victim : Victims)
	{
		if (Standing(Victim))
		{
			Target = Victim;
			Sim->IssueAttack(Mine, Target, kSpeed);
			return;
		}
	}
}

FString UThalassaScenario_KillStreak::GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const
{
	const FThalassaPlayerStatus Status = Sim->GetPlayerStatus(kPlayer);
	return FString::Printf(TEXT("hero kills: %d"), Status.HeroKills);
}
