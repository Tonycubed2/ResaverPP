// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// (132) What kind of mod each plugin is (combat, lighting, castles...), for the save gallery's smart filter
// (about:combat, "mods about lighting"). Where it comes from, best first:
//  1. the user's own tag (right-click a plugin in the filter builder), kept in resaverpp-topics.json beside resaverpp.ini;
//  2. Mod Organizer 2: the mod folder that provides the plugin (the profile's enabled mods, modlist.txt, highest priority
//     first) and its meta.ini. nexusCategory= is the mod's Nexus category id; the instance's nexuscatmap.dat (MO2 2.5+:
//     "mo2 id|name|nexus id") or categories.dat (older MO2: "id|name|nexus ids|parent") gives its name ("Combat").
//     meta.ini's category= holds MO2's own ids. MO2 2.5 renumbers its categories when it fetches them from Nexus, and
//     the meta.ini files written before keep the old numbers (checked in Tony's setup: Vilja in Skyrim's category=28 is
//     "Stealth" in today's categories.dat, the Unofficial High Definition Audio Project's 38 is "Locations - Vanilla").
//     So category= is used only with the old categories.dat format, which has no such renumbering (its nexus id column
//     still matches);
//  3. otherwise (and for topics no category of the table names, such as lighting in Skyrim SE's Nexus list): guessed from
//     the plugin's records (what kinds it adds or changes) and from the plugin's and mod folder's names. Marked as guessed.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace ess::topics
{
	struct TopicDef
	{
		const char*              id;     // "combat"
		const char*              label;  // "Combat" (the interface translates it)
		std::vector<const char*> words;  // what the filter accepts for it: "combat", "fighting", "battle"...
	};
	const std::vector<TopicDef>& Topics();
	// the topic a word names (any case, plural or not): "Fighting" -> "combat", "castle" -> "castles"; nullopt if none
	std::optional<std::string> Canonical(const std::string& a_word);
	const TopicDef*            Find(const std::string& a_id);
	std::string                KnownList();  // "combat, lighting, weather, ..." for error messages

	// ---- Mod Organizer ----------------------------------------------------------------------------------------------

	struct CategoryTable
	{
		std::map<int, std::string> byId;     // MO2 category id -> name
		std::map<int, std::string> byNexus;  // Nexus category id -> name
		bool                       oldFormat = false;  // categories.dat with a nexus id column (category= ids can be trusted)
		bool                       found = false;
	};
	// categories.dat: "id|name|nexus ids|parent" (old) or "id|name|parent" (MO2 2.5+)
	CategoryTable ParseCategoriesDat(const std::string& a_text);
	// nexuscatmap.dat (MO2 2.5+): "mo2 id|name|nexus id"
	void          ParseNexusCatMap(const std::string& a_text, CategoryTable& a_table);
	// the files of an instance folder (the one holding ModOrganizer.ini)
	CategoryTable ReadCategoryTable(const std::filesystem::path& a_instanceDir);

	struct MetaInfo
	{
		bool             found = false;
		std::vector<int> categories;  // category="29,4,"
		int              nexusCategory = 0;
		int              modid = 0;
		std::string      gameName;
	};
	MetaInfo ParseMetaIni(const std::string& a_text);
	// the category names of a mod that can be trusted (see above), first the Nexus one
	std::vector<std::string> CategoryNames(const MetaInfo& a_meta, const CategoryTable& a_table);
	// the topics a category name stands for ("Weapons and Armour" -> weapons, armor); none for "Miscellaneous"
	std::vector<std::string> TopicsForCategory(const std::string& a_name);

	// ---- the plugin itself ------------------------------------------------------------------------------------------

	struct ContentStats
	{
		bool                                    ok = false;
		std::map<std::string, std::uint32_t>    records;     // record type -> how many the plugin has (new and changed)
		std::map<std::string, std::uint32_t>    newRecords;  // ... of them new (not a master's)
		std::uint32_t                           total = 0;
	};
	// walks the record headers of a plugin (TES4 format: Skyrim, Fallout 4, Starfield, New Vegas); nothing is unpacked
	ContentStats ScanPlugin(const std::filesystem::path& a_file);
	// topics guessed from the records: each with a short reason ("LIGH 120 of 150 records")
	std::vector<std::pair<std::string, std::string>> TopicsFromContent(const ContentStats& a_stats);
	// topics guessed from a name (plugin file or mod folder): each with the word that gave it
	std::vector<std::pair<std::string, std::string>> TopicsFromName(const std::string& a_name);
	// the game's own files and Creation Club content (no topic is guessed for them)
	bool IsBaseGamePlugin(const std::string& a_lower);

	// ---- the database ------------------------------------------------------------------------------------------------

	enum class Source
	{
		kUser,      // the user's tag
		kCategory,  // Mod Organizer / Nexus category
		kContent,   // guessed from the records
		kName       // guessed from the name
	};
	struct Hit
	{
		std::string topic;
		Source      source = Source::kCategory;
		std::string detail;  // the category name, the records, the word
	};
	struct PluginTopics
	{
		std::string              plugin;      // as the save names it
		std::string              mod;         // Mod Organizer mod folder ("" not found / no Mod Organizer)
		std::vector<std::string> categories;  // trusted category names
		std::vector<Hit>         hits;
		bool                     baseGame = false;
		bool                     userTagged = false;
		bool                     has(const std::string& a_topic) const;
	};

	struct Inputs
	{
		std::filesystem::path              instanceDir;  // Mod Organizer instance (categories.dat); empty: no Mod Organizer
		std::filesystem::path              modsDir, profileDir, overwriteDir;
		std::vector<std::filesystem::path> dataDirs;     // the game's Data folder(s), for plugins no mod provides
		std::vector<std::string>           plugins;      // the plugins to look up (as the saves name them)
		std::filesystem::path              cacheFile;    // the content scans are kept here (by path, size and time)
	};

	class Database
	{
	public:
		// reads everything (slow: run it on a thread). a_cancel / a_done for the progress
		void build(const Inputs& a_in, const std::atomic<bool>* a_cancel = nullptr, std::atomic<std::size_t>* a_done = nullptr);

		bool                built() const { return _built; }
		bool                mo2() const { return _mo2; }
		const PluginTopics* find(const std::string& a_pluginLower) const;
		bool                has(const std::string& a_pluginLower, const std::string& a_topic) const;
		std::size_t         count(const std::string& a_topic) const;  // plugins with the topic
		// how many looked-up plugins got a trusted Mod Organizer category / only guesses / nothing (base game excluded)
		std::size_t         withCategory = 0, guessedOnly = 0, none = 0, baseGame = 0;
		std::string         note;  // what was read ("Mod Organizer: categories.dat, 1155 mods")

		// the user's tags (lowercase plugin -> topic ids; an empty list: "no topic"): they win over everything else
		static std::map<std::string, std::vector<std::string>> LoadUserTags(const std::filesystem::path& a_file);
		static bool SaveUserTags(const std::filesystem::path& a_file, const std::map<std::string, std::vector<std::string>>& a_tags);
		void        setUserTags(std::map<std::string, std::vector<std::string>> a_tags);  // applies them at once
		const std::map<std::string, std::vector<std::string>>& userTags() const { return _user; }

	private:
		void apply(PluginTopics& a_p) const;  // user tags over the found hits
		std::unordered_map<std::string, PluginTopics> _plugins;  // lowercase name
		std::unordered_map<std::string, std::vector<Hit>> _found;  // the hits before user tags
		std::map<std::string, std::vector<std::string>> _user;
		bool _built = false, _mo2 = false;
	};

	// The mod folder providing each plugin: the enabled mods of a_modOrder (highest priority first, as modlist.txt lists
	// them), plugins in a mod folder's top level only (where Mod Organizer puts them in the game's Data folder), then the
	// overwrite folder (it wins over every mod). Lowercase plugin -> {mod folder name, the plugin's path}.
	std::unordered_map<std::string, std::pair<std::string, std::filesystem::path>> MapPluginsToMods(
		const std::filesystem::path& a_modsDir, const std::vector<std::string>& a_modOrder, const std::filesystem::path& a_overwriteDir);
}
