// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Copying between two saves of one game (Skyrim LE / SE): the Misc Stats, the global variables and whole change forms.
// Each can also go back to its original value, as a brand new game has it: a misc stat 0, a global variable the value its
// plugin gives it, a change form removed (the game then uses the plugin's own record again).
//
// Formats (global data table 1, UESP "Save File Format"; checked on Tony's Skyrim AE 1.6.1170 saves):
//   type 0, Misc Stats:        u32 count, then per stat: wstring name, u8 category, i32 value
//   type 3, Global Variables:  vsval count, then per variable: RefID (3 bytes), f32 value
// A RefID inside a change form names a form through the save's own form ID table, so a change form copied from the other
// save gets every link rewritten to this save's table (cf::Decode gives where each link sits).
#pragma once

#include "Save.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace ess::savecopy
{
	// ---- Misc Stats ----
	struct MiscStat
	{
		std::string   name;  // as stored (game text)
		std::uint8_t  category = 0;
		std::int32_t  value = 0;
	};
	bool                  HasMiscStats(const SaveFile& a_save);  // Skyrim save with a Misc Stats block
	std::vector<MiscStat> ReadMiscStats(const SaveFile& a_save);  // throws FormatError on a damaged block
	void                  WriteMiscStats(SaveFile& a_save, const std::vector<MiscStat>& a_stats);
	const char*           MiscCategoryName(std::uint8_t a_category);  // General, Quest, Combat, Magic, Crafting, Crime, DLC

	// ---- global variables ----
	struct Global
	{
		std::uint32_t formID = 0;  // in this save's load order
		float         value = 0.0f;
	};
	bool                HasGlobals(const SaveFile& a_save);
	std::vector<Global> ReadGlobals(const SaveFile& a_save);
	void                WriteGlobals(SaveFile& a_save, const std::vector<Global>& a_globals);  // adds the ones not there yet

	// a form ID of a_from's load order in a_to's (by plugin name); 0 when its plugin is not in a_to
	std::uint32_t Translate(const SaveFile& a_from, const SaveFile& a_to, std::uint32_t a_formID);

	// ---- change forms ----
	struct FormDiff
	{
		std::uint32_t formID = 0;       // in this save's load order (0: its plugin is not in this save)
		std::uint32_t otherFormID = 0;  // in the other save's
		std::uint8_t  type = 0;         // change form type code
		std::string   typeName;
		bool          inThis = false, inOther = false;
		std::size_t   sizeThis = 0, sizeOther = 0;  // stored sizes
	};
	// every change form that is not the same in both saves (only in one of them, or different data)
	std::vector<FormDiff> DiffChangeForms(const SaveFile& a_this, const SaveFile& a_other);

	// The player's own records (ACHR 00000014, NPC_ 00000007) are never copied or removed here: they hold the whole
	// character (Transplant is the tool for that).
	bool IsPlayerForm(std::uint32_t a_formID);

	// Copies a_other's change form of a_otherFormID (and type) into a_this, replacing this save's one. Returns "" when
	// done, otherwise why it was not (nothing changed then).
	// A made-in-game form (FF...) the copied one links to and this save lacks comes along (alsoCopied).
	std::string CopyChangeForm(const SaveFile& a_other, SaveFile& a_this, std::uint32_t a_otherFormID, std::uint8_t a_type);
	struct CopyResult
	{
		std::uint32_t              formID = 0;  // in the other save's load order
		std::uint8_t               type = 0;
		std::string                why;         // empty: copied
		std::vector<std::uint32_t> alsoCopied;  // made-in-game forms brought along with it
	};
	std::vector<CopyResult> CopyChangeForms(const SaveFile& a_other, SaveFile& a_this,
		const std::vector<std::pair<std::uint32_t, std::uint8_t>>& a_items);
	// Removes this save's change form of a_formID (and type): the game uses the plugin's record again, as in a new game.
	std::string ResetChangeForm(SaveFile& a_this, std::uint32_t a_formID, std::uint8_t a_type);
}
