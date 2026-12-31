#include "Framework/ThalassaDebugHUD.h"

#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/World.h"

#include "Framework/ThalassaGameModeBase.h"
#include "Framework/ThalassaPlayerControllerBase.h"
#include "Presentation/ThalassaHudWidget.h"
#include "Presentation/ThalassaMinimapWidget.h"
#include "Presentation/ThalassaPresenterComponent.h"
#include "Core/ThalassaRtsQueries.h"
#include "Core/ThalassaSimQueries.h"
#include "Core/ThalassaSimSource.h"
#include "Presentation/ThalassaUnitActor.h"

namespace
{
	constexpr float kLineHeight = 15.0f;
	constexpr float kHelpWidth = 640.0f;  // about the key help's widest line (small font), in canvas pixels
	const FLinearColor kTextColor(0.92f, 0.92f, 0.92f);
	const FLinearColor kHeaderColor(1.0f, 0.82f, 0.3f);
	const FLinearColor kDimColor(0.6f, 0.6f, 0.6f);
}

void AThalassaDebugHUD::BeginPlay()
{
	Super::BeginPlay();
	if (const AThalassaGameModeBase* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AThalassaGameModeBase>() : nullptr)
	{
		if (UThalassaPresenterComponent* Presenter = GameMode->GetPresenter())
		{
			Presenter->OnSimEvent.AddDynamic(this, &AThalassaDebugHUD::HandleSimEvent);
			bSubscribed = true;
		}
	}
}

void AThalassaDebugHUD::HandleSimEvent(const FThalassaSimEvent& Event)
{
	if (!bShowEventLog)
	{
		return;
	}
	const bool bFrequent = Event.Type == EThalassaSimEventType::AttackStarted ||
		Event.Type == EThalassaSimEventType::AttackCancelled ||
		Event.Type == EThalassaSimEventType::ProjectileLaunched ||
		Event.Type == EThalassaSimEventType::MeleeHit ||
		Event.Type == EThalassaSimEventType::ProjectileHit ||
		Event.Type == EThalassaSimEventType::XpGained;
	if (bFrequent && !bLogFrequentEvents)
	{
		return;
	}
	FLinearColor Color = kTextColor;
	switch (Event.Type)
	{
	case EThalassaSimEventType::AbilityFailed:
	case EThalassaSimEventType::ItemFailed:
	case EThalassaSimEventType::BuildingRejected: Color = FLinearColor(1.0f, 0.4f, 0.35f); break;
	case EThalassaSimEventType::UnitDied: Color = FLinearColor(1.0f, 0.6f, 0.2f); break;
	case EThalassaSimEventType::MatchEnded:
	case EThalassaSimEventType::FirstBlood:
	case EThalassaSimEventType::HeroKilled:
	case EThalassaSimEventType::StreakEnded: Color = FLinearColor(1.0f, 0.95f, 0.3f); break;
	case EThalassaSimEventType::GoldEarned: Color = FLinearColor(1.0f, 0.85f, 0.2f); break;
	case EThalassaSimEventType::LevelUp:
	case EThalassaSimEventType::AbilityLearned: Color = FLinearColor(0.5f, 1.0f, 0.5f); break;
	case EThalassaSimEventType::ItemBought:
	case EThalassaSimEventType::ItemSold:
	case EThalassaSimEventType::ItemUsed:
	case EThalassaSimEventType::CastStarted:
	case EThalassaSimEventType::AbilityImpact:
	case EThalassaSimEventType::AbilityCast: Color = FLinearColor(0.55f, 0.75f, 1.0f); break;
	default: break;
	}
	// Described now: the entities named in the event may be gone by the next frame.
	const FString Text = FString::Printf(TEXT("[%lld] %s"), Event.Tick,
	                                     *ThalassaSimQueries::DescribeEvent(ThalassaSimSource::FindActiveSim(GetWorld()), Event));
	EventLog.Add(FLogLine{Text, Color});
	if (EventLog.Num() > FMath::Max(MaxEventLines, 1))
	{
		EventLog.RemoveAt(0, EventLog.Num() - FMath::Max(MaxEventLines, 1));
	}
}

void AThalassaDebugHUD::DrawLines(const TArray<FString>& Lines, float X, float& InOutY, const FLinearColor& Color)
{
	UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
	for (const FString& Line : Lines)
	{
		DrawText(Line, Color, X, InOutY, Font);
		InOutY += kLineHeight;
	}
}

void AThalassaDebugHUD::DrawHUD()
{
	Super::DrawHUD();
	if (!Canvas)
	{
		return;
	}
	DrawPanels();
}

void AThalassaDebugHUD::DrawPanels()
{
	const UWorld* World = GetWorld();
	const IThalassaSimSource* Source = ThalassaSimSource::FindActive(World);
	const thalassa::sim::SimWorld* Sim = Source ? Source->GetPresentedSim() : nullptr;
	const AThalassaGameModeBase* GameMode = World->GetAuthGameMode<AThalassaGameModeBase>();
	const AThalassaPlayerControllerBase* PC = Cast<AThalassaPlayerControllerBase>(GetOwningPlayerController());

	float Y = 12.0f;
	const float X = 12.0f;

	TArray<FString> Lines;
	if (GameMode)
	{
		GameMode->GetStatusLines(Lines);
	}
	if (!Source)
	{
		Lines.Add(TEXT("no active Thalassa simulation"));
	}
	int32 WinnerTeam = -1;
	int32 LoserTeam = -1;
	if (ThalassaSimQueries::GetMatchResult(Sim, WinnerTeam, LoserTeam))
	{
		// The end screen, as one line until the HUD has one: from the viewer's side when it plays.
		const int32 ViewerTeam = Source ? Source->GetViewerTeam() : -1;
		const TCHAR* const Fell = ThalassaRtsQueries::GetRuleSet(Sim) == EThalassaRuleSet::Rts ? TEXT("lost its last building")
		                                                                                        : TEXT("'s ancient fell");
		Lines.Add(ViewerTeam >= 0 && Source->GetViewerPlayerId() >= 0
		              ? FString::Printf(TEXT("=== %s: team %d %s ==="), ViewerTeam == LoserTeam ? TEXT("DEFEAT") : TEXT("VICTORY"), LoserTeam, Fell)
		              : FString::Printf(TEXT("=== team %d wins: team %d %s ==="), WinnerTeam, LoserTeam, Fell));
	}
	DrawLines(Lines, X, Y, kHeaderColor);
	Y += 6.0f;

	// The viewer's player: resources and supply in an Rts match (docs/rts.md), gold, hero and items in a Dota match.
	if (Source && Source->GetViewerPlayerId() >= 0 && ThalassaRtsQueries::GetRuleSet(Sim) == EThalassaRuleSet::Rts)
	{
		const FThalassaRtsPlayerStatus Me = ThalassaRtsQueries::GetPlayerStatus(Sim, Source->GetViewerPlayerId());
		Lines.Reset();
		Lines.Add(FString::Printf(TEXT("Player %d (team %d)  crystals %d (gathered %d)  supply %d/%d"), Me.PlayerId, Me.Team,
		                          Me.Crystals, Me.GatheredCrystals, Me.SupplyUsed, Me.SupplyCap));
		DrawLines(Lines, X, Y, kTextColor);
		Y += 6.0f;
	}
	else if (Source && Source->GetViewerPlayerId() >= 0)
	{
		const FThalassaPlayerStatus Me = ThalassaSimQueries::GetPlayerStatus(Sim, Source->GetViewerPlayerId());
		Lines.Reset();
		Lines.Add(FString::Printf(TEXT("Player %d (team %d)  gold %d  K/D %d/%d  LH/DN %d/%d"), Me.PlayerId,
		                          Source->GetViewerTeam(), Me.Gold, Me.HeroKills, Me.Deaths, Me.LastHits, Me.Denies));
		if (Me.bHeroAlive)
		{
			Lines.Add(FString::Printf(TEXT("Hero lvl %d  XP %d/%d  skill points %d"), Me.Level, Me.Xp, Me.XpNextLevel,
			                          Me.SkillPoints));
			// Items: the six inventory slots, then the backpack (in brackets); '*' waiting after the backpack.
			FString ItemsLine = TEXT("Items:");
			for (int32 Slot = 0; Slot < Me.Items.Num(); ++Slot)
			{
				const FThalassaItemStatus& Item = Me.Items[Slot];
				ItemsLine += Slot == 6 ? TEXT("  [backpack]") : TEXT("");
				ItemsLine += Item.ItemId == 0 ? FString(TEXT(" -"))
					: FString::Printf(TEXT(" %s%s%s%s"), *Item.Name, Item.Charges > 0 ? *FString::Printf(TEXT(" x%d"), Item.Charges) : TEXT(""),
					                  Item.ReadyRemainingSeconds > 0.0f ? TEXT("*") : TEXT(""),
					                  Item.CooldownRemainingSeconds > 0.0f ? *FString::Printf(TEXT(" (cd %.0fs)"), Item.CooldownRemainingSeconds) : TEXT(""));
				ItemsLine += TEXT(",");
			}
			ItemsLine.RemoveFromEnd(TEXT(","));
			Lines.Add(ItemsLine + (Me.ShopsInRange != 0 ? TEXT("  (at a shop)") : TEXT("")));
		}
		else
		{
			Lines.Add(TEXT("no living hero"));
		}
		DrawLines(Lines, X, Y, kTextColor);
		Y += 6.0f;
	}

	// The first selected unit.
	const TArray<AThalassaUnitActor*> Selected = PC ? PC->GetSelectedUnits() : TArray<AThalassaUnitActor*>();
	if (Sim && Selected.Num() > 0)
	{
		const FThalassaEntityInfo Info = ThalassaSimQueries::GetEntityInfo(Sim, Selected[0]->EntityHandle);
		if (Info.bValid)
		{
			Lines.Reset();
			Lines.Add(FString::Printf(TEXT("Selected: %s #%d (def %d)%s"), *Info.Name, Info.Entity.Index, Info.DefId,
			                          Selected.Num() > 1 ? *FString::Printf(TEXT("  +%d more"), Selected.Num() - 1) : TEXT("")));
			DrawLines(Lines, X, Y, kHeaderColor);
			Lines.Reset();
			Lines.Add(FString::Printf(TEXT("owner %d team %d  HP %.0f/%.0f  mana %.0f/%.0f  lvl %d%s"), Info.OwnerPlayer,
			                          Info.Team, Info.Health, Info.MaxHealth, Info.Mana, Info.MaxMana, Info.Level,
			                          Info.bInvulnerable ? TEXT("  INVULNERABLE (protected)") : TEXT("")));
			Lines.Add(FString::Printf(TEXT("damage %.1f  armor %.1f  magic resist %.0f%%  speed x%.2f"), Info.AttackDamage,
			                          Info.Armor, Info.MagicResist * 100.0f, Info.SpeedScale));
			static const TCHAR* const Keys[] = {TEXT("Q"), TEXT("W"), TEXT("E"), TEXT("R")};
			for (int32 Slot = 0; Slot < Info.Abilities.Num() && Slot < 4; ++Slot)
			{
				const FThalassaAbilityStatus& A = Info.Abilities[Slot];
				if (A.AbilityId == 0)
				{
					continue;
				}
				Lines.Add(FString::Printf(TEXT(" [%s] %s  lvl %d/%d  mana %.0f  %s%s"), Keys[Slot], *A.Name, A.Level, A.MaxLevel,
				                          A.ManaCost,
				                          A.CooldownRemainingSeconds > 0.0f ? *FString::Printf(TEXT("cd %.1fs "), A.CooldownRemainingSeconds) : TEXT(""),
				                          A.bLearnable ? TEXT("(Ctrl+key: learn)") : (A.bCastable ? TEXT("ready") : TEXT(""))));
			}
			for (const FThalassaModifierInfo& M : Info.Modifiers)
			{
				Lines.Add(FString::Printf(TEXT(" * %s  %.1fs  x%d"), *M.Name, M.RemainingSeconds, M.Stacks));
			}
			DrawLines(Lines, X, Y, kTextColor);
		}
	}

	// Event log, top right.
	if (bShowEventLog && EventLog.Num() > 0)
	{
		const float LogX = Canvas->ClipX - 470.0f;
		float LogY = 12.0f;
		UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
		DrawText(TEXT("Simulation events"), kHeaderColor, LogX, LogY, Font);
		LogY += kLineHeight;
		for (const FLogLine& Line : EventLog)
		{
			DrawText(Line.Text, Line.Color, LogX, LogY, Font);
			LogY += kLineHeight;
		}
	}

	// Key help, bottom left (right of the minimap widget when it sits there, above the HUD's panel when they meet).
	if (PC && PC->IsHelpVisible())
	{
		Lines.Reset();
		PC->GetHelpLines(Lines);
		float HelpX = X;
		FBox2D MinimapRect;
		UThalassaMinimapWidget* Minimap = PC->GetMinimapWidget();
		if (Minimap && Minimap->IsVisible() && Minimap->GetViewportPixelRect(MinimapRect) &&
		    MinimapRect.Min.X < static_cast<double>(Canvas->ClipX) * 0.5 && MinimapRect.Max.Y > static_cast<double>(Canvas->ClipY) * 0.5)
		{
			HelpX = static_cast<float>(MinimapRect.Max.X) + 12.0f;
		}
		float HelpBottom = Canvas->ClipY - 12.0f;
		FBox2D PanelRect;
		const UThalassaHudWidget* Hud = PC->GetHudWidget();
		if (Hud && Hud->GetPanelViewportRect(PanelRect) && PanelRect.Min.X < static_cast<double>(HelpX) + kHelpWidth)
		{
			HelpBottom = FMath::Min(HelpBottom, static_cast<float>(PanelRect.Min.Y) - 12.0f);
		}
		float HelpY = HelpBottom - kLineHeight * static_cast<float>(Lines.Num());
		DrawLines(Lines, HelpX, HelpY, kDimColor);
	}
}
