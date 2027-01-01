// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Quests: what a quest is (from its QUST record in the plugins: stages, journal entries, objectives,
// stage scripts and their properties) and where it stands in a save (its change form: quest flags,
// stages done, objective states).
#pragma once

#include "Save.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace ess::quests
{
	// ---- from the plugin -------------------------------------------------------------------------
	struct LogEntry
	{
		std::uint8_t  flags = 0;  // QSDT: 1 complete quest, 2 fail quest
		std::string   text;       // CNAM journal text
		std::uint32_t nextQuest = 0;
		bool          completes() const { return flags & 1; }
		bool          fails() const { return flags & 2; }
	};

	struct Stage
	{
		std::uint16_t         index = 0;
		std::uint8_t          flags = 0;  // INDX: 2 start-up stage, 4 shut-down stage
		std::vector<LogEntry> logs;
		bool                  completes() const;  // one of its journal entries completes the quest
		bool                  fails() const;
	};

	struct Fragment
	{
		std::uint16_t stage = 0;
		std::int32_t  logEntry = 0;
		std::string   script, function;  // e.g. QF_MQ101_0003372B, Fragment_12
	};

	struct Property
	{
		std::string                name;
		std::uint8_t               type = 0;  // 1 object, 2 string, 3 int, 4 float, 5 bool, 11-15 arrays
		std::uint32_t              form = 0;  // object: runtime form ID
		std::int16_t               alias = -1;
		std::string                text;      // string / number / bool as text
		std::vector<std::uint32_t> forms;     // object arrays
	};

	struct Objective
	{
		std::uint16_t             index = 0;
		std::string               text;     // NNAM
		std::vector<std::int32_t> targets;  // QSTA: the aliases its compass markers point at
	};

	// one condition (CTDA, 32 bytes; xEdit wbDefinitionsTES5 wbCTDA): enough to say what it tests
	struct Condition
	{
		std::uint8_t  type = 0;       // bits 5-7 the comparison (0 ==, 1 !=, 2 >, 3 >=, 4 <, 5 <=), 1 OR, 4 the value is a global
		float         value = 0.0f;   // the comparison value (or the global's form id in valueGlobal)
		std::uint32_t valueGlobal = 0;
		std::uint16_t function = 0;   // condition function index
		std::uint32_t param1 = 0, param2 = 0;  // raw; a form parameter already made a runtime id (paramForm1/2 true)
		bool          paramForm1 = false, paramForm2 = false;
		std::uint32_t runOn = 0;      // 0 subject, 1 target, 2 reference, 3 combat target, 4 linked ref, 5 quest alias, 6 package data, 7 event data
		std::uint32_t reference = 0;  // run on 2: the reference
		std::int32_t  param3 = -1;    // run on 5: the alias
	};

	// a quest alias as the plugin defines it (xEdit wbDefinitionsTES5 QUST "Aliases": ALST reference alias / ALLS location
	// alias; Fallout 4 also ALCS reference collection), what fills it and what it gives
	struct AliasDef
	{
		std::uint32_t id = 0;
		char          kind = 'R';  // R reference (ALST), L location (ALLS), C reference collection (ALCS)
		std::string   name;        // ALID
		std::uint32_t flags = 0;   // FNAM: 1 reserves, 2 optional, 4 quest object, 8 allow reuse, 0x10 allow dead, 0x20 in loaded
		                           // area, 0x40 essential, 0x80 allow disabled, 0x100 stores text, 0x200 allow reserved, 0x400
		                           // protected, 0x800 no fill type, 0x1000 allow destroyed, 0x2000 closest, 0x4000 uses stored
		                           // text, 0x8000 initially disabled, 0x10000 allow cleared, 0x20000 clear names when removed
		std::int32_t  forceInto = -1;          // ALFI
		std::uint32_t specificLocation = 0;    // ALFL
		std::uint32_t forcedRef = 0;           // ALFR
		std::uint32_t uniqueActor = 0;         // ALUA
		std::int32_t  locationAlias = -1;      // ALFA (location alias reference / reference alias location)
		std::uint32_t locKeyword = 0;          // KNAM
		std::uint32_t locRefType = 0;          // ALRT
		std::uint32_t extQuest = 0;            // ALEQ
		std::int32_t  extAlias = -1;           // ALEA
		std::uint32_t createObject = 0;        // ALCO
		std::int16_t  createAlias = -1;        // ALCA alias
		bool          createIn = false;        // ALCA create: 0x8000 in (the alias's inventory), else at
		std::int32_t  createLevel = -1;        // ALCL: 0 easy, 1 medium, 2 hard, 3 very hard, 4 none
		std::int32_t  nearAlias = -1;          // ALNA (find matching reference near alias)
		std::uint32_t nearType = 0;            // ALNT: 0 linked from, 1 linked ref
		std::string   fromEvent;               // ALFE (find matching reference from a Story Manager event)
		std::uint32_t displayName = 0;         // ALDN (MESG)
		std::uint32_t maxInitialFill = 0;      // Fallout 4 ALCS collection: ALMI
		std::vector<Condition>                             conditions;  // CTDA
		std::vector<std::pair<std::uint32_t, std::int32_t>> items;      // CNTO: the alias's inventory (item, count)
		std::vector<std::uint32_t> keywords, spells, factions, packages;  // KWDA, ALSP, ALFC, ALPC
		std::vector<std::string>   scripts;     // its scripts (VMAD alias section)
		std::vector<Property>      scriptProps; // their properties
		std::string fillType() const;  // "forced reference", "unique actor", "created reference", ...
	};

	struct QuestDef
	{
		std::string            edid, name;
		std::uint16_t          flags = 0;  // DNAM: 0x8 allow repeated stages, 0x100 run once
		std::uint8_t           priority = 0, type = 0;
		std::uint32_t          event = 0;  // Skyrim ENAM: the Story Manager event that starts it ('CLOC', 'SCPT'...), 0 none
		std::vector<Stage>     stages;
		std::vector<Objective> objectives;
		std::string            fragmentScript;   // the quest's stage-fragment script
		std::vector<Fragment>  fragments;
		std::vector<Property>  properties;       // of the fragment script (what its fragments use)
		std::vector<std::string> scripts;        // every script attached to the quest
		std::uint16_t          plugin = 0;       // index into PluginDB::plugins() (last override)
		std::unordered_map<std::uint32_t, std::string> aliases;  // alias id (ALST / ALLS / ALCS) -> name (ALID)
		std::vector<AliasDef>  aliasDefs;        // the aliases in the plugin's order, with their fill and items
		std::vector<std::uint16_t> definedIn;    // every plugin (index into PluginDB::plugins()) with this record, load order
		std::string            description;      // NNAM after the aliases (Skyrim: the quest's description; rarely set)
		const AliasDef* alias(std::int32_t a_id) const;
		std::vector<AliasDef>  vmadAliases;      // (while reading: the alias scripts from the VMAD, merged into aliasDefs)

		// started by the Story Manager (a radiant quest) or allowed to repeat its stages: such quests are stopped and
		// started again by the game or their mod, so a stopped one is normal and closing it out can break the next run
		bool            storyManager() const { return event != 0; }
		bool            repeatedStages() const { return flags & 0x8; }
		bool            runOnce() const { return flags & 0x100; }
		std::string     eventText() const;  // "CLOC" (empty when none)

		const Stage*    stage(std::uint16_t a_index) const;
		const Fragment* fragmentFor(std::uint16_t a_stage) const;
		// the stages whose journal entry completes the quest, lowest first
		std::vector<std::uint16_t> completionStages() const;
	};

	using ToRuntime = std::function<bool(std::uint32_t a_raw, std::uint32_t& a_out)>;
	// Reads one CTDA (Skyrim's layout, 32 bytes; Fallout 4's is the same for these fields). a_isFormParam(function, n): the
	// parameter n (1 or 2) of that function is a form (ConditionFunctions.h).
	Condition ReadCondition(const std::uint8_t* a_data, std::size_t a_size, const ToRuntime& a_toRuntime, bool a_fo4);
	// the condition function's name ("GetIsID"), "" when unknown
	const char* ConditionFunctionName(std::uint16_t a_index, bool a_fo4 = false);
	// Reads the VMAD of a QUST record (scripts, their properties, the stage fragments). False if it
	// cannot be read; whatever was read before the problem is kept.
	bool ParseQuestVMAD(const std::uint8_t* a_data, std::size_t a_size, const ToRuntime& a_toRuntime, QuestDef& a_out);
	// A SCEN record's VMAD (Skyrim; xEdit wbScriptFragmentsScene, checked on every scene of Skyrim.esm): what runs at the
	// scene's begin and end and when a phase begins or ends. Scenes move their quest on there.
	struct SceneFragment
	{
		enum class When : std::uint8_t
		{
			kSceneBegins,
			kSceneEnds,
			kPhaseBegins,
			kPhaseEnds
		} when = When::kSceneBegins;
		std::uint32_t phase = 0;  // from 0
		std::string   script, function;
	};
	bool ParseSceneVMAD(const std::uint8_t* a_data, std::size_t a_size, const ToRuntime& a_toRuntime, std::vector<SceneFragment>& a_out, std::vector<Property>& a_properties);
	// The same for Fallout 4's QUST VMAD (xEdit wbVMADFragmentedQUST: structs, the fragment script's own properties,
	// fragments keyed by stage and stage index)
	bool ParseQuestVMADFO4(const std::uint8_t* a_data, std::size_t a_size, const ToRuntime& a_toRuntime, QuestDef& a_out);

	// ---- what a stage script does -----------------------------------------------------------------
	// The lines of one function ("Fragment_12") in a decompiled script, without its Function/EndFunction.
	std::vector<std::string> FunctionBody(const std::vector<std::string>& a_source, const std::string& a_function);

	struct Effect
	{
		enum class Kind
		{
			kReward,    // AddItem, AddPerk, AddSpell, AddShout, TeachWord, ModActorValue...
			kQuest,     // starts, stops, completes or sets the stage of a quest
			kOther      // calls into other scripts
		} kind = Kind::kOther;
		std::string line;  // the source line, trimmed
	};
	// Lines of a stage script worth telling the player about. Rewards may also be given by other
	// scripts the stage calls; those calls are listed as kOther.
	std::vector<Effect> ScanEffects(const std::vector<std::string>& a_body);

	// Quests that lead into a_target: a journal entry names it as the next quest, or a completion
	// stage script starts it / sets its stage (through a property that is the quest). a_bodies gives the
	// script lines of a quest's completion stages (empty if unknown).
	using StageBodies = std::function<std::vector<std::pair<std::uint16_t, std::vector<std::string>>>(std::uint32_t a_quest)>;
	std::vector<std::uint32_t> LeadsInto(std::uint32_t a_target, const std::unordered_map<std::uint32_t, QuestDef>& a_defs, const StageBodies& a_bodies);

	// ---- from the save ---------------------------------------------------------------------------
	struct ObjectiveState
	{
		std::int32_t  index = 0;
		std::int32_t  state = 0;     // 0 dormant, 1 shown, 2 completed, 3 completed + shown, 4 failed, 5 failed + shown
		std::uint32_t instance = 0;  // journal entries: the quest instance (run) the entry belongs to
	};

	struct QuestState
	{
		std::uint32_t                                  formID = 0;
		bool                                           hasFlags = false;
		std::uint16_t                                  flags = 0;  // 1 running, 2 completed, 0x40 failed, 0x800 active
		std::vector<std::pair<std::int16_t, bool>>     stages;     // stage, done
		std::vector<ObjectiveState>                    objectives;
		bool                                           decoded = false;
		// what the player's journal lists for this quest (the journal itself, read from the player's record;
		// journalKnown false when the save's journal list could not be found)
		std::vector<ObjectiveState>                    journal;
		bool                                           journalKnown = false;
		// Fallout 4: the quest's log entries the Pip-Boy shows (stage, log entry index within the stage), from the
		// player's quest log (PlayerCharacter::questLog)
		std::vector<std::pair<std::uint16_t, std::uint8_t>> logShown;
		// the quest's current instance (TESQuest+0x50 currentInstanceID): saved first in CHANGE_QUEST_INSTANCES (change
		// flag 27, SkyrimSE.exe 1.6.1170 TESQuest::SaveGame 0x3cadec); without that flag the game keeps its default 0
		std::uint32_t currentInstance = 0;

		bool          inJournal() const;  // the journal shows one of its objectives
		// Objectives the Journal shows under the quest's in-progress entry although the quest is not running (stopped
		// without being completed): the "leftovers" a save check can point at. What the Journal shows was checked in
		// SkyrimSE.exe 1.6.1170 (quest list 0x989f90, entry 0x98b270): an entry of the player's list is shown when its
		// state is 1, 3 or 5 (a Miscellaneous quest, type 6: only 1); it is under Completed when the quest is completed
		// OR the entry belongs to an earlier run (its instance is not the quest's current instance). So completed
		// quests and earlier runs of a repeatable / radiant quest (stopped and started again) are the journal working
		// as designed and are not counted. a_type: the quest's type from its plugin (DNAM), -1 when unknown.
		std::size_t   leftoverObjectives(int a_type = -1) const;
		// the journal lists this quest under Completed only through entries of earlier runs (a repeated quest)
		bool          earlierRunsOnly() const;

		bool          running() const { return hasFlags && (flags & 1); }
		bool          completed() const { return hasFlags && (flags & 2); }
		bool          failed() const { return hasFlags && (flags & 0x40); }
		std::int32_t  highestDoneStage() const;  // -1 if none
		std::size_t   shownObjectives() const;   // objectives the journal shows (states 1, 3, 5): from the journal when known
		const char*   statusText() const;
	};

	// The player's journal: every quest objective the journal lists, as saved in the player's record
	// (ACHR 00000014): a count, then per objective the quest (RefID), the objective index, the quest
	// instance and the state. Skyrim: the list is found by its shape (the player's record is not decoded field
	// by field); a_found tells whether it was found. Entries of quests that no longer run stay listed: when the save
	// is loaded the game only drops entries whose quest or objective it cannot find (SkyrimSE.exe 1.6.1170
	// PlayerCharacter::LoadGame 0x73c6ca: each entry read by 0x38ac20, removed when 0x38ace0, objective != null, fails).
	struct JournalEntry
	{
		std::uint32_t quest = 0, index = 0, instance = 0, state = 0;
	};
	// Fallout 4: the same list (PlayerCharacter::objectives, the Pip-Boy's objectives), from fo4cf::DecodeActor when the
	// player reads completely (else found by shape) where the game reads it:
	// right after the player's quest log, both written by PlayerCharacter::LoadGame (Fallout4.exe 1.11.240: the quest
	// log at RVA 0xD6682A, a vsval count of { quest RefID, stage u16, log entry u8 }; the objectives at 0xD66961, a
	// vsval count of { quest RefID, objective index u32, instance u32, state u32 }, element reader 0x61E170).
	std::vector<JournalEntry> ReadJournal(const SaveFile& a_save, bool* a_found = nullptr);

	// Skyrim: the journal entries the game dropped from the player's list when it was full (it holds at most
	// iMaxQuestObjectives entries, 3000 unless a mod raises it, and drops the oldest quest's entries to make room): every
	// objective whose state the quest's own saved data has (not dormant) without an entry for the quest's current run.
	std::vector<JournalEntry> LostJournalEntries(const SaveFile& a_save, const std::vector<QuestState>& a_states);
	// Puts them back at the front of the list (the oldest end), as the game keeps them. Returns how many entries were
	// added (0: none, or the list was not found). Unless the game's limit is raised, it drops them again at the next new
	// objective, one quest at a time.
	std::size_t RestoreLostJournal(SaveFile& a_save);
	// (tests) drops the front quest's entries from the list, as the game does when the list is full; returns how many
	std::size_t DropJournalFrontQuest(SaveFile& a_save);

	// Fallout 4: the player's quest log, the log entries the Pip-Boy shows (empty for Skyrim)
	struct LogShown
	{
		std::uint32_t quest = 0;
		std::uint16_t stage = 0;
		std::uint8_t  log = 0;
	};
	std::vector<LogShown> ReadQuestLog(const SaveFile& a_save, bool* a_found = nullptr);

	// Every quest with saved state in the save (its QUST change form), in change form order, with what
	// the journal lists for it (quests only in the journal are added at the end).
	std::vector<QuestState> ReadStates(const SaveFile& a_save);

	// A quest that is meant to stop and start again: started by the Story Manager (radiant, ENAM), allowed to repeat its
	// stages (DNAM 0x8), or the journal already lists objectives of an earlier run of it. a_why gets the reason
	// ("started by the Story Manager (CLOC)"...). a_q or a_def may be null.
	bool QuestRepeats(const QuestState* a_q, const QuestDef* a_def, std::string* a_why = nullptr);

	// Stopped (not running, not completed) quests the Journal still shows as in progress (leftoverObjectives). Those
	// that repeat (QuestRepeats) are marked: for them it is normal, their next run moves the old entries to Completed.
	struct JournalLeftover
	{
		std::uint32_t quest = 0;
		std::size_t   objectives = 0;
		bool          repeats = false;
		std::string   why;  // why it repeats
	};
	using DefOf = std::function<const QuestDef*(std::uint32_t)>;
	std::vector<JournalLeftover> JournalLeftovers(const std::vector<QuestState>& a_states, const DefOf& a_defOf);
	const char*             ObjectiveStateText(std::int32_t a_state);
}
