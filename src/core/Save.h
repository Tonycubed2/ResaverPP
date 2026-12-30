// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Skyrim Special Edition / Anniversary Edition .ess save file.
#pragma once

#include "Papyrus.h"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ess
{
	enum class Compression : std::uint16_t
	{
		kNone = 0,
		kZlib = 1,
		kLZ4 = 2
	};

	struct Header
	{
		std::string               magic;  // "TESV_SAVEGAME" (Skyrim), "FO4_SAVEGAME" (Fallout 4) or "SFS_SAVEGAME" (Starfield)
		std::uint32_t             version = 0;
		std::uint32_t             saveNumber = 0;
		std::string               playerName;
		std::uint32_t             playerLevel = 0;
		std::string               location;
		std::string               gameDate;
		std::string               race;
		std::uint16_t             sex = 0;
		float                     currentXP = 0, neededXP = 0;
		std::uint64_t             fileTime = 0;
		std::uint32_t             shotWidth = 0, shotHeight = 0;
		Compression               compression = Compression::kLZ4;
		std::vector<std::uint8_t> screenshot;  // SE and Fallout 4: RGBA (4 bytes a pixel); LE: RGB (3)
		// Starfield (docs/CLAUDE-HANDOFF.md, "Starfield"): version holds the engine version (27), then a u8 save version;
		// no screenshot; the bytes after the file time (u32 0, u32 0, u32 1 in every save seen) are kept as read
		std::uint8_t              sfSaveVersion = 0;
		std::vector<std::uint8_t> sfRest;

		// Fallout New Vegas (SaveFNV.cpp): the header fields are '|'-delimited; kept as read (fnvRaw) and shown parsed
		std::vector<std::uint8_t> fnvRaw;  // the header after the size field, up to the screenshot
		std::string               fnvLanguage, fnvKarma;

		bool          isFNV() const { return magic == "FO3SAVEGAME"; }       // Fallout New Vegas
		bool          isFO4() const { return magic == "FO4_SAVEGAME"; }      // Fallout 4 (and Fallout 4 VR)
		bool          isSF() const { return magic == "SFS_SAVEGAME"; }       // Starfield
		bool          isLE() const { return !isFO4() && !isSF() && !isFNV() && version < 12; }  // Skyrim Legendary Edition (save version 9)
		bool          hasCompressionField() const { return !isFO4() && !isLE() && !isSF() && !isFNV(); }  // Skyrim SE/AE/VR
		void          read(Reader& r);
		void          write(Writer& w) const;
		std::uint32_t partialSize() const;  // the value stored in the header-size field
		std::uint32_t totalSize() const;    // magic + size field + header + screenshot
	};

	struct PluginInfo
	{
		std::vector<std::string> full;
		std::vector<std::string> lite;
		bool                     hasLite = false;
		// Starfield: medium plugins (form ids FD xx yyyy) and, per plugin (save version 120+: names only before), the
		// Creations details the game writes for files that are not base game files
		struct SfExtra
		{
			std::uint8_t isCreation = 0;
			std::string  title, id, version;
			std::uint8_t achievementFriendly = 0;
		};
		std::vector<std::string>   medium;
		bool                       hasMedium = false;  // Starfield: the medium count is in the save (save version 108+)
		bool                       sfExtras = false;  // entries carry SfExtra
		// Starfield: how the entries carry SfExtra (the loader's plugin entry reader 0x141812e80, by the header's save
		// version): 0 names only (< 120); 1 no flag byte, the details only for files that are not base game files
		// (120..139; the achievement byte from 121: sfAchievementByte); 2 a flag byte, the details when it is set (140+)
		std::uint8_t               sfExtraMode = 0;
		bool                       sfAchievementByte = true;
		std::vector<SfExtra>       sfFull, sfLite, sfMedium;
		bool                       sfHasTail = false;  // the u16 after the lists (1 in every save seen)
		std::uint16_t              sfTail = 0;
	};

	struct FileLocationTable
	{
		std::uint32_t formIDArrayCountOffset = 0, unknownTable3Offset = 0;
		std::uint32_t table1Offset = 0, table2Offset = 0, changeFormsOffset = 0, table3Offset = 0;
		std::uint32_t table1Count = 0, table2Count = 0, table3Count = 0, changeFormCount = 0;
		std::uint32_t unused[15]{};  // Starfield: unused[1] (field 11) = offset of the change form type list (rewritten)
	};

	struct GlobalData
	{
		std::uint32_t             type = 0;
		std::vector<std::uint8_t> raw;      // every block except Papyrus
		std::unique_ptr<Papyrus>  papyrus;  // type 1001
		// Starfield: the layout depends on the type (FORMAT: global data tables)
		enum class SfKind : std::uint8_t
		{
			kSized,      // u32 type, u32 size, data
			kOffset,     // types 0 and 2: u32 type, u32 offset (string table / created-ID section; rewritten)
			kStrings,    // u32 type, vsval n, u16 string index[n], u32 size, data
			kTypeOnly    // u32 type and nothing else
		};
		SfKind                     sfKind = SfKind::kSized;
		std::uint32_t              sfOffset = 0;
		std::vector<std::uint16_t> sfStrings;
		// Starfield Papyrus kept as raw bytes (in raw) while papyrus is an empty stand-in: nothing in it is shown or edited
		bool                       sfRawPapyrus = false;
	};

	enum class ChangeFormType : std::uint8_t
	{
		REFR = 0, ACHR, PMIS, PGRE, PBEA, PFLA, CELL, INFO, QUST, NPC_, ACTI, TACT, ARMO, BOOK, CONT, DOOR, INGR, LIGH, MISC, APPA, STAT, MSTT, FURN, WEAP, AMMO, KEYM, ALCH, IDLM, NOTE, ECZN, CLAS, FACT, PACK, NAVM, WOOP, MGEF, SMQN, SCEN, LCTN, RELA, PHZD, PBAR, PCON, FLST, LVLN, LVLI, LVSP, PARW, ENCH
	};
	const char* ChangeFormTypeName(std::uint8_t a_code, bool a_fo4 = false);  // Fallout 4 numbers its types differently from 28 on
	const char* ChangeFormTypeNameSF(std::uint8_t a_code);
	// Fallout New Vegas 1.4.0.525: the exe's change form type table (0xda0028 in the file: change type -> form type)
	const char* ChangeFormTypeNameFNV(std::uint8_t a_code);  // Starfield 1.16.244 (its own numbering: no APPA, TERM 47...)
	// Starfield: the game's "base game file" test (exe 1.16.244 0x140425850), which decides at save versions 120..139
	// whether a plugin entry carries the Creations details
	bool IsBaseGameFileSF(std::string_view a_name);


	struct ChangeForm
	{
		RefID                     refID;
		std::uint32_t             changeFlags = 0;
		std::uint8_t              typeField = 0;  // low 6 bits type, high 2 bits length width
		std::uint8_t              version = 0;
		std::uint32_t             length1 = 0;  // stored data length
		std::uint32_t             length2 = 0;  // uncompressed length (0 = not compressed)
		std::vector<std::uint8_t> data;
		// Starfield: header flags (1 version, 2 change flags, 8 refID list, 0x10 string list, 0x20 data); the type
		// (typeField) comes from the save's type list; the data is never compressed (length2 0)
		std::uint8_t               sfFlags = 0;
		std::vector<RefID>         sfRefs;     // form references hoisted out of the data
		std::vector<std::uint16_t> sfStrings;  // indices into SaveFile::sfStrings

		std::uint8_t typeCode() const { return typeField & 0x3F; }
		// Skyrim SE: an empty record the game wrote with width code 3: no length fields, no data (Save.cpp ReadChangeForm)
		bool noLengths() const { return (typeField >> 6) == 3; }
	};

	// Starfield: a placed reference's change form (types REFR, ACHR, PMIS, PGRE, PBEA, PFLA, PHZD, PBAR, PCON, PARW, PPLA,
	// PEMI: the exe's reference test 0x140b36310, engine types 0x4A..0x55). Its "initial data" (writer 0x141832fd0, type
	// chosen by 0x141832f00 from the form ID and the change flags) comes first and is what the game needs to make the
	// reference again: 5 = made in game (FF) without flag 0x8000, 6 = flags 0x2000008, 4 = flags 0x6, 7 = flag 0x8000.
	// Every form ID written goes to the change form's reference list (0x141868de0) in writing order:
	//   type 5: [0] the cell or worldspace, [1] the base object (GetBaseObject 0x140b4cd10); position and angle in the data
	//   type 6: [0] the cell or worldspace, [1] the cell or worldspace it was placed in by its plugin (vfunc +0x320)
	//   types 4 and 7: [0] the cell / location, no base object
	// then TESForm::SaveGame (0x1405df980) adds the form's own ID, and TESObjectREFR::SaveGame (0x140b29700) adds the base
	// object (the reference's +0x98) when change flag 0x80 is set and the form is not an actor (ACHR).
	bool IsReferenceChangeFormSF(std::uint8_t a_code);
	int  InitialDataTypeSF(std::uint32_t a_formID, std::uint8_t a_code, std::uint32_t a_changeFlags);
	// the base objects a reference's change form names, best first (GetBaseObject's, then the +0x98 one); empty when it
	// names none (a reference of a plugin whose base did not change, or initial data without one)
	std::vector<RefID> BaseObjectsSF(std::uint32_t a_formID, const ChangeForm& a_cf);

	// Starfield: the start of a quest's change form (TESQuest::SaveGame 0x140d0f2e0, Starfield.exe 1.16.244), read up to the
	// stages; the rest (objectives 0x20000000, running data 0x10000000, ...) is kept as it is:
	//   change flag 0x1: u32 form flags, u16 (TESForm::SaveGame 0x1405df980)
	//   0x2: u32 quest flags (TESQuest +0x114: 0x1 enabled, 0x2 completed: Quest.IsCompleted 0x1420cdc30 tests bit 1;
	//        Quest.IsRunning 0x1420cdca0 is 0x1 set, 0x80 clear and nothing starting or stopping)
	//   0x4: u32 (+0x110)
	//   0x80000000: vsval count, then per stage u16 index (+0x10) and u8 whose bit 0 is "done" (+0x12; IsStageDone 0x140d0dbd0)
	struct SfQuestStage
	{
		std::uint16_t index = 0;
		bool          done = false;
		std::size_t   offset = 0;  // of its flag byte in the change form's data
	};
	struct SfQuestData
	{
		bool                      ok = false;           // the data is long enough for every field above
		bool                      hasFlags = false;
		std::uint32_t             questFlags = 0;
		std::size_t               flagsOffset = 0;
		std::vector<SfQuestStage> stages;
		bool completed() const { return hasFlags && (questFlags & 2); }
		bool enabled() const { return hasFlags && (questFlags & 1); }
	};
	SfQuestData DecodeQuestSF(const ChangeForm& a_cf);  // a QUST change form (type code 8)

	class SaveFile;
	// Starfield: the aliases a quest's change form says are filled. In the running data (change flag 0x10000000, written by
	// TESQuest::SaveGame 0x140d0f2e0 after the stages; Starfield.exe 1.16.244): u8, u16 n and n forms, u32 entries (+0x324),
	// then per filled reference (0x140d24c80) u32 alias id and u8 (0: the reference's form follows, in the form list). Read
	// only when nothing before it is unknown (no objectives, 0x20000000) and every entry is a form (u8 0); else empty and
	// a_why says why. Checked on 5 saves of 2 players: the entries end exactly where the next block starts.
	struct SfAliasFill
	{
		std::uint32_t alias = 0;  // the alias id (ALST / ALLS in the quest's record)
		std::uint32_t ref = 0;    // the form id of the reference in it
	};
	std::vector<SfAliasFill> DecodeQuestAliasesSF(const SaveFile& a_save, const ChangeForm& a_cf, std::string* a_why = nullptr);
	// Starfield: the player's ships, as the game keeps them. Quest SQ_PlayerShip (Starfield.esm 000174A2, script
	// SQ_PlayerShipScript) has the aliases PlayerShip (0), HomeShip (0x10), PlayerShips (0x12, a collection) and
	// PreviousHomeShip (0x13). Its script keeps PlayerShips as the list of owned ships (AddPlayerOwnedShip /
	// RemovePlayerOwnedShip, Game.GetPlayerOwnedShips, the 'ownedShips' / 'playerOwnedShips' arrays); the game's own
	// AddPlayerOwnedShip (native callback 0x142008640) also makes the player the ship's owner (0x140ba5260: extra 0x1f).
	// Checked: one save with 9 ships in PlayerShips, all 9 owned by the player and no other ship; another with 8, 7 of
	// them owned by the player (the 8th, a quest's prototype ship, has no owner saved).
	inline constexpr std::uint32_t kPlayerShipQuestSF = 0x000174A2;
	inline constexpr std::uint32_t kPlayerShipAliasSF = 0x00, kHomeShipAliasSF = 0x10, kPlayerShipsAliasSF = 0x12, kPreviousHomeShipAliasSF = 0x13;
	// The game keeps a second list of its own: the owned-ship component of the player's entity, saved in global data 6
	// (SaveGlobalData 0x141825820 type 6 -> 0x141822570 -> 0x14130fba0 / 0x14130ce90): u32 entity reference (0x400014 the
	// player), u16, u32 home ship, u32 n + n ship references, u32, u32 m + m references (references as u32 of the 3-byte
	// reference ID). Game.GetPlayerOwnedShips (0x14200bd70), the ship crew menu (ShipCrewData 0x14153cfe0) and the hangar's
	// owned / home-ship checks (0x1413e56e0, 0x1413e34d0, 0x141a6be40) read that list (getter 0x14130feb0), not the alias.
	// The two lists can differ: Janrith's save has 3 ships the player owns in the game's list and not in PlayerShips, and 2
	// unowned ones in PlayerShips only (one of them the vanilla prototype 0017E6EC, which is so in other saves too).
	struct SfPlayerFleet
	{
		bool                       ok = false;
		std::string                why;  // when not ok
		std::uint32_t              homeShip = 0, playerShip = 0, previousHomeShip = 0;  // 0: the alias is empty
		std::vector<std::uint32_t> ships;  // PlayerShips, in the game's order
		bool                       ownedOk = false;  // the game's owned-ship list was found (global data 6)
		std::string                ownedWhy;         // when not
		std::uint32_t              ownedHome = 0;    // the home ship that list names
		std::vector<std::uint32_t> owned;            // the game's owned-ship list, in its order
		bool inAlias(std::uint32_t a_ref) const { return std::find(ships.begin(), ships.end(), a_ref) != ships.end(); }
		bool inOwnedList(std::uint32_t a_ref) const { return std::find(owned.begin(), owned.end(), a_ref) != owned.end(); }
		// in either list: a ship the game treats as the player's somewhere
		bool has(std::uint32_t a_ref) const { return inAlias(a_ref) || inOwnedList(a_ref); }
	};
	SfPlayerFleet PlayerFleetSF(const SaveFile& a_save);

	// Starfield: a reference's change form data (version 153), read by SaveSFRefr.cpp from the start to the end of its
	// reference part: initial data, havok (0x4), the actor's head (ACHR), TESObjectREFR::SaveGame (form, extra data,
	// inventory, 0x10000000 block, component data). For a REFR family record that is the whole data; an actor's AI
	// process and the rest of Actor::SaveGame follow and are kept as they are.
	// The inventory (change flags 0x8000020; 0x1406447c0) is the whole list: vsval items; per item FORMID base, vsval
	// stacks, per stack its extra data and u32 count; then u32 and u8.
	struct SfInventoryStack
	{
		std::uint32_t count = 0;
		std::size_t   countOffset = 0;  // in the change form's data
		std::size_t   extrasBegin = 0;
		std::size_t   extraRefs = 0;  // forms its extra data names
	};
	struct SfInventoryItem
	{
		std::size_t                   refIndex = 0;  // the item's base object: sfRefs[refIndex]
		std::size_t                   begin = 0, end = 0;
		std::size_t                   refEnd = 0;                    // its forms: sfRefs[refIndex, refEnd)
		std::size_t                   stringBegin = 0, stringEnd = 0;  // its strings: sfStrings[stringBegin, stringEnd)
		std::vector<SfInventoryStack> stacks;
		std::uint32_t                 value20 = 0;  // (the item's +0x20 and +0x24; not known yet)
		std::uint8_t                  value24 = 0;
		std::uint64_t total() const
		{
			std::uint64_t n = 0;
			for (const auto& s : stacks) {
				n += s.count;
			}
			return n;
		}
	};
	// one entry of a reference's own extra data list: its bytes [begin, end) (the type byte first), its forms
	// sfRefs[refBegin, refEnd) and strings sfStrings[strBegin, strEnd)
	struct SfExtraEntry
	{
		std::uint8_t type = 0;
		std::size_t  begin = 0, end = 0, refBegin = 0, refEnd = 0, strBegin = 0, strEnd = 0;
	};
	struct SfReferenceData
	{
		bool          ok = false;
		std::string   error;
		std::uint32_t actorFlags = 0;
		bool          hasInventory = false;
		std::size_t   inventoryBegin = 0, inventoryEnd = 0;  // bytes
		std::size_t   inventoryRefBegin = 0, inventoryRefEnd = 0;  // indices into sfRefs
		std::size_t   referenceEnd = 0, referenceRefs = 0, referenceStrings = 0;
		// where it is (initial data types 4, 5, 6): the cell or worldspace is sfRefs[cellRef]; type 5 names its base
		// (sfRefs[baseRef]), type 6 the cell its plugin put it in (sfRefs[startCellRef]); SIZE_MAX when not saved
		bool          hasPosition = false;
		std::size_t   cellRef = SIZE_MAX, baseRef = SIZE_MAX, startCellRef = SIZE_MAX;
		float         pos[3]{}, rot[3]{};
		std::size_t   havokOffset = SIZE_MAX, havokEnd = SIZE_MAX;  // change flag 0x4: the havok block (0x140b75360)
		std::uint32_t components = 0;  // component data (0x1421592f0): its component count; 0 none; 0xFFFFFFFF present, no component
		// its own extra 0x1f (ExtraOwnership): sfRefs[ownerRef] and sfRefs[ownerRef + 1] are its two forms; SIZE_MAX when it
		// has none. A ship the player owns names the player (0x00000014) there: every ship the game's fleet list holds in two
		// saves checked, and no other ship. Items the player owns name the player's base (0x00000007) in the first form.
		std::size_t   ownerRef = SIZE_MAX;
		std::size_t   ownerExtra = SIZE_MAX;  // its index in extras
		std::size_t   formFlagsOffset = SIZE_MAX;  // change flag 0x1: u32 form flags (TESForm +0x20) and u16 (+0x2c)
		// the reference's own extra data list (change flags 0xa6031f40, an actor's 0xa6071b40): vsval count at
		// extrasOffset (its bytes end at extrasCountEnd), the entries, the list ends at extrasEnd / sfRefs[extrasRefEnd]
		bool          hasExtras = false;
		std::size_t   extrasOffset = SIZE_MAX, extrasCountEnd = SIZE_MAX, extrasEnd = SIZE_MAX, extrasRefEnd = SIZE_MAX;
		std::vector<SfExtraEntry> extras;
		std::vector<SfInventoryItem> items;
	};
	SfReferenceData DecodeReferenceSF(std::uint32_t a_formID, const ChangeForm& a_cf);
	// Starfield: a ship reference's owner as the game's SetOwner (0x140ba5260, Papyrus SetActorRefOwner) keeps it: its own
	// ExtraOwnership (0x1f: form +0x18, owner reference +0x20, u8 +0x24; the player's ships: none, 0x14, 0), saved in its
	// extra data list when change flag 0x40 or 0x400 is set (the type table 0x144a4a620). editable: the record is read, it
	// has an extra data list and change flag 0x40 (SetOwner adds 0x40; with it already set the edit writes no other extra
	// than this one). Owning a ship is not being in the fleet: the fleet (SQ_PlayerShip's PlayerShips and the game's own
	// owned-ship list) is separate and not changed by these.
	struct SfShipOwner
	{
		bool          editable = false;
		std::string   why;  // when not editable
		bool          hasOwner = false, player = false;
		std::uint32_t ownerForm = 0, ownerRef = 0;
		std::uint8_t  flag = 0;
	};
	SfShipOwner ShipOwnerSF(const SaveFile& a_save, const ChangeForm& a_cf);
	// makes the player the owner (none, 0x14, 0; an ExtraOwnership the ship has is changed in place, a new one goes to the end
	// of the list) or takes the player's ownership away (the entry is removed, as SetOwner(none) does). Refuses anything
	// ShipOwnerSF does not call editable; the record must read back with every other entry unchanged.
	bool SetShipOwnerSF(SaveFile& a_save, ChangeForm& a_cf, bool a_mine, std::string* a_why = nullptr);
	// the reference's own owner (extra 0x1f) is the player (0x14) or the player's base (0x7)
	bool OwnedByPlayerSF(const SaveFile& a_save, const ChangeForm& a_cf, const SfReferenceData& a_ref);
	// Starfield: an NPC_ change form (TESNPC::SaveGame 0x140cdf140, version 153), read to its end; the same layout is
	// inside an actor's extra 0x2b (a leveled actor's base). Offsets of the parts a later editor needs.
	struct SfNpcData
	{
		bool        ok = false;
		std::string error;
		std::size_t statsOffset = SIZE_MAX;  // change flag 0x2: 16 bytes (TESActorBase +0xe8 +8)
		std::size_t factionsOffset = SIZE_MAX, factionRefs = 0, factions = 0;  // 0x40: n x (FORMID, u8 rank)
		std::size_t faceOffset = SIZE_MAX;  // 0x800: the face data (0x140cdd070)
		// the whole 0x800 block (u8, FORMID, vsval n FORMIDs, the face data): its bytes, its form references and its
		// strings (index ranges into the record's lists)
		std::size_t appearanceBegin = SIZE_MAX, appearanceEnd = SIZE_MAX;
		std::size_t appearanceRefBegin = 0, appearanceRefEnd = 0, appearanceStrBegin = 0, appearanceStrEnd = 0;
		bool        hasName = false;  // 0x20: its name is in the string list
		// the face's numbers (0x140cdd070), each an f32 at offset in the data. group 1: (key, value) with no name; group 2:
		// per key, (name, value) pairs; group 3: (name, value) pairs. name = index into the record's string list, or
		// SIZE_MAX (group 1). Strings counted: the record's string list must hold exactly what the layout writes.
		struct FaceValue
		{
			int           group = 0;
			std::uint32_t key = 0;
			std::size_t   name = SIZE_MAX;
			std::size_t   offset = 0;
		};
		std::vector<FaceValue> face;
		std::size_t            strings = 0;  // strings the data writes (checked against the list)
	};
	SfNpcData DecodeNpcSF(const ChangeForm& a_cf);
	// a face number changed in place (SfNpcData::face[i].offset)
	bool SetFaceValueSF(ChangeForm& a_cf, std::size_t a_offset, float a_value);
	// takes the saved appearance (change flag 0x800: head parts and the face) out of an NPC_ record, so the game uses
	// the appearance its plugins give the character again; everything else in the record stays. false when the record
	// is not read or keeps no appearance.
	bool ResetNpcAppearanceSF(ChangeForm& a_cf, std::string* a_why = nullptr);
	class SaveFile;
	// renames an NPC_ (the player is NPC_ 0x7; its header name follows); false when the record has no name to change
	bool RenameNpcSF(SaveFile& a_save, ChangeForm& a_cf, const std::string& a_name);
	// the save's reference to a form (Starfield.esm IDs below 0x400000 as they are, others through the form table,
	// added there when missing)
	RefID RefIDForFormSF(SaveFile& a_save, std::uint32_t a_formID);
	// Starfield: the player's level and XP. The level is NPC_ 0x7's (change flag 0x2 block, u16 at +6; the header's level
	// comes from it, 0x1405d5990); the XP is the actor value Experience (AVIF 0x2C9) in the player's actor values, minus
	// XPForLevelSF(level) (0x141a3c360). a_isActorValue: true for an AVIF form (the player's names) or an engine form
	// (Starfield.esm, ID below 0x800).
	float XPForLevelSF(unsigned a_level);
	struct SfPlayerXP
	{
		bool        ok = false;
		std::string error;
		std::size_t fits = 0;
		std::size_t xpOffset = 0;  // in the player's ACHR data
		float       experience = 0;
	};
	SfPlayerXP FindPlayerXPSF(const SaveFile& a_save, const ChangeForm& a_player, const std::function<bool(std::uint32_t)>& a_isActorValue);
	// an actor's saved actor values (0x1419aec20): base values that differ from the default (value[0]) and the three
	// modifiers (value[0..2], each saved when not 0); offsets in the actor's data, SIZE_MAX when not saved. The modifiers
	// are in the game's modifier order: 0 permanent (Papyrus ModValue passes 0: 0x1420774c0), 1 temporary (equipment and
	// effects), 2 damage (DamageValue passes 2: 0x14206b424)
	struct SfActorValue
	{
		std::size_t refIndex = 0;  // the AVIF: sfRefs[refIndex]
		std::size_t value[3] = { SIZE_MAX, SIZE_MAX, SIZE_MAX };
	};
	struct SfActorValues
	{
		bool                      ok = false;
		std::string               error;
		std::size_t               fits = 0;
		std::size_t               listOffset = 0;
		std::vector<SfActorValue> base, modifiers;
	};
	SfActorValues FindActorValuesSF(const SaveFile& a_save, const ChangeForm& a_actor, const std::function<bool(std::uint32_t)>& a_isActorValue);

	// An actor's active effects (Starfield): the list the AI process writes (0x1419ebc80 -> 0x141764a10, MagicTarget +0x238):
	// vsval n, then per effect (0x141741450): FORMID magic item; its effect: u8 index (0xff none) when every effect of the item
	// has id 0 (EffectItem +0x34), else vsval that id; vsval the effect's archetype (EffectSetting +0x15c); a sized block
	// (u16 references, u16 strings, vsval length) with ActiveEffect::SaveGame (vfunc 12, 0x141740dd0): f32 elapsed (+0x80),
	// f32 magnitude (+0x88), f32 duration (+0x84), u32 flags (+0x8c), FORMID caster, FORMID target (their handles +0x44 / +0x48),
	// FORMID +0x78, FORMID source (+0x68: the item whose enchantment it is), then a vsval-counted list, u32, u16, the
	// subclass's data and a u8. The loader 0x141741660 reads it back the same way ("Could not load active effect").
	// The AI process before it is not read, so the list is found by its shape (as the actor values): a unique place where
	// the list reads through and its magic items, taken in a row from the record's reference list, are spells,
	// enchantments, potions or ingredients (a_kind: 1 yes, 0 no, -1 not known: a plugin not read). Not inside any
	// length-prefixed block (the AI process closes its sized blocks before and after it), so effects can be taken out.
	struct SfActiveEffect
	{
		std::size_t   begin = 0, end = 0;     // bytes of the whole effect (index .. block end)
		std::size_t   refIndex = 0;           // the magic item: sfRefs[refIndex]; its own forms follow (refCount in all)
		std::size_t   refCount = 0;
		std::uint16_t strings = 0;            // strings its block adds (0 in every save seen)
		std::uint32_t effect = 0;             // index or id of the effect within the item
		std::uint32_t archetype = 0;
		float         elapsed = 0, magnitude = 0, duration = 0;
		std::uint32_t flags = 0;
		std::uint32_t item = 0, caster = 0, target = 0, source = 0;  // runtime form IDs (0 none)
	};
	struct SfActiveEffects
	{
		bool                        ok = false;
		std::string                 error;
		std::size_t                 fits = 0;
		std::size_t                 countOffset = 0, listEnd = 0;
		std::vector<SfActiveEffect> effects;
	};
	SfActiveEffects FindActiveEffectsSF(const SaveFile& a_save, const ChangeForm& a_actor, const std::function<int(std::uint32_t)>& a_kind);
	// takes the chosen effects (indices into FindActiveEffectsSF().effects) out; refuses one whose block adds strings. Read
	// back after the change (the list found again, with that many fewer); "" when done, else why not (nothing changed).
	std::string RemoveActiveEffectsSF(const SaveFile& a_save, ChangeForm& a_actor, const std::set<std::size_t>& a_indices,
		const std::function<int(std::uint32_t)>& a_kind, std::size_t* a_removed = nullptr);
	// An actor's perks (Starfield): Actor::SaveGame 0x141916b30 writes the actor's perk rank array (Actor +0x360, the one
	// HasPerk 0x141955080 reads) with 0x1412b60a0: vsval n, n x (FORMID perk, u8 rank); vsval m, m x FORMID; vsval k, k x (FORMID,
	// u32). As the active effects, the part of the actor before it is not read, so it is found by its shape: n + m + k
	// references in a row that are perks (a_kind: 1 yes, 0 no, -1 not known: a plugin not read), the ranks 1..20, m and k
	// not above n; the
	// longest list that fits in only one place (the player's: 92 to 134 perks with 74 to 113 and 18 to 21 entries in every
	// save checked, ranks 1..4).
	struct SfPerk
	{
		std::uint32_t formID = 0;  // runtime form ID
		std::uint8_t  rank = 0;
		std::size_t   rankOffset = 0, refIndex = 0;
	};
	struct SfPerks
	{
		bool                ok = false;
		std::string         error;
		std::size_t         fits = 0;
		std::size_t         listOffset = 0;
		std::vector<SfPerk> perks;
	};
	SfPerks FindPerksSF(const SaveFile& a_save, const ChangeForm& a_actor, const std::function<int(std::uint32_t)>& a_kind);
	// a saved value changed in place
	bool SetActorValueSF(ChangeForm& a_actor, std::size_t a_offset, float a_value);
	// sets the level and the XP into it (0 .. what the level needs); also the header's level / XP (the load menu)
	bool SetPlayerLevelSF(SaveFile& a_save, std::uint16_t a_level, float a_xpIntoLevel, const std::function<bool(std::uint32_t)>& a_isActorValue,
		std::string* a_why = nullptr);
	// Starfield: the names the player gave ships (global data type 4, table 1), by the ship reference's form ID. The block:
	//   u32 n, n x { u32 ship, u16, u32 base, u32 m, u32, m x (u32, u32) }                (replaced parts)
	//   u32 n, n x { u32 ship, u16, u32 plugin base, u32 made base, u32 k, k x u32, u32 parts, parts x 72 bytes (part, position,
	//                rotation, colours), u32 length, name, i32 }                          (ships built in the ship builder)
	// The name ends its own ship's record. (Up to 136 this read it as the start of the next ship's, so every name was shown on
	// the ship after it: Janrith's 0015C8FA "Prototype Ship" was called "Golden Eagle", which is 001322DA.) Read right, the
	// names are the same as the references' own ExtraTextDisplayData (extra 0x96) in Janrith's save.
	std::map<std::uint32_t, std::string> ShipNamesSF(const SaveFile& a_save);
	// a reference's own ExtraTextDisplayData name (extra 0x96 holding a plain name: none of its flags 2/4/8); empty if none
	std::string TextDisplayNameSF(const SaveFile& a_save, const ChangeForm& a_cf, const SfReferenceData& a_ref);
	// Starfield: the player's outposts. An outpost is its beacon: a reference made in game (FF) whose base object is
	// OutpostBeaconActivator (Starfield.esm ACTI 002C60E9; placed with its pack-in OutpostBeacon_Packin 0029A8C6). The
	// outpost's name is the beacon's first string (checked on a save with 10 outposts: "Tau Ceti VIII-b Outpost 2",
	// "Nemeria IV-a Outpost 1", ...; the beacon's other strings are its animation and sound names, OBJ_..., AnimationManager,
	// CapacityPercent). Its cell is the first form the change form names (initial data type 5: the cell, then the base).
	// Its storage: every reference with an inventory that stands in the beacon's cell or that the beacon names (checked on
	// the same save: the big storage boxes are in the beacon's cell, not named by it; ships landed there show up too).
	struct SfOutpostStorage
	{
		RefID         ref;
		std::uint32_t fid = 0, base = 0;
		std::size_t   items = 0;
		std::uint64_t total = 0;
	};
	struct SfOutpost
	{
		RefID         ref;
		std::uint32_t fid = 0, cell = 0;
		std::string   name;
		std::size_t   forms = 0;  // forms the beacon's change form names (the bigger the outpost, the more it links)
		bool          hasPos = false;  // the beacon's position in its cell (checked: each outpost's storage boxes sit
		float         pos[3]{};        // within about 200 units of its beacon at the same height)
		std::vector<SfOutpostStorage> storage;
	};
	inline constexpr std::uint32_t kOutpostBeaconSF = 0x002C60E9;
	std::vector<SfOutpost> OutpostsSF(const SaveFile& a_save);
	// adds an item (a_formID in the save's load order, as formIDOf gives) to a reference's inventory: one stack of a_count
	bool AddInventoryItemSF(SaveFile& a_save, ChangeForm& a_cf, std::uint32_t a_formID, std::uint32_t a_count, std::string* a_why = nullptr);
	// every inventory entry of the save's references and actors (Starfield), and removing items from one record (the
	// item's bytes, its forms and its strings; the record must read back, else nothing changes): Leftover items
	struct SfHeldItem
	{
		std::uint32_t holderRefRaw = 0, holder = 0, item = 0;
		std::uint8_t  holderType = 0;
		std::int64_t  count = 0;
	};
	std::vector<SfHeldItem> ListInventoriesSF(const SaveFile& a_save);
	// Reset Havok for one REFR: its havok block saved again with length 0, as the game saves a reference with no physics
	// state. 1 reset (or would be, a_dryRun), 0 nothing to reset, -1 not read (nothing changed)
	int ResetHavokSF(ChangeForm& a_cf, std::uint32_t a_formID, bool a_dryRun);
	std::string RemoveInventoryItemsSF(const SaveFile& a_save, ChangeForm& a_cf, const std::set<std::uint32_t>& a_items, std::size_t* a_removed = nullptr);
	// changes one stack's count in place (the data keeps its size and its forms)
	bool SetInventoryCountSF(ChangeForm& a_cf, const SfInventoryStack& a_stack, std::uint32_t a_count);

	// Starfield's "BCPS" container: the whole save in zlib chunks (FORMAT: container)
	struct SfContainer
	{
		bool          present = false;  // false: the file was the bare SFS_SAVEGAME data
		std::uint64_t unk10 = 0, maxSize = 0x40000000, chunkSize = 0x40000, alignment = 0x10;
		std::uint8_t  level = 3;
		std::uint8_t  pad[3]{};  // uninitialised padding in the game's writer: kept as read
		char          codec[4]{ 'Z', 'I', 'P', ' ' };
		std::size_t   chunks = 0, storedChunks = 0;
	};

	class SaveFile
	{
	public:
		static std::unique_ptr<SaveFile> load(const std::filesystem::path& a_path);
		void save(const std::filesystem::path& a_path) const;  // also writes the .skse co-save next to it

		// Writes the save (and its .skse co-save) safely:
		//  1. both files are written to temporary files and the new save is read back (a save that cannot
		//     be read is never put in place);
		//  2. with a_backup, the files already there are copied to a matching backup generation first
		//     (name.ess.bak + name.skse.bak, name.ess.bak2 + name.skse.bak2, ...); a failed copy stops
		//     everything before anything is replaced;
		//  3. the save is put in place, then the co-save; if the co-save cannot be, the save is rolled
		//     back to the previous file (or removed, if there was none).
		// Throws std::runtime_error on any failure; then nothing but the temporary files was changed.
		struct WriteResult
		{
			std::filesystem::path backup, cosaveBackup;  // empty when none was made
		};
		WriteResult write(const std::filesystem::path& a_path, bool a_backup) const;
		std::vector<std::uint8_t> serialize() const;  // the whole .ess file

		std::vector<std::uint8_t> buildBody() const;  // uncompressed body, offsets recomputed

		std::filesystem::path     path;
		Header                    header;
		std::uint8_t              formVersion = 0;
		std::string               gameVersion;  // Fallout 4: the game version the save was made with ("1.5.157.0")
		bool                      isLE() const { return header.isLE(); }
		bool                      isFO4() const { return header.isFO4(); }
		// Papyrus string indices are 16-bit: Skyrim LE, and Fallout 4 saves of form version 61 and older
		bool                      str16() const { return isLE() || (isFO4() && formVersion <= 61); }
		bool                      isSF() const { return header.isSF(); }
		bool                      isFNV() const { return header.isFNV(); }
		// Starfield: the header's save version, which the loader goes by for the plugin entries, the change form version
		// default and the change form type list (its stream byte +0x110, set from the header: 0x141830755)
		std::uint8_t              sfVersion() const { return header.sfSaveVersion ? header.sfSaveVersion : formVersion; }
		const char*               cosaveExt() const { return isSF() ? ".sfse" : isFNV() ? ".nvse" : isFO4() ? ".f4se" : ".skse"; }
		const char*               saveExt() const { return isSF() ? ".sfs" : (isFO4() || isFNV()) ? ".fos" : ".ess"; }
		const char*               gameTitle() const { return isSF() ? "Starfield" : isFNV() ? "Fallout New Vegas" : isFO4() ? "Fallout 4" : isLE() ? "Skyrim Legendary Edition" : "Skyrim Special Edition"; }
		const char*               cfTypeName(const ChangeForm& a_cf) const { return isSF() ? ChangeFormTypeNameSF(a_cf.typeCode()) : isFNV() ? ChangeFormTypeNameFNV(a_cf.typeCode()) : a_cf.noLengths() ? "NONE" : ChangeFormTypeName(a_cf.typeCode(), isFO4()); }
		// Fallout New Vegas: bytes between the parts, kept as read (the padding after the file location table, and any
		// gaps after global data 1, the change forms, global data 2 and the visited worldspaces)
		struct FnvGaps
		{
			std::vector<std::uint8_t> afterFLT, afterTable1, afterChangeForms, afterTable2, afterWorldspaces;
		} fnv;
		// Starfield
		std::string                sfCreatedVersion;  // the game version the playthrough started on
		SfContainer                sfContainer;
		std::vector<std::uint8_t>  sfUnknownTable3;   // its data (u32 count, 0 in every save seen)
		std::vector<std::string>   sfStrings;         // the global string table (change forms and global data index it)
		std::vector<std::uint8_t>  sfCreated;         // the created-ID section at the end, kept as read
		bool                       sfPapyrusRaw() const;  // Papyrus kept as raw bytes (it could not be read: sfPapyrusError)
		std::string                sfPapyrusError;        // why the Papyrus section could not be read (it is kept as it is)
		PluginInfo                plugins;
		FileLocationTable         flt;
		std::vector<GlobalData>   table1, table2, table3;
		std::vector<ChangeForm>   changeForms;
		std::vector<std::uint32_t> formIDs;
		std::vector<std::uint32_t> visitedWorldspaces;
		std::vector<std::uint8_t> unknown3;
		std::vector<std::uint8_t> cosave;  // .skse (.f4se for Fallout 4, .sfse for Starfield: kept as is) file contents (empty if none)
		std::size_t               originalBodySize = 0;
		// Structural problems found while reading (layout that does not add up, bad string indices,
		// duplicate ids...). A save with problems may not be written back faithfully: open it read-only.
		std::vector<std::string>  problems;

		Papyrus*       papyrus();
		const Papyrus* papyrus() const { return const_cast<SaveFile*>(this)->papyrus(); }

		// Resolves a RefID to a full form id (0xFF...... for created forms). 0 if unknown.
		std::uint32_t formIDOf(const RefID& a_id) const;
		// Which plugin a form id comes from ("Created" for FF forms, "?" if out of range).
		std::string   pluginOf(std::uint32_t a_formID) const;
		ChangeForm*   findChangeForm(const RefID& a_id);
		void          reindexChangeForms();

	private:
		static std::unique_ptr<SaveFile> loadInner(const std::filesystem::path& a_path, const char*& a_stage);
		static std::unique_ptr<SaveFile> loadSF(const std::filesystem::path& a_path, const std::vector<std::uint8_t>& a_file, const char*& a_stage);
		std::vector<std::uint8_t>         serializeSF() const;
		static std::unique_ptr<SaveFile> loadFNV(const std::filesystem::path& a_path, const std::vector<std::uint8_t>& a_file, const char*& a_stage);
		std::unordered_map<std::uint32_t, std::size_t> _cfIdx;
	};

	// A name for an edited copy of a save that the game still reads correctly. The game takes the
	// character's ID and other details from the name's fields (Save<n>_<character id>_..._<date>_<level>_<n>);
	// text added at the end ("_edited") breaks that, and the saves made after it lose the character ID
	// (00000000) and drop out of the character's group in the load menu. So the tag goes right after the
	// 14-digit date, as letters and digits only ("..._20261025075454edited_66_1.ess"). Names not in the
	// game's format get "_<tag>" at the end. a_unique: the first name not taken (tag, tag2, tag3...).
	// Starfield (.sfs) is different: its date field must stay exactly 14 characters, so the tag goes after the save
	// number of the first field ("Save1471cleaned_2C1EE8CF_..._73_1_4.sfs"; Autosave/Quicksave/Exitsave alike): see Save.cpp.
	std::filesystem::path EditedSaveName(const std::filesystem::path& a_save, const std::string& a_tag, bool a_unique = true);

	// What the save is made of, one line each, for the log and for support requests: format, versions, the
	// plugins, the file location table, the global data blocks, change forms by type, the Papyrus counts and
	// widths, every thread (a_detail), and the problems found.
	std::vector<std::string> DescribeSave(const SaveFile& a_save, bool a_detail);

	// A save that cannot be opened: what is wrong with it (cut off, the game's 128 MB limit, which parts are missing,
	// what fills the scripts), one line each, ending with a "VERDICT:" line in plain words. Never throws.
	std::vector<std::string> DiagnoseDamagedSave(const std::filesystem::path& a_path);

	// Only the header and screenshot of a save (the first few hundred KB of the file): for the save gallery.
	// False if the file is not a Skyrim save.
	bool ReadSaveHeader(const std::filesystem::path& a_save, Header& a_header);
	// (132) only the plugin list of a save (every game ReSaver++ reads), without reading the rest: the gallery's smart filter.
	// False if it cannot be read.
	bool ReadSavePlugins(const std::filesystem::path& a_save, PluginInfo& a_out);
	bool ReadSavePluginsSF(const std::vector<std::uint8_t>& a_file, PluginInfo& a_out);   // SaveSF.cpp
	bool ReadSavePluginsFNV(const std::vector<std::uint8_t>& a_file, PluginInfo& a_out);  // SaveFNV.cpp
	// Fallout New Vegas: the header and screenshot from r (at the magic); SaveFNV.cpp
	void ReadHeaderFNV(Reader& r, Header& a_header, std::vector<std::string>* a_problems = nullptr);

	// Starfield's BCPS container (SaveSF.cpp): unpack (throws on anything the game would reject) and pack again
	// with the container's settings (zlib at its level, its chunk size and alignment; raw chunks where zlib does
	// not shrink them)
	std::vector<std::uint8_t> UnpackBCPS(const std::vector<std::uint8_t>& a_file, SfContainer& a_info);
	std::vector<std::uint8_t> PackBCPS(const std::vector<std::uint8_t>& a_inner, const SfContainer& a_info);

	std::vector<std::uint8_t> DecompressLZ4(const std::uint8_t* a_src, std::size_t a_srcLen, std::size_t a_dstLen);
	std::vector<std::uint8_t> CompressLZ4(const std::vector<std::uint8_t>& a_src);
	std::vector<std::uint8_t> DecompressZlib(const std::uint8_t* a_src, std::size_t a_srcLen, std::size_t a_dstLen);
	std::vector<std::uint8_t> CompressZlib(const std::vector<std::uint8_t>& a_src);
}
