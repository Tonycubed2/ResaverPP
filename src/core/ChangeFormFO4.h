// ReSaver++ - Fallout 4 change form decoding: REFR, the reference part of ACHR (the player too) and NPC_.
// The layouts follow the game's own loaders in Fallout4.exe 1.11.240 (TESObjectREFR::LoadGame 0x4f5c50,
// Actor::LoadGame 0xc8abd0, ExtraDataList::LoadGame 0x294760, the inventory loader 0x34ee00,
// TESNPC::LoadGame 0x65bae0 / TESActorBase 0x644dd0; RVAs) and were checked byte for byte on real saves.
// Every part keeps the byte range it was read from, so an edit can replace exactly that range.
#pragma once
#include "Save.h"

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace ess
{
	class PluginDB;
}
namespace ess::fo4cf
{
	struct Range
	{
		std::size_t begin = 0, end = 0;  // [begin, end) in the decompressed body
		std::size_t size() const { return end - begin; }
	};

	struct Extra
	{
		std::uint8_t type = 0;
		Range        range;  // the type byte and its data
	};

	struct Stack  // one stack of an inventory item
	{
		std::vector<Extra> extras;  // the stack's own extra data (object mods, health, ...)
		std::int32_t       count = 0;
		std::uint16_t      flags = 0;
		Range              range;  // the extra list, count and flags
		Range              countRange;  // the i32 count alone
	};

	struct Item
	{
		RefID              item;
		std::uint32_t      formID = 0;
		std::int32_t       count = 0;  // sum over the stacks
		std::vector<Stack> stacks;
		Range              range;
	};

	struct Part
	{
		const char* name = "";  // initial, havok, actor prefix, form flags, base object, scale, extra data,
		                        // inventory, animation, actor
		Range       range;
	};

	struct Refr
	{
		bool        decoded = false;  // the reference part was read without an error
		bool        complete = false; // ... and, for a REFR, the whole body was read (an ACHR has its actor part left)
		std::string error;
		bool        actor = false;
		std::vector<Part> parts;

		// initial data (bits 1/2/3/25, or a created reference): cell or worldspace, position, rotation.
		// The 27 bytes are read as one block by the game; that they hold cell + 3 + 3 floats is the Skyrim
		// layout and matches the values seen (not traced further in the exe).
		bool          hasInitial = false;
		RefID         cell;
		float         pos[3] = {}, rot[3] = {};
		RefID         startCell;  // bit 3 / 25: the cell it started in (initial type 6)
		RefID         base;       // a created reference's base object (from its initial data), or bit 7
		bool          createdBase = false;  // base came from the created reference's initial data
		bool          hasScale = false;
		float         scale = 1.0f;
		std::uint32_t formFlags = 0;  // bit 0

		// bit 2 (havok moved): read with the initial data by the initial data loader (0xbf77b0), not by LoadGame:
		// u8 (the form version the blob was written with), vsval size, that many bytes (0xc10b00, blob kind 2).
		// A size of 0 stores nothing (the game writes it so itself for references with no physics state).
		bool          hasHavok = false;
		std::uint8_t  havokVersion = 0;
		std::uint32_t havokSize = 0;
		Range         havokRange;  // the u8, the vsval and the bytes

		std::vector<Extra> extras;
		bool               hasInventory = false;
		std::vector<Item>  inventory;
		Range              refrPart;  // the reference part as a whole (an ACHR's actor part follows it)
		// an ACHR: the pointer ids (+0x68, +0x70, +0x78 of the pathing reader) read in its reference part's package data;
		// the game keeps one table per Actor::LoadGame, so the actor part starts from these
		std::set<std::uint32_t> ids68, ids70, ids78;
	};

	struct Npc
	{
		bool        decoded = false;
		bool        complete = false;
		std::string error;
		std::vector<Part> parts;  // flags, ACBS, factions, spells, AI data, name, gender, skills, class, race,
		                          // face, body morphs, outfit, sleep outfit
		std::string name;         // bit 5
	};

	// ---- the actor part of an ACHR (after its reference part) ----
	struct ActiveEffect
	{
		RefID         item;            // the magic item (spell, potion, enchantment, ...)
		std::uint8_t  effectIndex = 0; // which of the item's effects
		std::uint32_t archetype = 0;   // the effect archetype the data was saved for
		Range         range;           // the whole entry
		Range         data;            // the effect's own data (ActiveEffect::LoadGame), skipped by size
		// the start of every class's data (ActiveEffect::LoadGame 0xb74e90 reads +0x78, +0x80, +0x7c, +0x84 first);
		// valid when the data has at least 16 bytes
		float         elapsed = 0, magnitude = 0, duration = 0;
		std::uint32_t flags = 0;
		// flag bits as ActiveEffect::Update (0xb75b10..) sets them: 0x10000 started (the class's Start ran: a value
		// modifier's strength is in the actor's saved modifiers), 0x20000 finished (Finish ran: taken off again), 0x8000
		// inactive (conditions false: finished), 0x40000 dispelled, 0x80 has conditions, 0x200 the magnitude is the
		// saved one (0xb740d0)
		bool          started() const { return (flags & 0x10000u) != 0 && (flags & 0x20000u) == 0; }
		// the effect's unique id (+0x8c), read by ActiveEffect::LoadGame (0xb75214) after the 16 bytes above, four refs
		// (+0x38 caster, +0x58 target, +0x70, +0x60: 3 bytes each), the hit effect list (vsval count, 0xc0fd30; its entries
		// have class data of their own) and a u32 (+0x88). Known only when that list is empty (one 0 byte), which it was
		// for every one of the ~3,000 effects of the 12 test saves. 0: no script handle was taken for it. With the actor it
		// makes the Papyrus handle of the effect's ActiveMagicEffect scripts (GameScript::HandlePolicy::GetHandleForObject
		// 0x109a4f0, type 0xA3: 2 << 48 | unique id << 32 | the target's form id)
		bool          uniqueKnown = false;
		std::uint16_t uniqueID = 0;
	};
	// The four actor values the game keeps outside the actor value storage (Actor +0x444 .. +0x468, 0xccbe80), each
	// saved by 0xced2e0 as u32 n and min(n, 3) f32 modifiers (the rest are 0): Health, ActionPoints, UnusedStamina, Rads
	constexpr std::uint32_t kVitalAV[4] = { 0x2D4, 0x2D5, 0x2D6, 0x2E1 };
	struct VitalMods
	{
		std::uint32_t count = 0;
		float         mod[3] = {};
		Range         range;  // the u32 and the floats
	};
	struct ActorValue
	{
		RefID         av;        // the actor value (AVIF); SPECIAL is 0x2C2 (Strength) .. 0x2C8 (Luck)
		std::uint32_t formID = 0;
		float         base = 0;
		Range         range;     // ref + f32
		Range         baseRange; // the f32 alone
	};
	struct ActorValueMod
	{
		RefID         av;
		std::uint32_t formID = 0;
		float         mod[3] = {};  // the three modifier slots: 0 permanent, 1 temporary, 2 damage (kModifierNames)
		Range         range;
	};
	struct Perk
	{
		RefID         perk;
		std::uint32_t formID = 0;
		std::uint8_t  rank = 0;
		Range         range;      // ref + u8
		Range         rankRange;  // the u8 alone
	};
	struct PerkRef  // the second perk list (0x986b40): a perk alone
	{
		RefID         perk;
		std::uint32_t formID = 0;
		Range         range;
	};
	struct PerkValue  // the third perk list: a perk and a u32
	{
		RefID         perk;
		std::uint32_t formID = 0;
		std::uint32_t value = 0;
		Range         range;
	};
	// The player's Pip-Boy quest log (PlayerCharacter::LoadGame 0xd6682a): the log entries shown, by quest stage
	struct QuestLogEntry
	{
		RefID         quest;
		std::uint32_t formID = 0;
		std::uint16_t stage = 0;  // the quest stage (looked up on the quest, 0x66c3e0)
		std::uint8_t  log = 0;    // the log entry within that stage (0x682fc0)
		Range         range;      // ref + u16 + u8
	};
	// The player's objectives (0xd66961, element reader 0x61e170)
	struct ObjectiveEntry
	{
		RefID         quest;
		std::uint32_t formID = 0;
		std::uint32_t index = 0;     // the objective index (looked up on the quest, 0x66a290)
		std::uint32_t instance = 0;  // u32 stored at +8
		std::uint32_t state = 0;     // u32 stored at +0xc
		Range         range;         // ref + 3 x u32
	};

	struct Actor
	{
		bool          decoded = false;  // read up to and including the actor values
		bool          tail = false;     // ... and the actor's own part to its end (perks included); for the
		                                // player the PlayerCharacter part follows at tailEnd
		std::string   error;
		std::size_t   stoppedAt = 0;    // where reading stopped (end of the actor values when decoded)
		std::uint32_t formID = 0;
		std::int32_t  processLevel = -1;  // 0 high .. 3 low, -1 no AI process
		Range         processRange;
		Range         effectsRange;     // end of the active effect list (begin 0 when there is none)
		std::vector<ActiveEffect>  effects;
		bool          hasEffectList = false;  // the middle-high process was saved (process level 0 or 1): the list exists
		Range         effectList;       // the list with its vsval count (AIProcess middle-high data, 0xb896c0)
		VitalMods     vitals[4];        // modifiers of kVitalAV (read before the actor values)
		Range                      valuesRange;  // the actor value storage (0xcedc80)
		std::vector<ActorValue>    values;       // base values
		std::vector<ActorValueMod> modifiers;

		// after the actor values (Actor::LoadGame from 0xc8b0d2)
		bool          hasController = false;  // the movement controller (0xdc8e40) was saved
		Range         controllerRange;
		bool          hasCombat = false;      // the combat controller (0x87c540) was saved
		Range         combatRange;
		bool          hasPerks = false;       // the perk lists (0x986b40) were saved
		Range         perksRange;             // the three lists (begin = the first vsval)
		Range         perkList;               // the first list with its vsval count
		std::vector<Perk>      perks;         // vsval n x (perk, u8 rank)
		std::vector<PerkRef>   perkRefs;      // vsval n x perk
		std::vector<PerkValue> perkValues;    // vsval n x (perk, u32)
		std::size_t   tailEnd = 0;            // end of Actor::LoadGame (an NPC's body ends here)

		// the player (form 0x14) only: the PlayerCharacter part after Actor::LoadGame (PlayerCharacter::LoadGame
		// 0xd65bd0, read to its end; see ChangeFormFO4Player.cpp)
		bool          player = false;         // the change form is the player's
		bool          playerPart = false;     // ... and its PlayerCharacter part was read to its end
		Range         playerRange;            // [tailEnd, end of PlayerCharacter::LoadGame)
		std::vector<Part> playerParts;        // the named pieces of that part, in body order (see PlayerPartNames)
		Range         questLogRange;          // the quest log with its vsval count
		std::vector<QuestLogEntry>  questLog;
		Range         objectivesRange;        // the objectives with their vsval count
		std::vector<ObjectiveEntry> objectives;
		Range         cameraRange;            // PlayerCamera::LoadGame (0x102aac0) with its 13 camera states
		Range         extraInventoryRange;    // the inventory of the reference at PlayerCharacter +0xd80 (0x4f6bb0
		                                      // -> 0x34ee00); empty (begin = end) for form versions 0x2e..0x30
		std::vector<Item> extraInventory;

		bool          complete = false;       // the whole body was read exactly (NPCs: Actor::LoadGame ends at the
		                                      // body's end; the player: PlayerCharacter::LoadGame does)
	};
	// Reads the actor part: the AI process (with its running packages' data), the actor values, the movement
	// controller and the actor's remaining fields with the perk lists (Actor::LoadGame); for the player also the
	// PlayerCharacter part after it (PlayerCharacter::LoadGame) to the body's end.
	// a_trace (tests): receives (position, kind) of every read.
	Actor DecodeActor(const SaveFile& a_save, const ChangeForm& a_cf, std::vector<std::pair<std::uint32_t, char>>* a_trace = nullptr);
	// Rewrites an actor value's saved base in place; the body is decoded again before the change is kept.
	std::string SetActorValueBase(SaveFile& a_save, ChangeForm& a_cf, std::uint32_t a_avif, float a_value);
	// The player's SPECIAL: 0 Strength .. 6 Luck.
	std::string SetPlayerSpecial(SaveFile& a_save, int a_index, float a_value);

	// Sets the saved rank of a perk the actor has (u8, rewritten in place). Returns "" or what went wrong (then the
	// change form is unchanged); the body is decoded again before the change is kept.
	std::string SetPerkRank(SaveFile& a_save, ChangeForm& a_cf, std::uint32_t a_perkFormID, std::uint8_t a_rank);
	// Adds a perk with a rank (or sets the rank when the actor has it) / removes it from the first perk list. The
	// list count is a vsval, so the body is rebuilt; it is decoded again before the change is kept.
	std::string AddPerk(SaveFile& a_save, ChangeForm& a_cf, std::uint32_t a_perkFormID, std::uint8_t a_rank);
	std::string RemovePerk(SaveFile& a_save, ChangeForm& a_cf, std::uint32_t a_perkFormID);

	// ---- removing active effects ----
	// What the plugins say about an effect (EffectSourceOf): its MGEF and the magic item it comes from. Needed only to undo
	// a started value modifier's strength.
	struct EffectSource
	{
		bool          known = false;      // the item and its effect were found in the plugins
		std::uint32_t mgef = 0;           // runtime form ids
		std::uint32_t mgefFlags = 0;      // MGEF DATA flags (0x2: recover, undone when it ends)
		std::uint32_t archetype = 0xFFFFFFFF;
		std::uint32_t actorValue = 0;     // AVIF form id (0: none)
		char          itemType[5] = {};   // SPEL, ENCH, ALCH, INGR, SCRL
		std::uint8_t  spellType = 0xFF;   // SPEL type (4 ability), ENCH enchant type (6), ALCH 7, INGR 8, SCRL 13
		std::uint8_t  castType = 0xFF;    // 0 constant effect
		bool          poison = false;     // ALCH
	};
	// What removing one effect undoes, by the rules of the game's own end of that effect (Finish), so that the actor is
	// as it would be had the effect ended:
	//  - not started, or already finished: nothing (its Start never ran or its Finish already did);
	//  - archetype 0 (ValueModifierEffect) / 34 (PeakValueModifierEffect), MGEF recover: Finish (0xba02d0 -> 0xba0150 ->
	//    0xba0400) takes the saved magnitude off the modifier slot its Start used: for the player, slot 0 when the item is
	//    an ability (spell type 4), a constant effect enchantment, or a potion that is not a poison and changes Health or a
	//    S.P.E.C.I.A.L. value (actor value type 1); otherwise slot 1. A modifier within 0.0001 of 0 becomes 0 (0xcc9b70).
	//    Without recover nothing is undone (0xba0130);
	//  - archetypes whose Finish does nothing to the actor: 1 Script (0xb96bc0 frees runtime objects), 2, 3, 9, 10, 15,
	//    16, 19, 27, 28, 29, 33, 35 (0xb77720, an empty function) and those without a class of their own (17, 26, 30, 36:
	//    a plain ActiveEffect, 0xb89b00);
	//  - anything else that is started: refused (its end would change the actor in ways not modelled here).
	struct EffectUndo
	{
		bool          ok = true;          // false: refused (why says why)
		bool          modifier = false;   // a modifier is changed
		std::uint32_t actorValue = 0;
		int           slot = -1;          // 0..2
		float         amount = 0;         // taken off
		std::string   why;
	};
	// The three modifier slots as the console's GetValueInfo prints them (Fallout4.exe 1.11.240, 0x5ee6e2: it asks for slot 1,
	// 0, 2 and prints them as "Temp", "Perm", "Damage").
	constexpr const char* kModifierNames[3] = { "permanent", "temporary", "damage" };
	// One actor value's saved modifiers, and how much of each the effects running on the actor account for (the sum of what
	// PlanEffectRemoval would take off). What is left over was put there by something else: for the
	// temporary one first of all the mods on worn armor and weapons (real saves: carry weight +10, Luck +2 from them, while the
	// permanent ones are exactly the effects' sums), else a script, a console command, or an effect that did not take its strength off. sure: false when a running effect could not be judged.
	struct StatModifier
	{
		std::uint32_t actorValue = 0;
		bool          vital = false;  // one of kVitalAV
		float         value[3] = {};
		float         effects[3] = {};
		bool          sure = true;
	};
	std::vector<StatModifier> StatModifiers(const Actor& a_actor, const std::vector<EffectSource>& a_sources);
	// The name of the actor values the game's own file defines and people ask for ("" for the others)
	const char* KnownActorValue(std::uint32_t a_avif);
	// Writes one modifier of an actor value the actor has modifiers saved for (the four vitals always). Everything else of the
	// actor must read back unchanged, or nothing is changed.
	std::string SetStatModifier(SaveFile& a_save, ChangeForm& a_cf, std::uint32_t a_avif, int a_slot, float a_value);
	EffectUndo PlanEffectRemoval(const Actor& a_actor, const ActiveEffect& a_effect, const EffectSource* a_source);
	// Removes these entries (indexes into DecodeActor().effects) from the actor's active effect list: the entries go, the
	// vsval count in front of them is rewritten, and each one's started value modifier is taken off its modifier
	// (PlanEffectRemoval; a_sources: one per effect of the actor, or empty when the plugins are not loaded). Refused
	// unless the whole body reads exactly (Actor::complete); the result is decoded again and must read exactly, with
	// the same parts before and after the list, before it is kept. a_changes: what was changed, one line each.
	//
	// The effects' Papyrus ActiveMagicEffect script instances (EffectScriptInstances) go with them, with their threads,
	// suspended stacks, queued calls and queued unbinds (ops::PurgeInstances, the Purge script code), so the save is what
	// the game writes after an effect ends. What the game does with such an instance when it is left (Fallout4.exe
	// 1.11.240, GameScript::HandlePolicy, vtable 0x25b8620): for a type 2 (active effect) handle IsHandleLoaded (0x109a2d0)
	// and IsHandleObjectAvailable (0x109a3d0) only ask whether the actor's form exists, ShouldAttemptToCleanHandle
	// (0x109a490) answers false, so the VM keeps the object; GetObjectForHandle (0x109aae0) looks for an effect of the
	// actor with that unique id and finds none, so the script has no effect, and no effect event reaches it. A new effect
	// on the actor takes the lowest unique id its current effects do not use (0xb76730), which can be the removed one's:
	// its scripts then get the same handle as the old instance. In the 12 test saves the game itself kept such an
	// instance only once (an actor whose effect list is saved, with no effect of that id): Save10 SynthCrippleMeleeScript
	// on 00190540. An instance is kept (and the reason added to a_changes) when another object still names it: a
	// variable of another instance, reference, array, struct or of a thread that is not removed (ops::ReferrersOutside).
	std::string RemoveActiveEffects(SaveFile& a_save, ChangeForm& a_cf, const std::vector<std::size_t>& a_indexes,
		const std::vector<EffectSource>& a_sources, std::vector<std::string>* a_changes = nullptr);
	// The Papyrus instances bound to an effect of this actor: handle type 2 (the instance's unknown2bits), the effect's
	// unique id (its unknown u16), the actor (its RefID). Empty when the unique id is not known or 0.
	std::vector<std::uint64_t> EffectScriptInstances(const SaveFile& a_save, std::uint32_t a_actor, const ActiveEffect& a_effect);

	// The effects (indexes) that come from one magic item (runtime form id) / from the plugin that defines the item
	// (SaveFile::pluginOf's name, any letter case).
	std::vector<std::size_t> EffectsFrom(const SaveFile& a_save, const Actor& a_actor, std::uint32_t a_item);
	std::vector<std::size_t> EffectsFromPlugin(const SaveFile& a_save, const Actor& a_actor, const std::string& a_plugin);

	// The source of every active effect of an actor (one per DecodeActor().effects entry).
	std::vector<EffectSource> EffectSources(const SaveFile& a_save, const Actor& a_actor, const PluginDB* a_db);

	// The body is decompressed here; a_cf must be a REFR / ACHR (Refr) or NPC_ (Npc) of a Fallout 4 save.
	Refr DecodeRefr(const SaveFile& a_save, const ChangeForm& a_cf);
	Refr DecodeRefr(const SaveFile& a_save, const ChangeForm& a_cf, const std::vector<std::uint8_t>& a_body);
	Npc  DecodeNpc(const SaveFile& a_save, const ChangeForm& a_cf);

	// Reset Havok for one REFR: the havok blob's size becomes 0 (its version byte stays), so the game stores no physics
	// state for it and places it at its initial data position. Only for a REFR whose body reads completely; the result
	// is decoded again before it is kept. Returns "" (also when the blob was already empty: a_changed false), else why not.
	std::string ClearHavok(const SaveFile& a_save, ChangeForm& a_cf, bool* a_changed = nullptr);

	// A form list (FLST, change form type 42 in Fallout 4). BGSListForm::LoadGame (0x5898f0): TESForm::LoadGame
	// (0x311980: bit 0, u32 + u16), then bit 31: u32 count and that many refs (the added forms); nothing else.
	struct FormList
	{
		bool                       complete = false;
		std::string                error;
		std::vector<std::uint32_t> raw;   // the refs as stored (0 = null)
		Range                      list;  // the count and the refs
	};
	FormList DecodeFormList(const SaveFile& a_save, const ChangeForm& a_cf);
	// Removes the null entries (ref 0) from a form list's added forms; decoded again before it is kept.
	// Returns "" (a_removed: entries removed), else why not (then the change form is unchanged).
	std::string PurifyFormList(const SaveFile& a_save, ChangeForm& a_cf, std::size_t* a_removed = nullptr);
	constexpr std::uint8_t kFlstType = 42;  // Fallout 4 numbering (Skyrim's FLST is 43)

	// The player's reference (ACHR 0x14).
	const ChangeForm* FindPlayer(const SaveFile& a_save);
	// Caps the player carries (item 0x0000000F in the player's inventory); -1 when the inventory cannot be read.
	std::int64_t PlayerCaps(const SaveFile& a_save);

	// Sets the caps the player carries: the first stack of item 0x0000000F gets a_count, the other caps stacks 0
	// (counts are rewritten in place, so nothing else moves). The body is decoded again afterwards and must give
	// a_count. Returns "" or what went wrong (then the save is unchanged).
	std::string SetPlayerCaps(SaveFile& a_save, std::int32_t a_count);

	// The player's level: the i16 level in the ACBS block (20 bytes, read raw into TESActorBaseData's actor data by
	// 0x30adf0) of the player's NPC_ change form (form 0x7, change flag 1). -1 when the save has no changed ACBS for
	// the player (the level is then the plugin's; the header's level is the one shown).
	int PlayerLevel(const SaveFile& a_save);
	// Sets the level in the ACBS block (in place) and the header's level. Refused when the save has no ACBS block.
	std::string SetPlayerLevel(SaveFile& a_save, int a_level);
	// The player's experience: the base of actor value 0x2C9 (Experience: index 13, form id 0x2BC + index, 0x6fd1e0).
	// -1 when it cannot be read or the player has no saved base for it.
	double      PlayerXP(const SaveFile& a_save);
	std::string SetPlayerXP(SaveFile& a_save, float a_xp);

	// What a change flag of a REFR / ACHR makes the game read (short text), or "" when it reads nothing itself.
	const char* RefrFlagMeaning(int a_bit, bool a_actor);

	struct Coverage
	{
		std::size_t refr = 0, refrComplete = 0, achr = 0, achrRefrPart = 0, achrValues = 0, achrTail = 0, achrComplete = 0, npc = 0, npcComplete = 0;
		std::vector<std::pair<std::string, std::size_t>> errors;  // most frequent first
	};
	Coverage Stats(const SaveFile& a_save);
}
