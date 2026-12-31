#pragma once

#include "CoreMinimal.h"

#include "Core/ThalassaSimEvents.h"

#include "ThalassaAnnouncerView.generated.h"

// What Dota's announcer calls out after a hero kill (docs/kill_streaks.md), from the simulation's kill streak events
// (FirstBlood, HeroKilled, StreakEnded; thalassa/sim/kill_streaks.hpp). The simulation counts; which count earns which
// call is decided here, as pure functions testable without a viewport. UThalassaAnnouncerWidget shows them.
UENUM(BlueprintType)
enum class EThalassaAnnouncement : uint8
{
	FirstBlood,
	// Multi-kills: hero kills each within the multi-kill window (18 s) of the one before.
	DoubleKill,
	TripleKill,
	UltraKill,
	Rampage,        // 5 and more
	// Kill streaks: hero kills without dying.
	KillingSpree,   // 3
	Dominating,
	MegaKill,
	Unstoppable,
	WickedSick,
	MonsterKill,
	Godlike,
	BeyondGodlike,  // 10 and more
	// A hero on a kill streak (3 or more) was killed.
	Shutdown,
};

// One call-out: what, who earned it and (first blood, shutdown) who fell.
struct FThalassaAnnouncementRequest
{
	EThalassaAnnouncement Kind = EThalassaAnnouncement::FirstBlood;
	FThalassaEntityHandle Killer;
	FThalassaEntityHandle Victim;  // invalid for multi-kills and streaks (the banner names the killer only)
};

namespace ThalassaAnnouncer
{
	// Dota's thresholds.
	inline constexpr int32 kFirstMultiKill = 2;  // a double kill
	inline constexpr int32 kFirstStreak = 3;     // a killing spree; also the least streak whose end is a shutdown

	// The multi-kill call of a chain of Count kills (2 = DoubleKill ... 5+ = Rampage); false below a double kill.
	THALASSABRIDGEUE_API bool MultiKillAnnouncement(int32 Count, EThalassaAnnouncement& Out);
	// The kill streak call of Streak kills without dying (3 = KillingSpree ... 10+ = BeyondGodlike); false below 3.
	THALASSABRIDGEUE_API bool StreakAnnouncement(int32 Streak, EThalassaAnnouncement& Out);
	// Appends the calls Event earns, in the order Dota's announcer makes them: first blood; a hero kill's multi-kill,
	// then its streak; a shutdown. Other events earn none.
	THALASSABRIDGEUE_API void AnnouncementsFor(const FThalassaSimEvent& Event, TArray<FThalassaAnnouncementRequest>& Out);
	// Does the banner name the victim too ("Assassin > Wizard")?
	THALASSABRIDGEUE_API bool NamesVictim(EThalassaAnnouncement Kind);
	// The English call ("MONSTER KILL"): the default title of each kind.
	THALASSABRIDGEUE_API FText DefaultTitle(EThalassaAnnouncement Kind);
	// A banner's look at Age of Lifetime seconds: it pops in over PopSeconds (scale from PopScale down to 1, opacity up
	// to 1), stays and fades out over its last FadeSeconds. Opacity 0 once it is over.
	THALASSABRIDGEUE_API void BannerMotion(float Age, float Lifetime, float PopSeconds, float FadeSeconds, float PopScale,
	                                       float& OutScale, float& OutOpacity);
}
