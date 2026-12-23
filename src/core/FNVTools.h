// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Fallout New Vegas: the tools built on its decoded change forms (ChangeFormFNV.h). Every edit checks that the changed
// change form still decodes to exactly its length, else nothing is changed.
#pragma once
#include "ChangeFormData.h"
#include "ChangeFormFNV.h"
#include "Quests.h"

#include <set>
#include <string>
#include <vector>

namespace ess::fnv
{
	std::vector<quests::QuestState> QuestStates(const SaveFile& a_save);
	std::vector<cf::ActorPlace>     Actors(const SaveFile& a_save);
	std::vector<cf::InventoryEntry> Inventories(const SaveFile& a_save);
	std::vector<cf::LeveledActor>   LeveledActors(const SaveFile& a_save);
	std::string RemoveItems(const SaveFile& a_save, ChangeForm& a_cf, const std::set<std::uint32_t>& a_items, std::size_t* a_removed);
	// Reset Havok: placed objects (REFR) lose their saved physics state; they keep their position (the change flag
	// REFR_HAVOK_MOVE becomes REFR_MOVE, whose data is the position already saved in front of it)
	cf::HavokResult ResetHavok(SaveFile& a_save, bool a_dryRun);
	// Purify FormLists: form list additions that point at nothing
	cf::PurifyResult PurifyFormLists(SaveFile& a_save, bool a_dryRun);
	// Find NPCs: puts an actor a little in front of the player. Only when the actor is already in the player's cell or
	// worldspace, or the save already records it as moved out of its own cell (else the game's own record of where it
	// started would be wrong: say so)
	std::string MoveActorToPlayer(SaveFile& a_save, ChangeForm& a_cf);

	// the player
	struct Player
	{
		std::string   error;
		const ChangeForm* ref = nullptr;   // ACHR 00000014
		const ChangeForm* base = nullptr;  // NPC_ 00000007
		Data          refData, baseData;
		bool          hasCaps = false;
		std::int32_t  caps = 0;            // the item change's count for Caps001 (0000000F): more than the base record holds
		bool          hasSpecial = false;
		int           special[7]{};
		bool          hasLevel = false;
		int           level = 0;
		float         scriptAV[77]{};      // ScriptActorValueModifiers (24 experience, 23 karma, 32..45 skills)
		float         tempAV[77]{}, damageAV[77]{};
		std::vector<std::pair<std::uint32_t, int>> perks;  // form ID, rank
		std::vector<std::pair<std::uint32_t, std::int32_t>> items;  // form ID, count change
		std::vector<std::uint32_t> teammates;  // the player's followers (its EXTRA_FOLLOWER list; form IDs)
	};
	Player ReadPlayer(const SaveFile& a_save);
	std::string SetCaps(SaveFile& a_save, std::int32_t a_caps);
	std::string SetSpecial(SaveFile& a_save, int a_index, int a_value);
	std::string SetLevel(SaveFile& a_save, int a_level);
	// one of the player's ScriptActorValueModifiers (77 values: 24 experience...)
	std::string SetScriptAV(SaveFile& a_save, int a_av, float a_value);
	extern const char* const kActorValueNames[77];
}
