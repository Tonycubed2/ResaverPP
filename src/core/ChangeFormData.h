// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Decoding of change form bodies (REFR, ACHR, NPC_, QUST, FLST, LVLN/LVLI, RELA), following
// ReSaver's ChangeForm* classes, plus the edits built on it: Reset Havok and Purify FormLists.
#pragma once
#include <set>

#include "Save.h"

#include <cstdint>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace ess::cf
{
	struct Node
	{
		std::string       label;
		std::string       value;      // text for plain values
		bool              isRef = false;
		std::uint32_t     refRaw = 0;  // the 3-byte RefID as stored
		std::uint32_t     formID = 0;  // resolved runtime form ID (0 if none / unknown)
		std::uint32_t     at = UINT32_MAX;  // a RefID: where its 3 bytes start in the uncompressed body
		std::vector<Node> kids;
	};

	// An inventory entry that carries an enchantment and/or a charge in its extra data (weapons and
	// staves enchanted at a table or by a script, or partly used). Offsets are in the uncompressed body.
	struct InvCharge
	{
		std::uint32_t item = 0;     // runtime form ID of the base item
		std::int32_t  count = 0;
		bool          hasEnchant = false;
		std::uint32_t enchRaw = 0;  // ENCH RefID as stored (0: none)
		std::uint32_t ench = 0;     // runtime form ID (0 if it does not resolve)
		std::uint16_t maxCharge = 0;
		std::size_t   maxChargeOffset = 0;
		bool          hasCharge = false;
		float         charge = 0;
		std::size_t   chargeOffset = 0;
		// the stack is equipped: extra data 0x16 ExtraWorn (right hand / the only slot) or 0x17 ExtraWornLeft (left
		// hand), both without data of their own (CommonLibSSE ExtraDataType kWorn 0x16 / kWornLeft 0x17)
		bool          worn = false, wornLeft = false;
		// where the stack sits in the uncompressed body (filled for Decoded::stacks): the entry's vsval count of extra
		// data lists, this list's vsval count of extra data and its end, its number of extra data, and the type byte of
		// its Worn / WornLeft entry (0: none); hasCountExtra: it holds a 0x24 ExtraCount
		std::size_t   listsAt = 0, listAt = 0, listEnd = 0, wornAt = 0, wornLeftAt = 0;
		std::uint32_t extras = 0;
		bool          hasCountExtra = false;
	};

	struct ExtraEntry
	{
		std::string name;  // as shown ("Ownership", "PackageData"...)
		std::size_t start = 0, end = 0;
	};

	struct Decoded
	{
		bool        supported = false;  // the type has a decoder
		bool        complete = false;   // the whole body was decoded with nothing left over
		std::string error;              // why decoding stopped (if it did)
		bool        damaged = false;    // the body itself could not be read (zlib data damaged: see Body)
		std::size_t bodySize = 0, consumed = 0;
		Node        root;

		bool          hasHavok = false;
		std::size_t   havokOffset = 0, havokSize = 0;  // in the uncompressed body
		std::uint32_t baseObject = 0;                  // runtime form ID, when the body names one
		// an actor made from a leveled list or template (ACHR "LeveledCreature" extra data): the original base it was
		// placed from (normally a plugin's NPC; a created FF one is a ghost base, see GhostActors.h) and the template
		std::uint32_t leveledBase = 0, leveledTemplate = 0;

		// ReSaver filter facts
		bool          hasFormFlags = false;
		std::uint32_t formFlags = 0;      // CHANGE_FORM_FLAGS block, when present
		bool          isEmptyRef = false;  // "empty REFR": no change flags 0-7 and nothing but empty initial data
		bool          inCellMinus1 = false;  // moved to the "-1" cell ("cell(-1) change forms")

		// form lists
		bool                       isFormList = false;
		std::vector<std::uint32_t> listRaw;  // the entries' RefIDs (raw 3-byte values)

		// inventory entries with an enchantment or charge (REFR containers, ACHR actors incl. the player)
		std::vector<InvCharge> charged;
		// every stack of every inventory entry (one per extra data list), in body order: item, count, worn, enchantment
		std::vector<InvCharge> stacks;

		// where each change flag's data sits in the uncompressed body: bit -> [start, end) (NPC_, ACHR)
		std::map<int, std::pair<std::size_t, std::size_t>> sections;

		// a reference's own extra data list: its count (a vsval) and each entry [start, end)
		bool                    hasExtras = false;
		std::size_t             extrasCountAt = 0, extrasCountEnd = 0;
		std::vector<ExtraEntry> extras;

		// an actor's AI: the process level field, the AI process data (absent at level -1), and the
		// movement and combat controllers (each its "has" byte and data)
		// values that can be edited in place (offsets in the body)
		struct InvAt
		{
			std::uint32_t item = 0;  // runtime form ID
			std::size_t   entryAt = 0, countAt = 0, endAt = 0;
		};
		struct ValueAt
		{
			std::uint32_t id = 0;  // actor value / faction form ID
			std::size_t   at = 0;
		};
		std::size_t              inventoryCountAt = 0;  // the inventory's count (a vsval)
		std::vector<InvAt>       inventory;
		std::vector<ValueAt>     baseAVs;         // an actor's changed base actor values: id, value offset (f32)
		std::vector<std::size_t> playerSkillsAt;  // the player's 18 skills: level, XP, XP for next level (f32 each)
		std::vector<ValueAt>     crimeGold;       // the player's bounties: faction, offset of 4 i32
		std::size_t              baseAVListAt = 0, avModListAt = 0;  // the two actor value lists' counts (vsval)
		std::size_t              vitalModsAt[4]{};  // Health, Magicka, Stamina, Voice modifiers: offset of permanent, temporary, damage (f32), 0 if none
		std::vector<ValueAt>     avMods;          // actor value modifiers: id, offset of permanent, temporary, damage (f32)
		std::size_t              addedSpellsAt = 0;  // the added spells' count (u32)
		std::vector<ValueAt>     addedSpells;     // spell form ID, offset of its RefID
		// the actor's active magic effects (in the high process): the count (a vsval) and each entry's bytes
		struct ActiveEffectAt
		{
			std::uint32_t magicItem = 0;     // runtime form ID of the spell / enchantment / potion... (0 if it does not resolve)
			std::uint32_t magicItemRaw = 0;  // its RefID as stored
			std::uint8_t  effectIndex = 0;   // which of the item's effects
			std::uint32_t type = 0;          // the active effect's class (vsval)
			std::size_t   start = 0, end = 0, dataAt = 0, dataSize = 0;
		};
		std::size_t                 activeEffectsCountAt = 0, activeEffectsCountEnd = 0;
		std::vector<ActiveEffectAt> activeEffects;
		std::size_t              playerXPAt = 0;          // XP, XP for next level (f32 each)
		std::size_t              playerPerkPointsAt = 0;  // u8

		// an actor's path followers (MovementAgentPathFollowerStandard): offset of each one's state (i32) and the state
		struct PathStateAt
		{
			std::size_t  at = 0;
			std::int32_t state = 0;
		};
		std::vector<PathStateAt> pathFollowerStates;

		// an actor's BOOL BITS (Actor::boolBits) and where they are in the body; bit 0x2 is kProcessMe (the AI runs)
		std::size_t   boolBitsAt = 0;
		std::uint32_t boolBits = 0;

		// the movement controller's MovementPathManagerArbiter (the part that walks the actor to a destination):
		// its bytes in the body, its state (0 idle) and whether it holds a path request
		std::pair<std::size_t, std::size_t> pathManager{ 0, 0 };
		std::int32_t                        pathManagerState = 0;
		bool                                pathManagerRequest = false;

		bool                                hasActorData = false;
		std::int32_t                        processLevel = -1;
		std::size_t                         levelAt = 0;
		std::pair<std::size_t, std::size_t> aiProcess{ 0, 0 }, movement{ 0, 0 }, combat{ 0, 0 };
	};

	// Every inventory entry with an enchantment or charge in the save, with the change form holding it.
	struct ChargedItem
	{
		std::uint32_t holderRefID = 0;  // the change form's RefID (raw)
		std::uint32_t holder = 0;       // its runtime form ID
		InvCharge     inv;
	};
	std::vector<ChargedItem> FindChargedItems(const SaveFile& a_save);

	// Fixes enchanted inventory items that cannot be recharged: max charge 0 (no "EAMT") is set to
	// a_maxCharge, and a current charge above the max is lowered to it. Only fixed-size values are
	// rewritten in place, nothing is added or removed. a_only: change form RefIDs (raw) to touch (empty:
	// all) and item form IDs (empty: all). Returns how many items were fixed.
	std::size_t FixCharges(SaveFile& a_save, std::uint16_t a_maxCharge, const std::vector<std::pair<std::uint32_t, std::uint32_t>>& a_only);
	bool        NeedsChargeFix(const InvCharge& a_item);  // has an enchantment with max charge 0, or charge > max

	// Actors saved while their path follower waited to play a start / stop / turn idle (state 14). The game saves that
	// state but not the idle, so loading such a save crashes (SkyrimSE.exe+0CEC680 on 1.6.1170, MovementMessagePlayIdle
	// reading null + 0xE8). The fix is the game's own reset when an actor gets a new path, as PathIdleCrashFix does it
	// in game: the state goes back to 1 (follow the path); the idle and the state object are not in the save anyway.
	inline constexpr std::int32_t kPathStateWaitIdle = 14;
	inline constexpr std::int32_t kPathStateFollowPath = 1;
	struct StuckPathIdle
	{
		std::uint32_t refID = 0;   // the actor's change form RefID (raw)
		std::uint32_t formID = 0;  // its runtime form ID
		std::size_t   count = 0;   // path followers stuck in this actor
	};
	std::vector<StuckPathIdle> FindStuckPathIdles(const SaveFile& a_save);
	// the same for one change form (0 if none or not an actor): the app scans a few actors per frame with it
	std::size_t CountStuckPathIdles(const SaveFile& a_save, const ChangeForm& a_cf);
	// sets each stuck path follower's state to 1 (in place, 4 bytes); a_only: actor RefIDs (raw) to touch (empty: all).
	// Every changed actor is read back; one that does not read back is put back as it was. Returns the actors fixed.
	std::size_t FixStuckPathIdles(SaveFile& a_save, const std::vector<std::uint32_t>& a_only = {});

	// Optional: record type of a form ("EXPL", ...), from the plugin database. Needed only to
	// decode the explosion data of spawned explosion references.
	using TypeLookup = std::function<std::string(std::uint32_t)>;

	// The decompressed body. A compressed change form whose zlib data does not inflate to exactly its length2 bytes
	// ("damaged") throws BodyError: an edit must never write back a body it could not read. Code that only looks at
	// forms (scans, checks, views) uses TryBody and treats such a form as unreadable (skips it). The game itself
	// loads it anyway (TESV.exe 1.9.32: inflate(Z_SYNC_FLUSH) into a length2 buffer, result not checked), so one
	// such form must never stop the app or a whole check; a write keeps its original bytes.
	struct BodyError : std::runtime_error
	{
		using std::runtime_error::runtime_error;
	};
	std::vector<std::uint8_t> Body(const ChangeForm& a_cf);                        // decompressed (throws BodyError)
	// false (a_out empty, a_why = what is wrong with it) for a damaged change form
	bool                      TryBody(const ChangeForm& a_cf, std::vector<std::uint8_t>& a_out, std::string* a_why = nullptr);
	// "" when the body can be read, else what is wrong ("zlib data damaged: ...")
	std::string               BodyProblem(const ChangeForm& a_cf);
	struct DamagedForm
	{
		std::size_t   index = 0;   // in a_save.changeForms
		std::uint32_t formID = 0;  // runtime form ID
		std::string   why;
	};
	// every change form whose body cannot be read (decompresses each compressed form once); with a_only: only the forms
	// with those form IDs are checked
	std::vector<DamagedForm>  DamagedForms(const SaveFile& a_save, const std::vector<DamagedForm>* a_only = nullptr);
	void                      SetBody(ChangeForm& a_cf, const std::vector<std::uint8_t>& a_body);  // recompresses if it was compressed
	// a_inventoryOnly: stop once the inventory (and its charged items) is read; much faster for actors, whose AI data follows
	Decoded                   Decode(const SaveFile& a_save, const ChangeForm& a_cf, const TypeLookup& a_types = {}, bool a_inventoryOnly = false);
	std::vector<std::string>  FlagNames(std::uint8_t a_type, std::uint32_t a_flags);

	// Removes one part of a change form: clears its change flag and cuts out the data that flag holds,
	// keeping everything else (e.g. an NPC's changed face, so the game uses the plugin's face again,
	// while its factions, outfits and spells stay). For change forms whose body is fully decoded and
	// whose parts are known (NPC_, ACHR). Checks the result decodes completely, else changes nothing.
	// Returns "" when done, else why not.
	// ACHR (an actor reference): REFR_MOVE (back to its editor position, when the position is saved for
	// that flag alone), REFR_SCALE, REFR_INVENTORY (when not shared with the leveled inventory) and
	// REFR_ANIMATION. The player: only REFR_SCALE and REFR_ANIMATION.
	bool        CanRemoveFlag(const ChangeForm& a_cf, int a_bit);
	std::string RemoveFlagEffect(std::uint8_t a_type, int a_bit);  // what removing it does, for the user
	std::string RemoveFlag(const SaveFile& a_save, ChangeForm& a_cf, int a_bit);

	// Removes one entry from an actor's (ACHR) own extra data list, keeping the rest and the change
	// flags: the game falls back to the plugin's value, or none, for that entry. Only entries that are
	// safe to drop are offered (a package also takes its package data with it, and the reverse).
	// Checks the result decodes completely, else changes nothing. Returns "" when done, else why not.
	bool        CanRemoveExtra(const std::string& a_name);
	bool        CanRemoveExtraFrom(const ChangeForm& a_cf, const std::string& a_name);  // the player only gets a few
	std::string RemoveExtraEffect(const std::string& a_name);
	std::string RemoveExtra(const SaveFile& a_save, ChangeForm& a_cf, std::size_t a_index);

	// ---- the player's character: read and change gold, skills and bounties in place ----
	struct PlayerBounty
	{
		std::uint32_t faction = 0;  // form ID
		std::int32_t  violent = 0, nonViolent = 0, nonViolentTotal = 0, violentTotal = 0;
	};
	struct PlayerAV
	{
		std::uint32_t id = 0;
		bool          hasBase = false, hasMod = false;
		float         base = 0, permanent = 0, temporary = 0, damage = 0;
		float         current() const { return base + permanent + temporary + damage; }
	};
	struct PlayerItem
	{
		std::uint32_t item = 0;  // form ID
		std::int32_t  count = 0;
		bool          hasExtra = false;  // enchanted, tempered, worn...
	};
	// A stack the player has equipped: an inventory stack whose extra data list holds 0x16 ExtraWorn (right hand / the
	// only slot) and/or 0x17 ExtraWornLeft (left hand) (Decoded::stacks, read by Inventory and ExtraDataData).
	struct PlayerEquipped
	{
		std::uint32_t item = 0;   // form ID
		std::int32_t  count = 0;  // this stack's count (ExtraCount, else 1)
		bool          worn = false, wornLeft = false;
		bool          enchanted = false;  // the stack carries its own enchantment (made at a table or by a script)
		std::size_t   stack = 0;          // its index in the player's Decoded::stacks (for UnequipPlayerStack)
	};
	struct PlayerValues
	{
		std::string               error;  // empty when read
		bool                      hasGold = false;
		std::int32_t              gold = 0;
		float                     skills[18]{};  // base skill values (One-handed ... Enchanting)
		bool                      hasSkill[18]{};
		std::int32_t              legendary[18]{};
		bool                      hasLegendary = false;
		std::vector<PlayerBounty> bounties;
		bool                      hasLevel = false;
		int                       level = 0;
		float                     xp = 0, xpNext = 0;
		int                       perkPoints = 0;
		std::vector<PlayerAV>     avs;  // every actor value with a saved base value or modifier
		std::vector<PlayerItem>   items;
		std::vector<PlayerEquipped> equipped;  // in inventory order
		std::vector<std::uint32_t> spells;  // spells and powers added in game
	};
	extern const char* const kSkillNames[18];
	const char*  ActorValueName(std::uint32_t a_av);  // "Health", "DragonSouls"...
	PlayerValues ReadPlayer(const SaveFile& a_save);
	// Takes the Worn / WornLeft flags off one equipped stack of the player (PlayerEquipped::stack, a_item its item), as an
	// unequipped item is saved: the extra data entry goes (the whole extra data list when nothing else is in it, so the
	// item joins the plain stack) and, when no other stack of the item is still worn in that hand, the item
	// leaves the player's AI process: its equipped forms (object, equip slot) and the left / right hand objects
	// (CommonLibSSE AIProcess::equippedForms 0xA0 and equippedObjects[2] 0xF0, ReSaver's PAIRS / UNKF0 / UNKF8). The
	// item's enchantment effects are not touched here (CharEffects::UnequipPlayerItem removes them). Skyrim only.
	std::string UnequipPlayerStack(SaveFile& a_save, std::size_t a_stack, std::uint32_t a_item);

	// The player's active magic effects as the save has them (the high process's list).
	struct ActiveEffectView
	{
		std::size_t               index = 0;      // position in the list
		std::uint32_t             magicItem = 0;  // runtime form ID of the spell / enchantment / potion... (0: does not resolve)
		std::uint8_t              effectIndex = 0;
		std::uint32_t             type = 0;       // the active effect's class
		std::vector<std::uint8_t> data;           // the class's own data
		// the start every class shares: time so far, strength (negative for harmful ones), duration, flags
		float         elapsed = 0, magnitude = 0, duration = 0;
		std::uint32_t flags = 0;
		bool          inactive() const { return (flags & 0x8000) != 0 || (flags & 0x40000) != 0; }  // switched off / dispelled
		bool          conditional() const { return (flags & 0x80) != 0; }
		bool          enchantment() const { return (flags & 0x100) != 0; }
	};
	std::vector<ActiveEffectView> ReadPlayerActiveEffects(const SaveFile& a_save, std::string& a_error);
	// Which of the player's saved modifiers an effect's strength sits in, as the game keeps them: a value or peak
	// value modifier that is applied (not switched off) and undone when it ends, in the temporary modifier when it has
	// conditions, else in the permanent one. -1: removing the effect changes no saved stat (a script, cloak, light...
	// effect, a switched off one, or one whose change stays after it ends). 0 permanent, 1 temporary.
	int  ActiveEffectModifier(const ActiveEffectView& a_effect);
	// removes these entries of the player's active effects (ReadPlayerActiveEffects indexes); for each, a_actorValue
	// (the effect's actor value from its MGEF, -1 if not known) has the effect's strength taken off the modifier that
	// holds it, so the stat is as it would be once the effect ended. a_changes (optional) says what was changed.
	struct EffectRemoval
	{
		std::size_t  index = 0;
		std::int32_t actorValue = -1;
	};
	std::string RemovePlayerActiveEffects(SaveFile& a_save, const std::vector<EffectRemoval>& a_remove, std::vector<std::string>* a_changes = nullptr);
	std::string  SetPlayerGold(SaveFile& a_save, std::int32_t a_gold);  // adds a gold entry when there is none
	std::string  SetPlayerSkill(SaveFile& a_save, int a_skill, float a_level);
	std::string  SetPlayerLegendary(SaveFile& a_save, int a_skill, std::int32_t a_count);
	std::string  SetPlayerBounty(SaveFile& a_save, std::uint32_t a_faction, std::int32_t a_violent, std::int32_t a_nonViolent);
	std::string  ClearPlayerCrimes(SaveFile& a_save, std::uint32_t a_faction);  // bounty and crime totals to 0
	std::string  SetPlayerLevel(SaveFile& a_save, int a_level);  // also sets the XP needed for the next level
	std::string  SetPlayerXP(SaveFile& a_save, float a_xp);
	std::string  SetPlayerPerkPoints(SaveFile& a_save, int a_points);
	std::string  SetPlayerDragonSouls(SaveFile& a_save, int a_souls);
	// actor values: set the base value; reset it (the saved value and its permanent and damage modifiers are
	// dropped, so the race and plugins give it again: not for skills, Health, Magicka, Stamina or dragon souls,
	// whose saved values hold your progress);
	// clear modifiers (a_which: 1 permanent, 2 temporary, 4 damage)
	std::string  SetPlayerAV(SaveFile& a_save, std::uint32_t a_av, float a_base);
	bool         CanResetPlayerAV(std::uint32_t a_av);
	std::string  ResetPlayerAV(SaveFile& a_save, std::uint32_t a_av);
	std::string  ClearPlayerAVModifiers(SaveFile& a_save, std::uint32_t a_av, int a_which);
	// items: set the count (a stack without extra data), or remove every stack of the item
	std::string  SetPlayerItemCount(SaveFile& a_save, std::uint32_t a_item, std::int32_t a_count);
	std::string  RemovePlayerItem(SaveFile& a_save, std::uint32_t a_item);
	std::string  RemovePlayerSpell(SaveFile& a_save, std::uint32_t a_spell);

	// Resets an actor's (ACHR) saved AI: the process level becomes -1 (the state the game saves for
	// actors it has no AI loaded for) and the AI process, movement controller and combat controller
	// data are dropped, so the game builds fresh AI when the actor loads. Its stats, spells, inventory,
	// factions and position stay. Never the player. Returns "" when done, else why not.
	bool        CanResetAI(const ChangeForm& a_cf, const Decoded& a_decoded);
	std::string ResetAI(const SaveFile& a_save, ChangeForm& a_cf);

	// The player cannot use any furniture (chairs, beds, crafting stations: E does nothing, or the furniture camera comes
	// on and the body never sits) when the player's AI is switched off: Actor::boolBits without kProcessMe (0x2), what a
	// script's EnableAI(false) on the player leaves behind. The game hands "use this furniture" to the player's AI (walk
	// to the marker, then the enter animation), so nothing carries it out: TESFurniture::Activate (1.6.1170 0x269C00) and
	// its checks pass, but the sit/sleep state never leaves "normal". Each attempt also leaves a "walk to" job in the
	// movement controller (MovementPathManagerArbiter) saved busy, state not 0, that never finishes.
	// Found in a save where this started between two saves and a new character in the same setup could sit; confirmed
	// in game: setting the bit back (what EnableAI(true) does) made chairs and beds work again.
	// ClearStuckPlayerMovement switches the AI back on and sets the path manager back to idle; nothing else changes.
	struct StuckMovement
	{
		bool          found = false;   // aiOff or the path manager busy
		bool          aiOff = false;   // kProcessMe not set on the player
		bool          pathBusy = false;  // the player's path manager is busy
		std::uint32_t boolBits = 0;
		std::int32_t  state = 0;
		std::size_t   bytes = 0;       // the size of its saved data
		bool          hasGoal = false;
		float         goal[3]{};       // where it was walking to
		std::uint32_t goalCell = 0;    // in which cell / worldspace (form id)
		std::string   error;           // the player's record could not be read
	};
	StuckMovement FindStuckPlayerMovement(const SaveFile& a_save);
	std::string   StuckMovementText(const StuckMovement& a_stuck);  // one line for reports and the GUI
	std::string   ClearStuckPlayerMovement(SaveFile& a_save);        // "" when done, else why not

	// Actors made from a leveled list or a template (random bandits, militia, spawned encounters...). The game builds
	// their real base NPC (a created FF copy, never in the save) again from the original base and the template at
	// every load. `base` is the ORIGINAL base the save stores: normally a plugin's NPC. When it is a created FF form
	// (an "NPC" FF000998 of actor FF0040DF), the actor was copied from another actor's temporary base and the save
	// does not have it (GhostActors.h): a crash log naming that id means that actor.
	struct LeveledActor
	{
		std::uint32_t refRaw = 0;    // the actor's change form RefID (raw)
		std::uint32_t formID = 0;    // the actor reference's form ID
		std::uint32_t base = 0;      // the original base it was placed from (ExtraLeveledCreature +0x10)
		std::uint32_t templ = 0;     // the template it is built from (a plugin's NPC or leveled list)
	};
	std::vector<LeveledActor> ListLeveledActors(const SaveFile& a_save);

	// Where every actor (ACHR) is, as the save has it. Actors the game never moved have no position in
	// the save (they stand where their plugin places them): hasPosition false.
	struct ActorPlace
	{
		std::uint32_t refRaw = 0;    // the change form's RefID (raw)
		std::uint32_t formID = 0;    // the actor reference's form id
		std::uint32_t baseObject = 0;  // set for actors created in game (their base NPC)
		bool          hasPosition = false;
		std::uint32_t cell = 0;       // the cell (interior) or worldspace (exterior) it is in
		std::uint32_t startCell = 0;  // where its plugin put it, when it changed cell
		float         pos[3]{}, rot[3]{};
		bool          isPlayer = false;
	};
	std::vector<ActorPlace> ListActors(const SaveFile& a_save);
	// Moves an actor next to the player (same cell or worldspace, a little in front of them) and resets its
	// saved AI so it does not keep walking an old path. Only actors the save already has a position for.
	// Checks the result decodes completely, else changes nothing. Returns "" when done, else why not.
	std::string MoveActorToPlayer(SaveFile& a_save, ChangeForm& a_cf);

	// Every inventory entry in the save (the player, NPCs, containers): who holds what. For finding items
	// left by mods that are gone.
	struct InventoryEntry
	{
		std::uint32_t holderRefRaw = 0;  // the change form's RefID (raw)
		std::uint32_t holder = 0;        // its form id
		std::uint8_t  holderType = 0;    // ChangeFormType (REFR or ACHR)
		std::uint32_t item = 0;          // the item's form id
		std::int32_t  count = 0;
	};
	std::vector<InventoryEntry> ListInventories(const SaveFile& a_save);
	// Removes every entry of the given items from one change form's inventory. Checks the result decodes
	// completely, else changes nothing. Returns "" when done (a_removed: entries removed), else why not.
	std::string RemoveInventoryItems(const SaveFile& a_save, ChangeForm& a_cf, const std::set<std::uint32_t>& a_items, std::size_t* a_removed = nullptr);

	// ReSaver "Reset Havok": zeroes the saved physics state of every object reference whose body
	// decodes completely. Returns {reset, could not be decoded}.
	struct HavokResult
	{
		std::size_t reset = 0, failed = 0;
	};
	HavokResult ResetHavok(SaveFile& a_save, const TypeLookup& a_types = {}, bool a_dryRun = false);

	// ReSaver "Purify FormLists": removes null entries from form lists.
	struct PurifyResult
	{
		std::size_t entries = 0, forms = 0, failed = 0;
	};
	PurifyResult PurifyFormLists(SaveFile& a_save, bool a_dryRun = false, std::uint32_t a_onlyRefID = 0);  // 0: every list

	// ReSaver's change form content filter: terms separated by ";" must all match, alternatives
	// separated by "," need one match, "!" negates. A term is a path of field names separated by
	// "/" ending in a value, e.g. "EXTRADATA/Ownership" or "INITIAL/CELL/0000003C" or
	// "INVENTORY/ITEM/0001F4" (hex form IDs match as prefixes). Field names ignore case and counts.
	bool ContentMatches(const Node& a_root, const std::string& a_expression);
	std::size_t  NullEntries(const SaveFile& a_save, const ChangeForm& a_cf);  // null entries in a form list (0 if none / not a list)
}
