// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Fallout New Vegas change form data (.fos saves, SaveFNV.cpp has the file layout).
//
// The layouts are FalloutNV.exe 1.4.0.525's own save writers (the TESForm::SaveGame of each class, the reference's
// initial data, extra data, inventories, the AI processes, movers and packages, the player), as written down from the
// exe in the nv-rs project's docs/FOS_SAVES.md (format facts only; this decoder is written for ReSaver Plus). Checked on
// 19 saves (vanilla to 86 plugins, DLC, end game): all 165,877 change forms decode to exactly their length. One
// correction found that way: a DialoguePackage made in game ends with three u16 after its dialogue lists (two in the
// document; four saves hold such packages).
//
// The data is a "pipe buffer": every value is followed by a '|' byte; counts are vsvals (the low 2 bits of the first
// byte give the size, the value is shifted right by 2); refIDs are 3 bytes, most significant first.
#pragma once
#include "Save.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ess::fnv
{
	// change form types (the exe's table; Save.cpp ChangeFormTypeNameFNV)
	enum Type : std::uint8_t
	{
		kREFR = 0, kACHR = 1, kACRE = 2, kPMIS = 3, kPGRE = 4, kPBEA = 5, kPFLA = 6, kCELL = 7, kINFO = 8, kQUST = 9,
		kNPC_ = 10, kCREA = 11, kFACT = 34, kCLAS = 33, kFLST = 37, kLVLC = 38, kLVLN = 39, kLVLI = 40, kREPU = 43, kCHAL = 50
	};

	struct Span
	{
		std::size_t begin = 0, end = 0;  // bytes of the change form's data
	};

	struct Extra
	{
		std::uint8_t type = 0;
		Span         span;          // the type byte to the end of its data
		std::uint32_t ref = 0;      // SCRIPT: the script; OWNERSHIP...: the form; LEVELEDCREATURE: the original base (raw refIDs)
		std::uint32_t ref2 = 0;     // LEVELEDCREATURE: the template
		std::int32_t  value = 0;    // COUNT
		float         fvalue = 0;   // HEALTH
		std::vector<std::uint32_t> refs;  // FOLLOWER (0x1D): the actors following this one (raw refIDs)
	};

	// an active effect (the player's list; actors keep theirs in the process): its magic item, the effect's index in it,
	// the effect type and its own data (a sized block, not read)
	struct Effect
	{
		std::uint32_t item = 0;  // raw refID of the magic item (spell, ingestible, enchantment...)
		std::uint8_t  index = 0;
		std::uint32_t type = 0;
		std::uint32_t dataSize = 0;
		Span          span;
	};

	struct Item
	{
		std::uint32_t itemRef = 0;  // raw refID
		std::int32_t  count = 0;
		std::size_t   countAt = 0;  // the i32 count's bytes
		Span          span;         // the whole item change
		std::vector<std::vector<Extra>> stacks;
		bool          worn = false;
	};

	struct Data
	{
		bool          ok = false;          // decoded to exactly its length
		std::string   error;
		// references
		int           initialKind = 0;     // 0 none, 4 location, 5 created, 6 moved (cells: 1..3)
		Span          initialSpan;
		std::uint32_t space = 0;           // raw refID: cell or worldspace
		float         pos[3]{}, rot[3]{};
		std::uint32_t createdBase = 0;     // kind 5: raw refID of the base object
		std::uint32_t editorCell = 0;      // kind 6
		bool          hasHavok = false;
		Span          havokSpan;           // the vsval and its block
		bool          hasFormFlags = false;
		std::uint32_t formFlags = 0;
		std::vector<Extra> extras;         // the reference's own extra data list
		Span          extrasSpan;          // its vsval count and every extra
		std::vector<std::size_t> scriptRefAt;  // (124) script variables holding a form: where their refIDs are
		bool          hasInventory = false;
		Span          inventorySpan;       // the vsval count and every item change
		Span          inventoryCount;      // the vsval count alone
		std::vector<Item> items;
		// actors
		int           processLevel = -1;   // 0 high .. 3 low, 0xFF none
		bool          hasLifeState = false;
		std::uint8_t  lifeState = 0;       // 0 alive, 1 dying, 2 dead, 3 unconscious
		bool          teammate = false;    // bPlayerTeammate
		bool          processMe = true;
		// the player (ACHR 00000014)
		bool          player = false;
		std::size_t   playerAVAt = 0;      // three lists of 77 f32 (temporary, script, damage), each value followed by '|'
		std::vector<std::pair<std::uint32_t, std::uint8_t>> perks;  // raw refID, rank (from 1)
		Span          perksSpan;           // the vsval count and every perk
		std::vector<Effect> playerEffects; // the player's active effects
		Span          playerEffectsSpan;   // the vsval count and every effect
		std::uint32_t activeQuest = 0;
		// quests
		bool          hasQuestFlags = false;
		std::uint8_t  questFlags = 0;      // 0x01 running, 0x02 completed, 0x40 failed
		std::vector<std::pair<std::uint8_t, bool>> stages;  // stage, done
		std::vector<std::pair<std::uint32_t, std::uint32_t>> objectives;  // index, state (1 shown, 2 completed)
		// actor bases (NPC_, CREA)
		bool          hasBaseData = false;
		std::size_t   baseDataAt = 0;      // the 24 bytes of ACBS (level at +8, karma f32 at +16)
		bool          hasAttributes = false;
		std::size_t   attributesAt = 0;    // 7 bytes: S.P.E.C.I.A.L.
		bool          hasSkills = false;
		std::size_t   skillsAt = 0;        // 28 bytes: 14 skill values, 14 offsets
		std::string   name;
		// form lists, leveled lists: the forms added in game (raw refIDs)
		std::vector<std::uint32_t> added;
	};

	// Decodes one change form; a_formID is its resolved form ID (the player's reference, 0x14, saves more).
	Data Decode(const SaveFile& a_save, const ChangeForm& a_cf);

	// vsval of a value (the game's widths)
	std::vector<std::uint8_t> VsvalBytes(std::uint32_t a_value);
}
