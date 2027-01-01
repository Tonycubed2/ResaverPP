// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// quest_info ("Ask the AI" tool and resaverpp-cli --quest-info): everything the player's own plugins say about one quest,
// as plain text for the AI: its record (type, flags, Story Manager event, the plugins that define it), every stage with its
// flags, journal text and what its stage script does, every objective with the aliases it points at, every alias with what
// fills it and what it gives, and the items the quest involves. Read from the plugins the save (or a folder) uses, so it
// covers vanilla and modded quests exactly as that game has them. With a save: where the quest stands in it.
#pragma once

#include "PluginDB.h"
#include "Quests.h"
#include "ScriptSources.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ess
{
	class SaveFile;
}

namespace ess::questinfo
{
	// Quests matching the text, best first: a hex form id, then an exact editor id or name, then editor ids / names
	// containing the text (case-insensitive; every word of the text must be in it).
	std::vector<std::uint32_t> Find(const PluginDB& a_db, const std::string& a_text, std::size_t a_max = 25);

	// the quest's filled aliases in a save (QUST change form QUEST_RUN_DATA: alias id -> reference); a_found false when
	// the save has no run data for it (Skyrim saves only)
	std::vector<std::pair<std::int32_t, std::uint32_t>> AliasFills(const SaveFile& a_save, std::uint32_t a_quest, bool* a_found = nullptr);

	struct Options
	{
		const ScriptSources* sources = nullptr;  // where the stage script (.pex) is found; null: stage scripts not read
		const SaveFile*      save = nullptr;     // the save: the quest's state in it
		bool                 fo4 = false;
		bool                 fullScripts = false;  // every line of each stage script, not only a summary
		bool                 detail = false;       // aliases with conditions, spells, factions, packages, keywords, scripts
		// inside the running game (ReSaverHelper): a script's .pex ("QF_MS13_0001F7A3") through the game's own files, the name
		// of a form the plugins' names do not cover (a placed reference), and where the quest stands now, instead of the save
		std::function<std::vector<std::uint8_t>(const std::string&)> readPex;
		std::function<std::string(std::uint32_t)>                    formName;
		std::function<std::string(std::uint32_t)>                    now;
		int                  stage = -1;           // only this stage (with every line of its script)
	};

	// The whole description of one quest (empty when the plugins do not have it).
	std::string Describe(const PluginDB& a_db, std::uint32_t a_quest, const Options& a_opt);

	// Who says this? Dialogue lines matching a subtitle (punctuation and small reading mistakes do not matter), the best first:
	// the quest, and for a scene's line the scene, its phase and the actor. Needs PluginDB::loadLines.
	std::string FindLine(const PluginDB& a_db, const std::string& a_text, std::size_t a_max = 12);

	// Find, then Describe the one quest found (or list the quests found when several match and none is exact).
	std::string Answer(const PluginDB& a_db, const std::string& a_text, const Options& a_opt);

	// item record types counted as "items involved"
	bool IsItemType(const std::string& a_type);
}
