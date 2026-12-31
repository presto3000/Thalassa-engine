#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "Core/ThalassaEntityHandle.h"

#include "ThalassaSandboxScenario.generated.h"

class UThalassaWorldSubsystem;

// UThalassaSandboxScenario: one test setup for the sandbox level (AThalassaSandboxGameMode). A scenario only
// issues ordinary commands through UThalassaWorldSubsystem (spawn from UnitDef, move, attack, cast, modifiers), so
// whatever it does is decided by the simulation and recorded in the sandbox replay like player input.
//
// Testing a new feature = adding a scenario: subclass this in C++ (override Setup_Implementation /
// OnSimTick_Implementation) or in a Blueprint (implement Setup / On Sim Tick), then add the class to the game
// mode's Scenarios list (or the level's World Settings game mode). F7 / F8 switch scenarios in play, F6 restarts.
//
// Coordinates are Unreal units (cm). The built-in arena: team 0 near Y = 0, team 1 near Y = 4000. Pathfinding
// scenarios for the level with walls: ThalassaNavScenarios.h.
UCLASS(Abstract, Blueprintable)
class THALASSASANDBOX_API UThalassaSandboxScenario : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Thalassa|Scenario")
	FString DisplayName = TEXT("Scenario");

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Thalassa|Scenario")
	FString Description;

	// Match seed: the same scenario + seed + inputs give the same match.
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Thalassa|Scenario")
	int64 Seed = 1;

	// Where the camera looks when the scenario starts.
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Thalassa|Scenario")
	FVector CameraFocus = FVector(0.0f, 2000.0f, 0.0f);

	// Called once on a fresh match (tick 0): spawn units, issue the first orders.
	UFUNCTION(BlueprintNativeEvent, Category = "Thalassa|Scenario")
	void Setup(UThalassaWorldSubsystem* Sim);

	// Called after every simulation tick (Tick = ticks simulated so far), also when a slow frame runs several ticks:
	// scripted waves, checks. Orders given here enter the match at that tick, so a scenario plays the same at any
	// frame rate.
	UFUNCTION(BlueprintNativeEvent, Category = "Thalassa|Scenario")
	void OnSimTick(UThalassaWorldSubsystem* Sim, int64 Tick);

	// One line on how the test is going ("at the goal: 2/3"), shown in the HUD and logged in the -ThalassaAutoQuit
	// summary. Read-only; empty = nothing to report.
	UFUNCTION(BlueprintNativeEvent, Category = "Thalassa|Scenario")
	FString GetProgress(UThalassaWorldSubsystem* Sim) const;

protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) { (void)Sim; }
	virtual void OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick) { (void)Sim; (void)Tick; }
	virtual FString GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const { (void)Sim; return FString(); }
};

// Nothing spawned: build your own test with the spawn keys (1-5, Shift for the enemy).
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_Empty : public UThalassaSandboxScenario
{
	GENERATED_BODY()
public:
	UThalassaScenario_Empty();
};

// Your archer hero (4 abilities) next to an allied creep, three enemy creeps and an enemy hero standing as
// targets: learn (Ctrl+Q..R) and cast (Q..R) spells, watch cooldowns, mana, modifiers and failures in the HUD.
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_AbilityLab : public UThalassaSandboxScenario
{
	GENERATED_BODY()
public:
	UThalassaScenario_AbilityLab();
protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
};

// One lane: a hero per side and creep waves (3 melee + 1 ranged) every WaveIntervalSeconds meeting in the middle.
// Last hits, denies, gold, XP and levels.
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_Lane : public UThalassaSandboxScenario
{
	GENERATED_BODY()
public:
	UThalassaScenario_Lane();

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Thalassa|Scenario")
	float WaveIntervalSeconds = 30.0f;

protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
	virtual void OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick) override;

private:
	void SpawnWave(UThalassaWorldSubsystem* Sim);
	int64 NextWaveTick = 0;
};

// Performance: UnitsPerSide creeps per team (every fourth ranged) in blocks that march into each other and fight, so
// health changes everywhere. With -ThalassaAutoQuit the summary logs the frame timings (presentation cost at scale:
// health bars, minimap; docs/health_bars.md).
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_Stress : public UThalassaSandboxScenario
{
	GENERATED_BODY()
public:
	UThalassaScenario_Stress();

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Thalassa|Scenario", meta = (ClampMin = "1"))
	int32 UnitsPerSide = 150;

protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
};

// The Beast's kit (docs/beast_abilities.md) and the HUD (docs/hud.md): your Beast at hero level 18 with Q and W at
// their last level and E / R one short (free skill points: the HUD's "+"), at a shop with two healing potions in the
// inventory and a regen ring in the backpack; an enemy Beast casts its own kit at yours in a loop, so every animation,
// effect and HUD state (cooldowns, debuffs) can be watched.
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_Beast : public UThalassaSandboxScenario
{
	GENERATED_BODY()

public:
	UThalassaScenario_Beast();

	// Seconds between two of the enemy Beast's casts.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa")
	float EnemyCastInterval = 2.5f;

protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
	virtual void OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick) override;
	virtual FString GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const override;

private:
	UPROPERTY(Transient)
	FThalassaEntityHandle Mine;
	UPROPERTY(Transient)
	FThalassaEntityHandle Theirs;
	int32 NextEnemySlot = 0;
};

// The Assassin's kit (docs/assassin_abilities.md): your Assassin at hero level 18 (Q and W at their last level, E / R
// one short: skill points for the HUD's "+"; god mode, G turns it off: docs/cheats.md) fighting an enemy Assassin 5 m
// away, which casts its whole kit at yours in a loop (smoke bomb, shadow leap, venom flurry, assassinate) and fights
// in between.
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_Assassin : public UThalassaSandboxScenario
{
	GENERATED_BODY()

public:
	UThalassaScenario_Assassin();

	// Seconds between two of the enemy Assassin's casts (it attacks yours half way between them).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa")
	float EnemyCastInterval = 3.0f;

protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
	virtual void OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick) override;
	virtual FString GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const override;

private:
	UPROPERTY(Transient)
	FThalassaEntityHandle Mine;
	UPROPERTY(Transient)
	FThalassaEntityHandle Theirs;
	int32 NextEnemySlot = 0;
};

// The Wizard's kit (docs/wizard_abilities.md): your Wizard at hero level 18 (Q and W at their last level, E / R one
// short: skill points for the HUD's "+") shooting magic bolts at an enemy Wizard 7 m away, which casts its whole kit
// at yours in a loop (cataclysm, glacial burst, lightning, blink) and shoots back between the casts, so every
// animation, effect and projectile can be watched.
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_Wizard : public UThalassaSandboxScenario
{
	GENERATED_BODY()

public:
	UThalassaScenario_Wizard();

	// Seconds between two of the enemy Wizard's casts (it attacks yours half way between them).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa")
	float EnemyCastInterval = 3.0f;

protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
	virtual void OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick) override;
	virtual FString GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const override;

private:
	UPROPERTY(Transient)
	FThalassaEntityHandle Mine;
	UPROPERTY(Transient)
	FThalassaEntityHandle Theirs;
	int32 NextEnemySlot = 0;
};

// Three heroes per side (footman, archer, scout) walking into each other.
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_TeamFight : public UThalassaSandboxScenario
{
	GENERATED_BODY()
public:
	UThalassaScenario_TeamFight();
protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
};

// Neutral creeps (docs/neutral_creeps.md): a wasp camp and a small dinosaur camp (spawning at once, then every minute
// while their area is empty), your Beast at hero level 18 attack-moving past them (calm neutrals are left alone) and
// then attacking the wasps (the camp fights back together; RMB takes over at any time); an enemy Beast stands next to
// the dinosaurs and leaves them alone. Pull a camp past its 8 m leash and it walks home.
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_NeutralCamps : public UThalassaSandboxScenario
{
	GENERATED_BODY()
public:
	UThalassaScenario_NeutralCamps();
protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
	virtual void OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick) override;
	virtual FString GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const override;

private:
	UPROPERTY(Transient)
	FThalassaEntityHandle Mine;
};

// The fountain and buyback (docs/respawn.md): your hurt Wizard is restored beside its fountain; an enemy Beast walks in
// and is shot; then the Wizard walks to the enemy's fountain, dies and buys back.
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_Fountain : public UThalassaSandboxScenario
{
	GENERATED_BODY()
public:
	UThalassaScenario_Fountain();
protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
	virtual void OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick) override;
	virtual FString GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const override;

private:
	UPROPERTY(Transient)
	FThalassaEntityHandle Mine;
	UPROPERTY(Transient)
	FThalassaEntityHandle Diver;
};

// Runes (docs/runes.md): all six in a row and your hurt Wizard, who takes one every five seconds (RMB on a rune takes over
// at any time); a bounty and two river spots behind them follow Dota's schedule.
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_Runes : public UThalassaSandboxScenario
{
	GENERATED_BODY()
public:
	UThalassaScenario_Runes();
protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
	virtual void OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick) override;
	virtual FString GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const override;

private:
	UPROPERTY(Transient)
	FThalassaEntityHandle Mine;
	UPROPERTY(Transient)
	TArray<FThalassaEntityHandle> Runes;  // in the order they are taken
};

// The courier and the stash (docs/courier.md): your Wizard walks 30 m away from its fountain (base shop there), buys a
// healing potion, a regen ring and a Quelling Blade there (into the stash: no shop near) and the drone courier delivers
// them, flying past an enemy ranged creep that shoots at it; every DeliveryInterval seconds another potion goes the same
// way. F3 selects the courier, F4 delivers, Shift+F4 sends it home; the HUD's courier strip shows it all.
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_Courier : public UThalassaSandboxScenario
{
	GENERATED_BODY()
public:
	UThalassaScenario_Courier();

	// Seconds between two scripted purchases + deliveries after the first one.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Thalassa")
	float DeliveryInterval = 30.0f;

protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
	virtual void OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick) override;
	virtual FString GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const override;

private:
	UPROPERTY(Transient)
	FThalassaEntityHandle Mine;
};

// The shop window and item orders (docs/shop.md): your Wizard at its fountain's base shop, a healing potion and a
// Quelling Blade bought, a regen ring dropped on the ground beside it (a chest), a side shop (an NPC shopkeeper: the stun rod, the haste charm) 20 m north. B or a click on the
// gold opens the shop; a right click buys. A right click on an item opens its menu (sell, drop, give to the courier);
// drag an item out onto the ground to drop it, onto the courier to give it; a right click on an item on the ground picks
// it up. Walk away (or die) and base items go to the stash, which F4's courier brings and which sells from anywhere.
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_Shop : public UThalassaSandboxScenario
{
	GENERATED_BODY()
public:
	UThalassaScenario_Shop();

protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
	virtual void OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick) override;
	virtual FString GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const override;

private:
	UPROPERTY(Transient)
	FThalassaEntityHandle Mine;
};

// Kill streaks, the announcer and the kill feed (docs/kill_streaks.md, docs/kill_feed.md): your Assassin at hero level
// 18 (god mode) kills five enemy Wizards standing around it, one after the other, each of another enemy player: first
// blood, double kill ... rampage, killing spree and on (they respawn at their spots and it goes on to beyond
// godlike); every death shows in the kill feed. A melee creep of the enemy team is in the ring too and is killed with
// the Wizards (no feed line: only heroes).
UCLASS()
class THALASSASANDBOX_API UThalassaScenario_KillStreak : public UThalassaSandboxScenario
{
	GENERATED_BODY()
public:
	UThalassaScenario_KillStreak();
protected:
	virtual void Setup_Implementation(UThalassaWorldSubsystem* Sim) override;
	virtual void OnSimTick_Implementation(UThalassaWorldSubsystem* Sim, int64 Tick) override;
	virtual FString GetProgress_Implementation(UThalassaWorldSubsystem* Sim) const override;

private:
	UPROPERTY(Transient)
	FThalassaEntityHandle Mine;
	UPROPERTY(Transient)
	TArray<FThalassaEntityHandle> Victims;
	UPROPERTY(Transient)
	FThalassaEntityHandle Target;
};
