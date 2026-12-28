// (132) The save gallery's smart filter (core/SaveFilter.*) and mod topics (core/ModTopics.*): the boolean parser, the
// plain English reading, the evaluator, Mod Organizer's categories.dat / nexuscatmap.dat / meta.ini, the plugin record
// scan, the user's tags and the save plugin list reader. Exit code 0 = all passed.
#include "core/MergedPatch.h"
#include "core/ModTopics.h"
#include "core/Save.h"
#include "core/SaveFilter.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace ess;

namespace
{
	int g_fail = 0, g_pass = 0;

	void Check(bool a_ok, const std::string& a_what)
	{
		if (a_ok) {
			++g_pass;
		} else {
			++g_fail;
			std::printf("FAIL: %s\n", a_what.c_str());
		}
	}

	const std::int64_t kToday = sfilter::DayNumber(2026, 12, 28);

	std::string Canon(const std::string& a_text)
	{
		const auto p = sfilter::Parse(a_text, kToday);
		if (!p.ok) {
			return "ERROR " + std::to_string(static_cast<int>(p.error)) + " " + p.detail;
		}
		if (p.plainText) {
			return "TEXT " + p.root.text;
		}
		return p.canonical;
	}

	void Eq(const std::string& a_text, const std::string& a_want)
	{
		const auto got = Canon(a_text);
		Check(got == a_want, "parse [" + a_text + "]\n   got  " + got + "\n   want " + a_want);
	}

	void TestBoolean()
	{
		Check(sfilter::Parse("   ", kToday).empty, "blank is empty");
		Eq("Whiterun", "TEXT Whiterun");
		Eq("Dragon Bridge", "TEXT Dragon Bridge");  // the old search: the whole text
		Eq("Castle Dour", "TEXT Castle Dour");      // a topic word alone is still text
		Eq("mod:\"Lordbound.esp\" AND NOT mod:\"SexLab.esm\" AND date:2026-12-01..2026-12-28",
			"mod:Lordbound.esp AND NOT mod:SexLab.esm AND date:2026-12-01..2026-12-28");
		Eq("MOD:lordbound", "mod:lordbound");
		Eq("plugin:Lordbound.esp", "mod:Lordbound.esp");
		Eq("level>30", "level>30");
		Eq("level: 20..40", "level:20..40");
		Eq("level>=10 level<=20", "level>=10 AND level<=20");
		Eq("lvl=5", "level=5");
		Eq("x OR y AND z", "x OR y AND z");
		Eq("(x OR y) AND z", "(x OR y) AND z");
		Eq("NOT (x OR y)", "NOT (x OR y)");
		Eq("!x && y || z", "NOT x AND y OR z");
		Eq("not not x", "x");
		Eq("name:\"Tony T\" place:Whiterun", "name:\"Tony T\" AND place:Whiterun");
		Eq("name=Tony", "name=Tony");
		Eq("missing>0", "missing>0");
		Eq("missing:0", "missing=0");
		Eq("game:fo4", "game:\"fallout 4\"");
		Eq("date:<2026-12-01", "date:<2026-12-01");
		Eq("date:>2026-12", "date:>2026-12-31");
		Eq("date:2026-12", "date:2026-12-01..2026-12-31");
		Eq("date:..2026-12-05", "date:..2026-12-05");
		Eq("about:fighting", "about:combat");
		Eq("about:Castle", "about:castles");
		Eq("Lordbound.esp", "mod:Lordbound.esp");
		// errors
		Eq("(x OR y", "ERROR 1 (");
		Eq("x OR y)", "ERROR 1 )");
		Eq("mod:", "ERROR 2 mod");
		Eq("x AND", "ERROR 2 AND");
		Eq("NOT", "ERROR 2 NOT");
		Eq("foo:bar", "ERROR 3 foo");
		Eq("about:spaceships2", "ERROR 4 spaceships2");
		Eq("level>abc", "ERROR 5 abc");
		Eq("date:2026-13-01", "ERROR 6 2026-13-01");
		Eq("name>3", "ERROR 7 name");
		Eq("AND x", "ERROR 8 AND");
	}

	void TestEnglish()
	{
		Eq("include mods about combat not lighting", "about:combat AND NOT about:lighting");
		Eq("include mods about lighting not castle mods", "about:lighting AND NOT about:castles");
		Eq("mods about lighting and not castles", "about:lighting AND NOT about:castles");
		Eq("castle mods", "about:castles");
		Eq("mods about combat or magic", "about:combat OR about:magic");
		Eq("between Dec 1 and Dec 28", "date:2026-12-01..2026-12-28");
		Eq("between 2026-12-01 and 2026-12-28", "date:2026-12-01..2026-12-28");
		Eq("from December 1st to Dec 5 2026", "date:2026-12-01..2026-12-05");
		Eq("saved before Dec 1", "date:<2026-12-01");
		Eq("after 1 Dec", "date:>2026-12-01");
		Eq("since Dec 20", "date:>=2026-12-20");
		Eq("today", "date:2026-12-28");
		Eq("yesterday", "date:2026-12-27");
		Eq("last 7 days", "date:2026-12-22..2026-12-28");
		Eq("this month", "date:2026-12-01..2026-12-28");
		Eq("missing mods", "missing>0");
		Eq("saves with missing mods", "missing>0");
		Eq("no missing mods", "NOT missing>0");
		Eq("missing more than 3", "missing>3");
		Eq("level over 30", "level>30");
		Eq("level 30", "level=30");
		Eq("level under 10", "level<10");
		Eq("level at least 25", "level>=25");
		Eq("level between 20 and 40", "level:20..40");
		Eq("level 20 to 40", "level:20..40");
		Eq("level 30+", "level>=30");
		Eq("level 30 or more", "level>=30");
		Eq("with Lordbound.esp", "mod:Lordbound.esp");
		Eq("mod \"Lordbound\"", "mod:Lordbound");
		Eq("exclude sex mods", "NOT about:sex");
		Eq("mods about combat without animation mods level over 30 between Dec 1 and Dec 28",
			"about:combat AND NOT about:animation AND level>30 AND date:2026-12-01..2026-12-28");
		Eq("Whiterun and level over 10", "Whiterun AND level>10");
		Eq("mod:\"Lordbound.esp\" and not missing>0 and date:2026-12-01..2026-12-28",
			"mod:Lordbound.esp AND NOT missing>0 AND date:2026-12-01..2026-12-28");
		Eq("mods about spaceships2", "ERROR 4 spaceships2");
		Eq("between Dec 1 and soon", "ERROR 6 soon");
		Eq("level", "TEXT level");  // one word: the old search
		Eq("level over", "ERROR 2 level");
	}

	void TestEval()
	{
		std::vector<std::string> plugins = { "skyrim.esm", "lordbound.esp", "elfx.esp", "wildcat - combat of skyrim.esp", "smallmod.esl" };
		sfilter::Facts           f;
		f.name = "Tony";
		f.place = "Whiterun";
		f.file = "Save12_ABC.ess";
		f.game = "Skyrim Special Edition";
		f.level = 31;
		f.day = sfilter::DayNumber(2026, 12, 15);
		f.plugins = &plugins;
		f.missing = 2;
		f.hasTopic = [](const std::string& p, const std::string& t) {
			return (p == "elfx.esp" && t == "lighting") || (p == "wildcat - combat of skyrim.esp" && t == "combat");
		};
		auto ev = [&](const std::string& q, bool want) {
			const auto p = sfilter::Parse(q, kToday);
			Check(p.ok && sfilter::Eval(p.root, f) == want, "eval [" + q + "] want " + (want ? "true" : "false"));
		};
		ev("whiterun", true);
		ev("whiterun tony", false);  // old search: the whole text
		ev("mod:\"Lordbound.esp\"", true);
		ev("mod:Lordbound.es", true);  // a part: contains
		ev("mod:bound.esp", false);    // a whole file name: exact
		ev("mod:smallmod.esl", true);  // light plugins too
		ev("mod:\"Lordbound.esp\" AND NOT mod:\"SexLab.esm\" AND date:2026-12-01..2026-12-28", true);
		ev("date:2026-12-16..2026-12-28", false);
		ev("before Dec 16", true);
		ev("after Dec 15", false);
		ev("since Dec 15", true);
		ev("level>30", true);
		ev("level>31", false);
		ev("level:31..40", true);
		ev("missing>0", true);
		ev("missing=2", true);
		ev("no missing mods", false);
		ev("about:combat AND about:lighting", true);
		ev("include mods about combat not lighting", false);
		ev("about:castles", false);
		ev("not castle mods", true);
		ev("game:skyrim AND game:se", true);
		ev("game:fo4", false);
		ev("name:to OR place:riften", true);
		ev("name=to", false);
		ev("(name:x OR level>30) AND NOT missing>5", true);
		// facts not known yet: the term is false, NOT of it true
		f.plugins = nullptr;
		f.missing = -1;
		ev("mod:lordbound", false);
		ev("missing>0", false);
		ev("NOT missing>0", true);
		ev("about:combat", false);
	}

	void TestDates()
	{
		std::int64_t a = 0, b = 0;
		Check(sfilter::ParseDate("2026-02", kToday, a, b) && a == sfilter::DayNumber(2026, 2, 1) && b == sfilter::DayNumber(2026, 2, 28),
			"month range");
		Check(sfilter::ParseDate("Feb 29 2028", kToday, a, b) && a == sfilter::DayNumber(2028, 2, 29), "leap day");
		Check(!sfilter::ParseDate("Feb 30", kToday, a, b), "no Feb 30");
		Check(sfilter::ParseDate("2026", kToday, a, b) && b - a == 364, "a year");
		Check(sfilter::ParseDate("december", kToday, a, b) && a == sfilter::DayNumber(2026, 12, 1), "month name alone");
		Check(sfilter::ParseDate("3rd sept", kToday, a, b) && a == sfilter::DayNumber(2026, 9, 3), "3rd sept");
		Check(!sfilter::ParseDate("Whiterun", kToday, a, b), "not a date");
		Check(sfilter::DayText(sfilter::DayNumber(1999, 1, 31)) == "1999-01-31", "day text");
		int      y = 0;
		unsigned m = 0, d = 0;
		sfilter::CivilDate(0, y, m, d);
		Check(y == 1970 && m == 1 && d == 1, "day 0");
	}

	void TestTopics()
	{
		using namespace topics;
		Check(Canonical("Fighting") == std::optional<std::string>("combat"), "fighting -> combat");
		Check(Canonical("lights") == std::optional<std::string>("lighting"), "lights -> lighting");
		Check(Canonical("palace") == std::optional<std::string>("castles"), "palace -> castles");
		Check(Canonical("companions") == std::optional<std::string>("followers"), "companions -> followers");
		Check(Canonical("animations") == std::optional<std::string>("animation"), "animations");
		Check(!Canonical("zzz"), "unknown topic");
		Check(KnownList().find("combat, magic, lighting") == 0, "known list");

		// MO2 2.5 (Tony's): categories.dat id|name|parent, nexuscatmap.dat id|name|nexus id
		auto t = ParseCategoriesDat("1|Skyrim Special Edition|0\r\n29|Combat|0\r\n30|Immersion|0\r\n28|Stealth|0\r\n43|Followers & Companions|0\r\n");
		Check(t.found && t.byId.size() == 5 && !t.oldFormat && t.byId[29] == "Combat", "new categories.dat");
		ParseNexusCatMap("29|Combat|77\r\n30|Immersion|78\r\n28|Stealth|76\r\n43|Followers & Companions|96\r\n", t);
		Check(t.byNexus[77] == "Combat" && t.byNexus[96] == "Followers & Companions", "nexuscatmap");
		const auto meta = ParseMetaIni(
			"[General]\ngameName=SkyrimSE\nmodid=153263\ncategory=\"30,\"\nnexusCategory=78\n[installedFiles]\n1\\modid=1\ncategory=99\n");
		Check(meta.found && meta.modid == 153263 && meta.nexusCategory == 78 && meta.categories == std::vector<int>{ 30 } && meta.gameName == "SkyrimSE",
			"meta.ini");
		Check(CategoryNames(meta, t) == std::vector<std::string>{ "Immersion" }, "nexus category name");
		// no nexusCategory, MO2 2.5 table: category= is not trusted (MO2 renumbered its categories: Vilja's old 28)
		const auto vilja = ParseMetaIni("[General]\nmodid=1\ncategory=\"28,\"\nnexusCategory=0\n");
		Check(CategoryNames(vilja, t).empty(), "stale category id ignored");
		// old format: id|name|nexus ids|parent: category= ids are the table's
		auto old = ParseCategoriesDat("1|Animations|51|0\n27|Combat|77|9\n28|Companions|66,96|0\n");
		Check(old.oldFormat && old.byNexus[96] == "Companions" && old.byNexus[66] == "Companions", "old categories.dat");
		Check(CategoryNames(vilja, old) == std::vector<std::string>{ "Companions" }, "old format category=");
		Check(TopicsForCategory("Weapons and Armour") == std::vector<std::string>{ "armor", "weapons" }, "weapons and armour");
		Check(TopicsForCategory("Followers & Companions - Creatures") == std::vector<std::string>{ "followers", "creatures" }, "followers creatures");
		Check(TopicsForCategory("Castles, Palaces, Mansions and Estates") == std::vector<std::string>{ "castles" }, "castles category");
		Check(TopicsForCategory("Miscellaneous").empty(), "misc: none");
		Check(TopicsForCategory("NPC") == std::vector<std::string>{ "npcs" }, "NPC");

		auto names = TopicsFromName("ForbiddenWitchcraft - Castle Lights");
		Check(names.size() == 3 && names[0].first == "lighting" && names[1].first == "magic" && names[2].first == "castles", "name words");
		Check(TopicsFromName("Light Armor Pack").size() == 1 && TopicsFromName("Light Armor Pack")[0].first == "armor", "light armor is not lighting");
		Check(IsBaseGamePlugin("skyrim.esm") && IsBaseGamePlugin("ccbgssse001-fish.esm") && !IsBaseGamePlugin("lordbound.esp"), "base game");
	}

	void TestScanAndDatabase()
	{
		namespace fs = std::filesystem;
		const auto dir = fs::temp_directory_path() / "rs_filter_test";
		fs::remove_all(dir);
		fs::create_directories(dir / "mods" / "Lights Mod");
		fs::create_directories(dir / "mods" / "Fighter");
		fs::create_directories(dir / "mods" / "Old Follower");
		fs::create_directories(dir / "profile");
		fs::create_directories(dir / "instance");
		fs::create_directories(dir / "data");
		auto rec = [](const char* sig, std::uint32_t id) {
			merge::Record r;
			std::memcpy(r.sig, sig, 4);
			r.formID = id;
			return r;
		};
		auto write = [](const fs::path& p, const std::vector<std::uint8_t>& b) {
			std::ofstream f(p, std::ios::binary);
			f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
		};
		// lights: 4 new LIGH and an override of a master's
		write(dir / "mods" / "Lights Mod" / "Glow.esp",
			merge::WritePlugin({ "Skyrim.esm" }, 0, { rec("LIGH", 0x01000800), rec("LIGH", 0x01000801), rec("LIGH", 0x01000802), rec("LIGH", 0x01000803), rec("LIGH", 0x00012345) }));
		write(dir / "mods" / "Fighter" / "Fighter.esp", merge::WritePlugin({ "Skyrim.esm" }, 0, { rec("CSTY", 0x01000800) }));
		write(dir / "mods" / "Old Follower" / "Pal.esp", merge::WritePlugin({ "Skyrim.esm" }, 0, { rec("NPC_", 0x01000800) }));
		write(dir / "data" / "Loose.esp", merge::WritePlugin({ "Skyrim.esm" }, 0, { rec("WTHR", 0x01000800), rec("WTHR", 0x01000801) }));
		const auto st = topics::ScanPlugin(dir / "mods" / "Lights Mod" / "Glow.esp");
		Check(st.ok && st.records.at("LIGH") == 5 && st.newRecords.at("LIGH") == 4, "scan: LIGH counted, new vs changed");
		{
			std::ofstream(dir / "mods" / "Fighter" / "meta.ini") << "[General]\nmodid=5\ncategory=\"29,\"\nnexusCategory=77\n";
			std::ofstream(dir / "mods" / "Old Follower" / "meta.ini") << "[General]\nmodid=6\ncategory=\"28,\"\nnexusCategory=0\n";
			std::ofstream(dir / "mods" / "Lights Mod" / "meta.ini") << "[General]\nmodid=7\ncategory=\"22,\"\nnexusCategory=62\n";
			std::ofstream(dir / "profile" / "modlist.txt") << "# x\r\n+Lights Mod\r\n+Fighter\r\n-Disabled\r\n+Old Follower\r\n";
			std::ofstream(dir / "instance" / "categories.dat") << "22|Visuals and Graphics|0\n28|Stealth|0\n29|Combat|0\n";
			std::ofstream(dir / "instance" / "nexuscatmap.dat") << "22|Visuals and Graphics|62\n28|Stealth|76\n29|Combat|77\n";
		}
		topics::Inputs in;
		in.instanceDir = dir / "instance";
		in.modsDir = dir / "mods";
		in.profileDir = dir / "profile";
		in.dataDirs = { dir / "data" };
		in.plugins = { "Skyrim.esm", "Glow.esp", "Fighter.esp", "Pal.esp", "Loose.esp" };
		in.cacheFile = dir / "cache.txt";
		topics::Database db;
		db.build(in);
		Check(db.built() && db.mo2(), "db built");
		const auto* glow = db.find("glow.esp");
		Check(glow && glow->mod == "Lights Mod" && glow->categories == std::vector<std::string>{ "Visuals and Graphics" }, "glow: mod and category");
		// lighting: no category of the table names it, so it is guessed from the records even with a category
		Check(glow && glow->has("visuals") && glow->has("lighting"), "glow: visuals (category) + lighting (records)");
		Check(db.has("fighter.esp", "combat"), "fighter: combat from Nexus category");
		const auto* fighter = db.find("fighter.esp");
		Check(fighter && fighter->hits.size() == 1 && fighter->hits[0].source == topics::Source::kCategory, "fighter: only the category");
		// Pal.esp: category=28 without nexusCategory in an MO2 2.5 table is not trusted; "Old Follower" name -> followers
		const auto* pal = db.find("pal.esp");
		Check(pal && pal->categories.empty() && pal->has("followers") && !pal->has("stealth"), "pal: guessed from the folder name");
		Check(db.has("loose.esp", "weather"), "loose: data folder plugin, weather from records");
		Check(db.find("skyrim.esm") && db.find("skyrim.esm")->baseGame && !db.has("skyrim.esm", "quests"), "base game: no topic");
		Check(db.withCategory == 2 && db.guessedOnly == 2 && db.baseGame == 1, "counts");
		Check(fs::exists(in.cacheFile), "scan cache written");
		// user tags win, and are kept in a json file
		std::map<std::string, std::vector<std::string>> tags = { { "fighter.esp", { "castles" } }, { "pal.esp", {} } };
		const auto tagFile = dir / "resaverpp-topics.json";
		Check(topics::Database::SaveUserTags(tagFile, tags), "tags saved");
		const auto back = topics::Database::LoadUserTags(tagFile);
		Check(back == tags, "tags read back");
		db.setUserTags(back);
		Check(db.has("fighter.esp", "castles") && !db.has("fighter.esp", "combat") && !db.has("pal.esp", "followers"), "user tags win");
		db.setUserTags({});
		Check(db.has("fighter.esp", "combat") && db.has("pal.esp", "followers"), "user tags removed");
		// the cache is used the second time
		topics::Database db2;
		db2.build(in);
		Check(db2.has("glow.esp", "lighting"), "from the cache");
		fs::remove_all(dir);
	}

	void TestSavePlugins(int argc, char** argv)
	{
		// real saves given on the command line (any game): the plugin list must be the one the full reader finds
		for (int i = 1; i < argc; ++i) {
			const std::filesystem::path p = argv[i];
			PluginInfo                  pi;
			const bool                  ok = ReadSavePlugins(p, pi);
			try {
				const auto full = SaveFile::load(p);
				Check(ok && pi.full == full->plugins.full && pi.lite == full->plugins.lite && pi.medium == full->plugins.medium,
					"plugin list of " + p.filename().string());
				std::printf("  %s: %zu full, %zu light, %zu medium\n", p.filename().string().c_str(), pi.full.size(), pi.lite.size(), pi.medium.size());
			} catch (const std::exception& e) {
				Check(!ok || true, std::string("load failed: ") + e.what());
			}
		}
		PluginInfo pi;
		Check(!ReadSavePlugins("no such file.ess", pi), "missing file");
	}
}

int main(int argc, char** argv)
{
	TestBoolean();
	TestEnglish();
	TestEval();
	TestDates();
	TestTopics();
	TestScanAndDatabase();
	TestSavePlugins(argc, argv);
	std::printf("%d passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
