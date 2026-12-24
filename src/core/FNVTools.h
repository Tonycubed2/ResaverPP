// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Fallout New Vegas: the tools built on its decoded change forms (ChangeFormFNV.h). Every edit checks that the changed
// change form still decodes to exactly its length, else nothing is changed.
#pragma once
#include "ChangeFormData.h"
#include "ChangeFormFNV.h"
#include "Quests.h"

#include <functional>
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
		struct Effect
		{
			std::uint32_t item = 0;  // form ID of the magic item
			int           index = 0, type = 0;
			std::uint32_t dataSize = 0;
		};
		std::vector<Effect> effects;  // the player's active effects (in the save's order)
	};
	Player ReadPlayer(const SaveFile& a_save);
	std::string SetCaps(SaveFile& a_save, std::int32_t a_caps);
	std::string SetSpecial(SaveFile& a_save, int a_index, int a_value);
	std::string SetLevel(SaveFile& a_save, int a_level);
	// one of the player's ScriptActorValueModifiers (77 values: 24 experience...)
	std::string SetScriptAV(SaveFile& a_save, int a_av, float a_value);
	extern const char* const kActorValueNames[77];

	// (124) the player's perks and inventory, in the save file. Each change is checked: the player's record must read back
	// exactly, else nothing changes.
	//  SetPerkRank: a perk the player has gets this rank (1..255); 0 takes the perk off the list.
	//  AddPerk: a perk the player does not have yet, at a_rank (a_formID in the save's load order).
	//  SetItemCount: the item's count change in the save (what the game adds to the base record's count); 0 removes it.
	//  AddItem: an item the player does not have yet (a plain stack, as the game adds one).
	// A perk taken off here keeps any ability (active effect) it gave: remove that one in Character effects.
	std::string SetPerkRank(SaveFile& a_save, std::uint32_t a_perk, int a_rank);
	std::string AddPerk(SaveFile& a_save, std::uint32_t a_perk, int a_rank);
	std::string SetItemCount(SaveFile& a_save, std::uint32_t a_item, std::int32_t a_count);
	std::string AddItem(SaveFile& a_save, std::uint32_t a_item, std::int32_t a_count);
	// (124) Script cleanups. New Vegas keeps no Papyrus: a script's variables are saved in the change form of the reference
	// or quest that runs it (the SCRIPT extra data names the script). Two kinds of leftovers of removed mods:
	//  - a reference's SCRIPT extra whose script is gone (its plugin is not in the load order, or the refID points at no
	//    form): the extra and its variables are taken off the reference;
	//  - a script variable that holds a form that is gone: set to none (000000), as a variable that was never set.
	// a_missing: is this plugin (name as the save lists it) in the save but not in the load order read.
	struct ScriptCleanup
	{
		std::size_t deadScripts = 0;  // SCRIPT extra data removed (or to remove)
		std::size_t deadVars = 0;     // variables set to none
		std::size_t forms = 0;        // change forms changed
		std::size_t failed = 0;       // change forms that did not read back (left as they were)
		std::vector<std::pair<std::uint32_t, std::uint32_t>> examples;  // (holder form ID, script or form ID), first 200
	};
	ScriptCleanup CleanScripts(SaveFile& a_save, const std::function<bool(const std::string&)>& a_missing, bool a_dryRun);
	// the same with a test on the form ID (0 = a refID that points at no form): Batch Clean's list of plugins and script ids
	ScriptCleanup CleanScriptsWhere(SaveFile& a_save, const std::function<bool(std::uint32_t)>& a_dead, bool a_dryRun);

	// (124) Character effects: takes the player's active effects at these positions (Player::effects) off the list
	std::string RemoveEffects(SaveFile& a_save, const std::set<std::size_t>& a_positions, std::size_t* a_removed = nullptr);
}
