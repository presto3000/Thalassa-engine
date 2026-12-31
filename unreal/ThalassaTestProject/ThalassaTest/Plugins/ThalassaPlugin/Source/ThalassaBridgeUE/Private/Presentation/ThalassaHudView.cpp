#include "Presentation/ThalassaHudView.h"

#include "Core/ThalassaSimSource.h"

bool FThalassaHudSlotView::SameAs(const FThalassaHudSlotView& Other) const
{
	return Id == Other.Id && Level == Other.Level && MaxLevel == Other.MaxLevel && Shade == Other.Shade &&
		Target == Other.Target && bLearnable == Other.bLearnable && bClickable == Other.bClickable &&
		bDraggable == Other.bDraggable && CooldownFraction == Other.CooldownFraction &&
		Name.Equals(Other.Name, ESearchCase::CaseSensitive) && Hotkey.Equals(Other.Hotkey, ESearchCase::CaseSensitive) &&
		CornerText.Equals(Other.CornerText, ESearchCase::CaseSensitive) &&
		CooldownText.Equals(Other.CooldownText, ESearchCase::CaseSensitive);
}

namespace ThalassaHud
{
	FString FormatCooldown(float RemainingSeconds)
	{
		return RemainingSeconds > 0.0f ? FString::FromInt(FMath::CeilToInt(RemainingSeconds)) : FString();
	}

	float CooldownFraction(float RemainingSeconds, float TotalSeconds)
	{
		return TotalSeconds > 0.0f && RemainingSeconds > 0.0f ? FMath::Clamp(RemainingSeconds / TotalSeconds, 0.0f, 1.0f)
		                                                      : 0.0f;
	}

	FString FormatPool(float Current, float Max)
	{
		return FString::Printf(TEXT("%d / %d"), FMath::CeilToInt(FMath::Max(Current, 0.0f)),
		                       FMath::RoundToInt(FMath::Max(Max, 0.0f)));
	}

	FString FormatRegen(float PerSecond)
	{
		if (PerSecond <= 0.0f)
		{
			return FString();
		}
		// One decimal like Dota ("+1.0"), whole numbers from 100 on.
		return PerSecond >= 100.0f ? FString::Printf(TEXT("+%d"), FMath::RoundToInt(PerSecond))
		                           : FString::Printf(TEXT("+%.1f"), PerSecond);
	}

	FString FormatClock(double Seconds)
	{
		const int64 Whole = FMath::Max<int64>(0, static_cast<int64>(FMath::FloorToDouble(Seconds)));
		const int64 Hours = Whole / 3600;
		const int64 Minutes = (Whole / 60) % 60;
		const int64 Secs = Whole % 60;
		return Hours > 0 ? FString::Printf(TEXT("%lld:%02lld:%02lld"), Hours, Minutes, Secs)
		                 : FString::Printf(TEXT("%02lld:%02lld"), Minutes, Secs);
	}

	FString FormatBuyback(const FThalassaPlayerStatus& Viewer)
	{
		return FString::Printf(TEXT("BUYBACK %d"), Viewer.BuybackCost);
	}

	FString FormatBuybackHint(const FThalassaPlayerStatus& Viewer)
	{
		if (Viewer.BuybackCooldownSeconds > 0.0f)
		{
			return TEXT("READY IN ") + FormatClock(FMath::CeilToDouble(Viewer.BuybackCooldownSeconds - 1.0e-3f));
		}
		const int32 Short = Viewer.BuybackCost - Viewer.Gold;
		return Short > 0 ? FString::Printf(TEXT("%d GOLD SHORT"), Short) : FString(TEXT("READY"));
	}

	FString FormatRespawn(float Seconds)
	{
		return FString::Printf(TEXT("RESPAWN IN %d"), FMath::Max(0, FMath::CeilToInt(Seconds - 1.0e-3f)));
	}

	FString FormatCourierState(EThalassaCourierState State, bool bDead, float RespawnSeconds)
	{
		if (bDead)
		{
			return FString::Printf(TEXT("DEAD %d"), FMath::Max(0, FMath::CeilToInt(RespawnSeconds - 1.0e-3f)));
		}
		switch (State)
		{
		case EThalassaCourierState::ToStash: return TEXT("TO STASH");
		case EThalassaCourierState::ToHero: return TEXT("DELIVERING");
		case EThalassaCourierState::Returning: return TEXT("RETURNING");
		case EThalassaCourierState::Collect: return TEXT("PICKING UP");
		case EThalassaCourierState::Idle: break;
		}
		return TEXT("AT BASE");
	}

	int32 CountItems(const TArray<FThalassaItemStatus>& Slots)
	{
		return Slots.FilterByPredicate([](const FThalassaItemStatus& S) { return S.ItemId != 0; }).Num();
	}

	bool IsGoldPopupFor(const FThalassaSimEvent& Event, int32 ViewerPlayerId)
	{
		return Event.Type == EThalassaSimEventType::GoldEarned && Event.Source.IsValid() && ViewerPlayerId >= 0 &&
			FMath::RoundToInt(Event.Value2) == ViewerPlayerId && Event.Value >= 0.5f;
	}

	FString FormatGoldPopup(int32 Amount)
	{
		return FString::Printf(TEXT("+%d"), Amount);
	}

	bool IsMissPopupFor(const FThalassaSimEvent& Event, int32 SourceOwner, int32 TargetOwner, int32 ViewerPlayerId)
	{
		return Event.Type == EThalassaSimEventType::AttackMissed && ViewerPlayerId >= 0 &&
			(SourceOwner == ViewerPlayerId || TargetOwner == ViewerPlayerId);
	}

	void PopupMotion(float Age, float Lifetime, float& OutRise, float& OutOpacity)
	{
		if (Lifetime <= 0.0f || Age >= Lifetime)
		{
			OutRise = 1.0f;
			OutOpacity = 0.0f;
			return;
		}
		const float T = FMath::Clamp(Age / Lifetime, 0.0f, 1.0f);
		OutRise = 1.0f - FMath::Square(1.0f - T);  // fast at first, then slowing (ease out)
		OutOpacity = T < 0.5f ? 1.0f : 1.0f - (T - 0.5f) * 2.0f;
	}

	FString Initials(const FString& Name)
	{
		TArray<FString> Words;
		Name.ParseIntoArrayWS(Words);
		if (Words.Num() == 0)
		{
			return FString();
		}
		if (Words.Num() == 1)
		{
			return Words[0].Left(2).ToUpper();
		}
		return (Words[0].Left(1) + Words[1].Left(1)).ToUpper();
	}

	FString TitleCase(const FString& Name)
	{
		FString Out = Name;
		bool bWordStart = true;
		for (TCHAR& C : Out)
		{
			if (FChar::IsWhitespace(C))
			{
				bWordStart = true;
				continue;
			}
			if (bWordStart)
			{
				C = FChar::ToUpper(C);
			}
			bWordStart = false;
		}
		return Out;
	}

	FText UnitDisplayName(const FThalassaEntityInfo& Info, const TMap<int32, FText>& DisplayNames)
	{
		if (const FText* Display = DisplayNames.Find(Info.DefId))
		{
			return *Display;
		}
		return FText::FromString(TitleCase(Info.Name));
	}

	FText UnitDisplayName(const thalassa::sim::SimWorld* Sim, const FThalassaEntityHandle& Entity,
	                      const TMap<int32, FText>& DisplayNames)
	{
		const FThalassaEntityInfo Info = ThalassaSimQueries::GetEntityInfo(Sim, Entity);
		return Info.bValid ? UnitDisplayName(Info, DisplayNames) : FText::GetEmpty();
	}

	FLinearColor ViewerRelationColor(const IThalassaSimSource& Source, const FThalassaEntityHandle& Entity,
	                                 const FThalassaRelationColors& Colors)
	{
		int32 OwnerPlayer = -1;
		int32 Team = -1;
		(void)ThalassaSimQueries::GetOwnership(Source.GetPresentedSim(), Entity, OwnerPlayer, Team);
		return Colors.Choose(
			ThalassaSimQueries::GetViewerRelation(OwnerPlayer, Team, Source.GetViewerPlayerId(), Source.GetViewerTeam()), Team);
	}

	float XpFraction(int32 Xp, int32 LevelStart, int32 NextLevel)
	{
		if (NextLevel <= LevelStart)
		{
			return 1.0f;  // max level: a full bar
		}
		return FMath::Clamp(static_cast<float>(Xp - LevelStart) / static_cast<float>(NextLevel - LevelStart), 0.0f, 1.0f);
	}

	FThalassaHudSlotView MakeAbilitySlot(const FThalassaAbilityStatus& Status, float UnitMana, const FString& Hotkey,
	                                     bool bCommandable)
	{
		FThalassaHudSlotView View;
		View.Hotkey = Hotkey;
		View.Id = Status.AbilityId;
		if (View.IsEmpty())
		{
			return View;
		}
		View.Name = Status.Name;
		View.Level = Status.Level;
		View.MaxLevel = Status.MaxLevel;
		View.Target = Status.Target;
		View.bLearnable = bCommandable && Status.bLearnable;
		View.bClickable = bCommandable && Status.Level > 0;
		if (Status.ManaCost > 0.0f)
		{
			View.CornerText = FString::FromInt(FMath::CeilToInt(Status.ManaCost));
		}
		if (Status.Level <= 0)
		{
			View.Shade = EThalassaHudSlotShade::Unlearned;
			return View;
		}
		if (Status.CooldownRemainingSeconds > 0.0f)
		{
			View.CooldownText = FormatCooldown(Status.CooldownRemainingSeconds);
			View.CooldownFraction = CooldownFraction(Status.CooldownRemainingSeconds, Status.CooldownSeconds);
			return View;  // the sweep shows it; Dota adds no other shade
		}
		if (!Status.bCastable)
		{
			View.Shade = UnitMana < Status.ManaCost ? EThalassaHudSlotShade::NoMana : EThalassaHudSlotShade::Disabled;
		}
		return View;
	}

	FThalassaHudSlotView MakeItemSlot(const FThalassaItemStatus& Status, int32 SlotIndex, bool bCommandable)
	{
		FThalassaHudSlotView View;
		View.Id = Status.ItemId;
		if (View.IsEmpty())
		{
			return View;
		}
		const bool bInventory = SlotIndex >= 0 && SlotIndex < kInventorySlots;
		View.Name = Status.Name;
		View.Target = Status.Target;
		View.bDraggable = bCommandable;
		View.bClickable = bCommandable && bInventory && Status.bHasActive;
		if (Status.Charges > 0)
		{
			View.CornerText = FString::FromInt(Status.Charges);
		}
		if (!bInventory)
		{
			View.Shade = EThalassaHudSlotShade::Inactive;  // the backpack: no bonuses, no use (Dota)
			return View;
		}
		if (Status.ReadyRemainingSeconds > 0.0f)
		{
			View.Shade = EThalassaHudSlotShade::Inactive;
			View.CooldownText = FormatCooldown(Status.ReadyRemainingSeconds);
			View.CooldownFraction = CooldownFraction(Status.ReadyRemainingSeconds, Status.ReadySeconds);
			return View;
		}
		if (Status.CooldownRemainingSeconds > 0.0f)
		{
			View.CooldownText = FormatCooldown(Status.CooldownRemainingSeconds);
			View.CooldownFraction = CooldownFraction(Status.CooldownRemainingSeconds, Status.CooldownSeconds);
			return View;
		}
		if (Status.bHasActive && !Status.bUsable)
		{
			View.Shade = EThalassaHudSlotShade::Disabled;  // stunned or short of mana
		}
		return View;
	}

	FThalassaHudSlotView MakeSpellbookTile(const FThalassaSpellbookSpell& Spell, bool bQueued, const TArray<FString>& Hotkeys,
	                                       bool bCommandable)
	{
		FThalassaHudSlotView View;
		View.Id = Spell.AbilityId;
		if (View.IsEmpty())
		{
			return View;
		}
		View.Name = Spell.Name;
		View.bDraggable = bCommandable;
		if (Hotkeys.IsValidIndex(Spell.Slot))
		{
			View.Hotkey = Hotkeys[Spell.Slot];
		}
		else
		{
			View.Shade = EThalassaHudSlotShade::Inactive;  // in the book only
		}
		if (bQueued && Spell.QueuedSlot != Spell.Slot)
		{
			View.CornerText = Hotkeys.IsValidIndex(Spell.QueuedSlot) ? TEXT(">") + Hotkeys[Spell.QueuedSlot] : TEXT("-");
		}
		View.CooldownText = FormatCooldown(Spell.CooldownRemainingSeconds);
		return View;
	}

	FString DescribeSpellbookState(const FThalassaSpellbookStatus& Status)
	{
		if (!Status.bValid)
		{
			return FString();
		}
		if (Status.bCanChangeNow)
		{
			return TEXT("IN BASE: CHANGES APPLY AT ONCE");
		}
		return Status.bQueued ? TEXT("QUEUED: APPLIES WHEN YOU REACH THE BASE") : TEXT("AWAY: CHANGES APPLY WHEN YOU REACH THE BASE");
	}

	FString FormatTooltipNumber(float Value)
	{
		const float Rounded = FMath::RoundToFloat(Value * 10.0f) / 10.0f;
		return FMath::IsNearlyEqual(Rounded, FMath::RoundToFloat(Rounded))
			? FString::FromInt(FMath::RoundToInt(Rounded))
			: FString::Printf(TEXT("%.1f"), Rounded);
	}

	FThalassaTooltipRow MakeTooltipRow(const FString& Label, const TArray<float>& PerLevel, int32 Level)
	{
		FThalassaTooltipRow Row;
		Row.Label = Label;
		if (!PerLevel.ContainsByPredicate([](float V) { return V != 0.0f; }))
		{
			return Row;  // nothing at any level: left out
		}
		const bool bConstant = !PerLevel.ContainsByPredicate([&PerLevel](float V) { return V != PerLevel[0]; });
		if (bConstant)
		{
			Row.Values.Add(FormatTooltipNumber(PerLevel[0]));
			Row.Current = Level > 0 ? 0 : -1;
			return Row;
		}
		for (const float V : PerLevel)
		{
			Row.Values.Add(FormatTooltipNumber(V));
		}
		Row.Current = Level > 0 && Level <= PerLevel.Num() ? Level - 1 : -1;
		return Row;
	}

	// Tooltip helpers (a named namespace: unity builds join .cpp files, anonymous helpers could collide).
	namespace TooltipDetail
	{
		void AddProperty(FThalassaTooltipView& View, const FString& Label, const FString& Value)
		{
			FThalassaTooltipRow Row;
			Row.Label = Label;
			Row.Values.Add(Value);
			View.Properties.Add(MoveTemp(Row));
		}

		void AddValueRow(FThalassaTooltipView& View, FThalassaTooltipRow&& Row)
		{
			if (!Row.Values.IsEmpty())
			{
				View.Values.Add(MoveTemp(Row));
			}
		}

		const TCHAR* TargetName(EThalassaAbilityTarget Target)
		{
			static const TCHAR* const Targets[] = {TEXT("No Target"), TEXT("Unit Target"), TEXT("Point Target"), TEXT("Tree")};
			return Targets[FMath::Clamp(static_cast<int32>(Target), 0, 3)];
		}

		// What an ability does at each level (damage, heal, its modifier, radius, range, cast point) and what it costs
		// (cooldown, mana): shared by abilities and item actives.
		void AddAbilityNumbers(FThalassaTooltipView& View, const FThalassaAbilityDefInfo& Info, int32 Level)
		{
			AddValueRow(View, MakeTooltipRow(TEXT("DAMAGE"), Info.Damage, Level));
			AddValueRow(View, MakeTooltipRow(TEXT("HEAL"), Info.Heal, Level));
			if (Info.ModifierId != 0)
			{
				const FString Modifier = Info.ModifierName.ToUpper();
				AddValueRow(View, MakeTooltipRow(Modifier + TEXT(" DURATION"), Info.ModifierSeconds, Level));
				TArray<float> Stacks;
				for (const int32 S : Info.ModifierStacks)
				{
					Stacks.Add(static_cast<float>(S));
				}
				if (Stacks.ContainsByPredicate([](float S) { return S > 1.0f; }))
				{
					AddValueRow(View, MakeTooltipRow(Modifier + TEXT(" STACKS"), Stacks, Level));
				}
			}
			const auto Single = [Level](const TCHAR* Label, float Value)
			{
				return MakeTooltipRow(Label, TArray<float>{Value}, Level > 0 ? 1 : 0);
			};
			AddValueRow(View, Single(TEXT("RADIUS"), Info.Radius));
			AddValueRow(View, Single(Info.bLeap ? TEXT("LEAP RANGE") : TEXT("CAST RANGE"), Info.CastRange));
			AddValueRow(View, Single(TEXT("CAST POINT"), Info.CastPointSeconds));
			View.Cooldown = MakeTooltipRow(TEXT("COOLDOWN"), Info.CooldownSeconds, Level);
			View.Mana = MakeTooltipRow(TEXT("MANA"), Info.ManaCost, Level);
		}

		// "+10" / "+2.5"; bPercent: a fraction as "+15%".
		FString FormatBonus(float Value, bool bPercent)
		{
			return FString(TEXT("+")) + FormatTooltipNumber(bPercent ? Value * 100.0f : Value) + (bPercent ? TEXT("%") : TEXT(""));
		}
	}

	FThalassaTooltipView MakeAbilityTooltip(const FThalassaAbilityDefInfo& Info, int32 Level, int32 HeroLevel,
	                                        const FString& Description)
	{
		using namespace TooltipDetail;
		FThalassaTooltipView View;
		if (!Info.bValid)
		{
			return View;
		}
		View.Title = Info.Name.ToUpper();
		View.bHeaderWarning = Level <= 0;
		View.HeaderText = Level > 0 ? FString::Printf(TEXT("LEVEL %d / %d"), Level, Info.MaxLevel) : FString(TEXT("NOT LEARNED"));

		const auto Property = [&View](const TCHAR* Label, const TCHAR* Value) { AddProperty(View, Label, Value); };
		Property(TEXT("ABILITY"), TargetName(Info.Target));
		const bool bHitsUnits = Info.Target != EThalassaAbilityTarget::Tree && !(Info.bLeap && Info.Radius <= 0.0f);
		if (bHitsUnits)
		{
			static const TCHAR* const Affects[] = {TEXT("Enemy Units"), TEXT("Allied Units"), TEXT("Units")};
			const bool bSelfOnly = Info.Target == EThalassaAbilityTarget::None && Info.Radius <= 0.0f;
			Property(TEXT("AFFECTS"), bSelfOnly ? TEXT("Self") : Affects[FMath::Clamp(static_cast<int32>(Info.Affects), 0, 2)]);
		}
		if (Info.Damage.ContainsByPredicate([](float V) { return V > 0.0f; }))
		{
			static const TCHAR* const Types[] = {TEXT("Physical"), TEXT("Magical"), TEXT("Pure")};
			Property(TEXT("DAMAGE TYPE"), Types[FMath::Clamp(static_cast<int32>(Info.DamageType), 0, 2)]);
		}
		if (Info.bDestroysTrees)
		{
			Property(TEXT("TREES"), TEXT("Destroyed"));
		}
		View.Description = Description;
		AddAbilityNumbers(View, Info, Level);
		if (HeroLevel > 0 && Level < Info.MaxLevel && Info.RequiredHeroLevel.IsValidIndex(Level) &&
		    HeroLevel < Info.RequiredHeroLevel[Level])
		{
			View.FooterText = FString::Printf(TEXT("NEXT LEVEL AT HERO LEVEL %d"), Info.RequiredHeroLevel[Level]);
			View.bFooterWarning = true;
		}
		return View;
	}

	FThalassaTooltipView MakeItemTooltip(const FThalassaItemDefInfo& Info, const FThalassaAbilityDefInfo& Active,
	                                     const FString& Description)
	{
		using namespace TooltipDetail;
		FThalassaTooltipView View;
		if (Info.ItemId == 0)
		{
			return View;
		}
		View.Title = Info.Name.ToUpper();
		View.HeaderText = FString::Printf(TEXT("%d GOLD"), Info.Cost);

		TArray<FString> Sellers;
		if ((Info.Shops & ThalassaShops::Base) != 0)
		{
			Sellers.Add(TEXT("Base Shop"));
		}
		if ((Info.Shops & ThalassaShops::Npc) != 0)
		{
			Sellers.Add(TEXT("Side Shop"));
		}
		AddProperty(View, TEXT("SOLD AT"), FString::Join(Sellers, TEXT(", ")));
		if (Info.Charges > 0)
		{
			AddProperty(View, TEXT("CONSUMABLE"),
			            Info.Charges == 1 ? FString(TEXT("1 charge")) : FString::Printf(TEXT("%d charges"), Info.Charges));
		}
		if (Active.bValid)
		{
			AddProperty(View, TEXT("ACTIVE"), TargetName(Active.Target));
		}
		View.Description = Description;

		const auto Bonus = [&View](const TCHAR* Label, float Value, bool bPercent = false)
		{
			if (Value != 0.0f)
			{
				FThalassaTooltipRow Row;
				Row.Label = Label;
				Row.Values.Add(FormatBonus(Value, bPercent));
				Row.Current = 0;
				View.Values.Add(MoveTemp(Row));
			}
		};
		Bonus(TEXT("DAMAGE"), Info.BonusDamage);
		Bonus(TEXT("ARMOR"), Info.BonusArmor);
		Bonus(TEXT("MAGIC RESISTANCE"), Info.BonusMagicResist, true);
		Bonus(TEXT("HEALTH"), Info.BonusHealth);
		Bonus(TEXT("MANA"), Info.BonusMana);
		Bonus(TEXT("HEALTH REGENERATION"), Info.HealthRegen);
		Bonus(TEXT("MANA REGENERATION"), Info.ManaRegen);
		Bonus(TEXT("MOVE SPEED"), Info.MoveSpeedPct, true);
		Bonus(TEXT("ATTACK SPEED"), Info.AttackSpeedPct, true);
		if (Active.bValid)
		{
			AddAbilityNumbers(View, Active, 1);  // items use their active at level 1
		}
		return View;
	}
}
