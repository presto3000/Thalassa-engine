#pragma once

#include "CoreMinimal.h"

#include "thalassa/sim/player_view.hpp"

#include "ThalassaSpellbook.generated.h"

// A spellbook hero's book as the HUD's book panel shows it (docs/arcanist_abilities.md; mirrors
// thalassa::sim::SpellbookStatus). Presentation only, built on demand: the simulation keeps the loadout.

// One spell of the book (by book index).
USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaSpellbookSpell
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 AbilityId = 0;  // 0 = empty book entry
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") FString Name;         // AbilityDef name (filled by ThalassaSimQueries)
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Slot = -1;        // the ability slot it is in now; -1: in the book only
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 QueuedSlot = -1;  // its slot in the queued loadout; -1: none
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 FitsSlots = 0;    // bit s set: it may go into slot s
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") float CooldownRemainingSeconds = 0.0f;  // follows the spell out of its slot

	[[nodiscard]] bool Fits(int32 InSlot) const { return InSlot >= 0 && InSlot < 32 && (FitsSlots & (1 << InSlot)) != 0; }
};

USTRUCT(BlueprintType)
struct THALASSABRIDGEUE_API FThalassaSpellbookStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bValid = false;  // a spellbook hero; nothing else means anything without it
	// In its base or dead: a new loadout applies at once (elsewhere it is queued and applied on arrival).
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bCanChangeNow = false;
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") bool bQueued = false;  // a loadout waits for the base
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 Loadout = 0;        // packed (thalassa::sim::pack_loadout)
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") int32 QueuedLoadout = 0;  // packed; meaningful while bQueued
	UPROPERTY(BlueprintReadOnly, Category = "Thalassa") TArray<FThalassaSpellbookSpell> Spells;  // by book index
};

namespace ThalassaSpellbook
{
	// The library's status (names left empty: ThalassaSimQueries adds them from GameData).
	THALASSABRIDGEUE_API FThalassaSpellbookStatus Convert(const thalassa::sim::SpellbookStatus& Status);

	// The loadout that puts book spell BookIndex into ability slot Slot, starting from the loadout the player last
	// chose (the queued one if any, so several changes away from the base add up). A spell already in another slot
	// trades places with Slot's spell. False (OutPacked untouched) when nothing would change or the move breaks a rule
	// the simulation enforces: an empty entry, a spell into a slot it does not fit, or the traded spell into one it
	// does not fit (an ultimate stays in R, basics in Q W E).
	THALASSABRIDGEUE_API bool LoadoutWithSpellInSlot(const FThalassaSpellbookStatus& Status, int32 BookIndex, int32 Slot,
	                                                 int32& OutPacked);
}
