#include "Core/ThalassaSpellbook.h"

#include "thalassa/sim/spellbook.hpp"

namespace ThalassaSpellbook
{
	namespace
	{
		constexpr std::uint32_t kSlots = thalassa::sim::components::kMaxAbilitySlots;

		// The slot whose book index in Packed is BookIndex; -1 when no slot holds it.
		int32 SlotOf(std::uint32_t Packed, std::uint32_t BookIndex)
		{
			for (std::uint32_t S = 0; S < kSlots; ++S)
			{
				if (thalassa::sim::loadout_book_index(Packed, S) == BookIndex)
				{
					return static_cast<int32>(S);
				}
			}
			return -1;
		}
	}

	FThalassaSpellbookStatus Convert(const thalassa::sim::SpellbookStatus& Status)
	{
		FThalassaSpellbookStatus Out;
		Out.bValid = Status.valid;
		if (!Status.valid)
		{
			return Out;
		}
		Out.bCanChangeNow = Status.can_change_now;
		Out.bQueued = Status.pending != thalassa::sim::components::kNoPendingLoadout;
		Out.Loadout = static_cast<int32>(Status.loadout);
		Out.QueuedLoadout = Out.bQueued ? static_cast<int32>(Status.pending) : 0;
		for (std::uint32_t I = 0; I < thalassa::sim::components::kSpellbookSize; ++I)
		{
			FThalassaSpellbookSpell& Spell = Out.Spells.AddDefaulted_GetRef();
			Spell.AbilityId = static_cast<int32>(Status.spells[I]);
			if (Spell.AbilityId == 0)
			{
				continue;
			}
			Spell.Slot = SlotOf(Status.loadout, I);
			Spell.QueuedSlot = Out.bQueued ? SlotOf(Status.pending, I) : -1;
			Spell.FitsSlots = static_cast<int32>(Status.fits_slots[I]);
			Spell.CooldownRemainingSeconds = static_cast<float>(Status.cooldown_remaining_seconds[I]);
		}
		return Out;
	}

	bool LoadoutWithSpellInSlot(const FThalassaSpellbookStatus& Status, int32 BookIndex, int32 Slot, int32& OutPacked)
	{
		if (!Status.bValid || !Status.Spells.IsValidIndex(BookIndex) || Status.Spells[BookIndex].AbilityId == 0 || Slot < 0 ||
		    Slot >= static_cast<int32>(kSlots) || !Status.Spells[BookIndex].Fits(Slot))
		{
			return false;
		}
		const std::uint32_t Base = static_cast<std::uint32_t>(Status.bQueued ? Status.QueuedLoadout : Status.Loadout);
		std::uint32_t Book[kSlots];
		for (std::uint32_t S = 0; S < kSlots; ++S)
		{
			Book[S] = thalassa::sim::loadout_book_index(Base, S);
		}
		const std::uint32_t Wanted = static_cast<std::uint32_t>(BookIndex);
		const std::uint32_t Target = static_cast<std::uint32_t>(Slot);
		if (Book[Target] == Wanted)
		{
			return false;  // already there
		}
		const int32 From = SlotOf(Base, Wanted);
		const std::uint32_t Displaced = Book[Target];
		Book[Target] = Wanted;
		if (From >= 0)
		{
			// The spell leaves a slot: Slot's spell takes it, if it fits there.
			if (!Status.Spells.IsValidIndex(static_cast<int32>(Displaced)) || !Status.Spells[static_cast<int32>(Displaced)].Fits(From))
			{
				return false;
			}
			Book[From] = Displaced;
		}
		OutPacked = static_cast<int32>(thalassa::sim::pack_loadout(Book[0], Book[1], Book[2], Book[3]));
		return true;
	}
}
