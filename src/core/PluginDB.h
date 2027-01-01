// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Reads the plugins (.esm/.esp/.esl) a save uses, so forms can be shown by editor ID and name
// (ReSaver's "Parse ESP/ESMs"). Only what is needed for naming is kept: editor ID, display
// name, record type, and the base object of placed references the save mentions.
#pragma once

#include <memory>
#include <cctype>
#include <set>

#include "Quests.h"
#include "ScriptSources.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <optional>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ess
{
	class PluginDB
	{
	public:
		struct Input
		{
			std::vector<std::string>          full, lite;  // the save's plugin lists (load order)
			std::unordered_set<std::uint32_t> wantedRefs;  // runtime form IDs of placed references to keep
			std::shared_ptr<const std::unordered_set<std::uint32_t>> wantedShared;  // or these when set (worked out already)
			const std::unordered_set<std::uint32_t>& wanted() const { return wantedShared ? *wantedShared : wantedRefs; }
			ScriptSources                     sources;     // where the plugin and strings files are
			std::shared_ptr<const ScriptSources> shared;   // or this one when set (the window's, not copied)
			const ScriptSources&              src() const { return shared ? *shared : sources; }
			std::string                       language = "english";  // Fallout 4: "en" (Fallout4_en.strings)
			// Starfield (PluginDBSF.cpp): the plugins are looked up in sfDataDirs (the game's Data folder first, then
			// Documents\My Games\Starfield\Data), strings files loose in their Strings folders or in their .ba2 archives;
			// medium plugins (FD:xx) come from medium; language "en"
			bool                               sf = false;
			std::vector<std::string>           medium;
			std::vector<std::filesystem::path> sfDataDirs;
			// only the first bytes of a compressed record are unpacked (its names are at the start; see PluginDBSF.cpp)
			std::size_t                        sfPrefix = 64 * 1024;
			// ReSaverHelper (version 32) reads the plugins inside the running game: only the record groups quest_info and
			// find_form need (no cells, worldspaces, dialogue, meshes), and the files through the game itself
			bool                              questsOnly = false;
			std::function<std::optional<std::filesystem::path>(const std::string&)> findPlugin;  // else sources.pluginPath
			std::function<std::vector<std::uint8_t>(const std::string&)>            readAsset;   // "strings\skyrim_english.strings"; else sources.stringsFiles
			bool                              fo4 = false;  // Fallout 4 plugins: names, editor IDs, quests (QUST in
			                                                // Fallout 4's layout) and the magic effect / spell data
			                                                // (MGEF, SPEL, ENCH, ALCH, INGR effects)
		};

		struct Progress
		{
			std::atomic<std::size_t> done{ 0 }, total{ 0 };
			std::atomic<bool>        cancel{ false };
			std::mutex               m;
			std::string              current;  // guarded by m
		};

		struct Form
		{
			std::uint32_t edid = UINT32_MAX;  // offsets into the string pool
			std::uint32_t name = UINT32_MAX;
			std::uint32_t base = 0;           // NAME of a placed reference (runtime form ID)
			std::uint16_t plugin = 0;         // index into plugins(): last plugin that defines it
			char          type[4]{};
			std::uint8_t  spellType = 0xFF;   // SPEL: 0 spell, 1 disease, 2 power, 3 lesser power, 4 ability, 5 poison,
			                                  // 10 addiction, 11 voice... (0xFF: not read). Fallout 4 also: ENCH its
			                                  // enchant type (ENIT +0x14: 6 enchantment), ALCH 7
			std::uint8_t  castType = 0xFF;    // Fallout 4 SPEL (SPIT +0x10) / ENCH (ENIT +8): 0 constant effect, 1 fire
			                                  // and forget, ...; ALCH 1
			bool          poison = false;     // Fallout 4 ALCH: ENIT flags (+4) bit 0x20000
			// ARMO: the biped slots it takes, the first u32 of BOD2 (Skyrim SE and Fallout 4) or BODT (Skyrim LE-format
			// records; xEdit tes5 / wbDefinitionsFO4 "First Person Flags": bit 0 = slot 30 ...). 0 when not read.
			std::uint32_t bipedSlots = 0;
			bool          hasBiped = false;
			// ARMO / WEAP: its enchantment (EITM, runtime form id; 0 none)
			std::uint32_t enchantment = 0;
		};

		// Reads every plugin of the save that can be found. Safe to call on a worker thread.
		void load(const Input& a_in, Progress& a_progress);

		bool                     loaded() const { return !_forms.empty(); }
		std::size_t              size() const { return _forms.size(); }
		const Form*              find(std::uint32_t a_formID) const;
		std::string              edid(const Form& f) const { return str(f.edid); }
		std::string              name(const Form& f) const { return str(f.name); }
		std::string              type(const Form& f) const { return std::string(f.type, 4); }
		const std::string&       pluginName(const Form& f) const { return _plugins[f.plugin]; }
		const std::vector<std::string>& plugins() const { return _plugins; }

		// "EditorID 'Name' [TYPE]" (whatever is known), empty if the form is unknown.
		std::string describe(std::uint32_t a_formID) const;
		// Forms whose editor ID or name contains the text (case-insensitive). Exact hex form IDs
		// match too.
		std::vector<std::uint32_t> search(const std::string& a_text, std::size_t a_max) const;
		// Every form of one record type ("SPEL"), as the last plugin that defines it has it.
		std::vector<std::uint32_t> ofType(const std::string& a_type) const;

		// QUST records (the last override of each), with stages, journal entries, objectives and
		// stage scripts: what the Quests view shows
		const quests::QuestDef* quest(std::uint32_t a_formID) const
		{
			auto it = _quests.find(a_formID);
			return it == _quests.end() ? nullptr : &it->second;
		}
		const std::unordered_map<std::uint32_t, quests::QuestDef>& questDefs() const { return _quests; }

		// SCEN records, as the last plugin that defines them has them (Skyrim: xEdit wbDefinitionsTES5; checked on Skyrim.esm)
		struct SceneAction
		{
			std::uint16_t type = 0;  // 0 dialogue, 1 package, 2 timer
			std::int32_t  actor = -1;
			std::uint32_t start = 0, end = 0;  // phases, from 0
			std::uint32_t topic = 0;           // dialogue: DIAL
			std::vector<std::uint32_t> packages;
			float         seconds = 0;         // timer
			bool          gotStart = false;    // (while reading)
		};
		struct SceneDef
		{
			std::uint32_t            id = 0, quest = 0, flags = 0;
			std::string              edid;
			struct Phase
			{
				std::string name;  // often empty
				std::vector<quests::Condition> start, done;  // what it needs to begin, and what it waits for to end
			};
			std::vector<Phase>       phases;
			std::vector<std::uint32_t> actors;  // alias ids
			std::vector<SceneAction> actions;
			std::vector<quests::SceneFragment> fragments;
			std::vector<quests::Property>      properties;  // of their script
		};
		const std::unordered_map<std::uint32_t, SceneDef>& scenes() const { return _scenes; }
		std::vector<const SceneDef*> scenesOf(std::uint32_t a_quest) const;  // by form id

		// What people say: the responses (INFO NAM1) of every dialogue topic (DIAL), as the last plugin that has each INFO has it.
		// Read by loadLines (Skyrim), after load. Scene actions name their topic, so a subtitle leads to its scene and phase.
		struct Topic
		{
			std::uint32_t quest = 0;  // QNAM
			std::string   edid;
			std::vector<std::pair<std::uint32_t, std::vector<std::string>>> infos;  // INFO id, its texts
		};
		void         loadLines(const Input& a_in, Progress& a_progress);
		bool         linesLoaded() const { return _linesLoaded; }
		const Topic* topic(std::uint32_t a_formID) const
		{
			const auto it = _topics.find(a_formID);
			return it == _topics.end() ? nullptr : &it->second;
		}
		const std::unordered_map<std::uint32_t, Topic>& topics() const { return _topics; }

		// Magic effects (MGEF DATA) and the effects of spells, enchantments, potions, ingredients and scrolls
		// (EFID + EFIT), as the last plugin that defines them has them: what an active effect does.
		struct MagicEffectDef
		{
			std::uint32_t flags = 0;
			std::uint32_t archetype = 0xFFFFFFFF;  // 0 value modifier, 34 peak value modifier, ...
			std::int32_t  actorValue = -1;         // primary actor value
		};
		struct EffectItem
		{
			std::uint32_t effect = 0;  // MGEF runtime form ID
			float         magnitude = 0.0f;
			std::uint32_t area = 0, duration = 0;
		};
		const MagicEffectDef* magicEffect(std::uint32_t a_formID) const
		{
			auto it = _mgef.find(a_formID);
			return it == _mgef.end() ? nullptr : &it->second;
		}
		const std::vector<EffectItem>* effects(std::uint32_t a_formID) const
		{
			auto it = _effects.find(a_formID);
			return it == _effects.end() ? nullptr : &it->second;
		}

		// GLOB records: the value a new game starts with (FLTV of the last plugin that defines it)
		bool globalValue(std::uint32_t a_formID, float& a_value) const
		{
			const auto it = _globals.find(a_formID);
			if (it == _globals.end()) {
				return false;
			}
			a_value = it->second;
			return true;
		}

		// CELL records, as the last plugin in load order that overrides each has them (a deleted override removes the cell).
		// The game's TESObjectCELL keeps DATA in +0x40 (bit 0: interior, Fallout4.exe 1.11.240 0x4c28d1; ResetInterior's
		// 0x4c9330 tests it) and XCLC's x / y in its exterior data (0x4c2ac9); the worldspace is the one whose World Children
		// group (group type 1) holds the record.
		struct CellDef
		{
			std::uint16_t flags = 0;          // DATA (bit 0: interior)
			bool          hasData = false;
			bool          hasGrid = false;    // XCLC read
			std::int32_t  x = 0, y = 0;       // XCLC
			std::uint32_t worldspace = 0;     // runtime form id of the WRLD holding it (0: not in a worldspace's group)
			bool          persistent = false; // record flag 0x400 in a worldspace: the worldspace's persistent cell
			std::uint16_t plugin = 0;         // index into plugins(): the last plugin that overrides it
			bool          interior() const { return hasData && (flags & 1); }
		};
		const CellDef* cell(std::uint32_t a_formID) const
		{
			auto it = _cells.find(a_formID);
			return it == _cells.end() ? nullptr : &it->second;
		}
		// the exterior cell at a grid position of a worldspace (not its persistent cell); 0 when no plugin has one
		std::uint32_t cellAt(std::uint32_t a_worldspace, std::int32_t a_x, std::int32_t a_y) const;
		std::size_t   cellCount() const { return _cells.size(); }

		std::vector<std::string> missing;  // plugins of the save whose file was not found
		// True only for a plugin that was found and read to the end (not missing, no read error): only then does
		// "the form is not in it" mean the plugin really no longer has the form. a_plugin: any letter case.
		bool wasRead(const std::string& a_plugin) const
		{
			std::string l = a_plugin;
			for (auto& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			return _readOk.contains(l);
		}
		std::vector<std::string> errors;
		std::size_t              pluginsRead = 0, recordsRead = 0;
		// Starfield: form ids in the plugins that name no plugin of the load order (should be 0: a check that the
		// master / light / medium index rules read every id right), overrides of forms no earlier plugin defines, and the
		// time spent (ms), split in reading the strings files and the plugins
		std::size_t              sfUnresolved = 0, sfOrphanOverrides = 0, sfStringsFiles = 0, sfArchivesRead = 0;
		std::uint64_t            sfBytes = 0;
		double                   sfMsStrings = 0, sfMsPlugins = 0, sfMsInflate = 0;
		std::size_t              sfInflated = 0;  // compressed records read
		std::vector<std::string> sfSamples;  // the first of those ids (for the log)
		bool                     starfield() const { return _sf; }

	private:
		void loadStarfield(const Input& a_in, Progress& a_progress);
		bool _sf = false;
		std::set<std::string> _readOk;  // lower-case names of the plugins read completely
		std::string str(std::uint32_t off) const { return off == UINT32_MAX ? std::string() : std::string(_pool.data() + off); }
		std::uint32_t addString(const std::string& s);

		std::unordered_map<std::uint32_t, Form> _forms;
		std::unordered_map<std::uint32_t, CellDef> _cells;
		std::unordered_map<std::uint64_t, std::uint32_t> _cellAt;  // (worldspace, x, y) key -> cell
		std::unordered_map<std::uint32_t, quests::QuestDef> _quests;
		std::unordered_map<std::uint32_t, SceneDef>         _scenes;
		std::unordered_map<std::uint32_t, Topic>            _topics;
		bool                                                _linesLoaded = false;
		std::unordered_set<std::uint32_t>                   _questRefs;  // ALFR targets (kept although the save does not name them)
		std::unordered_map<std::uint32_t, MagicEffectDef>   _mgef;
		std::unordered_map<std::uint32_t, float>            _globals;  // GLOB FLTV
		std::unordered_map<std::uint32_t, std::vector<EffectItem>> _effects;
		std::vector<char>                       _pool;
		std::vector<std::string>                _plugins;
	};

	class SaveFile;
	// Fills Input::full/lite/wantedRefs from a save (every form the save refers to).
	void PrepareInput(const SaveFile& a_save, PluginDB::Input& a_in);

	// A .strings file (u32 count, u32 data size, count x (id, offset), zero-terminated texts): id -> text as stored
	std::unordered_map<std::uint32_t, std::string> ReadStringsTable(const std::vector<std::uint8_t>& a_data);

	// Starfield: the plugins the game itself ships and always loads (the save marks every other file as a Creation:
	// FORMAT "isCreation = !IsBaseGameFile"; these 14 are the ones with 0 in Tony's and another player's saves, 1.16.244), lowercase
	const std::vector<std::string>& StarfieldBaseFiles();
	bool IsStarfieldBaseFile(const std::string& a_lower);

	// Text from a plugin or strings file: kept if valid UTF-8, otherwise read as Windows-1252.
	std::string GameTextToUtf8(const std::string& a_text);
}
