// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// (132) What kind of mod each plugin is: ModTopics.h.
#include "ModTopics.h"

#include "Json.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>

namespace ess::topics
{
	namespace
	{
		std::string Lower(std::string s)
		{
			for (auto& c : s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return s;
		}

		std::string Trim(const std::string& s)
		{
			const auto b = s.find_first_not_of(" \t\r\n\xEF\xBB\xBF");
			if (b == std::string::npos) {
				return {};
			}
			const auto e = s.find_last_not_of(" \t\r\n");
			return s.substr(b, e - b + 1);
		}

		std::vector<std::string> Split(const std::string& s, char d)
		{
			std::vector<std::string> out;
			std::string              cur;
			for (char c : s) {
				if (c == d) {
					out.push_back(cur);
					cur.clear();
				} else {
					cur += c;
				}
			}
			out.push_back(cur);
			return out;
		}

		bool ToInt(const std::string& a_s, int& a_out)
		{
			const auto s = Trim(a_s);
			if (s.empty()) {
				return false;
			}
			std::size_t i = s[0] == '-' ? 1 : 0;
			if (i >= s.size()) {
				return false;
			}
			for (std::size_t k = i; k < s.size(); ++k) {
				if (!std::isdigit(static_cast<unsigned char>(s[k]))) {
					return false;
				}
			}
			a_out = std::atoi(s.c_str());
			return true;
		}

		std::string ReadText(const std::filesystem::path& p)
		{
			std::ifstream f(p, std::ios::binary);
			if (!f) {
				return {};
			}
			std::ostringstream ss;
			ss << f.rdbuf();
			return ss.str();
		}

		void AddHit(std::vector<Hit>& a_hits, const std::string& a_topic, Source a_src, const std::string& a_detail)
		{
			for (const auto& h : a_hits) {
				if (h.topic == a_topic) {
					return;
				}
			}
			a_hits.push_back({ a_topic, a_src, a_detail });
		}

		// words of a name: split at anything that is not a letter or digit, and at lower -> upper case ("ForbiddenWitchcraft")
		std::vector<std::string> NameWords(const std::string& a_name)
		{
			std::vector<std::string> out;
			std::string              cur;
			auto                     flush = [&] {
                if (!cur.empty()) {
                    out.push_back(Lower(cur));
                    cur.clear();
                }
			};
			for (std::size_t i = 0; i < a_name.size(); ++i) {
				const unsigned char c = static_cast<unsigned char>(a_name[i]);
				if (!std::isalnum(c)) {
					flush();
					continue;
				}
				if (std::isupper(c) && !cur.empty() && std::islower(static_cast<unsigned char>(cur.back()))) {
					flush();
				}
				cur += static_cast<char>(c);
			}
			flush();
			return out;
		}
	}

	// ---- topics ---------------------------------------------------------------------------------------------------------

	const std::vector<TopicDef>& Topics()
	{
		static const std::vector<TopicDef> t = {
			{ "combat", "Combat", { "combat", "fighting", "fight", "battle", "melee", "killmove", "killmoves" } },
			{ "magic", "Magic", { "magic", "spell", "spells", "magicka", "shout", "shouts", "sorcery", "witchcraft", "necromancy" } },
			{ "lighting", "Lighting", { "lighting", "lights", "light" } },
			{ "weather", "Weather", { "weather", "weathers", "climate", "climates" } },
			{ "castles", "Castles", { "castles", "castle", "palace", "palaces", "fort", "forts", "fortress", "fortresses", "mansion", "mansions",
										"estate", "estates", "stronghold", "strongholds" } },
			{ "cities", "Cities and towns", { "cities", "city", "town", "towns", "village", "villages", "hamlet", "hamlets", "settlement", "settlements" } },
			{ "dungeons", "Dungeons", { "dungeons", "dungeon", "cave", "caves", "ruins" } },
			{ "locations", "Locations", { "locations", "location", "lands", "worldspace", "worldspaces", "places" } },
			{ "homes", "Player homes", { "homes", "home", "house", "houses", "playerhome", "playerhomes" } },
			{ "npcs", "NPCs", { "npcs", "npc", "people" } },
			{ "followers", "Followers", { "followers", "follower", "companions", "companion" } },
			{ "quests", "Quests", { "quests", "quest", "adventure", "adventures", "questline", "questlines" } },
			{ "animation", "Animation", { "animation", "animations", "anim", "anims", "poses", "pose" } },
			{ "armor", "Armor and clothing", { "armor", "armour", "armors", "armours", "clothing", "clothes", "outfits", "outfit" } },
			{ "weapons", "Weapons", { "weapons", "weapon", "swords", "bows" } },
			{ "items", "Items", { "items", "item", "objects", "loot", "collectables", "collectibles" } },
			{ "ui", "User interface", { "ui", "interface", "menus", "menu", "hud" } },
			{ "sex", "Adult", { "sex", "adult", "nsfw", "erotic" } },
			{ "body", "Body, face and hair", { "body", "bodies", "face", "faces", "hair", "hairs", "skin" } },
			{ "races", "Races and classes", { "races", "race", "classes", "class" } },
			{ "creatures", "Creatures and mounts", { "creatures", "creature", "monsters", "monster", "animals", "animal", "mounts", "mount",
											 "horses", "horse" } },
			{ "audio", "Audio and music", { "audio", "sound", "sounds", "music", "voice", "voices" } },
			{ "visuals", "Visuals and graphics", { "visuals", "visual", "graphics", "textures", "texture", "models", "meshes", "enb", "reshade" } },
			{ "environment", "Environment", { "environment", "environmental", "landscape", "trees", "grass", "flora" } },
			{ "gameplay", "Gameplay", { "gameplay" } },
			{ "immersion", "Immersion", { "immersion", "immersive" } },
			{ "overhauls", "Overhauls", { "overhauls", "overhaul" } },
			{ "fixes", "Bug fixes", { "fixes", "fix", "bugfixes", "bugfix", "bug" } },
			{ "patches", "Patches", { "patches", "patch" } },
			{ "utilities", "Utilities", { "utilities", "utility", "tools", "tool" } },
			{ "resources", "Modders resources", { "resources", "resource", "frameworks", "framework" } },
			{ "crafting", "Crafting", { "crafting", "craft", "smithing", "alchemy", "cooking" } },
			{ "stealth", "Stealth", { "stealth", "sneak", "sneaking", "thief", "thieves" } },
			{ "skills", "Skills and perks", { "skills", "skill", "perks", "perk", "leveling", "levelling" } },
			{ "survival", "Survival and needs", { "survival", "needs", "hunger", "camping" } },
			{ "factions", "Guilds and factions", { "factions", "faction", "guilds", "guild" } },
			{ "cheats", "Cheats", { "cheats", "cheat" } },
			{ "ships", "Ships", { "ships", "ship", "spaceships", "spaceship" } },
		};
		return t;
	}

	std::optional<std::string> Canonical(const std::string& a_word)
	{
		const auto w = Lower(Trim(a_word));
		if (w.empty()) {
			return std::nullopt;
		}
		auto look = [](const std::string& x) -> const TopicDef* {
			for (const auto& t : Topics()) {
				if (x == t.id) {
					return &t;
				}
				for (const char* s : t.words) {
					if (x == s) {
						return &t;
					}
				}
			}
			return nullptr;
		};
		if (const auto* t = look(w)) {
			return t->id;
		}
		if (w.size() > 3 && w.back() == 's') {
			if (const auto* t = look(w.substr(0, w.size() - 1))) {
				return t->id;
			}
		}
		if (const auto* t = look(w + "s")) {
			return t->id;
		}
		return std::nullopt;
	}

	const TopicDef* Find(const std::string& a_id)
	{
		for (const auto& t : Topics()) {
			if (a_id == t.id) {
				return &t;
			}
		}
		return nullptr;
	}

	std::string KnownList()
	{
		std::string s;
		for (const auto& t : Topics()) {
			s += (s.empty() ? "" : ", ") + std::string(t.id);
		}
		return s;
	}

	// ---- Mod Organizer ----------------------------------------------------------------------------------------------

	CategoryTable ParseCategoriesDat(const std::string& a_text)
	{
		CategoryTable t;
		std::istringstream in(a_text);
		for (std::string line; std::getline(in, line);) {
			line = Trim(line);
			if (line.empty()) {
				continue;
			}
			const auto f = Split(line, '|');
			int        id = 0;
			if (f.size() < 3 || !ToInt(f[0], id)) {
				continue;
			}
			t.found = true;
			t.byId[id] = Trim(f[1]);
			if (f.size() >= 4) {
				// old format: id|name|nexus ids (comma separated)|parent
				t.oldFormat = true;
				for (const auto& n : Split(f[2], ',')) {
					int nid = 0;
					if (ToInt(n, nid) && nid > 0) {
						t.byNexus.emplace(nid, Trim(f[1]));
					}
				}
			}
		}
		return t;
	}

	void ParseNexusCatMap(const std::string& a_text, CategoryTable& a_table)
	{
		std::istringstream in(a_text);
		for (std::string line; std::getline(in, line);) {
			const auto f = Split(Trim(line), '|');
			int        id = 0, nid = 0;
			if (f.size() < 3 || !ToInt(f[0], id) || !ToInt(f[2], nid) || nid <= 0) {
				continue;
			}
			// the MO2 category's name (categories.dat), else the map's own
			const auto it = a_table.byId.find(id);
			a_table.byNexus[nid] = it != a_table.byId.end() ? it->second : Trim(f[1]);
		}
	}

	CategoryTable ReadCategoryTable(const std::filesystem::path& a_instanceDir)
	{
		auto t = ParseCategoriesDat(ReadText(a_instanceDir / "categories.dat"));
		const auto map = ReadText(a_instanceDir / "nexuscatmap.dat");
		if (!map.empty()) {
			ParseNexusCatMap(map, t);
			t.oldFormat = false;  // MO2 2.5+: its own ids were renumbered (ModTopics.h)
		}
		return t;
	}

	MetaInfo ParseMetaIni(const std::string& a_text)
	{
		MetaInfo           m;
		std::istringstream in(a_text);
		bool               general = true;  // keys before any [section] count as [General]
		for (std::string line; std::getline(in, line);) {
			line = Trim(line);
			if (line.empty() || line[0] == ';' || line[0] == '#') {
				continue;
			}
			if (line[0] == '[') {
				general = Lower(line) == "[general]";
				continue;
			}
			if (!general) {
				continue;
			}
			const auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			const auto key = Lower(Trim(line.substr(0, eq)));
			auto       val = Trim(line.substr(eq + 1));
			if (val.size() >= 2 && val.front() == '"' && val.back() == '"') {
				val = val.substr(1, val.size() - 2);
			}
			m.found = true;
			if (key == "category") {
				for (const auto& c : Split(val, ',')) {
					int id = 0;
					if (ToInt(c, id) && id > 0 &&
						std::find(m.categories.begin(), m.categories.end(), id) == m.categories.end()) {
						m.categories.push_back(id);
					}
				}
			} else if (key == "nexuscategory") {
				ToInt(val, m.nexusCategory);
			} else if (key == "modid") {
				ToInt(val, m.modid);
			} else if (key == "gamename") {
				m.gameName = val;
			}
		}
		return m;
	}

	std::vector<std::string> CategoryNames(const MetaInfo& a_meta, const CategoryTable& a_table)
	{
		std::vector<std::string> out;
		auto add = [&](const std::string& n) {
			if (!n.empty() && std::find(out.begin(), out.end(), n) == out.end()) {
				out.push_back(n);
			}
		};
		if (a_meta.nexusCategory > 0) {
			if (const auto it = a_table.byNexus.find(a_meta.nexusCategory); it != a_table.byNexus.end()) {
				add(it->second);
			}
		}
		if (a_table.oldFormat) {
			for (int c : a_meta.categories) {
				if (const auto it = a_table.byId.find(c); it != a_table.byId.end()) {
					add(it->second);
				}
			}
		}
		return out;
	}

	std::vector<std::string> TopicsForCategory(const std::string& a_name)
	{
		const auto n = Lower(a_name);
		std::vector<std::string> out;
		auto has = [&](const char* s) { return n.find(s) != std::string::npos; };
		auto add = [&](const char* t) {
			if (std::find(out.begin(), out.end(), t) == out.end()) {
				out.push_back(t);
			}
		};
		if (has("combat")) add("combat");
		if (has("magic") || has("shout") || has("spell")) add("magic");
		if (has("light")) add("lighting");
		if (has("weather")) add("weather");
		if (has("castle") || has("palace") || has("mansion") || has("estate")) add("castles");
		if (has("cities") || has("towns") || has("village") || has("settlement")) add("cities");
		if (has("dungeon")) add("dungeons");
		if (has("location") || has("landscape") || has("buildings")) add("locations");
		if (has("player home") || has("home/") || has("homes")) add("homes");
		if (n == "npc" || has("npcs") || has("npc ")) add("npcs");
		if (has("follower") || has("companion")) add("followers");
		if (has("quest") || has("adventure")) add("quests");
		if (has("animation") || has("poses")) add("animation");
		if (has("armour") || has("armor") || has("clothing")) add("armor");
		if (has("weapon")) add("weapons");
		if (has("items") || has("collectable") || has("ammo")) add("items");
		if (has("user interface") || n == "ui" || has("pip-boy")) add("ui");
		if (has("adult") || has("sex")) add("sex");
		if (has("body") || has("face") || has("hair") || has("tattoo")) add("body");
		if (has("races") || has("classes")) add("races");
		if (has("creature") || has("mount") || has("vehicle")) add("creatures");
		if (has("audio") || has("sound") || has("music") || has("voice")) add("audio");
		if (has("visual") || has("graphics") || has("textures") || has("enb") || has("reshade") || has("shader")) add("visuals");
		if (has("environment")) add("environment");
		if (has("gameplay")) add("gameplay");
		if (has("immersion")) add("immersion");
		if (has("overhaul")) add("overhauls");
		if (has("bug fix") || has("bugfix")) add("fixes");
		if (has("patch")) add("patches");
		if (has("utilit")) add("utilities");
		if (has("modders resource") || has("resources")) add("resources");
		if (has("crafting") || has("alchemy")) add("crafting");
		if (has("stealth")) add("stealth");
		if (has("skill") || has("perk") || has("leveling") || has("levelling")) add("skills");
		if (has("guild") || has("faction")) add("factions");
		if (has("cheat")) add("cheats");
		if (has("ship")) add("ships");
		return out;
	}

	// ---- the plugin itself ------------------------------------------------------------------------------------------

	ContentStats ScanPlugin(const std::filesystem::path& a_file)
	{
		ContentStats  st;
		std::ifstream f(a_file, std::ios::binary);
		if (!f) {
			return st;
		}
		f.seekg(0, std::ios::end);
		const auto size = static_cast<std::uint64_t>(f.tellg());
		f.seekg(0);
		std::uint8_t h[24];
		// the header record: its MAST subrecords say how many masters there are (a form id's top byte below that is a
		// master's record, so a change; at or above it, the plugin's own new record)
		if (!f.read(reinterpret_cast<char*>(h), 24) || std::memcmp(h, "TES4", 4) != 0) {
			return st;
		}
		std::uint32_t hsize = 0;
		std::memcpy(&hsize, h + 4, 4);
		if (hsize > (1u << 24)) {
			return st;
		}
		std::vector<std::uint8_t> hd(hsize);
		if (!f.read(reinterpret_cast<char*>(hd.data()), hsize)) {
			return st;
		}
		unsigned masters = 0;
		for (std::size_t p = 0; p + 6 <= hd.size();) {
			std::uint16_t len = 0;
			std::memcpy(&len, hd.data() + p + 4, 2);
			if (std::memcmp(hd.data() + p, "MAST", 4) == 0) {
				++masters;
			}
			p += 6 + len;
		}
		std::uint64_t pos = 24 + hsize;
		std::uint32_t guard = 0;
		while (pos + 24 <= size && guard++ < 4000000) {
			f.seekg(static_cast<std::streamoff>(pos));
			if (!f.read(reinterpret_cast<char*>(h), 24)) {
				break;
			}
			std::uint32_t sz = 0;
			std::memcpy(&sz, h + 4, 4);
			if (std::memcmp(h, "GRUP", 4) == 0) {
				if (sz < 24) {
					break;
				}
				pos += 24;  // into the group: its records follow
				continue;
			}
			std::string type(reinterpret_cast<const char*>(h), 4);
			for (char c : type) {
				if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') {
					return st;  // not a record: the file is not laid out as expected
				}
			}
			std::uint32_t id = 0;
			std::memcpy(&id, h + 12, 4);
			++st.records[type];
			if ((id >> 24) >= masters) {
				++st.newRecords[type];
			}
			++st.total;
			pos += 24 + static_cast<std::uint64_t>(sz);
		}
		st.ok = true;
		return st;
	}

	std::vector<std::pair<std::string, std::string>> TopicsFromContent(const ContentStats& a_s)
	{
		std::vector<std::pair<std::string, std::string>> out;
		if (!a_s.ok) {
			return out;
		}
		// placed objects and navigation say little about what the mod is; they are left out of the share
		static const char* placed[] = { "REFR", "ACHR", "ACRE", "PGRE", "PMIS", "PHZD", "PARW", "PBAR", "PBEA", "PCON", "PFLA", "NAVM", "NAVI",
			"LAND", "CELL", "WRLD" };
		std::uint32_t base = a_s.total;
		for (const char* p : placed) {
			if (const auto it = a_s.records.find(p); it != a_s.records.end()) {
				base -= std::min(base, it->second);
			}
		}
		auto count = [&](std::initializer_list<const char*> a_types, bool a_new = false) {
			std::uint32_t n = 0;
			const auto&   m = a_new ? a_s.newRecords : a_s.records;
			for (const char* t : a_types) {
				if (const auto it = m.find(t); it != m.end()) {
					n += it->second;
				}
			}
			return n;
		};
		auto rule = [&](const char* a_topic, std::initializer_list<const char*> a_types, std::uint32_t a_min, double a_share, bool a_new = false) {
			const auto n = count(a_types, a_new);
			if (n >= a_min && base && n >= a_share * base) {
				std::string types;
				for (const char* t : a_types) {
					if (count({ t }, a_new)) {
						types += (types.empty() ? "" : "+") + std::string(t);
					}
				}
				out.emplace_back(a_topic, types + " " + std::to_string(n) + " / " + std::to_string(base));
			}
		};
		rule("lighting", { "LIGH", "LGTM", "IMGS" }, 3, 0.3);
		rule("weather", { "WTHR", "CLMT" }, 2, 0.3);
		rule("combat", { "CSTY" }, 3, 0.0);
		rule("combat", { "CSTY" }, 1, 0.2);
		rule("magic", { "SPEL", "MGEF", "ENCH", "SCRL", "SHOU", "WOOP" }, 3, 0.4);
		rule("skills", { "PERK", "AVIF" }, 3, 0.3);
		rule("npcs", { "NPC_" }, 5, 0.3, true);
		if (count({ "QUST" }, true) >= 1) {
			rule("quests", { "QUST", "DIAL", "INFO", "SCEN", "DLBR", "DLVW" }, 3, 0.4);
		}
		rule("armor", { "ARMO", "ARMA" }, 3, 0.4);
		rule("weapons", { "WEAP", "AMMO", "PROJ" }, 3, 0.4);
		rule("items", { "MISC", "BOOK", "ALCH", "INGR", "KEYM", "SLGM", "NOTE" }, 5, 0.4);
		rule("crafting", { "COBJ", "CNST" }, 5, 0.5);
		rule("audio", { "SOUN", "SNDR", "SNCT", "MUSC", "MUST", "SOPM", "SNDD" }, 3, 0.4);
		rule("animation", { "IDLE", "AACT" }, 3, 0.4);
		rule("environment", { "TREE", "FLOR", "GRAS" }, 3, 0.4);
		// a new place: a new cell or worldspace with many new objects placed in it
		const auto cells = count({ "CELL", "WRLD" }, true), placedNew = count({ "REFR", "ACHR", "ACRE" }, true);
		if (cells >= 1 && placedNew >= 200) {
			out.emplace_back("locations", "CELL/WRLD " + std::to_string(cells) + ", REFR " + std::to_string(placedNew));
		}
		// one hit a topic
		std::vector<std::pair<std::string, std::string>> uniq;
		for (auto& o : out) {
			if (std::none_of(uniq.begin(), uniq.end(), [&](const auto& u) { return u.first == o.first; })) {
				uniq.push_back(std::move(o));
			}
		}
		return uniq;
	}

	std::vector<std::pair<std::string, std::string>> TopicsFromName(const std::string& a_name)
	{
		static const std::vector<std::pair<const char*, std::vector<const char*>>> keys = {
			{ "lighting", { "lighting", "lights", "elfx", "lux", "lantern", "lanterns", "torch", "torches", "candle", "candles", "shadows" } },
			{ "weather", { "weather", "weathers", "rain", "snow", "storm", "storms", "fog", "mist", "climate", "climates", "clouds" } },
			{ "combat", { "combat", "fight", "fighting", "battle", "battles", "killmove", "killmoves", "melee", "archery", "parry", "dodge",
							"duel", "stagger", "hitstop" } },
			{ "magic", { "magic", "spell", "spells", "spellbook", "mage", "wizard", "sorcery", "witchcraft", "necromancy", "conjuration",
						   "destruction", "enchanting" } },
			{ "castles", { "castle", "castles", "palace", "fort", "forts", "fortress", "citadel", "stronghold", "mansion", "manor" } },
			{ "cities", { "city", "cities", "town", "towns", "village", "villages", "hamlet", "settlement", "settlements" } },
			{ "dungeons", { "dungeon", "dungeons", "cave", "caves", "crypt", "crypts", "barrow", "ruins" } },
			{ "homes", { "home", "homes", "house", "residence" } },
			{ "followers", { "follower", "followers", "companion", "companions", "spouse" } },
			{ "npcs", { "npc", "npcs", "populated", "citizens", "guards" } },
			{ "quests", { "quest", "quests", "questline", "adventure" } },
			{ "animation", { "animation", "animations", "anim", "anims", "oar", "dar", "idles", "poses" } },
			{ "armor", { "armor", "armour", "armors", "clothes", "clothing", "outfit", "outfits", "robes", "boots", "helmet" } },
			{ "weapons", { "weapon", "weapons", "sword", "swords", "bow", "bows", "dagger", "daggers", "axe", "axes", "spear", "spears" } },
			{ "ui", { "ui", "hud", "menu", "menus", "mcm", "interface", "skyui", "widget", "widgets" } },
			{ "sex", { "sexlab", "ostim", "sex", "adult", "nsfw", "aroused" } },
			{ "audio", { "sound", "sounds", "audio", "music", "voice", "voiced", "sfx", "ambience" } },
			{ "body", { "body", "face", "hair", "skin", "eyes", "brows", "cbbe", "bhunp", "unp" } },
			{ "creatures", { "creature", "creatures", "monster", "monsters", "dragon", "dragons", "horse", "horses", "animals", "wildlife" } },
			{ "crafting", { "craft", "crafting", "smithing", "alchemy", "cooking", "forge" } },
			{ "stealth", { "stealth", "sneak", "sneaking", "thief", "lockpick", "lockpicking", "pickpocket" } },
			{ "skills", { "perk", "perks", "skill", "skills", "leveling", "levelling", "xp" } },
			{ "fixes", { "fix", "fixes", "bugfix", "bugfixes", "unofficial" } },
			{ "patches", { "patch", "patches", "compatibility" } },
			{ "environment", { "tree", "trees", "grass", "flora", "landscape", "forest" } },
			{ "visuals", { "texture", "textures", "retexture", "mesh", "meshes", "enb", "reshade", "shader", "shaders", "graphics" } },
			{ "utilities", { "utility", "utilities", "tool", "tools" } },
			{ "resources", { "framework", "frameworks", "library", "resource", "resources" } },
			{ "immersion", { "immersive", "immersion" } },
			{ "overhauls", { "overhaul" } },
			{ "survival", { "needs", "survival", "hunger", "thirst", "camping", "frostfall" } },
			{ "races", { "race", "races", "classes" } },
			{ "factions", { "guild", "guilds", "faction", "factions" } },
			{ "cheats", { "cheat", "cheats", "godmode" } },
			{ "ships", { "ship", "ships", "spaceship" } },
		};
		std::vector<std::pair<std::string, std::string>> out;
		const auto words = NameWords(a_name);
		for (const auto& [topic, list] : keys) {
			for (const auto& w : words) {
				if (std::any_of(list.begin(), list.end(), [&](const char* k) { return w == k; })) {
					out.emplace_back(topic, w);
					break;
				}
			}
		}
		return out;
	}

	bool IsBaseGamePlugin(const std::string& a_lower)
	{
		static const char* base[] = { "skyrim.esm", "update.esm", "dawnguard.esm", "hearthfires.esm", "dragonborn.esm", "skyrimvr.esm",
			"fallout4.esm", "dlcrobot.esm", "dlcworkshop01.esm", "dlccoast.esm", "dlcworkshop02.esm", "dlcworkshop03.esm", "dlcnukaworld.esm",
			"dlcultrahighresolution.esm", "fallout4_vr.esm", "falloutnv.esm", "deadmoney.esm", "honesthearts.esm", "oldworldblues.esm",
			"lonesomeroad.esm", "gunrunnersarsenal.esm", "caravanpack.esm", "classicpack.esm", "mercenarypack.esm", "tribalpack.esm",
			"starfield.esm", "constellation.esm", "oldmars.esm", "blueprintships-starfield.esm", "sfbgs003.esm", "sfbgs004.esm",
			"sfbgs006.esm", "sfbgs007.esm", "sfbgs008.esm", "shatteredspace.esm" };
		for (const char* b : base) {
			if (a_lower == b) {
				return true;
			}
		}
		// Creation Club files (ccBGSSSE001-Fish.esm, ccQDRSSE001-SurvivalMode.esl...)
		return a_lower.size() > 6 && a_lower.compare(0, 2, "cc") == 0 && std::isalpha(static_cast<unsigned char>(a_lower[2])) &&
		       (a_lower.find("sse") != std::string::npos || a_lower.find("fo4") != std::string::npos);
	}

	// ---- the database ------------------------------------------------------------------------------------------------

	bool PluginTopics::has(const std::string& a_topic) const
	{
		return std::any_of(hits.begin(), hits.end(), [&](const Hit& h) { return h.topic == a_topic; });
	}

	std::unordered_map<std::string, std::pair<std::string, std::filesystem::path>> MapPluginsToMods(
		const std::filesystem::path& a_modsDir, const std::vector<std::string>& a_modOrder, const std::filesystem::path& a_overwriteDir)
	{
		std::unordered_map<std::string, std::pair<std::string, std::filesystem::path>> out;
		auto scan = [&](const std::filesystem::path& a_dir, const std::string& a_name) {
			std::error_code ec;
			for (std::filesystem::directory_iterator it(a_dir, ec), end; !ec && it != end; it.increment(ec)) {
				std::error_code e2;
				if (!it->is_regular_file(e2)) {
					continue;
				}
				const auto u = it->path().filename().u8string();
				const auto low = Lower(std::string(u.begin(), u.end()));
				if (low.size() > 4 && (low.ends_with(".esp") || low.ends_with(".esm") || low.ends_with(".esl"))) {
					out.emplace(low, std::make_pair(a_name, it->path()));  // the first (highest priority) wins
				}
			}
		};
		if (!a_overwriteDir.empty()) {
			scan(a_overwriteDir, "Overwrite");
		}
		for (const auto& m : a_modOrder) {
			scan(a_modsDir / std::filesystem::u8path(m), m);
		}
		return out;
	}

	namespace
	{
		// content scan cache: "path\tsize\ttime\tTYPE=n/new,..." a line
		struct CacheLine
		{
			std::uint64_t size = 0;
			std::int64_t  time = 0;
			ContentStats  stats;
		};

		std::int64_t FileTime(const std::filesystem::path& p, std::uint64_t& a_size)
		{
			std::error_code ec;
			a_size = std::filesystem::file_size(p, ec);
			if (ec) {
				a_size = 0;
			}
			const auto t = std::filesystem::last_write_time(p, ec);
			return ec ? 0 : static_cast<std::int64_t>(t.time_since_epoch().count());
		}

		std::unordered_map<std::string, CacheLine> LoadCache(const std::filesystem::path& a_file)
		{
			std::unordered_map<std::string, CacheLine> c;
			std::ifstream                              f(a_file);
			for (std::string line; std::getline(f, line);) {
				const auto p = Split(line, '\t');
				if (p.size() < 4) {
					continue;
				}
				CacheLine cl;
				cl.size = std::strtoull(p[1].c_str(), nullptr, 10);
				cl.time = std::strtoll(p[2].c_str(), nullptr, 10);
				cl.stats.ok = p[3] != "-";
				for (const auto& kv : Split(p[3], ',')) {
					const auto eq = kv.find('='), sl = kv.find('/');
					if (eq == std::string::npos || sl == std::string::npos || sl < eq) {
						continue;
					}
					const auto type = kv.substr(0, eq);
					const auto n = static_cast<std::uint32_t>(std::strtoul(kv.substr(eq + 1, sl - eq - 1).c_str(), nullptr, 10));
					const auto nn = static_cast<std::uint32_t>(std::strtoul(kv.substr(sl + 1).c_str(), nullptr, 10));
					cl.stats.records[type] = n;
					if (nn) {
						cl.stats.newRecords[type] = nn;
					}
					cl.stats.total += n;
				}
				c[p[0]] = std::move(cl);
			}
			return c;
		}

		void SaveCache(const std::filesystem::path& a_file, const std::unordered_map<std::string, CacheLine>& a_c)
		{
			// written beside it, then put in place: closing the program may cut this off
			const auto    tmp = std::filesystem::path(a_file) += ".tmp";
			std::ofstream f(tmp, std::ios::trunc);
			for (const auto& [k, v] : a_c) {
				std::string s;
				for (const auto& [t, n] : v.stats.records) {
					const auto it = v.stats.newRecords.find(t);
					s += (s.empty() ? "" : ",") + t + "=" + std::to_string(n) + "/" + std::to_string(it == v.stats.newRecords.end() ? 0 : it->second);
				}
				f << k << '\t' << v.size << '\t' << v.time << '\t' << (v.stats.ok ? (s.empty() ? std::string("none") : s) : std::string("-")) << '\n';
			}
			f.close();
			std::error_code ec;
			if (f) {
				std::filesystem::rename(tmp, a_file, ec);
			}
		}
	}

	void Database::build(const Inputs& a_in, const std::atomic<bool>* a_cancel, std::atomic<std::size_t>* a_done)
	{
		_plugins.clear();
		_found.clear();
		withCategory = guessedOnly = none = baseGame = 0;
		_mo2 = !a_in.instanceDir.empty() && !a_in.modsDir.empty();
		CategoryTable table;
		std::unordered_map<std::string, std::pair<std::string, std::filesystem::path>> byPlugin;
		std::set<std::string> expressible;  // topics some category of the table names
		if (_mo2) {
			table = ReadCategoryTable(a_in.instanceDir);
			if (!table.found && a_in.profileDir.has_parent_path()) {
				// a portable instance keeps categories.dat in its base folder (profiles' parent)
				table = ReadCategoryTable(a_in.profileDir.parent_path().parent_path());
			}
			std::vector<std::string> order;
			{
				std::ifstream f(a_in.profileDir / "modlist.txt");
				for (std::string line; std::getline(f, line);) {
					while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
						line.pop_back();
					}
					if (line.size() > 1 && line[0] == '+') {
						order.push_back(line.substr(1));
					}
				}
			}
			byPlugin = MapPluginsToMods(a_in.modsDir, order, a_in.overwriteDir);
			for (const auto& [id, name] : table.byId) {
				for (const auto& t : TopicsForCategory(name)) {
					expressible.insert(t);
				}
			}
			note = "Mod Organizer: " + std::to_string(order.size()) + " enabled mods, " + std::to_string(table.byId.size()) + " categories" +
			       (table.byNexus.empty() ? "" : ", " + std::to_string(table.byNexus.size()) + " Nexus categories");
		} else {
			note = "no Mod Organizer: topics are guessed from the plugins";
		}
		auto cache = a_in.cacheFile.empty() ? std::unordered_map<std::string, CacheLine>{} : LoadCache(a_in.cacheFile);
		bool cacheChanged = false;
		for (const auto& name : a_in.plugins) {
			if (a_cancel && *a_cancel) {
				break;
			}
			if (a_done) {
				++*a_done;
			}
			const auto   low = Lower(name);
			PluginTopics pt;
			pt.plugin = name;
			if (IsBaseGamePlugin(low)) {
				pt.baseGame = true;
				++baseGame;
				apply(pt);
				_plugins[low] = std::move(pt);
				continue;
			}
			std::filesystem::path file;
			std::vector<Hit>      hits;
			if (const auto it = byPlugin.find(low); it != byPlugin.end()) {
				pt.mod = it->second.first;
				file = it->second.second;
				if (pt.mod != "Overwrite") {
					const auto meta = ParseMetaIni(ReadText(a_in.modsDir / std::filesystem::u8path(pt.mod) / "meta.ini"));
					pt.categories = CategoryNames(meta, table);
					for (const auto& c : pt.categories) {
						for (const auto& t : TopicsForCategory(c)) {
							AddHit(hits, t, Source::kCategory, c);
						}
					}
				}
			} else {
				for (const auto& d : a_in.dataDirs) {
					std::error_code ec;
					if (std::filesystem::exists(d / std::filesystem::u8path(name), ec)) {
						file = d / std::filesystem::u8path(name);
						break;
					}
				}
			}
			const bool hasCategory = !pt.categories.empty();
			// the guesses: every topic when there is no category, else only topics no category of this table can name
			auto guessOk = [&](const std::string& t) { return !hasCategory || !expressible.contains(t); };
			if (!file.empty()) {
				std::uint64_t size = 0;
				const auto    time = FileTime(file, size);
				const auto    u = file.u8string();
				const std::string key(u.begin(), u.end());
				ContentStats  st;
				const auto    c = cache.find(key);
				if (c != cache.end() && c->second.size == size && c->second.time == time) {
					st = c->second.stats;
				} else {
					st = ScanPlugin(file);
					cache[key] = CacheLine{ size, time, st };
					cacheChanged = true;
				}
				for (const auto& [t, why] : TopicsFromContent(st)) {
					if (guessOk(t)) {
						AddHit(hits, t, Source::kContent, why);
					}
				}
			}
			const auto stem = name.size() > 4 ? name.substr(0, name.size() - 4) : name;
			for (const auto& src : { stem, pt.mod }) {
				for (const auto& [t, why] : TopicsFromName(src)) {
					if (guessOk(t)) {
						AddHit(hits, t, Source::kName, why);
					}
				}
			}
			if (hasCategory) {
				++withCategory;
			} else if (!hits.empty()) {
				++guessedOnly;
			} else {
				++none;
			}
			_found[low] = hits;
			pt.hits = std::move(hits);
			apply(pt);
			_plugins[low] = std::move(pt);
		}
		if (cacheChanged && !a_in.cacheFile.empty()) {
			SaveCache(a_in.cacheFile, cache);
		}
		_built = true;
	}

	void Database::apply(PluginTopics& a_p) const
	{
		const auto low = Lower(a_p.plugin);
		const auto it = _user.find(low);
		if (it == _user.end()) {
			a_p.userTagged = false;
			if (const auto f = _found.find(low); f != _found.end()) {
				a_p.hits = f->second;
			}
			return;
		}
		a_p.userTagged = true;
		a_p.hits.clear();
		for (const auto& t : it->second) {
			a_p.hits.push_back({ t, Source::kUser, {} });
		}
	}

	void Database::setUserTags(std::map<std::string, std::vector<std::string>> a_tags)
	{
		_user = std::move(a_tags);
		for (auto& [k, p] : _plugins) {
			if (!p.baseGame || _user.contains(k)) {
				apply(p);
			}
		}
	}

	const PluginTopics* Database::find(const std::string& a_pluginLower) const
	{
		const auto it = _plugins.find(a_pluginLower);
		return it == _plugins.end() ? nullptr : &it->second;
	}

	bool Database::has(const std::string& a_pluginLower, const std::string& a_topic) const
	{
		const auto* p = find(a_pluginLower);
		if (!p) {
			// not looked up (a plugin the saves did not list when it was built): only the user's tag counts
			const auto it = _user.find(a_pluginLower);
			return it != _user.end() && std::find(it->second.begin(), it->second.end(), a_topic) != it->second.end();
		}
		return p->has(a_topic);
	}

	std::size_t Database::count(const std::string& a_topic) const
	{
		std::size_t n = 0;
		for (const auto& [k, p] : _plugins) {
			n += p.has(a_topic) ? 1 : 0;
		}
		return n;
	}

	std::map<std::string, std::vector<std::string>> Database::LoadUserTags(const std::filesystem::path& a_file)
	{
		std::map<std::string, std::vector<std::string>> out;
		const auto text = ReadText(a_file);
		if (text.empty()) {
			return out;
		}
		try {
			const auto v = json::Parse(text);
			const auto* pl = v.get("plugins");
			if (!pl || pl->type != json::Value::Type::kObject) {
				return out;
			}
			for (const auto& [k, arr] : pl->o) {
				std::vector<std::string> ts;
				for (const auto& t : arr.a) {
					if (t.type == json::Value::Type::kString && Find(t.s)) {
						ts.push_back(t.s);
					}
				}
				out[Lower(k)] = std::move(ts);
			}
		} catch (...) {
		}
		return out;
	}

	bool Database::SaveUserTags(const std::filesystem::path& a_file, const std::map<std::string, std::vector<std::string>>& a_tags)
	{
		auto root = json::Obj();
		auto pl = json::Obj();
		for (const auto& [k, ts] : a_tags) {
			auto arr = json::Arr();
			for (const auto& t : ts) {
				arr.a.push_back(json::Str(t));
			}
			pl.o[k] = std::move(arr);
		}
		root.o["plugins"] = std::move(pl);
		root.o["about"] = json::Str("ReSaver Plus: your own topics for plugins (the save gallery's filter, about:topic). An empty list: no topic.");
		std::ofstream f(a_file, std::ios::binary | std::ios::trunc);
		f << json::Write(root) << "\n";
		return static_cast<bool>(f);
	}
}
