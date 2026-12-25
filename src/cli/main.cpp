#include <cctype>
#include <cmath>
#include <tuple>
// ReSaver++ command line - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "core/CellIndex.h"
#include "core/FollowersSky.h"
#include "core/Batch.h"
#include "core/Bsa.h"
#include "core/CliHelp.h"
#include "core/SkyrimLogs.h"
#include "core/ChangeFormData.h"
#include "core/ChangeFormFO4.h"
#include "core/CrashLog.h"
#include "core/Compare.h"
#include "core/ModRemove.h"
#include "core/Report.h"
#include "core/Pex.h"
#include "core/PluginDB.h"

#include <chrono>
#include "core/AssetConflicts.h"
#include "core/LoadOrder.h"
#include "core/MergedPatch.h"
#include "core/Mods.h"
#include "core/Ops.h"
#include "core/ScriptSources.h"
#include "core/Orphans.h"
#include "core/PropertyEdit.h"
#include "core/PluginEdit.h"
#include "core/Placeholder.h"
#include "core/Quests.h"
#include "core/Transplant.h"
#include "core/TransplantFO4.h"
#include "core/SaveBloat.h"
#include "core/LoadOrderCheck.h"
#include "core/LoadOrderFix.h"
#include "core/WorkshopFO4.h"
#include <functional>
#include <map>
#include <set>

#include <algorithm>
#include <fstream>
#include <memory>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace ess;

int Fo4WorldMain(int argc, char** argv);  // WorldF4.cpp: Fallout 4 world items / reset an area (-1: not those options)

namespace
{
	template <class... A>
	std::string Fmt(const char* a_fmt, A... a_args)
	{
		char buf[512];
		std::snprintf(buf, sizeof(buf), a_fmt, a_args...);
		return buf;
	}
}

bool IsFo4CompanionsCommand(int argc, char** argv);  // CompanionsCli.cpp
int  Fo4CompanionsMain(int argc, char** argv);
bool IsFo4EffectsCommand(int argc, char** argv);  // EffectsF4Cli.cpp
int  Fo4EffectsMain(int argc, char** argv);
bool IsCharEffectsCommand(int argc, char** argv);  // CharEffectsCli.cpp
int  CharEffectsMain(int argc, char** argv);

static void Usage()
{
	std::fputs(ess::CliUsage(), stdout);
}

static bool _stricmp_portable(const std::string& a_a, const std::string& a_b)
{
	return a_a.size() == a_b.size() && std::equal(a_a.begin(), a_a.end(), a_b.begin(), [](char x, char y) {
		return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
	});
}

// resaverpp-cli --load-order-check [--sources <mods>] [--profile <dir>] [--game <dir>] [--plugins-txt <file>] [--fo4 | --le]
// resaverpp-cli --fix-load-order [-n] (same options) [--vortex]: moves late masters up (locheck::PlanFix) and writes
//               plugins.txt / loadorder.txt with backups; -n only shows the plan and the changes
static int LoadOrderCheckMain(int argc, char** argv)
{
	std::filesystem::path mods, profile, game, pluginsTxt, overwrite;
	bool                  fo4 = false, le = false, dryRun = false, vortex = false;
	const bool            fix = std::string(argv[1]) == "--fix-load-order";
	for (int i = 2; i < argc; ++i) {
		const std::string a = argv[i];
		auto              next = [&]() -> std::string {
			if (i + 1 >= argc) {
				std::fprintf(stderr, "missing value after %s\n", a.c_str());
				std::exit(1);
			}
			return argv[++i];
		};
		if (a == "--sources") mods = next();
		else if (a == "--profile") profile = next();
		else if (a == "--game") game = next();
		else if (a == "--plugins-txt") pluginsTxt = next();
		else if (a == "--fo4") fo4 = true;
		else if (a == "--le") le = true;
		else if (fix && (a == "-n" || a == "--dry-run")) dryRun = true;
		else if (fix && a == "--vortex") vortex = true;
		else {
			std::fprintf(stderr, "unknown option %s\n", a.c_str());
			return 1;
		}
	}
	bool mo2Found = false;
	if (!mods.empty()) {
		if (auto mo2 = FindMo2Instance(mods)) {
			mo2Found = true;
			if (profile.empty()) profile = mo2->profilesDir / mo2->selectedProfile;
			overwrite = mo2->overwriteDir;
			if (game.empty()) game = mo2->gamePath;
		}
	}
	std::error_code ec;
	fo4 = fo4 || (!game.empty() && std::filesystem::exists(game / "Fallout4.exe", ec));
	le = le || (!game.empty() && std::filesystem::exists(game / "TESV.exe", ec));
	if (pluginsTxt.empty()) {
		pluginsTxt = profile.empty() ? loadorder::GamePluginsTxt(fo4 ? 2 : 0, le) : profile / "plugins.txt";
	}
	ScriptSources src;
	const auto    order = profile.empty() ? std::vector<std::string>{} : LoadModList(profile);
	if (!mods.empty() || !game.empty()) {
		src.scan(mods.empty() ? (game / "Data") : mods, order.empty() ? nullptr : &order, overwrite, game.empty() ? std::filesystem::path{} : game / "Data");
	}
	locheck::Options opt;
	opt.game = fo4 ? locheck::Game::kFallout4 : le ? locheck::Game::kSkyrimLE : locheck::Game::kSkyrimSE;
	opt.loadOrder = merge::ReadLoadOrder(pluginsTxt, game, fo4 ? 2 : -1);
	if (!game.empty()) opt.dataFolder = game / "Data";
	opt.dataIsVirtual = !profile.empty();  // (126) a Mod Organizer profile: its plugins are not in the real Data folder
	opt.findPlugin = [&](const std::string& a_name) -> std::optional<std::filesystem::path> {
		if (auto p = src.pluginPath(a_name)) {
			return p;
		}
		if (!game.empty()) {
			const auto f = game / "Data" / a_name;
			std::error_code e2;
			if (std::filesystem::exists(f, e2)) {
				return f;
			}
		}
		return std::nullopt;
	};
	std::printf("load order: %zu plugins (%s)\n", opt.loadOrder.size(), pluginsTxt.string().c_str());
	const auto r = locheck::Check(opt);
	if (!fix) {
		for (const auto& l : locheck::Describe(r)) {
			std::printf("%s\n", l.c_str());
		}
		return r.hasErrors() ? 2 : 0;
	}
	for (const auto& f : r.findings) {
		if (!f.lateMaster.empty()) {
			std::printf("%s: %s\n", locheck::SeverityWord(f.severity), f.text.c_str());
		}
	}
	const auto plan = locheck::PlanFix(r, lofix::EnabledLines(pluginsTxt));
	if (!plan.ok) {
		std::printf("%s\n", plan.error.c_str());
		return 1;
	}
	if (plan.moves.empty()) {
		std::printf("No master loads after a plugin that needs it: nothing to fix.\n");
		return 0;
	}
	std::printf("\nPlanned moves (%zu; #n = position among the enabled plugins in %s, counting from 0):\n", plan.moves.size(),
		pluginsTxt.filename().string().c_str());
	for (const auto& m : plan.moves) {
		std::printf("  %s\n", locheck::MoveText(m).c_str());
	}
	// which mod manager reads these files: a Mod Organizer profile, Vortex (the game's own plugins.txt is its load order)
	// or none
	const auto manager = (!profile.empty() || mo2Found) ? lofix::Manager::kMo2
	                     : (vortex || (!game.empty() && FindVortexDeployment(game))) ? lofix::Manager::kVortex
	                                                                                  : lofix::Manager::kNone;
	const auto targets = lofix::TargetsFor(pluginsTxt, manager);
	std::vector<std::string> oldOrder;
	for (const auto& p : r.plugins) {
		oldOrder.push_back(p.name);
	}
	const auto w = lofix::Write(targets, plan, oldOrder, dryRun);
	std::printf("\n");
	for (const auto& f : w.files) {
		if (f.changed) {
			std::printf("%s", lofix::Diff(f.before, f.after, f.file.string()).c_str());
		} else {
			std::printf("%s: no change\n", f.file.string().c_str());
		}
		for (const auto& sk : f.skipped) {
			std::printf("  (skipped in %s: %s)\n", f.file.filename().string().c_str(), sk.c_str());
		}
		if (!f.backup.empty()) {
			std::printf("  backup: %s\n", f.backup.string().c_str());
		}
	}
	std::printf("\n%s\n", w.message.c_str());
	if (w.ok && !dryRun) {
		std::printf("%s\n", lofix::AfterWriteNote(manager, false, true).c_str());
		// check again from the written files
		locheck::Options again = opt;
		again.loadOrder = merge::ReadLoadOrder(pluginsTxt, game, fo4 ? 2 : -1);
		const auto r2 = locheck::Check(again);
		std::size_t late = 0;
		for (const auto& f : r2.findings) {
			late += f.lateMaster.empty() ? 0 : 1;
		}
		std::printf("Checked again: %zu master(s) loading after a plugin that needs them.\n", late);
		return late ? 2 : 0;
	}
	return w.ok ? 0 : 1;
}

// resaverpp-cli --merged-patch <out.esp> --sources <mods> [--profile <dir>] [--game <dir>] [--plugins-txt <file>] [--language <lang>]
//               [--fo4] [--no-esl]
static int MergedPatchMain(int argc, char** argv)
{
	if (argc < 3) {
		Usage();
		return 1;
	}
	const std::filesystem::path out = argv[2];
	std::filesystem::path       mods, profile, game, pluginsTxt, overwrite;
	std::string                 language = "english";
	int                         maxRisk = 2;
	bool                        fo4 = false, light = true;
	for (int i = 3; i < argc; ++i) {
		const std::string a = argv[i];
		auto              next = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "missing value after %s\n", a.c_str());
                std::exit(1);
            }
            return argv[++i];
		};
		if (a == "--sources") mods = next();
		else if (a == "--profile") profile = next();
		else if (a == "--game") game = next();
		else if (a == "--plugins-txt") pluginsTxt = next();
		else if (a == "--overwrite") overwrite = next();
		else if (a == "--language") language = next();
		else if (a == "--only-safe" || a == "--no-risky") maxRisk = a == "--only-safe" ? 0 : 1;
		else if (a == "--fo4") fo4 = true;
		else if (a == "--no-esl") light = false;
		else {
			std::fprintf(stderr, "unknown option %s\n", a.c_str());
			return 1;
		}
	}
	if (mods.empty()) {
		std::fprintf(stderr, "--sources <MO2 mods folder or game Data folder> is needed\n");
		return 1;
	}
	if (std::error_code sec; !std::filesystem::is_directory(mods, sec)) {
		if (game.empty()) {
			std::fprintf(stderr, "error: the --sources folder does not exist: %s\n", mods.string().c_str());
			return 1;
		}
		std::fprintf(stderr, "warning: the --sources folder does not exist: %s; only the game's Data folder (%s) is read\n",
			mods.string().c_str(), (game / "Data").string().c_str());
	}
	if (auto mo2 = FindMo2Instance(mods)) {
		if (profile.empty()) profile = mo2->profilesDir / mo2->selectedProfile;
		if (overwrite.empty()) overwrite = mo2->overwriteDir;
		if (game.empty()) game = mo2->gamePath;
	}
	{
		std::error_code ec;
		fo4 = fo4 || (!game.empty() && std::filesystem::exists(game / "Fallout4.exe", ec));  // Fallout 4's game folder
	}
	if (pluginsTxt.empty()) {
		pluginsTxt = profile.empty() ? loadorder::GamePluginsTxt(fo4 ? 2 : 0) : profile / "plugins.txt";
	}
	const auto order = profile.empty() ? std::vector<std::string>{} : LoadModList(profile);
	ScriptSources src;
	const auto    t0 = std::chrono::steady_clock::now();
	src.scan(mods, order.empty() ? nullptr : &order, overwrite, game.empty() ? std::filesystem::path{} : game / "Data");
	std::printf("scanned %zu mod folders, %zu strings files\n", src.modsScanned, src.stringsFiles.size());
	merge::Options opt;
	opt.loadOrder = merge::ReadLoadOrder(pluginsTxt, game, fo4 ? 2 : -1);
	opt.language = language;
	opt.game = fo4 ? 2 : -1;  // -1: Fallout 4 when Fallout4.esm is in the load order
	opt.light = light;
	opt.patchName = out.filename().string();
	for (int c = 0; c < static_cast<int>(merge::Category::kCount); ++c) {
		opt.enabled[c] = merge::CategoryRisk(static_cast<merge::Category>(c)) <= maxRisk;
	}
	merge::UseSources(opt, src);
	std::printf("load order: %zu plugins (%s)\n", opt.loadOrder.size(), pluginsTxt.string().c_str());
	const auto r = merge::Build(opt);
	const auto secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	if (!r.ok) {
		std::fprintf(stderr, "error: %s\n", r.error.c_str());
		return 2;
	}
	{
		std::ofstream f(out, std::ios::binary);
		f.write(reinterpret_cast<const char*>(r.file.data()), static_cast<std::streamsize>(r.file.size()));
	}
	for (const auto& w : r.fixes) {
		std::printf("fixed: %s\n", w.c_str());
	}
	for (const auto& w : r.warnings) {
		std::printf("warning: %s\n", w.c_str());
	}
	auto rep = out;
	rep.replace_extension(".txt");
	std::ofstream(rep) << r.report();
	std::printf("%zu plugins read, %zu conflicting records, %zu merged, %zu not merged, %zu masters; %.1f s\nwrote %s and %s\n", r.pluginsRead,
		r.conflicts, r.merged.size(), r.skipped.size(), r.masters.size(), secs, out.string().c_str(), rep.string().c_str());
	return 0;
}

// resaverpp-cli --file-conflicts <report.txt> --sources <mods> [--profile <dir>] [--game <dir>] [--overwrite <dir>]
static int FileConflictsMain(int argc, char** argv)
{
	if (argc < 3) {
		Usage();
		return 1;
	}
	const std::filesystem::path out = argv[2];
	assets::Input               in;
	std::filesystem::path       profile, game;
	for (int i = 3; i < argc; ++i) {
		const std::string a = argv[i];
		auto              next = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "missing value after %s\n", a.c_str());
                std::exit(1);
            }
            return argv[++i];
		};
		if (a == "--sources") in.modsDir = next();
		else if (a == "--profile") profile = next();
		else if (a == "--game") game = next();
		else if (a == "--overwrite") in.overwrite = next();
		else {
			std::fprintf(stderr, "unknown option %s\n", a.c_str());
			return 1;
		}
	}
	if (auto mo2 = in.modsDir.empty() ? std::nullopt : FindMo2Instance(in.modsDir)) {
		if (profile.empty()) profile = mo2->profilesDir / mo2->selectedProfile;
		if (in.overwrite.empty()) in.overwrite = mo2->overwriteDir;
		if (game.empty()) game = mo2->gamePath;
	}
	if (!profile.empty()) {
		in.modsLowFirst = LoadModList(profile);
		std::reverse(in.modsLowFirst.begin(), in.modsLowFirst.end());
	}
	if (!game.empty()) in.gameData = game / "Data";
	{
		std::error_code ec;
		in.fo4 = !game.empty() && std::filesystem::exists(game / "Fallout4.exe", ec);  // Fallout 4: .ba2 archives, its own order
	}
	in.loadOrder = merge::ReadLoadOrder(profile.empty() ? loadorder::GamePluginsTxt(in.fo4 ? 2 : 0) : profile / "plugins.txt", game, in.fo4 ? 2 : -1);
	const auto t0 = std::chrono::steady_clock::now();
	const auto r = assets::Find(in);
	std::ofstream(out) << r.report();
	std::printf("%zu files, %zu archives, %zu mod folders; %zu conflicting paths (%zu scripts), %zu mod pairs; %.1f s\nwrote %s\n", r.files,
		r.archives, r.modsRead, r.conflicts.size(), r.scriptConflicts, r.pairs.size(),
		std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), out.string().c_str());
	return 0;
}

// resaverpp-cli --bsa-list <bsa|ba2> [text] / --bsa-extract <bsa|ba2> <out> [text] [--overwrite]
static int BsaMain(int argc, char** argv)
{
	const std::string mode = argv[1];
	if (mode == "--bsa-find") {
		if (argc < 4) {
			std::fputs("--bsa-find needs a folder and a text\n", stderr);
			return 1;
		}
		std::string text = argv[3];
		for (auto& c : text) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		std::replace(text.begin(), text.end(), '/', '\\');
		std::size_t     archives = 0, hits = 0;
		std::error_code ec;
		for (std::filesystem::recursive_directory_iterator it(std::filesystem::u8path(argv[2]), std::filesystem::directory_options::skip_permission_denied, ec), end;
			 !ec && it != end; it.increment(ec)) {
			if (it.depth() > 3) {
				it.disable_recursion_pending();
			}
			auto ext = it->path().extension().string();
			for (auto& c : ext) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			if (!it->is_regular_file(ec) || (ext != ".bsa" && ext != ".ba2")) {
				continue;
			}
			++archives;
			try {
				BsaArchive bsa(it->path());
				for (const auto& e : bsa.entries()) {
					if (e.path.find(text) != std::string::npos) {
						const auto u = it->path().u8string();
						std::printf("%s : %s\n", std::string(u.begin(), u.end()).c_str(), e.path.c_str());
						if (++hits >= 500) {
							std::puts("... (500 shown; search for something narrower)");
							return 0;
						}
					}
				}
			} catch (const std::exception& e) {
				std::fprintf(stderr, "%s: %s\n", it->path().string().c_str(), e.what());
			}
		}
		std::printf("%zu match(es) in %zu archive(s)\n", hits, archives);
		return 0;
	}
	try {
		if (argc < 3) {
			std::fputs("missing the BSA or BA2 file\n", stderr);
			return 1;
		}
		BsaArchive bsa(std::filesystem::u8path(argv[2]));
		if (mode == "--bsa-list") {
			std::string filter = argc > 3 ? argv[3] : "";
			for (auto& c : filter) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			std::replace(filter.begin(), filter.end(), '/', '\\');
			std::size_t n = 0;
			for (const auto& e : bsa.entries()) {
				if (filter.empty() || e.path.find(filter) != std::string::npos) {
					std::printf("%10u  %s\n", e.size, e.path.c_str());
					++n;
				}
			}
			std::printf("%zu of %zu files (%s)\n", n, bsa.entries().size(), bsa.kind().c_str());
			return 0;
		}
		if (argc < 4) {
			std::fputs("--bsa-extract needs an output folder\n", stderr);
			return 1;
		}
		bool        overwrite = false;
		std::string filter;
		for (int i = 4; i < argc; ++i) {
			if (std::string(argv[i]) == "--overwrite") {
				overwrite = true;
			} else {
				filter = argv[i];
			}
		}
		const auto r = ExtractBsa(bsa, std::filesystem::u8path(argv[3]), filter, overwrite);
		std::printf("written %zu file(s) (%.1f MB), kept %zu already there, %zu failed\n", r.written, r.bytes / 1048576.0, r.skipped, r.failed);
		for (const auto& e : r.errors) {
			std::printf("  %s\n", e.c_str());
		}
		return r.failed ? 2 : 0;
	} catch (const std::exception& e) {
		std::fprintf(stderr, "error: %s\n", e.what());
		return 2;
	}
}

// resaverpp-cli --analyze-logs [<My Games folder>] [--days <n>]
int CosaveMain(int argc, char** argv);  // CosaveCli.cpp
int CompileMain(int argc, char** argv);  // CompileCli.cpp
int StageCheckMain(int argc, char** argv);  // StageCheckCli.cpp
int QuestInfoMain(int argc, char** argv);   // StageCheckCli.cpp

static int AnalyzeLogsMain(int argc, char** argv)
{
	std::vector<std::filesystem::path> myGames;
	logs::Options                      opt;
	for (int i = 2; i < argc; ++i) {
		const std::string a = argv[i];
		if (a == "--days" && i + 1 < argc) {
			opt.days = std::atoi(argv[++i]);
		} else {
			myGames.emplace_back(a);
		}
	}
	if (myGames.empty()) {
		if (const char* up = std::getenv("USERPROFILE")) {
			myGames.push_back(std::filesystem::path(up) / "Documents" / "My Games");
			myGames.push_back(std::filesystem::path(up) / "OneDrive" / "Documents" / "My Games");
		}
		if (const char* home = std::getenv("HOME")) {
			myGames.push_back(std::filesystem::path(home) / "Documents" / "My Games");
		}
	}
	const auto files = logs::Find(logs::Folders(myGames, {}));
	std::fputs(logs::ToText(logs::Analyze(files, opt)).c_str(), stdout);
	return 0;
}

#ifdef _WIN32
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>
#	include <shellapi.h>
#endif

int StarfieldMain(int argc, char** argv);  // StarfieldCli.cpp

int main(int argc, char** argv)
{
#ifdef _WIN32
	// The arguments as UTF-8 (what std::filesystem::path takes from text with MinGW): main's argv is in the Windows code
	// page, where a file or folder name with Chinese (on a non-Chinese Windows) already turned into '?'. Output in UTF-8.
	static std::vector<std::string> u8args;
	static std::vector<char*>       u8argv;
	if (int wargc = 0; LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc)) {
		for (int i = 0; i < wargc; ++i) {
			const int n = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0, nullptr, nullptr);
			std::string a(static_cast<std::size_t>(n > 0 ? n - 1 : 0), '\0');
			if (n > 1) {
				WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, a.data(), n, nullptr, nullptr);
			}
			u8args.push_back(std::move(a));
		}
		LocalFree(wargv);
		for (auto& a : u8args) {
			u8argv.push_back(a.data());
		}
		u8argv.push_back(nullptr);
		argc = wargc;
		argv = u8argv.data();
	}
	SetConsoleOutputCP(CP_UTF8);
#endif
	if (argc < 2 || !std::strcmp(argv[1], "-h") || !std::strcmp(argv[1], "--help")) {
		Usage();
		return argc < 2 ? 1 : 0;
	}
	std::string              in = argv[1], out;
	{
		std::string low = in;
		for (auto& c : low) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		if (low.size() > 4 && low.ends_with(".pex")) {
			try {
				const auto file = pex::ReadFile(in);
				const bool psc = argc > 2 && std::string(argv[2]) == "--psc";
				std::vector<std::string> warnings;
				for (const auto& l : psc ? pex::Decompile(file, &warnings) : pex::Disassemble(file)) {
					std::puts(l.c_str());
				}
				for (const auto& w : warnings) {
					std::fprintf(stderr, "warning: %s\n", w.c_str());
				}
				return 0;
			} catch (const std::exception& e) {
				std::fprintf(stderr, "error: %s\n", e.what());
				return 2;
			}
		}
	}
	if (const int r = StarfieldMain(argc, argv); r >= 0) {  // Starfield saves (StarfieldCli.cpp)
		return r;
	}
	if (std::string(argv[1]) == "--cell-index" && (argc == 3 || (argc == 4 && std::string(argv[3]) == "--repair"))) {
		// resaverpp-cli --cell-index <plugin> [--repair]: checks (or rebuilds) the worldspaces' cell index (OFST)
		const std::filesystem::path plugin = argv[2];
		if (argc == 4) {
			const auto r = ess::cellindex::RepairPlugin(plugin);
			std::printf("%s\n", r.message.c_str());
			return r.ok ? 0 : 1;
		}
		const auto c = ess::cellindex::CheckPlugin(plugin);
		if (!c.ok) {
			std::printf("could not read: %s\n", c.error.c_str());
			return 1;
		}
		for (const auto& w : c.worlds) {
			std::printf("%-32s %6zu cells  %6zu wrong\n", w.name.c_str(), w.cells, w.wrong);
		}
		std::printf("%zu wrong entr%s in all\n", c.wrong(), c.wrong() == 1 ? "y" : "ies");
		return c.wrong() ? 2 : 0;
	}
	if (std::string(argv[1]) == "--plugin-property" && (argc == 6 || argc == 7)) {
		// resaverpp-cli --plugin-property <plugin> <record id> <script> <property> [<value id>]: read (or set) an object
		// property in a plugin's script data; ids as the plugin writes them (master index in the top byte)
		const std::filesystem::path plugin = argv[2];
		const auto rec = static_cast<std::uint32_t>(std::stoul(argv[3], nullptr, 16));
		if (argc == 6) {
			std::printf("%08X\n", ess::plugedit::GetObjectProperty(plugin, rec, argv[4], argv[5]));
			return 0;
		}
		const auto r = ess::plugedit::SetObjectProperty(plugin, rec, argv[4], argv[5], static_cast<std::uint32_t>(std::stoul(argv[6], nullptr, 16)));
		std::printf("%s\n", r.message.c_str());
		return r.ok ? 0 : 1;
	}
	if (std::string(argv[1]) == "--merged-patch") {
		return MergedPatchMain(argc, argv);
	}
	if (std::string(argv[1]) == "--load-order-check" || std::string(argv[1]) == "--fix-load-order") {
		return LoadOrderCheckMain(argc, argv);
	}
	if (std::string(argv[1]) == "--file-conflicts") {
		return FileConflictsMain(argc, argv);
	}
	if (std::string(argv[1]) == "--bsa-list" || std::string(argv[1]) == "--bsa-extract" || std::string(argv[1]) == "--bsa-find") {
		return BsaMain(argc, argv);
	}
	if (std::string(argv[1]) == "--analyze-logs") {
		return AnalyzeLogsMain(argc, argv);
	}
	if (std::string(argv[1]) == "--compile") {
		return CompileMain(argc, argv);
	}
	// v89: "--cosave" is a mode of its own, but "<save> --cosave ..." works as well (the AI writes it that way)
	for (int i = 1; i < argc; ++i) {
		if (std::string(argv[i]) == "--cosave") {
			std::vector<char*> a{ argv[0], argv[i] };
			for (int k = 1; k < argc; ++k) {
				if (k != i) {
					a.push_back(argv[k]);
				}
			}
			a.push_back(nullptr);
			return CosaveMain(argc, a.data());
		}
	}
	if (std::string(argv[1]) == "--stage-check") {
		return StageCheckMain(argc, argv);
	}
	if (std::string(argv[1]) == "--quest-info") {
		return QuestInfoMain(argc, argv);
	}
	if (IsFo4CompanionsCommand(argc, argv)) {
		return Fo4CompanionsMain(argc, argv);
	}
	if (IsCharEffectsCommand(argc, argv)) {
		return CharEffectsMain(argc, argv);
	}
	if (IsFo4EffectsCommand(argc, argv)) {
		return Fo4EffectsMain(argc, argv);
	}
	if (const int r = Fo4WorldMain(argc, argv); r >= 0) {
		return r;
	}
	std::vector<std::string> purge;
	bool                     fixMcm = false, delForms = false, keepInst = false, unattached = false, undefined = false, termUndef = false, nonexist = false, stranded = false;
	std::size_t              top = 20;
	bool                     modsView = false;
	std::string              sources, profile, removeMod, game, findText;
	bool                     names = false, havok = false, purify = false, batchAll = false, repMods = false, repAnom = false;
	std::string              batchFile, compareWith, reportFile, transplantFrom;
	bool                     dryRun = false, spawned = false, spawnedGone = false, charged = false, allowDamaged = false;
	bool                     pathIdles = false, fixPathIdles = false;
	bool                     followersView = false, beastView = false, stuckStagesView = false, fixFollowerCount = false, fixAnimalCount = false, clearStuckMovement = false;
	std::vector<std::uint32_t> clearTeammates;
	int                      fixCharges = 0;
	bool                     questsView = false;
	bool journalOnly = false;
	std::uint32_t removeFlagForm = 0;
	int removeFlagBit = -1;
	std::uint32_t removeExtraForm = 0, resetAiForm = 0;
	std::vector<std::tuple<std::string, std::string, std::string>> setProps;
	std::vector<std::uint32_t> moveToPlayer;
	bool          npcsView = false;
	bool          ghostView = false;  // --ghost-actors
	std::string   crashLogFile;
	bool          removeCrashActors = false;
	std::vector<std::uint32_t> deleteForms;
	std::string   npcFilter;
	std::vector<std::pair<std::string, std::string>> renamePlugins;
	std::vector<std::pair<std::string, std::string>> placeholders;  // --placeholder <plugin> <folder for its file>
	bool          playerView = false;
	bool          fo4CfStats = false;
	std::vector<std::uint32_t> fo4Cfs;  // --fo4-cf: refids or form ids to show
	bool          describeView = false;  // what the save is made of (for support requests)
	bool          effectsView = false;
	std::vector<std::size_t> removeEffects;
	int           playerGold = -1;
	bool          journalInfo = false, restoreJournal = false;
	int           dropJournalFront = 0;  // test: drop the first N quests' entries, as the game does when the list is full
	std::vector<std::pair<std::uint32_t, int>> fo4PerkEdits;
	int           fo4Level = -1;
	std::string   fo4Transplant;  // --fo4-transplant <old save>
	bool          bloatView = false;  // --bloat
	std::string   bloatCompare;       // --bloat-compare <older save>
	bool          fo4Settlements = false;  // --fo4-settlements
	std::vector<std::tuple<std::string, std::optional<float>, std::optional<float>>> fo4Budgets;  // --fo4-reset-budget / --fo4-set-budget
	bool          fo4TransplantWrite = false;
	double        fo4Xp = -1;  // --fo4-set-perk (rank) / --fo4-remove-perk (-1)
	std::vector<std::pair<std::string, float>> playerSkills;
	std::vector<std::tuple<std::uint32_t, int, int>> playerBounties;
	std::vector<std::pair<std::string, std::vector<std::string>>> playerEdits;  // the other player edits, in order
	std::string   removeExtraName;
	std::string              questFilter;
	modremove::Options       removeOpt;
	bool                     clearFloods = false;  // --clear-floods [Script.Event]
	std::set<std::string>    floodKeys;
	for (int i = 2; i < argc; ++i) {
		const std::string a = argv[i];
		auto              next = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "missing value after %s\n", a.c_str());
                std::exit(1);
            }
            return argv[++i];
		};
		if (a == "--purge-script") {
			purge.push_back(next());
		} else if (a == "--delete-forms") {
			delForms = true;
		} else if (a == "--fix-mcm") {
			fixMcm = true;
		} else if (a == "--keep-instances") {
			keepInst = true;
		} else if (a == "--remove-unattached") {
			unattached = true;
		} else if (a == "--remove-undefined") {
			undefined = true;
		} else if (a == "--terminate-undefined") {
			termUndef = true;
		} else if (a == "--remove-stranded-threads") {
			stranded = true;
		} else if (a == "--clear-floods") {
			clearFloods = true;
			// optional Script.Event (not an option, not a save file)
			if (i + 1 < argc && argv[i + 1][0] != '-' && std::string(argv[i + 1]).find('.') != std::string::npos &&
				!std::filesystem::exists(argv[i + 1])) {
				floodKeys.insert(argv[++i]);
			}
		} else if (a == "--remove-nonexistent") {
			nonexist = true;
		} else if (a == "--set-property") {
			const auto obj = next();
			const auto prop = next();
			setProps.emplace_back(obj, prop, next());
		} else if (a == "--remove-extra") {
			removeExtraForm = static_cast<std::uint32_t>(std::stoul(next(), nullptr, 16));
			removeExtraName = next();
		} else if (a == "--describe") {
			describeView = true;
		} else if (a == "--player") {
			playerView = true;
		} else if (a == "--fo4-cf") {
			fo4Cfs.push_back(static_cast<std::uint32_t>(std::stoul(next(), nullptr, 16)));
		} else if (a == "--fo4-cf-stats") {
			fo4CfStats = true;
		} else if (a == "--fo4-perks") {
			fo4CfStats = true;
		} else if (a == "--fo4-set-perk") {
			const auto v = next();
			const auto c = v.find(':');
			if (c == std::string::npos) {
				std::fprintf(stderr, "--fo4-set-perk needs <perk formid>:<rank>\n");
				return 1;
			}
			fo4PerkEdits.push_back({ static_cast<std::uint32_t>(std::stoul(v.substr(0, c), nullptr, 16)), std::stoi(v.substr(c + 1)) });
		} else if (a == "--fo4-set-level") {
			fo4Level = std::atoi(next().c_str());
		} else if (a == "--fo4-transplant") {
			fo4Transplant = next();
		} else if (a == "--bloat") {
			bloatView = true;
		} else if (a == "--bloat-compare") {
			bloatView = true;
			bloatCompare = next();
		} else if (a == "--fo4-settlements") {
			fo4Settlements = true;
		} else if (a == "--fo4-reset-budget") {
			fo4Budgets.emplace_back(next(), 0.0f, 0.0f);
		} else if (a == "--fo4-set-budget") {
			// <workshop>:<draws>:<triangles>, "-" leaves one alone
			const auto v = next();
			const auto c1 = v.find(':'), c2 = c1 == std::string::npos ? c1 : v.find(':', c1 + 1);
			if (c2 == std::string::npos) {
				std::fprintf(stderr, "--fo4-set-budget needs <workshop formid>:<draws>:<triangles> (\"-\" leaves one as it is)\n");
				return 1;
			}
			auto num = [](const std::string& t) -> std::optional<float> {
				if (t == "-") return std::nullopt;
				return static_cast<float>(std::atof(t.c_str()));
			};
			fo4Budgets.emplace_back(v.substr(0, c1), num(v.substr(c1 + 1, c2 - c1 - 1)), num(v.substr(c2 + 1)));
		} else if (a == "--fo4-transplant-write") {
			fo4TransplantWrite = true;
		} else if (a == "--fo4-set-xp") {
			fo4Xp = std::atof(next().c_str());
		} else if (a == "--fo4-remove-perk") {
			fo4PerkEdits.push_back({ static_cast<std::uint32_t>(std::stoul(next(), nullptr, 16)), -1 });
		} else if (a == "--effects") {
			effectsView = true;
		} else if (a == "--remove-effect") {
			// one index or several, separated by commas (the numbers --effects shows)
			const auto list = next();
			std::size_t start = 0;
			for (std::size_t i = 0; i <= list.size(); ++i) {
				if (i == list.size() || list[i] == ',') {
					if (i > start) {
						removeEffects.push_back(static_cast<std::size_t>(std::stoul(list.substr(start, i - start))));
					}
					start = i + 1;
				}
			}
		} else if (a == "--journal") {
			journalInfo = true;
		} else if (a == "--restore-journal") {
			restoreJournal = true;
		} else if (a == "--drop-journal-front") {
			dropJournalFront = std::atoi(next().c_str());
		} else if (a == "--set-gold") {
			playerGold = std::atoi(next().c_str());
		} else if (a == "--set-skill") {
			const auto name = next();
			playerSkills.emplace_back(name, static_cast<float>(std::atof(next().c_str())));
		} else if (a == "--set-level" || a == "--set-xp" || a == "--set-perks" || a == "--set-souls" || a == "--reset-av" ||
				   a == "--clear-av-mods" || a == "--remove-item" || a == "--remove-spell" || a == "--clear-crimes") {
			playerEdits.push_back({ a, { next() } });
		} else if (a == "--set-av" || a == "--set-item" || a == "--set-legendary") {
			const auto x = next();
			playerEdits.push_back({ a, { x, next() } });
		} else if (a == "--set-bounty") {
			const auto fac = static_cast<std::uint32_t>(std::stoul(next(), nullptr, 16));
			const int  v = std::atoi(next().c_str());
			const int  nv = std::atoi(next().c_str());
			playerBounties.emplace_back(fac, v, nv);
		} else if (a == "--move-to-player") {
			moveToPlayer.push_back(static_cast<std::uint32_t>(std::stoul(next(), nullptr, 16)));
		} else if (a == "--crash-log") {
			crashLogFile = next();
		} else if (a == "--remove-crash-actors") {
			removeCrashActors = true;
		} else if (a == "--delete-form") {
			deleteForms.push_back(static_cast<std::uint32_t>(std::stoul(next(), nullptr, 16)));
		} else if (a == "--ghost-actors") {
			ghostView = true;
		} else if (a == "--npcs") {
			npcsView = true;
			if (i + 1 < argc && argv[i + 1][0] != '-') {
				npcFilter = argv[++i];
			}
		} else if (a == "--placeholder") {
			const auto plugin = next();
			placeholders.emplace_back(plugin, next());
		} else if (a == "--rename-plugin") {
			const auto from = next();
			renamePlugins.emplace_back(from, next());
		} else if (a == "--reset-ai") {
			resetAiForm = static_cast<std::uint32_t>(std::stoul(next(), nullptr, 16));
		} else if (a == "--remove-flag") {
			removeFlagForm = static_cast<std::uint32_t>(std::stoul(next(), nullptr, 16));
			removeFlagBit = std::atoi(next().c_str());
		} else if (a == "--journal") {
			questsView = true;
			journalOnly = true;
		} else if (a == "--quests") {
			questsView = true;
			if (i + 1 < argc && argv[i + 1][0] != '-') {
				questFilter = argv[++i];
			}
		} else if (a == "--allow-damaged") {
			allowDamaged = true;
		} else if (a == "--path-idles") {
			pathIdles = true;
		} else if (a == "--fix-path-idles") {
			fixPathIdles = true;
		} else if (a == "--followers") {
			followersView = true;
		} else if (a == "--beast-form") {
			beastView = true;
		} else if (a == "--stuck-stages") {
			stuckStagesView = true;
		} else if (a == "--fix-follower-count") {
			fixFollowerCount = true;
		} else if (a == "--fix-animal-count") {
			fixAnimalCount = true;
		} else if (a == "--clear-stuck-movement") {
			clearStuckMovement = true;
		} else if (a == "--clear-teammate") {
			// one form id or several, separated by commas (hex, as --followers shows them)
			const auto list = next();
			std::size_t start = 0;
			for (std::size_t i = 0; i <= list.size(); ++i) {
				if (i == list.size() || list[i] == ',') {
					if (i > start) {
						clearTeammates.push_back(static_cast<std::uint32_t>(std::stoul(list.substr(start, i - start), nullptr, 16)));
					}
					start = i + 1;
				}
			}
		} else if (a == "--charged") {
			charged = true;
		} else if (a == "--fix-charges") {
			fixCharges = std::atoi(next().c_str());
		} else if (a == "--spawned") {
			spawned = true;
		} else if (a == "--remove-spawned-gone") {
			spawnedGone = true;
		} else if (a == "-o") {
			out = next();
		} else if (a == "--mods") {
			modsView = true;
		} else if (a == "--sources") {
			sources = next();
		} else if (a == "--profile") {
			profile = next();
		} else if (a == "--remove-mod") {
			removeMod = next();
		} else if (a == "--keep-other-objects") {
			removeOpt.otherObjects = false;
		} else if (a == "--keep-spawned") {
			removeOpt.spawnedObjects = false;
		} else if (a == "--reset-havok") {
			havok = true;
		} else if (a == "--purify-formlists") {
			purify = true;
		} else if (a == "--batch") {
			batchFile = next();
		} else if (a == "--batch-all") {
			batchAll = true;
		} else if (a == "--transplant") {
			transplantFrom = next();
		} else if (a == "--compare") {
			compareWith = next();
		} else if (a == "--report") {
			reportFile = next();
		} else if (a == "--report-mods") {
			repMods = true;
		} else if (a == "--report-anomalies") {
			repAnom = true;
		} else if (a == "--names") {
			names = true;
		} else if (a == "--find") {
			findText = next();
			names = true;
		} else if (a == "--game") {
			game = next();
		} else if (a == "--dry-run") {
			dryRun = true;
		} else if (a == "--top") {
			top = std::stoul(next());
		} else {
			std::fprintf(stderr, "unknown option %s\n", a.c_str());
			Usage();
			return 1;
		}
	}

	// two snapshots: resaverpp-cli good.txt --transplant bad.txt
	if (!transplantFrom.empty() && std::filesystem::path(in).extension() == ".txt") {
		using namespace ess::transplant;
		const auto good = ReadSnapshot(in);
		Snapshot bad;
		if (std::filesystem::path(transplantFrom).extension() == ".txt") {
			bad = ReadSnapshot(transplantFrom);
		} else if (auto bs = ess::SaveFile::load(transplantFrom)) {
			bad = FromSave(*bs, std::filesystem::path(transplantFrom).filename().string());  // partial: read without the game
		}
		if (!good.valid || !bad.valid) {
			std::fprintf(stderr, "%s%s\n", good.error.c_str(), bad.error.c_str());
			return 1;
		}
		std::size_t journal = 0, background = 0;
		for (const auto& ch : Diff(good, bad)) {
			if (ch.cat != Category::kQuests) {
				continue;
			}
			(ch.background ? background : journal) += 1;
			std::printf("  %s %s\n", ch.background ? "[background, unticked]" : "[journal, ticked]   ", ch.label.c_str());
		}
		std::printf("quests: %zu journal, %zu background\n", journal, background);
		return 0;
	}
	try {
		std::unique_ptr<SaveFile> save;
		try {
			save = SaveFile::load(in);
		} catch (const std::exception& e) {
			// cannot be opened: say what is wrong with the file
			std::fprintf(stderr, "error: %s\n\nWhat is wrong with this save:\n", e.what());
			for (const auto& line : DiagnoseDamagedSave(in)) {
				std::fprintf(stderr, "%s\n", line.c_str());
			}
			return 2;
		}
		auto* p = save->papyrus();
		if (!save->problems.empty()) {
			std::fprintf(stderr, "warning: this save has structural problems; it may not be written back faithfully:\n");
			for (const auto& pr : save->problems) {
				std::fprintf(stderr, "  - %s\n", pr.c_str());
			}
		}
		const bool edits = !purge.empty() || unattached || undefined || termUndef || stranded || clearFloods || nonexist || !removeMod.empty() || fixMcm || havok || purify || !batchFile.empty() || spawnedGone || fixCharges > 0 || fixPathIdles || removeFlagBit >= 0 || !removeExtraName.empty() || resetAiForm != 0 || !moveToPlayer.empty() || !renamePlugins.empty() || !placeholders.empty() || playerGold >= 0 || restoreJournal || dropJournalFront > 0 || !fo4PerkEdits.empty() || fo4Level >= 0 || fo4Xp >= 0 || fo4TransplantWrite || !fo4Budgets.empty() || !playerSkills.empty() || !playerBounties.empty() || !playerEdits.empty() || !setProps.empty() || removeCrashActors || !deleteForms.empty() || !removeEffects.empty() || fixFollowerCount || fixAnimalCount || clearStuckMovement || !clearTeammates.empty();
		std::vector<crashlog::Finding> crashFindings;
		if (!crashLogFile.empty()) {
			const auto log = crashlog::Read(crashLogFile);
			if (!log.ok) {
				std::fprintf(stderr, "could not read %s: %s\n", crashLogFile.c_str(), log.error.c_str());
				return 1;
			}
			std::printf("%s%s%s%s%s\n", log.tool.empty() ? "crash log" : log.tool.c_str(), log.time.empty() ? "" : ", ", log.time.c_str(),
				log.game.empty() ? "" : ", ", log.game.c_str());
			if (log.fo4 != save->isFO4()) {
				std::printf("note: this is a %s crash log and a %s save\n", log.fo4 ? "Fallout 4" : "Skyrim", save->isFO4() ? "Fallout 4" : "Skyrim");
			}
			if (!log.exception.empty()) {
				std::printf("%s\n", log.exception.c_str());
			}
			crashFindings = crashlog::Match(log, *save, crashlog::LeveledBases(*save));
			for (const auto& f : crashFindings) {
				std::string what;
				switch (f.kind) {
				case crashlog::Kind::kChanged:
					what = Fmt("in the save: %s change form%s", f.cfType.c_str(), f.created ? " (spawned/created)" : "");
					break;
				case crashlog::Kind::kRebuiltBase:
					what = f.refRaw ? Fmt("not in the save: the base NPC the game rebuilds for leveled actor %08X (%s change form)", f.target, f.cfType.c_str())
					                : std::string("not in the save: a leveled actor's rebuilt base NPC");
					break;
				case crashlog::Kind::kTemporary: what = "not in the save (made by the game after loading)"; break;
				case crashlog::Kind::kPlugin: what = "a plugin's form the save did not change"; break;
				}
				std::printf("%s %08X  %-24s %-34s x%-3zu %s%s\n", f.suspect ? "**" : "  ", f.form.id, f.form.type.substr(0, 24).c_str(),
					("\"" + (f.form.name.empty() ? f.form.editorID : f.form.name).substr(0, 32) + "\"").c_str(), f.form.hits, what.c_str(),
					(std::string(f.scripts ? Fmt(", %zu scripts", f.scripts) : "") + (f.form.file.empty() ? "" : " [" + f.form.file + "]")).c_str());
			}
			std::size_t sus = 0;
			for (const auto& f : crashFindings) {
				sus += f.suspect ? 1 : 0;
			}
			std::printf(sus ? "** = a spawned or leveled actor the game was loading when it crashed: the likely cause\n"
			                : "no spawned or leveled actor of this save was being loaded when it crashed\n");
			if (!edits) {
				return 0;
			}
		} else if (removeCrashActors) {
			std::fputs("--remove-crash-actors needs --crash-log\n", stderr);
			return 1;
		}
		if (bloatView) {
			// save bloat by mod (and growth since an older save)
			const auto rep = bloat::Build(*save);
			for (const auto& l : bloat::Describe(rep, top)) {
				std::printf("%s\n", l.c_str());
			}
			if (!bloatCompare.empty()) {
				try {
					const auto old = SaveFile::load(bloatCompare);
					const auto g = bloat::Compare(bloat::Build(*old), rep);
					std::printf("\nGrowth since %s:\n", std::filesystem::path(bloatCompare).filename().string().c_str());
					for (const auto& l : bloat::DescribeGrowth(g, top)) {
						std::printf("%s\n", l.c_str());
					}
				} catch (const std::exception& e) {
					std::fprintf(stderr, "could not read %s: %s\n", bloatCompare.c_str(), e.what());
					return 1;
				}
			}
			if (!edits) {
				return 0;
			}
		}
		if (!fo4Transplant.empty()) {
			// Fallout 4 Transplant: what the old save has that this one does not, and where each part goes
			namespace tf4 = ess::transplant::fo4;
			if (!save->isFO4()) {
				std::fprintf(stderr, "--fo4-transplant needs a Fallout 4 save\n");
				return 1;
			}
			std::unique_ptr<SaveFile> old;
			try {
				old = SaveFile::load(fo4Transplant);
			} catch (const std::exception& e) {
				std::fprintf(stderr, "could not read %s: %s\n", fo4Transplant.c_str(), e.what());
				return 1;
			}
			const auto bad = tf4::FromSave(*old, std::filesystem::path(fo4Transplant).filename().string());
			const auto good = tf4::FromSave(*save, std::filesystem::path(in).filename().string());
			if (!bad.valid || !good.valid) {
				std::fprintf(stderr, "%s\n", (!bad.valid ? bad.error : good.error).c_str());
				return 1;
			}
			for (const auto* s2 : { &bad, &good }) {
				for (const auto& m : s2->missingParts) {
					std::printf("note: %s: could not read %s\n", s2->source.c_str(), m.c_str());
				}
			}
			const auto changes = tf4::Diff(good, bad, *save);
			for (const auto& c : changes) {
				std::string rec;
				for (const auto& r : tf4::GameRecords(c, c.goodFormID, true)) {
					for (const auto& f : r) {
						rec += (rec.empty() ? "" : " ") + f;
					}
					rec += ";";
				}
				std::printf("%s %-5s %-44s %-28s %s\n", c.available ? (c.tick ? "[x]" : "[ ]") : " - ", c.via == tf4::Via::kFile ? "file" : "game", c.label.c_str(),
					c.detail.c_str(), c.available ? rec.c_str() : c.why.c_str());
			}
			std::printf("%zu change(s); file: written into this save with --fo4-transplant-write -o <out>; game: put into the running game by "
						"ReSaverHelper (the Transplant page)\n",
				changes.size());
			if (fo4TransplantWrite) {
				std::size_t done = 0;
				for (const auto& c : changes) {
					if (c.via != tf4::Via::kFile || !c.available || !c.tick) {
						continue;
					}
					const auto why = tf4::ApplyToFile(*save, c);
					if (!why.empty()) {
						std::fprintf(stderr, "could not write %s: %s\n", c.label.c_str(), why.c_str());
					} else {
						++done;
					}
				}
				std::printf("written into the save: %zu change(s)\n", done);
			} else if (!edits) {
				return 0;
			}
		}
		if (ghostView) {
			// spawned actors whose created base NPC is not in the save (core/GhostActors.h)
			const auto g = ghost::Find(*save);
			for (const auto& a : g) {
				std::printf("%s; %zu script instance(s) on it\n", ghost::Describe(*save, a).c_str(), a.scripts);
			}
			std::printf("%zu spawned actor(s) name a created base NPC the save does not have%s\n", g.size(),
				g.empty() ? "" : " (made from another actor's temporary leveled base: PlaceAtMe of GetLeveledActorBase)");
			return 0;
		}
		if (npcsView) {
			std::size_t shown = 0, total = 0, placed = 0;
			std::string flt = npcFilter;
			for (auto& ch : flt) {
				ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
			}
			for (const auto& a : cf::ListActors(*save)) {
				++total;
				placed += a.hasPosition ? 1 : 0;
				char id[16];
				std::snprintf(id, sizeof(id), "%08X", a.formID);
				if (!flt.empty() && std::string(id).find(flt) == std::string::npos) {
					continue;
				}
				++shown;
				if (!a.hasPosition) {
					std::printf("%08X  %s  at its plugin's position (never moved)\n", a.formID, a.isPlayer ? "PLAYER" : "      ");
				} else {
					std::printf("%08X  %s  in %08X  at %.0f, %.0f, %.0f%s\n", a.formID, a.isPlayer ? "PLAYER" : "      ", a.cell, a.pos[0],
						a.pos[1], a.pos[2], a.startCell ? (" (started in " + [&] { char b[16]; std::snprintf(b, 16, "%08X", a.startCell); return std::string(b); }() + ")").c_str() : "");
				}
			}
			std::printf("%zu actors, %zu with a saved position, %zu listed\n", total, placed, shown);
			return 0;
		}
		if (fo4CfStats || !fo4Cfs.empty()) {
			if (!save->isFO4()) {
				std::fprintf(stderr, "--fo4-cf / --fo4-cf-stats need a Fallout 4 save\n");
				return 1;
			}
			if (fo4CfStats) {
				const auto st = fo4cf::Stats(*save);
				std::printf("REFR %zu, read completely %zu\nACHR %zu, reference part read %zu, actor part read up to the actor values %zu, to the end of Actor::LoadGame (perks included) %zu, whole body read exactly %zu\nNPC_ %zu, read completely %zu\n",
					st.refr, st.refrComplete, st.achr, st.achrRefrPart, st.achrValues, st.achrTail, st.achrComplete, st.npc, st.npcComplete);
				for (std::size_t i = 0; i < st.errors.size() && i < 20; ++i) {
					std::printf("  %6zu  %s\n", st.errors[i].second, st.errors[i].first.c_str());
				}
				const auto caps = fo4cf::PlayerCaps(*save);
				if (caps >= 0) {
					std::printf("player caps: %lld\n", static_cast<long long>(caps));
				}
				if (const auto* pl = fo4cf::FindPlayer(*save)) {
					const auto a = fo4cf::DecodeActor(*save, *pl);
					if (a.decoded) {
						std::printf("player: %zu active effects, %zu actor values, %zu modifiers; SPECIAL", a.effects.size(), a.values.size(), a.modifiers.size());
						for (std::uint32_t id = 0x2C2; id <= 0x2C8; ++id) {
							float v = -1;
							for (const auto& x : a.values) if (x.formID == id) v = x.base;
							std::printf(" %g", v);
						}
						std::printf("\n");
						std::printf("player level %d (header %u), experience %g\n", fo4cf::PlayerLevel(*save), save->header.playerLevel, fo4cf::PlayerXP(*save));
						if (a.tail && a.hasPerks) {
							std::printf("player perks: %zu (then %zu and %zu entries in the two lists after them)\n", a.perks.size(), a.perkRefs.size(), a.perkValues.size());
							for (const auto& p : a.perks) {
								std::printf("  perk %08X  rank %u  (%s)\n", p.formID, p.rank, save->pluginOf(p.formID).c_str());
							}
						} else if (!a.tail) {
							std::printf("player perks: %s\n", a.error.c_str());
						}
					} else {
						std::printf("player actor part: %s\n", a.error.c_str());
					}
				}
			}
			for (const auto want : fo4Cfs) {
				bool found = false;
				for (const auto& c : save->changeForms) {
					const auto fid = save->formIDOf(c.refID);
					if (c.refID.data != want && fid != want) {
						continue;
					}
					found = true;
					const auto t = static_cast<ChangeFormType>(c.typeCode());
					std::printf("%06X  form %08X  %s  flags %08X  version %u\n", c.refID.data, fid, ChangeFormTypeName(c.typeCode()), c.changeFlags, c.version);
					for (int b = 0; b < 32; ++b) {
						if ((c.changeFlags >> b) & 1) {
							const char* m = (t == ChangeFormType::REFR || t == ChangeFormType::ACHR) ? fo4cf::RefrFlagMeaning(b, t == ChangeFormType::ACHR) : "";
							std::printf("  flag %2d  %s\n", b, *m ? m : "(not read by the reference loader)");
						}
					}
					if (t == ChangeFormType::NPC_) {
						const auto n = fo4cf::DecodeNpc(*save, c);
						for (const auto& p : n.parts) {
							std::printf("  %-14s bytes %zu-%zu\n", p.name, p.range.begin, p.range.end);
						}
						if (!n.name.empty()) std::printf("  name: %s\n", n.name.c_str());
						std::printf("  %s\n", n.complete ? "read completely" : n.error.c_str());
						continue;
					}
					if (t != ChangeFormType::REFR && t != ChangeFormType::ACHR) {
						std::printf("  (only REFR, ACHR and NPC_ are decoded)\n");
						continue;
					}
					const auto d = fo4cf::DecodeRefr(*save, c);
					for (const auto& p : d.parts) {
						std::printf("  %-14s bytes %zu-%zu\n", p.name, p.range.begin, p.range.end);
					}
					if (d.hasInitial) {
						std::printf("  cell %08X  position %.1f, %.1f, %.1f  rotation %.3f, %.3f, %.3f\n", save->formIDOf(d.cell), d.pos[0], d.pos[1], d.pos[2], d.rot[0],
							d.rot[1], d.rot[2]);
					}
					if (!d.base.isZero()) std::printf("  base object %08X\n", save->formIDOf(d.base));
					if (d.hasScale) std::printf("  scale %g\n", d.scale);
					for (const auto& e : d.extras) {
						std::printf("  extra 0x%02X  bytes %zu-%zu\n", e.type, e.range.begin, e.range.end);
					}
					for (const auto& it : d.inventory) {
						std::printf("  item %08X (%s)  count %d  stacks %zu\n", it.formID, save->pluginOf(it.formID).c_str(), it.count, it.stacks.size());
					}
					if (!d.error.empty()) std::printf("  stopped: %s\n", d.error.c_str());
					else if (d.complete) std::printf("  read completely\n");
				}
				if (!found) {
					std::printf("%06X: no such change form\n", want);
				}
			}
			return 0;
		}
		if (describeView) {
			for (const auto& line : DescribeSave(*save, true)) {
				std::printf("%s\n", line.c_str());
			}
			return 0;
		}
		if (playerView) {
			const auto pv = cf::ReadPlayer(*save);
			if (!pv.error.empty()) {
				std::fprintf(stderr, "%s\n", pv.error.c_str());
				return 1;
			}
			std::printf("level: %d  level-up XP: %g of %g  perk points: %d\n", pv.level, pv.xp, pv.xpNext, pv.perkPoints);
			std::printf("gold: %d%s\n", pv.gold, pv.hasGold ? "" : " (none carried)");
			for (const auto& av : pv.avs) {
				if (av.id < 6 || av.id > 23) {
					std::printf("av %-24s base %s  permanent %g  temporary %g  damage %g\n", cf::ActorValueName(av.id),
						av.hasBase ? std::to_string(av.base).c_str() : "(plugin)", av.permanent, av.temporary, av.damage);
				}
			}
			std::printf("items: %zu kinds, spells added in game: %zu\n", pv.items.size(), pv.spells.size());
			std::printf("equipped: %zu stack(s)\n", pv.equipped.size());
			for (const auto& e : pv.equipped) {
				std::printf("  equipped %08X x%d %s%s\n", e.item, e.count, e.worn && e.wornLeft ? "worn + left hand" : e.wornLeft ? "left hand" : "worn / right hand",
					e.enchanted ? ", own enchantment" : "");
			}
			for (int i = 0; i < 18; ++i) {
				std::printf("skill %-12s %g\n", cf::kSkillNames[i], pv.skills[i]);
			}
			for (const auto& b : pv.bounties) {
				if (b.violent || b.nonViolent || b.violentTotal || b.nonViolentTotal) {
					std::printf("faction %08X: bounty %d violent + %d non-violent (crime totals %d violent, %d non-violent)\n", b.faction,
						b.violent, b.nonViolent, b.violentTotal, b.nonViolentTotal);
				}
			}
			return 0;
		}
		if (edits && !save->problems.empty() && !allowDamaged) {
			std::fprintf(stderr, "error: not editing a damaged save (use --allow-damaged to write it anyway, at your own risk)\n");
			return 3;
		}
		ScriptSources src;
		if (!sources.empty() && (modsView || !removeMod.empty() || names || !reportFile.empty() || spawned || spawnedGone || questsView || effectsView || !removeEffects.empty() || fo4Settlements || followersView || beastView || stuckStagesView)) {
			std::filesystem::path profDir = profile, overwrite, gameData;
			if (auto mo2 = FindMo2Instance(sources)) {
				if (profDir.empty()) {
					profDir = mo2->profilesDir / mo2->selectedProfile;
				}
				overwrite = mo2->overwriteDir;
				if (!mo2->gamePath.empty()) {
					gameData = mo2->gamePath / "Data";
				}
				std::printf("MO2 instance %s, profile %s\n", mo2->ini.string().c_str(), profDir.string().c_str());
			}
			if (!game.empty()) {
				gameData = std::filesystem::path(game) / "Data";
			}
			const auto order = profDir.empty() ? std::vector<std::string>{} : LoadModList(profDir);
			if (auto vx = FindMo2Instance(sources) ? std::nullopt : FindVortexDeployment(sources)) {
				std::printf("Vortex: staging %s, %zu deployed mods\n", vx->stagingPath.string().c_str(), vx->mods.size());
				src.scanVortex(*vx);
			} else {
				src.scan(sources, order.empty() ? nullptr : &order, overwrite, gameData);
			}
			std::printf("scanned %zu enabled + %zu disabled mod folders%s, %zu scripts, %zu BSAs, %zu errors\n", src.modsScanned, src.disabledScanned,
				src.gameDataScanned ? " + game Data" : "", src.pexFound, src.bsasRead, src.errors.size());
		}
		if (effectsView || !removeEffects.empty()) {
			std::string err;
			const auto  list = cf::ReadPlayerActiveEffects(*save, err);
			if (!err.empty()) {
				std::fprintf(stderr, "%s\n", err.c_str());
				return 1;
			}
			std::unique_ptr<PluginDB> db;
			if (!src.empty()) {
				PluginDB::Input in2;
				PrepareInput(*save, in2);
				in2.sources = src;
				PluginDB::Progress prog;
				db = std::make_unique<PluginDB>();
				db->load(in2, prog);
			}
			// the effect's MGEF and its actor value (-1: not known)
			auto effectOf = [&](const cf::ActiveEffectView& e, std::uint32_t& a_mgef) -> std::int32_t {
				a_mgef = 0;
				if (!db) {
					return -1;
				}
				if (const auto* fx = db->effects(e.magicItem); fx && e.effectIndex < fx->size()) {
					a_mgef = (*fx)[e.effectIndex].effect;
					if (const auto* m = db->magicEffect(a_mgef)) {
						return static_cast<std::int32_t>(m->actorValue);
					}
				}
				return -1;
			};
			if (effectsView) {
				std::printf("%zu active effect(s) on the player%s\n", list.size(), db ? "" : " (give --sources to see names and stats)");
				for (const auto& e : list) {
					std::uint32_t mgef = 0;
					const auto    av = effectOf(e, mgef);
					const int     slot = cf::ActiveEffectModifier(e);
					std::string   stat;
					if (slot >= 0 && e.magnitude != 0) {
						stat = Fmt("%+g %s %s", e.magnitude, av >= 0 ? cf::ActorValueName(static_cast<std::uint32_t>(av)) : "(stat not known)",
							slot ? "temporary" : "permanent");
					} else {
						stat = "no stat change saved";
					}
					std::printf("%4zu  %s | %s | magnitude %g, %s%s | %s\n", e.index,
						db ? db->describe(e.magicItem).c_str() : Fmt("%08X", e.magicItem).c_str(), mgef ? db->describe(mgef).c_str() : Fmt("effect #%u", e.effectIndex).c_str(),
						e.magnitude, e.duration > 0 ? Fmt("%.0f of %.0f s", e.elapsed, e.duration).c_str() : "constant",
						e.inactive() ? ", switched off" : "", stat.c_str());
				}
			}
			if (!removeEffects.empty()) {
				std::vector<cf::EffectRemoval> rm;
				for (const auto i : removeEffects) {
					cf::EffectRemoval r;
					r.index = i;
					if (i < list.size()) {
						std::uint32_t mgef = 0;
						r.actorValue = effectOf(list[i], mgef);
					}
					rm.push_back(r);
				}
				std::vector<std::string> changes;
				const auto               why = cf::RemovePlayerActiveEffects(*save, rm, &changes);
				if (!why.empty()) {
					std::fprintf(stderr, "could not remove the effect(s): %s\n", why.c_str());
					return 1;
				}
				std::printf("removed %zu active effect(s) from the player\n", removeEffects.size());
				for (const auto& c : changes) {
					std::printf("  %s\n", c.c_str());
				}
			} else {
				return 0;
			}
		}
		if (pathIdles) {
			const auto stuck = cf::FindStuckPathIdles(*save);
			std::printf("%zu character(s) saved waiting for an idle the save does not keep (this save crashes on load)\n", stuck.size());
			for (const auto& s : stuck) {
				std::printf("  %08X  %zu path follower(s) in state 14\n", s.formID, s.count);
			}
		}
		if (followersView || beastView || stuckStagesView) {
			std::unique_ptr<PluginDB> db;
			if (!src.empty()) {
				PluginDB::Input in2;
				PrepareInput(*save, in2);
				in2.sources = src;
				PluginDB::Progress prog;
				db = std::make_unique<PluginDB>();
				db->load(in2, prog);
			}
			auto nm = [&](std::uint32_t id) -> std::string {
				if (!db || !id) {
					return {};
				}
				const auto d = db->describe(id);
				return d.empty() ? std::string() : " " + d;
			};
			if (followersView) {
				const auto st = skyf::ReadFollowers(*save, [&](std::uint32_t ref) -> std::uint32_t {
					const auto* f = db ? db->find(ref) : nullptr;
					return f ? f->base : 0;
				});
				if (!st.error.empty()) {
					std::fprintf(stderr, "%s\n", st.error.c_str());
					return 1;
				}
				std::printf("vanilla follower quest (DialogueFollower 000750BA): %s; PlayerFollowerCount %s, PlayerAnimalCount %s\n",
					st.questRunning ? "running" : (st.questInSave ? "not running" : "not in the save"),
					st.hasCount ? Fmt("%g", st.followerCount).c_str() : "0 (never changed in game)", st.hasAnimalCount ? Fmt("%g", st.animalCount).c_str() : "0 (never changed in game)");
				for (const auto& [al, ref] : st.runAliases) {
					std::printf("  quest alias %d (%s) -> %08X%s\n", al, al == skyf::kFollowerAlias ? "Follower" : al == skyf::kAnimalAlias ? "Animal" : "?", ref, nm(ref).c_str());
				}
				std::printf("%zu actor(s) with a follower sign:\n", st.actors.size());
				for (const auto& a : st.actors) {
					std::string why;
					auto        add = [&](const std::string& w) { why += (why.empty() ? "" : ", ") + w; };
					if (a.inFollowerAlias) add("Follower alias");
					if (a.inAnimalAlias) add("Animal alias");
					if (a.teammate) add("teammate");
					if (a.inFaction(skyf::kCurrentFollowerFaction)) add("CurrentFollowerFaction");
					if (a.inFaction(skyf::kPlayerFollowerFaction)) add("PlayerFollowerFaction");
					if (a.inFaction(skyf::kDismissedFollowerFaction)) add("dismissed");
					if (a.inFaction(skyf::kCurrentHireling)) add("hireling");
					if (a.dead()) add("dead");
					if (a.disabled) add("disabled");
					if (!a.aliases.empty()) add(Fmt("%zu quest alias(es)", a.aliases.size()));
					std::printf("  %08X%s: %s%s\n", a.formID, nm(a.formID).c_str(), why.c_str(),
						a.hasPosition ? Fmt("; in %08X%s", a.cell, nm(a.cell).c_str()).c_str() : "");
				}
				std::printf("%zu problem(s)\n", st.findings.size());
				for (const auto& f : st.findings) {
					std::printf("  %s%s%s\n    %s\n", f.actor ? Fmt("%08X", f.actor).c_str() : "the follower quest", nm(f.actor).c_str(), "", f.text.c_str());
				}
			}
			if (beastView) {
				const auto list = skyf::ReadBeastForms(*save);
				if (list.empty()) {
					std::printf("the player has never been a werewolf or a Vampire Lord in this save\n");
				}
				for (const auto& b : list) {
					std::printf("%s (%08X): %s, stages done:", b.questEdid.c_str(), b.quest, b.questRunning ? "running" : (b.questInSave ? "not running" : "not in the save"));
					for (auto st : b.stagesDone) {
						std::printf(" %d", st);
					}
					std::printf("\n  race %08X%s (%s)%s, beast race %08X%s, race to go back to %08X%s\n", b.playerRace, nm(b.playerRace).c_str(), b.playerRaceFrom.c_str(),
						b.raceIsBeast ? " = THE BEAST RACE" : "", b.beastRace, nm(b.beastRace).c_str(), b.originalRace, nm(b.originalRace).c_str());
					std::printf("  script guards: tracking %d, trying to shift back %d, shifting back %d, shutting down %d\n", b.trackingStarted, b.tryingToShiftBack,
						b.shiftingBack, b.shuttingDown);
					for (auto x : b.spells) std::printf("  still has spell %08X%s\n", x, nm(x).c_str());
					for (auto x : b.factions) std::printf("  still in faction %08X%s\n", x, nm(x).c_str());
					for (auto x : b.items) std::printf("  still carries %08X%s\n", x, nm(x).c_str());
					using F = skyf::BeastState::Fix;
					std::printf("  %s\n", b.fix == F::kNone ? "nothing wrong" : b.problem.c_str());
					if (b.fix == F::kSetStage) {
						std::printf("  fix in the running game: setstage %s %d (ReSaverHelper SETSTAGE %08X %d)\n", b.questEdid.c_str(), skyf::kShiftBackStage, b.quest, skyf::kShiftBackStage);
					} else if (b.fix == F::kGameRevert) {
						std::printf("  fix in the running game: ReSaverHelper 13 BEASTREVERT %s (the script's own ShiftBack)\n", b.kind == skyf::Beast::kWerewolf ? "werewolf" : "vampire");
					}
				}
			}
			if (stuckStagesView) {
				const auto list = skyf::FindStuckStages(*save, [&](std::uint32_t q) {
					std::vector<std::pair<std::uint16_t, std::uint8_t>> v;
					if (const auto* d = db ? db->quest(q) : nullptr) {
						for (const auto& st : d->stages) {
							v.emplace_back(st.index, st.flags);
						}
					}
					return skyf::ShutdownOnlyStages(v);
				});
				std::printf("%zu quest stage(s) not finished%s\n", list.size(), db ? "" : " (give --sources for the shut-down stage check and names)");
				for (const auto& x : list) {
					std::printf("  %08X%s stage %d: %s\n    %s\n", x.quest, nm(x.quest).c_str(), x.stage, x.kind.c_str(), x.text.c_str());
				}
			}
			if (!edits) {
				return 0;
			}
		}
		if (charged) {
			const auto items = cf::FindChargedItems(*save);
			std::size_t bad = 0;
			for (const auto& c : items) {
				bad += cf::NeedsChargeFix(c.inv) ? 1 : 0;
			}
			std::printf("%zu enchanted/charged inventory item(s), %zu cannot be recharged\n", items.size(), bad);
			for (std::size_t i = 0; i < items.size() && i < top; ++i) {
				const auto& c = items[i];
				std::printf("  holder %08X  item %08X x%d  ench %08X  max %u  charge %s%s\n", c.holder, c.inv.item, c.inv.count, c.inv.ench, c.inv.maxCharge,
					c.inv.hasCharge ? std::to_string(c.inv.charge).c_str() : "(full)", cf::NeedsChargeFix(c.inv) ? "  <- NEEDS FIX" : "");
			}
			if (!edits) {
				return 0;
			}
		}
		if (spawned) {
			const auto groups = orphans::Find(*save, src.scanned() ? &src : nullptr);
			std::size_t total = 0;
			for (const auto& g : groups) {
				total += g.instances;
			}
			std::printf("%zu instance(s) on missing spawned objects in %zu group(s)\n", total, groups.size());
			for (const auto& g : groups) {
				std::printf("\n%-40s %-28s %6zu instance(s), %zu held\n", g.mod.c_str(), orphans::StatusText(g.status), g.instances, g.held);
				for (std::size_t i = 0; i < g.scripts.size() && i < top; ++i) {
					std::printf("    %-50s %6zu  held %zu\n", g.scripts[i].script.c_str(), g.scripts[i].ids.size(), g.scripts[i].held.size());
				}
				if (g.scripts.size() > top) {
					std::printf("    ... %zu more script(s)\n", g.scripts.size() - top);
				}
			}
			if (!edits) {
				return 0;
			}
		}
		if (!transplantFrom.empty()) {
			using namespace ess::transplant;
			const auto good = FromSave(*save, std::filesystem::path(in).filename().string());
			Snapshot   bad;
			if (std::filesystem::path(transplantFrom).extension() == ".txt") {
				bad = ReadSnapshot(transplantFrom);
			} else {
				auto other = SaveFile::load(transplantFrom);
				bad = FromSave(*other, std::filesystem::path(transplantFrom).filename().string());
			}
			if (!bad.valid) {
				std::fprintf(stderr, "%s\n", bad.error.c_str());
				return 1;
			}
			const auto changes = Diff(good, bad);
			std::printf("%zu thing(s) the bad save has and this one does not:\n", changes.size());
			for (int c = 0; c < static_cast<int>(Category::kCount); ++c) {
				bool head = false;
				for (const auto& ch : changes) {
					if (static_cast<int>(ch.cat) != c) {
						continue;
					}
					if (!head) {
						std::printf("\n%s\n", CategoryName(static_cast<Category>(c)));
						head = true;
					}
					std::printf("  [%s] %s%s%s\n", ch.risk == 0 ? "safe" : ch.risk == 1 ? "caution" : "risky", ch.label.c_str(), ch.detail.empty() ? "" : "   ",
						ch.detail.c_str());
				}
			}
			return 0;
		}
		if (!compareWith.empty()) {
			auto other = SaveFile::load(compareWith);
			for (const auto& l : compare::Compare(*save, *other).text()) {
				std::puts(l.c_str());
			}
			return 0;
		}
		if (!reportFile.empty()) {
			report::Options ro;
			if (repMods || repAnom) {
				ro.mods = repMods;
				ro.anomalies = repAnom;
			}
			std::unique_ptr<PluginDB> db;
			if (!src.empty()) {
				PluginDB::Input in;
				PrepareInput(*save, in);
				in.sources = src;
				PluginDB::Progress prog;
				db = std::make_unique<PluginDB>();
				db->load(in, prog);
			}
			const auto table = mods::Build(*save, src.empty() ? nullptr : &src);
			const auto lines = report::Build(*save, table, db.get(), ro, std::filesystem::path(in).filename().string());
			std::filesystem::path rp = reportFile;
			std::string ext = rp.extension().string();
			for (auto& c : ext) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			if (ext == ".pdf") {
				report::WritePdf(rp, "ReSaver++ report - " + std::filesystem::path(in).filename().string(), lines);
			} else {
				report::WriteText(rp, lines);
			}
			std::printf("report written: %s (%zu lines)\n", reportFile.c_str(), lines.size());
			return 0;
		}
		if (fo4Settlements) {
			if (!save->isFO4()) {
				std::fprintf(stderr, "--fo4-settlements needs a Fallout 4 save\n");
				return 1;
			}
			std::unique_ptr<PluginDB> db;
			if (!src.empty()) {
				PluginDB::Input in2;
				PrepareInput(*save, in2);
				in2.sources = src;
				in2.fo4 = true;
				in2.language = "en";  // (Fallout4_en.strings)
				PluginDB::Progress prog;
				db = std::make_unique<PluginDB>();
				db->load(in2, prog);
			}
			auto name = [&](std::uint32_t a_id) -> std::string {
				if (!db || !a_id) return {};
				const auto* f = db->find(a_id);
				return f ? (db->name(*f).empty() ? db->edid(*f) : db->name(*f)) : std::string();
			};
			const auto list = fo4ws::List(*save);
			std::printf("%-8s %-8s %-30s %4s %13s %21s %6s %5s %5s %s\n", "workshop", "location", "name", "id", "draws", "triangles", "meter", "pop", "happy", "linked");
			for (const auto& w : list) {
				std::printf("%08X %08X %-30.30s %4d %6lld/%-6lld %10lld/%-10lld %5.0f%% %5.0f %5.0f %zu objects, %zu actors%s%s%s\n", w.formID, w.location,
					name(w.location).c_str(), w.workshopID, static_cast<long long>(w.usedDraws()), static_cast<long long>(w.limitDraws()),
					static_cast<long long>(w.usedTriangles()), static_cast<long long>(w.limitTriangles()), std::floor(w.meter() * 100.0), w.population, w.happiness,
					w.linkedObjects, w.linkedActors, w.overBudget() ? "  OVER BUDGET" : "", w.readable ? "" : "  (cannot be edited: ", w.readable ? "" : (w.error + ")").c_str());
			}
			std::printf("%zu settlement workshops. The game keeps a running total of what was built (draws, triangles): building adds, scrapping\n"
			            "or storing subtracts (never below 0); it never counts the objects again. A max of 0 means the game's default\n"
			            "(%u draws, %u triangles). The meter is the larger of the two shares.\n", list.size(), fo4ws::kDefaultMaxDraws, fo4ws::kDefaultMaxTriangles);
			for (const auto& f : fo4ws::Check(*save)) {
				std::printf("check: %s\n", f.text.c_str());
			}
			if (fo4Budgets.empty()) {
				return 0;
			}
		}
		if (questsView) {
			std::unique_ptr<PluginDB> db;
			if (!src.empty()) {
				PluginDB::Input in2;
				PrepareInput(*save, in2);
				in2.sources = src;
				if (save->isFO4()) {
					in2.fo4 = true;
					in2.language = "en";  // (Fallout4_en.strings)
				}
				PluginDB::Progress prog;
				db = std::make_unique<PluginDB>();
				db->load(in2, prog);
				std::printf("plugins read %zu, quests defined %zu\n", db->pluginsRead, db->questDefs().size());
			}
			auto        states = quests::ReadStates(*save);
			if (db && !questFilter.empty()) {
				// with a search text, quests of the load order that this save never started are included
				std::set<std::uint32_t> have;
				for (const auto& q : states) {
					have.insert(q.formID);
				}
				for (const auto& [id, d] : db->questDefs()) {
					if (!have.contains(id)) {
						quests::QuestState q;
						q.formID = id;
						states.push_back(q);
					}
				}
			}
			std::size_t running = 0, shown = 0;
			for (const auto& q : states) {
				running += q.running() && !q.completed() ? 1 : 0;
				shown += q.shownObjectives();
			}
			std::printf("%zu quests in the save, %zu running, %zu objectives shown in the journal\n", states.size(), running, shown);
			{
				bool        found = false;
				const auto  j = quests::ReadJournal(*save, &found);
				std::size_t inJournal = 0;
				for (const auto& q : states) {
					inJournal += q.inJournal() ? 1 : 0;
				}
				if (found) {
					std::printf("journal: %zu entries, %zu quests listed (read from the player's record)\n", j.size(), inJournal);
					if (save->isFO4()) {
						std::printf("Pip-Boy quest log: %zu log entries shown\n", quests::ReadQuestLog(*save).size());
					}
				} else {
					std::printf("journal: not found in the player's record (objective counts come from the quests' own records)\n");
				}
				// stopped quests the Journal still shows as in progress (the save check's finding); completed quests and
				// earlier runs of repeated quests are the Journal's Completed list
				const auto  lo = quests::JournalLeftovers(states, [&](std::uint32_t a_id) { return db ? db->quest(a_id) : nullptr; });
				std::size_t loObj = 0, loReal = 0, loRealObj = 0, doneOrStopped = 0;
				for (const auto& l : lo) {
					loObj += l.objectives;
					loReal += l.repeats ? 0 : 1;
					loRealObj += l.repeats ? 0 : l.objectives;
				}
				for (const auto& q : states) {
					doneOrStopped += (q.completed() || !q.running()) ? q.shownObjectives() : 0;
				}
				std::printf("stopped but shown as in progress: %zu objective(s) of %zu quest(s); %zu quest(s) (%zu objectives) do not repeat by design "
				            "(the old count, every shown objective of completed or stopped quests: %zu)\n",
					loObj, lo.size(), loReal, loRealObj, doneOrStopped);
				if (journalOnly) {
					for (const auto& l : lo) {
						const auto* def = db ? db->quest(l.quest) : nullptr;
						std::printf("  leftover %08X  %-32s %-30s %zu objective(s)%s%s\n", l.quest, def ? def->edid.c_str() : "", def ? def->name.c_str() : "",
							l.objectives, l.repeats ? "  repeats: " : "", l.why.c_str());
					}
				}
			}
			auto lower = [](std::string x) {
				for (auto& c : x) {
					c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
				}
				return x;
			};
			const auto needle = lower(questFilter);
			std::size_t listed = 0;
			for (const auto& q : states) {
				const auto* def = db ? db->quest(q.formID) : nullptr;
				const std::string edid = def ? def->edid : "", name = def ? def->name : "";
				if (!needle.empty() && lower(edid).find(needle) == std::string::npos && lower(name).find(needle) == std::string::npos) {
					continue;
				}
				if (needle.empty() && (journalOnly ? !q.inJournal() : !(q.running() && !q.completed()))) {
					continue;
				}
				if (++listed > top && needle.empty()) {
					continue;
				}
				std::printf("%08X  %-32s %-30s %-24s stage %d  shown %zu", q.formID, edid.c_str(), name.c_str(), q.statusText(), q.highestDoneStage(),
					q.shownObjectives());
				if (def) {
					std::string cs;
					for (auto st : def->completionStages()) {
						cs += (cs.empty() ? "" : ",") + std::to_string(st);
					}
					std::printf("  completes at %s", cs.empty() ? "-" : cs.c_str());
				}
				std::printf("\n");
				if (!needle.empty() && def) {
					std::printf("    plugin %s, type %u, priority %u, flags %04X, fragment script %s (%zu fragments, %zu properties)\n",
						db->plugins()[def->plugin].c_str(), def->type, def->priority, def->flags, def->fragmentScript.c_str(), def->fragments.size(),
						def->properties.size());
					for (const auto& sg : def->stages) {
						bool done = false;
						for (const auto& [st, d] : q.stages) {
							done |= st == sg.index && d;
						}
						const auto* fr = def->fragmentFor(sg.index);
						std::printf("    stage %4u %s%s%s%s\n", sg.index, done ? "[done] " : "", sg.completes() ? "[COMPLETES] " : "", sg.fails() ? "[FAILS] " : "",
							fr ? fr->function.c_str() : "");
						for (const auto& l : sg.logs) {
							if (!l.text.empty()) {
								std::printf("        \"%s\"\n", l.text.substr(0, 140).c_str());
							}
						}
					}
					for (const auto& o : def->objectives) {
						int state = 0;
						for (const auto& os : q.objectives) {
							if (os.index == o.index) {
								state = os.state;
							}
						}
						std::printf("    objective %u (%s): %s\n", o.index, quests::ObjectiveStateText(state), o.text.c_str());
					}
					if (q.journalKnown) {
						std::string js;
						for (const auto& o : q.journal) {
							js += (js.empty() ? "" : ", ") + std::to_string(o.index) + " " + quests::ObjectiveStateText(o.state);
						}
						std::printf("    in the journal: %s\n", js.empty() ? "no" : js.c_str());
					}
					if (!q.logShown.empty()) {
						std::string ls;
						for (const auto& [st, lg] : q.logShown) {
							ls += (ls.empty() ? "" : ", ") + std::string("stage ") + std::to_string(st) + (lg ? " entry " + std::to_string(lg) : std::string());
						}
						std::printf("    Pip-Boy log shows: %s\n", ls.c_str());
					}
					for (const auto& pr : def->properties) {
						std::printf("    property %s = %s\n", pr.name.c_str(), pr.type == 1 ? db->describe(pr.form).c_str() : pr.text.c_str());
					}
					// earlier quests of its quest line
					{
						std::map<std::uint32_t, std::vector<std::pair<std::uint16_t, std::vector<std::string>>>> cache;
						auto bodies = [&](std::uint32_t qid) {
							auto it = cache.find(qid);
							if (it != cache.end()) {
								return it->second;
							}
							std::vector<std::pair<std::uint16_t, std::vector<std::string>>> out;
							const auto* d = db->quest(qid);
							try {
								if (d && !d->fragmentScript.empty()) {
									if (auto px = src.findPex(d->fragmentScript)) {
										const auto code = pex::Decompile(pex::Read(ScriptSources::readPex(*px)));
										for (auto st : d->completionStages()) {
											if (const auto* fr = d->fragmentFor(st)) {
												out.push_back({ st, quests::FunctionBody(code, fr->function) });
											}
										}
									}
								}
							} catch (...) {
							}
							cache[qid] = out;
							return out;
						};
						std::set<std::uint32_t> seen{ q.formID };
						std::function<void(std::uint32_t, int)> walk = [&](std::uint32_t t, int depth) {
							if (depth > 12) {
								return;
							}
							const auto pre = quests::LeadsInto(t, db->questDefs(), bodies);
							for (auto id : pre) {
								if (!seen.insert(id).second) {
									continue;
								}
								bool done = false;
								for (const auto& s2 : states) {
									done |= s2.formID == id && s2.completed();
								}
								const auto* d = db->quest(id);
								std::printf("    %*sleads here: %08X %s '%s' %s%s\n", depth * 2, "", id, d->edid.c_str(), d->name.c_str(), done ? "[completed]" : "",
									pre.size() > 1 ? " (one of several)" : "");
								if (!done) {
									walk(id, depth + 1);
								}
							}
						};
						walk(q.formID, 0);
					}
					// what the completion stage's script does
					if (!def->fragmentScript.empty()) {
						try {
							if (auto px = src.findPex(def->fragmentScript)) {
								const auto file = pex::Read(ScriptSources::readPex(*px));
								const auto code = pex::Decompile(file);
								for (auto st : def->completionStages()) {
									const auto* fr = def->fragmentFor(st);
									if (!fr) {
										continue;
									}
									std::printf("    stage %u script (%s):\n", st, fr->function.c_str());
									const auto body = quests::FunctionBody(code, fr->function);
									for (const auto& l : body) {
										std::printf("        %s\n", l.c_str());
									}
									for (const auto& e : quests::ScanEffects(body)) {
										std::printf("      %s: %s\n", e.kind == quests::Effect::Kind::kReward ? "REWARD" : e.kind == quests::Effect::Kind::kQuest ? "QUEST" : "CALLS",
											e.line.c_str());
									}
								}
							} else {
								std::printf("    (fragment script %s not found)\n", def->fragmentScript.c_str());
							}
						} catch (const std::exception& e) {
							std::printf("    (fragment script: %s)\n", e.what());
						}
					}
				}
			}
			return 0;
		}
		if (names) {
			PluginDB::Input in;
			PrepareInput(*save, in);
			in.sources = src;
			PluginDB::Progress prog;
			PluginDB          db;
			const auto        t0 = std::chrono::steady_clock::now();
			db.load(in, prog);
			const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
			std::printf("plugins read %zu of %zu in %lld ms, %zu records kept, %zu forms, %zu missing, %zu errors\n", db.pluginsRead, db.plugins().size(),
				static_cast<long long>(ms), db.recordsRead, db.size(), db.missing.size(), db.errors.size());
			for (std::size_t i = 0; i < db.missing.size() && i < 10; ++i) {
				std::printf("  missing: %s\n", db.missing[i].c_str());
			}
			for (std::size_t i = 0; i < db.errors.size() && i < 10; ++i) {
				std::printf("  error: %s\n", db.errors[i].c_str());
			}
			for (std::uint32_t id : { 0x00000007u, 0x00000014u, 0x0001A66Au, 0x00013BBFu, 0x0003BC26u }) {
				std::printf("  %08X %s\n", id, db.describe(id).c_str());
			}
			if (!findText.empty()) {
				for (auto id : db.search(findText, 40)) {
					std::printf("  %08X %s (%s)\n", id, db.describe(id).c_str(), db.pluginName(*db.find(id)).c_str());
				}
			}
			if (p) {
				std::size_t shown = 0;
				for (const auto& i : p->instances) {
					if (shown >= 8) {
						break;
					}
					if (const auto id = save->formIDOf(i.refID); id && (id >> 24) != 0xFF) {
						const auto d = db.describe(id);
						if (!d.empty() && d.find('\'') != std::string::npos) {
							std::printf("  instance %s on %08X %s\n", p->str(i.script).c_str(), id, d.c_str());
							++shown;
						}
					}
				}
			}
			return 0;
		}
		if (!removeMod.empty()) {
			if (!p) {
				std::fputs("save has no Papyrus section\n", stderr);
				return 1;
			}
			const auto plan = modremove::MakePlan(*save, removeMod, src.empty() ? nullptr : &src, removeOpt);
			std::fputs(plan.summary().c_str(), stdout);
			if (!plan.canApply()) {
				std::fputs("\nnot removed.\n", stdout);
				return 3;
			}
			if (dryRun) {
				return 0;
			}
			std::error_code ec;
			if (out.empty() || std::filesystem::equivalent(in, out, ec)) {
				std::fputs("\n--remove-mod writes a new file: give -o <new.ess> (not the input file)\n", stderr);
				return 1;
			}
			std::printf("\nremoved: %s\n", modremove::Apply(*save, plan).text().c_str());
		}
		if (modsView) {
			auto t = mods::Build(*save, src.empty() ? nullptr : &src);
			std::vector<const mods::ModRow*> rows;
			for (const auto& r : t.rows) {
				if (r.scriptCount || r.threadCount || !r.provided.empty()) {
					rows.push_back(&r);
				}
			}
			std::sort(rows.begin(), rows.end(), [](auto a, auto b) { return a->threadCount != b->threadCount ? a->threadCount > b->threadCount : a->instanceCount > b->instanceCount; });
			std::printf("%-50s %8s %10s %8s %9s\n", "mod", "scripts", "instances", "running", "provides");
			for (std::size_t i = 0; i < rows.size() && i < top; ++i) {
				const auto* r = rows[i];
				std::printf("%-50.50s %8zu %10zu %8zu %9zu\n", r->name.c_str(), r->scriptCount, r->instanceCount, r->threadCount, r->providedInSave);
			}
			return 0;
		}
		if (!edits) {
			std::fputs(ops::FormatReport(ops::Analyze(*save), top).c_str(), stdout);
			return 0;
		}
		if (out.empty() && !dryRun) {
			std::fputs("an output file (-o) is required when editing (or --dry-run to only see what would change)\n", stderr);
			return 1;
		}
		if (dryRun) {
			std::fputs("DRY RUN: the changes below are made in memory only; nothing is written.\n", stdout);
		}
		if (!p) {
			std::fputs("save has no Papyrus section\n", stderr);
			return 1;
		}
		if (removeFlagBit >= 0) {
			ChangeForm* target = nullptr;
			for (auto& c : save->changeForms) {
				if (save->formIDOf(c.refID) == removeFlagForm) {
					target = &c;
					break;
				}
			}
			if (!target) {
				std::fprintf(stderr, "no change form for %08X in this save\n", removeFlagForm);
				return 1;
			}
			const auto why = cf::RemoveFlag(*save, *target, removeFlagBit);
			if (!why.empty()) {
				std::fprintf(stderr, "could not remove flag %d from %08X: %s\n", removeFlagBit, removeFlagForm, why.c_str());
				return 1;
			}
			std::printf("removed change flag %d from %08X\n", removeFlagBit, removeFlagForm);
		}
		auto findCf = [&](std::uint32_t a_form) -> ChangeForm* {
			for (auto& c : save->changeForms) {
				if (save->formIDOf(c.refID) == a_form) {
					return &c;
				}
			}
			return nullptr;
		};
		for (const auto& [objText, propName, formText] : setProps) {
			auto* pp = save->papyrus();
			if (!pp) {
				std::fprintf(stderr, "this save has no Papyrus data\n");
				return 1;
			}
			auto&            p = *pp;
			ScriptInstance*  inst = nullptr;
			const auto       at = objText.find('@');
			auto lower = [](std::string x) {
				for (auto& c : x) {
					c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
				}
				return x;
			};
			if (at == std::string::npos) {
				inst = p.findInstance(std::stoull(objText, nullptr, 16));
			} else {
				const auto sc = lower(objText.substr(0, at));
				const auto fid = props::ParseFormID(*save, objText.substr(at + 1));
				for (auto& i : p.instances) {
					if (lower(p.str(i.script)) == sc && save->formIDOf(i.refID) == fid) {
						inst = &i;
						break;
					}
				}
			}
			if (!inst || !inst->data) {
				std::fprintf(stderr, "no script instance %s in this save\n", objText.c_str());
				return 1;
			}
			// the script's members, parents first (the order of the instance's variables)
			std::vector<const Script*> chain;
			for (const Script* sc = p.findScript(inst->script); sc && chain.size() < 32; sc = p.findScript(sc->parent)) {
				chain.push_back(sc);
				if (p.str(sc->parent).empty()) {
					break;
				}
			}
			std::vector<std::pair<std::string, std::string>> members;  // name, type
			for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
				for (const auto& m : (*it)->members) {
					members.emplace_back(p.str(m.name), p.str(m.type));
				}
			}
			std::size_t idx = members.size();
			for (std::size_t k = 0; k < members.size(); ++k) {
				const auto n = lower(members[k].first);
				if (n == lower(propName) || n == "::" + lower(propName) + "_var") {
					idx = k;
					break;
				}
			}
			if (idx >= members.size() || idx >= inst->data->vars.size()) {
				std::fprintf(stderr, "%s has no property %s; its variables:\n", p.str(inst->script).c_str(), propName.c_str());
				for (const auto& [n, t] : members) {
					std::fprintf(stderr, "  %s %s\n", t.c_str(), n.c_str());
				}
				return 1;
			}
			const auto fid = props::ParseFormID(*save, formText);
			if (!fid) {
				std::fprintf(stderr, "not a form id of a plugin in this save: %s\n", formText.c_str());
				return 1;
			}
			auto&      var = inst->data->vars[idx];
			std::string type = members[idx].second;
			if (var.type == VType::kRef) {
				type = p.str(var.refType);
			}
			const auto scriptName = p.str(inst->script);  // inst can move when an object is added
			const auto o = props::PointAt(*save, var, type, fid);
			if (!o.ok) {
				std::fprintf(stderr, "could not set %s: %s\n", members[idx].first.c_str(), o.message.c_str());
				return 1;
			}
			std::printf("%s.%s now points at %08X: %s\n", scriptName.c_str(), members[idx].first.c_str(), fid, o.message.c_str());
		}
		if (!removeExtraName.empty()) {
			auto* target = findCf(removeExtraForm);
			if (!target) {
				std::fprintf(stderr, "no change form for %08X in this save\n", removeExtraForm);
				return 1;
			}
			const auto d = cf::Decode(*save, *target);
			std::size_t idx = d.extras.size();
			for (std::size_t k = 0; k < d.extras.size(); ++k) {
				if (d.extras[k].name == removeExtraName) {
					idx = k;
					break;
				}
			}
			if (idx == d.extras.size()) {
				std::fprintf(stderr, "%08X has no \"%s\" extra data\n", removeExtraForm, removeExtraName.c_str());
				return 1;
			}
			const auto why = cf::RemoveExtra(*save, *target, idx);
			if (!why.empty()) {
				std::fprintf(stderr, "could not remove %s from %08X: %s\n", removeExtraName.c_str(), removeExtraForm, why.c_str());
				return 1;
			}
			std::printf("removed %s from %08X\n", removeExtraName.c_str(), removeExtraForm);
		}
		for (const auto& [which, draws, tris] : fo4Budgets) {
			if (!save->isFO4()) {
				std::fprintf(stderr, "--fo4-reset-budget / --fo4-set-budget need a Fallout 4 save\n");
				return 1;
			}
			std::vector<std::uint32_t> targets;
			for (const auto& w : fo4ws::List(*save)) {
				if (which == "all" ? w.hasStorage : which == "over" ? (w.hasStorage && w.overBudget()) : w.formID == static_cast<std::uint32_t>(std::stoul(which, nullptr, 16))) {
					targets.push_back(w.formID);
				}
			}
			if (targets.empty()) {
				std::fprintf(stderr, "no settlement workshop matches \"%s\" (give a workbench form id, \"all\" or \"over\"; --fo4-settlements lists them)\n", which.c_str());
				return 1;
			}
			for (const auto id : targets) {
				bool       changed = false;
				const auto why = fo4ws::SetUsed(*save, id, draws, tris, &changed);
				if (!why.empty()) {
					std::fprintf(stderr, "could not change the budget of %08X: %s\n", id, why.c_str());
					return 1;
				}
				auto num = [](const std::optional<float>& v) { return v ? Fmt("%g", *v) : std::string("unchanged"); };
				std::printf("workshop %08X: used draws %s, triangles %s%s\n", id, num(draws).c_str(), num(tris).c_str(), changed ? "" : " (already so)");
			}
		}
		if (fo4Level >= 0 || fo4Xp >= 0) {
			if (!save->isFO4()) {
				std::fprintf(stderr, "--fo4-set-level / --fo4-set-xp need a Fallout 4 save\n");
				return 1;
			}
			if (fo4Level >= 0) {
				const auto why = fo4cf::SetPlayerLevel(*save, fo4Level);
				if (!why.empty()) {
					std::fprintf(stderr, "could not set the level: %s\n", why.c_str());
					return 1;
				}
				std::printf("set the player's level to %d\n", fo4Level);
			}
			if (fo4Xp >= 0) {
				const auto why = fo4cf::SetPlayerXP(*save, static_cast<float>(fo4Xp));
				if (!why.empty()) {
					std::fprintf(stderr, "could not set experience: %s\n", why.c_str());
					return 1;
				}
				std::printf("set the player's experience to %g\n", fo4Xp);
			}
		}
		for (const auto& [perk, rank] : fo4PerkEdits) {
			auto* pl = save->isFO4() ? const_cast<ChangeForm*>(fo4cf::FindPlayer(*save)) : nullptr;
			if (!pl) {
				std::fprintf(stderr, "--fo4-set-perk / --fo4-remove-perk need a Fallout 4 save with the player's change form\n");
				return 1;
			}
			if (rank > 255) {
				std::fprintf(stderr, "a perk rank is 0..255\n");
				return 1;
			}
			const auto why = rank < 0 ? fo4cf::RemovePerk(*save, *pl, perk) : fo4cf::AddPerk(*save, *pl, perk, static_cast<std::uint8_t>(rank));
			if (!why.empty()) {
				std::fprintf(stderr, "could not change perk %08X: %s\n", perk, why.c_str());
				return 1;
			}
			if (rank < 0) std::printf("removed perk %08X from the player\n", perk);
			else std::printf("player perk %08X: rank %d\n", perk, rank);
		}
		if (journalInfo || restoreJournal || dropJournalFront > 0) {
			auto info = [&](const char* a_when) {
				bool       found = false;
				const auto j = quests::ReadJournal(*save, &found);
				const auto lost = quests::LostJournalEntries(*save, quests::ReadStates(*save));
				std::set<std::uint32_t> lq;
				for (const auto& e : lost) {
					lq.insert(e.quest);
				}
				std::printf("journal%s: %s, %zu entries; lost (quests with shown objectives the list no longer names): %zu quests, %zu entries\n",
					a_when, found ? "found" : "NOT found", j.size(), lq.size(), lost.size());
			};
			info("");
			if (dropJournalFront > 0) {
				std::size_t removed = 0;
				for (int k = 0; k < dropJournalFront; ++k) {
					removed += quests::DropJournalFrontQuest(*save);
				}
				std::printf("dropped %zu entries of the first %d quests\n", removed, dropJournalFront);
				info(" after dropping");
			}
			if (restoreJournal) {
				std::printf("put back %zu journal entries\n", quests::RestoreLostJournal(*save));
				info(" after restoring");
			}
		}
		if (playerGold >= 0) {
			const auto why = cf::SetPlayerGold(*save, playerGold);
			if (!why.empty()) {
				std::fprintf(stderr, "could not set gold: %s\n", why.c_str());
				return 1;
			}
			std::printf("set the player's gold to %d\n", playerGold);
		}
		for (const auto& [name, level] : playerSkills) {
			int idx = -1;
			for (int i = 0; i < 18; ++i) {
				std::string a = cf::kSkillNames[i], b = name;
				std::erase_if(a, [](char ch) { return ch == ' ' || ch == '-'; });
				std::erase_if(b, [](char ch) { return ch == ' ' || ch == '-'; });
				if (_stricmp_portable(a, b)) {
					idx = i;
				}
			}
			if (idx < 0) {
				std::fprintf(stderr, "no skill called %s\n", name.c_str());
				return 1;
			}
			const auto why = cf::SetPlayerSkill(*save, idx, level);
			if (!why.empty()) {
				std::fprintf(stderr, "could not set %s: %s\n", cf::kSkillNames[idx], why.c_str());
				return 1;
			}
			std::printf("set the player's %s to %g\n", cf::kSkillNames[idx], level);
		}
		for (const auto& [op, args] : playerEdits) {
			auto avId = [](const std::string& a_s) -> std::uint32_t {
				for (std::uint32_t i = 0; i < 164; ++i) {
					if (_stricmp_portable(cf::ActorValueName(i), a_s)) {
						return i;
					}
				}
				return static_cast<std::uint32_t>(std::stoul(a_s));
			};
			auto hex = [](const std::string& a_s) { return static_cast<std::uint32_t>(std::stoul(a_s, nullptr, 16)); };
			auto skill = [](const std::string& a_s) {
				for (int i = 0; i < 18; ++i) {
					std::string a = cf::kSkillNames[i], b = a_s;
					std::erase_if(a, [](char ch) { return ch == ' ' || ch == '-'; });
					std::erase_if(b, [](char ch) { return ch == ' ' || ch == '-'; });
					if (_stricmp_portable(a, b)) {
						return i;
					}
				}
				return -1;
			};
			std::string why;
			try {
				if (op == "--set-level") {
					why = cf::SetPlayerLevel(*save, std::stoi(args[0]));
				} else if (op == "--set-xp") {
					why = cf::SetPlayerXP(*save, std::stof(args[0]));
				} else if (op == "--set-perks") {
					why = cf::SetPlayerPerkPoints(*save, std::stoi(args[0]));
				} else if (op == "--set-souls") {
					why = cf::SetPlayerDragonSouls(*save, std::stoi(args[0]));
				} else if (op == "--reset-av") {
					why = cf::ResetPlayerAV(*save, avId(args[0]));
				} else if (op == "--clear-av-mods") {
					why = cf::ClearPlayerAVModifiers(*save, avId(args[0]), 1 | 4);
				} else if (op == "--remove-item") {
					why = cf::RemovePlayerItem(*save, hex(args[0]));
				} else if (op == "--remove-spell") {
					why = cf::RemovePlayerSpell(*save, hex(args[0]));
				} else if (op == "--clear-crimes") {
					why = cf::ClearPlayerCrimes(*save, hex(args[0]));
				} else if (op == "--set-av") {
					why = cf::SetPlayerAV(*save, avId(args[0]), std::stof(args[1]));
				} else if (op == "--set-item") {
					why = cf::SetPlayerItemCount(*save, hex(args[0]), std::stoi(args[1]));
				} else if (op == "--set-legendary") {
					why = cf::SetPlayerLegendary(*save, skill(args[0]), std::stoi(args[1]));
				}
			} catch (const std::exception&) {
				why = "bad value";
			}
			if (!why.empty()) {
				std::fprintf(stderr, "%s %s: %s\n", op.c_str(), args[0].c_str(), why.c_str());
				return 1;
			}
			std::printf("%s %s: done\n", op.c_str(), args[0].c_str());
		}
		for (const auto& [fac, v, nv] : playerBounties) {
			const auto why = cf::SetPlayerBounty(*save, fac, v, nv);
			if (!why.empty()) {
				std::fprintf(stderr, "could not set the bounty with %08X: %s\n", fac, why.c_str());
				return 1;
			}
			std::printf("set the player's bounty with %08X to %d violent + %d non-violent\n", fac, v, nv);
		}
		for (const auto& [plugin, folder] : placeholders) {
			const auto m = placeholder::Make(*save, plugin);
			if (!m.error.empty()) {
				std::fprintf(stderr, "could not replace %s with a placeholder: %s\n", plugin.c_str(), m.error.c_str());
				return 1;
			}
			std::error_code ec;
			std::filesystem::create_directories(folder, ec);
			const auto    path = std::filesystem::path(folder) / m.name;
			std::ofstream f(path, std::ios::binary);
			f.write(reinterpret_cast<const char*>(m.file.data()), static_cast<std::streamsize>(m.file.size()));
			if (!f) {
				std::fprintf(stderr, "could not write %s\n", path.string().c_str());
				return 1;
			}
			std::printf("the save now lists %s (%s plugin) where it had %s; wrote %s\n", m.name.c_str(), m.kind, plugin.c_str(), path.string().c_str());
		}
		for (const auto& [from, to] : renamePlugins) {
			if (const auto why = ops::RenamePlugin(*save, from, to); !why.empty()) {
				std::fprintf(stderr, "could not rename %s: %s\n", from.c_str(), why.c_str());
				return 1;
			}
			std::printf("the save now loads %s where it had %s\n", to.c_str(), from.c_str());
		}
		for (const auto fid : moveToPlayer) {
			auto* target = findCf(fid);
			if (!target) {
				std::fprintf(stderr, "no change form for %08X in this save\n", fid);
				return 1;
			}
			if (const auto why = cf::MoveActorToPlayer(*save, *target); !why.empty()) {
				std::fprintf(stderr, "could not move %08X: %s\n", fid, why.c_str());
				return 1;
			}
			std::printf("moved %08X next to the player\n", fid);
		}
		{
			std::set<std::uint32_t> del;
			for (const auto fid : deleteForms) {
				auto* target = findCf(fid);
				if (!target) {
					std::fprintf(stderr, "no change form for %08X in this save\n", fid);
					return 1;
				}
				del.insert(target->refID.data);
			}
			if (removeCrashActors) {
				for (const auto& f : crashFindings) {
					if (f.suspect) {
						del.insert(f.refRaw);
					}
				}
				if (del.empty()) {
					std::fputs("the crash log names no spawned or leveled actor of this save at the crash: nothing to remove\n", stderr);
					return 1;
				}
			}
			if (!del.empty()) {
				std::printf("deleted %zu change form(s)\n", ops::DeleteChangeForms(*save, del));
			}
		}
		if (resetAiForm != 0) {
			auto* target = findCf(resetAiForm);
			if (!target) {
				std::fprintf(stderr, "no change form for %08X in this save\n", resetAiForm);
				return 1;
			}
			const auto why = cf::ResetAI(*save, *target);
			if (!why.empty()) {
				std::fprintf(stderr, "could not reset the AI of %08X: %s\n", resetAiForm, why.c_str());
				return 1;
			}
			std::printf("reset the AI of %08X\n", resetAiForm);
		}
		for (const auto& name : purge) {
			const auto r = ops::PurgeScript(*save, name, delForms, keepInst);
			std::printf("purge %s: %zu threads, %zu suspended stacks, %zu messages, %zu instances, %zu created forms\n", name.c_str(), r.threads,
				r.stacks, r.messages, r.instances, r.forms);
			if (!r.kept.empty()) {
				std::printf("  %s\n", ops::KeptText(r.kept).c_str());
			}
		}
		if (!batchFile.empty()) {
			std::ifstream bf(std::filesystem::path(std::u8string(batchFile.begin(), batchFile.end())));
			std::string   list((std::istreambuf_iterator<char>(bf)), std::istreambuf_iterator<char>());
			auto          matches = batch::Resolve(*save, list);
			for (auto& mt : matches) {
				if (batchAll) {
					mt.selected = true;
				}
				std::printf("  %s %s (%zu instances, %zu threads)%s\n", mt.selected ? "purge" : "skip ", mt.script.c_str(), mt.instances, mt.threads,
					mt.prompt.empty() ? "" : ("  @@ " + mt.prompt).c_str());
			}
			const auto br = batch::Apply(*save, matches);
			std::printf("batch clean: %zu scripts, %zu threads, %zu stacks, %zu messages, %zu instances\n", br.scripts, br.threads, br.stacks,
				br.messages, br.instances);
			if (!br.kept.empty()) {
				std::printf("  %s\n", ops::KeptText(br.kept).c_str());
			}
		}
		if (havok) {
			const auto hr = cf::ResetHavok(*save);
			std::printf("reset havok: %zu references reset, %zu could not be decoded (left alone)\n", hr.reset, hr.failed);
		}
		if (purify) {
			const auto pr = cf::PurifyFormLists(*save);
			std::printf("purify formlists: %zu null entries removed from %zu lists (%zu lists not decodable)\n", pr.entries, pr.forms, pr.failed);
		}
		if (fixMcm) {
			std::printf("fixed MCM jam: %s\n", ops::FixMcmJam(*p).text().c_str());
		}
		if (termUndef) {
			std::printf("terminated undefined threads: %zu\n", ops::TerminateUndefinedThreads(*p));
		}
		if (stranded) {
			if (save->isFO4() || save->isLE()) {
				std::printf("remove stranded threads: only for Skyrim SE/AE saves (checked in that game only)\n");
			} else {
				const auto r = ops::RemoveStrandedThreads(*p);
				std::printf("removed stranded threads: %zu\n", r.threads);
			}
		}
		if (clearFloods) {
			if (p->invalid) {
				std::printf("clear floods: this save's Papyrus data is flagged invalid; there is nothing to clear\n");
			} else {
				const auto fr = flood::Clear(*save, floodKeys);
				if (fr.floods.empty()) {
					std::printf("clear floods: %s\n", floodKeys.empty() ? "no script-call flood in this save" : "no such flood in this save");
				}
				for (const auto& k : fr.floods) {
					std::printf("flood: %s\n", k.c_str());
				}
				std::printf("cleared queued calls that never started: %zu (threads %zu, queued messages %zu); left alone: %zu already running, %zu "
							"for another reason\n",
					fr.calls, fr.threads, fr.messages, fr.leftRunning, fr.leftOther);
				if (save->isFO4() || save->isLE()) {
					std::printf("note: what the game does with these calls was checked in SkyrimSE.exe 1.6.1170 only\n");
				}
			}
		}
		if (undefined) {
			const auto ur = ops::RemoveUndefinedElements(*save);
			std::printf("removed undefined elements: %zu\n", ur.removed);
			if (!ur.kept.empty()) {
				std::printf("  %s\n", ops::KeptText(ur.kept).c_str());
			}
		}
		if (unattached) {
			const auto ar = ops::RemoveUnattachedInstances(*save);
			std::printf("removed unattached instances: %zu\n", ar.removed);
			if (!ar.kept.empty()) {
				std::printf("  %s\n", ops::KeptText(ar.kept).c_str());
			}
		}
		if (nonexist) {
			std::printf("removed instances on non-existent created forms: %zu\n", ops::RemoveNonexistentCreated(*save));
		}
		if (fixPathIdles) {
			std::printf("fixed the path of %zu character(s) (state 14 -> 1)\n", cf::FixStuckPathIdles(*save));
		}
		if (fixFollowerCount || fixAnimalCount) {
			for (const bool animal : { false, true }) {
				if (animal ? !fixAnimalCount : !fixFollowerCount) {
					continue;
				}
				std::string done;
				if (const auto why = skyf::FixFollowerCount(*save, animal, &done); !why.empty()) {
					std::fprintf(stderr, "%s\n", why.c_str());
					return 1;
				}
				std::printf("%s\n", done.c_str());
			}
		}
		if (clearStuckMovement) {
			const auto stuck = cf::FindStuckPlayerMovement(*save);
			if (const auto why = cf::ClearStuckPlayerMovement(*save); !why.empty()) {
				std::fprintf(stderr, "%s\n", why.c_str());
				return 1;
			}
			if (stuck.aiOff) {
				std::printf("switched the player's AI back on (actor bits %08X -> %08X)\n", stuck.boolBits, stuck.boolBits | 0x2u);
			}
			if (stuck.pathBusy) {
				std::printf("cleared the player's stuck \"walk to\" job (state %d)\n", stuck.state);
			}
			std::printf("chairs, beds and crafting stations work again\n");
		}
		for (const auto id : clearTeammates) {
			if (const auto why = skyf::ClearTeammate(*save, id); !why.empty()) {
				std::fprintf(stderr, "%08X: %s\n", id, why.c_str());
				return 1;
			}
			std::printf("%08X is no longer your teammate\n", id);
		}
		if (fixCharges > 0) {
			std::printf("fixed charges of %zu item(s)\n", cf::FixCharges(*save, static_cast<std::uint16_t>(std::min(fixCharges, 65535)), {}));
		}
		if (spawnedGone) {
			if (!src.scanned()) {
				std::fprintf(stderr, "--remove-spawned-gone needs --sources (to tell which mods are installed)\n");
				return 1;
			}
			std::set<EID> ids;
			for (const auto& g : orphans::Find(*save, &src)) {
				if (g.status != orphans::Status::kNotInstalled && g.status != orphans::Status::kDisabled && g.status != orphans::Status::kEngine) {
					continue;
				}
				for (const auto& sg : g.scripts) {
					for (EID id : sg.ids) {
						if (!sg.held.contains(id)) {
							ids.insert(id);
						}
					}
				}
			}
			std::printf("removed instances on missing spawned objects of mods no longer installed: %zu\n", orphans::Remove(*save, ids));
		}
		if (dryRun) {
			std::fputs("\nDRY RUN: nothing was written. Run the same command with -o <new save> instead of --dry-run to apply it.\n", stdout);
			return 0;
		}
		{
			std::error_code ec;
			const auto      wr = save->write(out, std::filesystem::exists(out, ec));
			if (!wr.backup.empty()) {
				std::printf("previous file kept as %s%s\n", wr.backup.filename().string().c_str(),
					wr.cosaveBackup.empty() ? "" : (" + " + wr.cosaveBackup.filename().string()).c_str());
			}
		}
		// verify by reading it back
		auto check = SaveFile::load(out);
		std::printf("written %s and verified (re-read OK: %zu instances, %zu threads)\n", out.c_str(), check->papyrus()->instances.size(),
			check->papyrus()->activeScripts.size());
		if ((clearFloods || stranded) && !check->papyrus()->invalid) {
			std::printf("re-read: %zu suspended stacks, %zu stranded threads\n", check->papyrus()->suspended1.size() + check->papyrus()->suspended2.size(),
				ops::StrandedThreads(*check->papyrus()).size());
		}
	} catch (const std::exception& e) {
		std::fprintf(stderr, "error: %s\n", e.what());
		return 2;
	}
	return 0;
}
