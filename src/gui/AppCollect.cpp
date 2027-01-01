// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// AI and logs > Collect all logs: every Skyrim and Fallout 4 log and what is needed to read them, in one dated zip
// on the desktop, ready to send with a report.
//   - Documents\My Games\<game>\SKSE (Fallout 4: F4SE; Starfield: SFSE) with all its folders (the script extender, every plugin's
//     log, crash logs: Crash Logger, Buffout 4), Logs (Papyrus), and the game's INI files (Skyrim.ini,
//     SkyrimPrefs.ini, SkyrimCustom.ini; Fallout4.ini, Fallout4Prefs.ini, Fallout4Custom.ini) - not the saves
//   - the load order the game reads: %LOCALAPPDATA%\<game>\plugins.txt and loadorder.txt
//   - .NET Script Framework crash logs (<game>\Data\NetScriptFramework\Crash)
//   - Mod Organizer: its own logs and the profile's mod list, plugins and load order
//   - ReSaver Plus's own logs (not resaverpp.ini: it holds the AI key)
//   - system-info.txt: computer, Windows / Wine, processor, memory, video cards, screen, game version
//   - the last 3 saves with their co-saves (.skse / .f4se / .sfse; Starfield .sfs too)
//   - "Report of the save open (...).txt": Tools > Write report for the save open in ReSaver Plus (mods, scripts, what the
//     save check found), for every game and with the game closed
//   - the script extender plugin DLLs in the game's Data folder
//   - Skyrim SE / AE / VR with ReSaverHelper 19+ and a save loaded: "Game state report.txt", the Snapshot mod's report
//     (REPORT, helper Report.cpp): the player, followers, nearby NPCs with their AI packages, running quests, every NPC's
//     factions, load order and SKSE plugins, read from the running game
// A file over 200 MB is left out (and listed as left out); the zip is written by a background thread.
#include "App.h"
#include "Ui.h"

#include "Platform.h"
#include "Shutdown.h"
#include "Theme.h"
#include "Tips.h"
#include "core/Report.h"
#include "core/Zip.h"

#include "imgui.h"

#include <atomic>
#include <cstdio>
#include <cctype>
#include <ctime>
#include <fstream>
#include <thread>

namespace
{
	std::string Fmt(const char* f, auto... args)
	{
		char buf[1024];
		std::snprintf(buf, sizeof(buf), f, args...);
		return buf;
	}

	std::string LowerC(std::string s)
	{
		for (auto& c : s) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return s;
	}
}

struct App::CollectJob
{
	struct Item
	{
		std::filesystem::path file;
		std::string           name;  // in the zip
	};
	std::vector<Item>        items;
	std::vector<std::string> notes;  // what was left out, for the readme
	std::string              sysInfo, header;
	std::filesystem::path    zip;
	std::thread              thread;
	std::atomic<std::size_t> done{ 0 };
	std::atomic<bool>        finished{ false };
	std::string              error;
	std::uint64_t            bytes = 0;
	std::size_t              files = 0;
	~CollectJob()
	{
		if (thread.joinable()) {
			thread.join();
		}
	}
};

bool App::collecting() const { return _collectJob && !_collectJob->finished; }

void App::startCollectLogs()
{
	_showCollect = true;
	if (_collectAsking || (_collectJob && !_collectJob->finished)) {
		return;
	}
	// the game-state report, from the running game (Skyrim SE / AE / VR helper 19+, a save loaded)
	const auto info = _live.info();
	std::string why;
	if (!info.connected) {
		why = tr("Game state report: not included (the game was not running with ReSaverHelper and \"Connect to the running game\" on).");
	} else if (info.runtime == "LE" || info.runtime == "SF" || info.runtime == "NV" || info.runtime.rfind("F4", 0) == 0) {
		why = tr("Game state report: not included (only the Skyrim SE / AE / VR helper writes it).");
	} else if (!helperAtLeast(19)) {
		why = Fmt(tr("Game state report: not included (it needs ReSaverHelper 19 or later; the game has version %s)."), info.helperVersion.c_str());
	} else if (!info.inGame) {
		why = tr("Game state report: not included (no save was loaded in the game).");
	}
	if (!why.empty()) {
		collectZip({}, why);
		return;
	}
	_collectAsking = true;
	_collectAskStart = ImGui::GetTime();
	_live.request({ "REPORT" }, [this](const LiveLink::Reply& r) {
		_collectAsking = false;
		if (!LiveLink::Ok(r)) {
			collectZip({}, tr("Game state report: the game could not write it: ") + LiveLink::Error(r));
			return;
		}
		collectZip(platform::FromUtf8(LiveLink::Field(r, 0)), {});
	});
}

void App::collectZip(const std::filesystem::path& a_report, const std::string& a_reportNote)
{
	auto job = std::make_shared<CollectJob>();
	if (!a_reportNote.empty()) {
		job->notes.push_back(a_reportNote);
	}
	std::error_code ec;
	auto            add = [&](const std::filesystem::path& a_file, const std::string& a_name) {
        const auto size = std::filesystem::file_size(a_file, ec);
        if (ec) {
            return;
        }
        if (size > 200ull * 1024 * 1024) {
            job->notes.push_back("left out (over 200 MB): " + platform::ToUtf8(a_file));
            return;
        }
        for (const auto& it : job->items) {
            if (it.file == a_file) {
                return;
            }
        }
        job->items.push_back({ a_file, a_name });
	};
	auto addTree = [&](const std::filesystem::path& a_dir, const std::string& a_prefix) {
		if (!std::filesystem::is_directory(a_dir, ec)) {
			return;
		}
		for (std::filesystem::recursive_directory_iterator it(a_dir, std::filesystem::directory_options::skip_permission_denied, ec), end;
			 !ec && it != end; it.increment(ec)) {
			if (it->is_regular_file(ec)) {
				auto rel = platform::ToUtf8(std::filesystem::relative(it->path(), a_dir, ec));
				std::replace(rel.begin(), rel.end(), '\\', '/');
				add(it->path(), a_prefix + "/" + rel);
			}
		}
	};

	// Documents\My Games\<game>
	const char* games[] = { "Skyrim Special Edition", "Skyrim Special Edition GOG", "Skyrim Special Edition EPIC", "Skyrim VR", "Skyrim", "Fallout4",
		"Starfield", "FalloutNV" };
	for (const auto& mg : myGamesFolders()) {
		for (const char* g : games) {
			const auto dir = mg / g;
			if (!std::filesystem::is_directory(dir, ec)) {
				continue;
			}
			const char* se = std::string(g) == "Fallout4" ? "F4SE" : std::string(g) == "Starfield" ? "SFSE" : std::string(g) == "FalloutNV" ? "NVSE" : "SKSE";
			addTree(dir / se, std::string(g) + "/" + se);
			addTree(dir / "Logs", std::string(g) + "/Logs");
			for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
				if (it->is_regular_file(ec) && LowerC(platform::ToUtf8(it->path().extension())) == ".ini") {
					add(it->path(), std::string(g) + "/" + platform::ToUtf8(it->path().filename()));
				}
			}
		}
	}
	// the load order the game reads
	if (const auto la = platform::LocalAppDataFolder(); !la.empty()) {
		for (const char* g : games) {
			for (const char* f : { "plugins.txt", "loadorder.txt", "DLCList.txt" }) {
				const auto p = la / g / f;
				if (std::filesystem::is_regular_file(p, ec)) {
					add(p, std::string("Load order (AppData)/") + g + "/" + f);
				}
			}
		}
	}
	// .NET Script Framework crash logs
	if (const auto gf = gameFolder(); !gf.empty()) {
		addTree(gf / "Data" / "NetScriptFramework" / "Crash", "NetScriptFramework crash logs");
		// (124) New Vegas: xNVSE and its plugins (JIP, NVAC, the crash loggers...) write their logs into the game's own folder;
		// every .log there, the crash loggers' folders of older logs, and logs in Data\NVSE\Plugins
		if (std::filesystem::is_regular_file(gf / "FalloutNV.exe", ec)) {
			for (std::filesystem::directory_iterator it(gf, ec), end; !ec && it != end; it.increment(ec)) {
				if (it->is_regular_file(ec) && LowerC(platform::ToUtf8(it->path().extension())) == ".log") {
					add(it->path(), "New Vegas folder/" + platform::ToUtf8(it->path().filename()));
				}
			}
			ec.clear();
			for (const char* d : { "Crash Logs", "CrashLogs", "crashlogs" }) {
				addTree(gf / d, std::string("New Vegas folder/") + d);
			}
			const auto plugins = gf / "Data" / "NVSE" / "Plugins";
			for (std::filesystem::directory_iterator it(plugins, ec), end; !ec && it != end; it.increment(ec)) {
				const auto ext = LowerC(platform::ToUtf8(it->path().extension()));
				if (it->is_regular_file(ec) && (ext == ".log" || ext == ".ini")) {
					add(it->path(), "New Vegas folder/Data/NVSE/Plugins/" + platform::ToUtf8(it->path().filename()));
				}
			}
			ec.clear();
			addTree(plugins / "Crash Logs", "New Vegas folder/Data/NVSE/Plugins/Crash Logs");
		}
	}
	// Mod Organizer
	if (_mo2) {
		addTree(_mo2->base / "logs", "Mod Organizer/logs");
		if (!_profile.empty()) {
			const auto prof = _mo2->profilesDir / platform::FromUtf8(_profile);
			for (const char* f : { "modlist.txt", "plugins.txt", "loadorder.txt", "settings.ini" }) {
				if (std::filesystem::is_regular_file(prof / f, ec)) {
					add(prof / f, "Mod Organizer/profile " + _profile + "/" + f);
				}
			}
		}
	}
	// the game-state report first, at the top of the zip
	if (!a_report.empty() && std::filesystem::is_regular_file(a_report, ec)) {
		std::erase_if(job->items, [&](const CollectJob::Item& it) { return it.file == a_report; });  // (also in the SKSE folder)
		job->items.insert(job->items.begin(), { a_report, "Game state report.txt" });
	}
	// the last 3 saves, each with its co-save
	{
		std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> saves;
		std::set<std::filesystem::path>                                               seen;
		for (const auto& dir : watchFolders()) {
			for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
				const auto ext = LowerC(platform::ToUtf8(it->path().extension()));
				if (it->is_regular_file(ec) && (ext == ".ess" || ext == ".fos" || ext == ".sfs") && seen.insert(it->path()).second) {
					saves.emplace_back(it->last_write_time(ec), it->path());
				}
			}
			ec.clear();
		}
		std::sort(saves.begin(), saves.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
		for (std::size_t i = 0; i < saves.size() && i < 3; ++i) {
			const auto& s = saves[i].second;
			add(s, "Saves/" + platform::ToUtf8(s.filename()));
			for (const char* co : { ".skse", ".f4se", ".sfse", ".nvse" }) {
				auto c = s;
				c.replace_extension(co);
				if (std::filesystem::is_regular_file(c, ec)) {
					add(c, "Saves/" + platform::ToUtf8(c.filename()));
				}
			}
		}
	}
	// the report of the save open in ReSaver Plus (every game, also with the game closed): its mods with their scripts,
	// and everything the save check found (the same as Tools > Write report)
	const auto tmp = std::filesystem::temp_directory_path(ec) / "ReSaverPP collect";
	std::filesystem::create_directories(tmp, ec);
	if (_save) {
		try {
			ensureMods();
			ess::report::Options opt;
			opt.mods = opt.anomalies = true;
			const auto saveName = platform::ToUtf8(_path.filename());
			const auto lines = ess::report::Build(*_save, *_mods, _db.get(), opt, saveName);
			const auto file = tmp / "Save report.txt";
			ess::report::WriteText(file, lines);
			add(file, "Report of the save open (" + saveName + ").txt");
		} catch (const std::exception& e) {
			job->notes.push_back(std::string("Report of the save open: could not be written: ") + e.what());
		}
	} else {
		job->notes.push_back("Report of the save: not included (no save was open in ReSaver Plus).");
	}
	// the script extender plugins installed in the game's Data folder (Mod Organizer's are in its mod list)
	if (const auto gf = gameFolder(); !gf.empty()) {
		const char*                se = _game == 3 ? "SFSE" : _game == 2 ? "F4SE" : "SKSE";
		const auto                 dir = gf / "Data" / se / "Plugins";
		std::vector<std::string>   dlls;
		for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
			if (it->is_regular_file(ec) && LowerC(platform::ToUtf8(it->path().extension())) == ".dll") {
				dlls.push_back(Fmt("%-56s %12llu bytes", platform::ToUtf8(it->path().filename()).c_str(),
					static_cast<unsigned long long>(it->file_size(ec))));
			}
		}
		ec.clear();
		if (!dlls.empty()) {
			std::sort(dlls.begin(), dlls.end());
			const auto file = tmp / "Script extender plugins.txt";
			if (std::ofstream f(file, std::ios::trunc); f) {
				f << se << " plugins in " << platform::ToUtf8(dir) << " (" << dlls.size() << "):\n";
				for (const auto& d : dlls) {
					f << "  " << d << "\n";
				}
			}
			add(file, std::string(se) + " plugins (game Data folder).txt");
		}
	}
	// ReSaver Plus's own logs (not resaverpp.ini: it holds the AI key)
	for (const char* f : { "ReSaverPP-startup.log", "ReSaverPP-startup.previous.log", "ReSaverPP AI.log", "PapyrusCompileLog.txt" }) {
		const auto p = platform::ExeFolder() / f;
		if (std::filesystem::is_regular_file(p, ec)) {
			add(p, std::string("ReSaver Plus/") + f);
		}
	}

	// system-info.txt
	const auto gf = gameFolder();
	auto       exe = gf / "SkyrimSE.exe";
	if (!std::filesystem::exists(exe, ec)) {
		for (const char* e : { "SkyrimVR.exe", "TESV.exe", "Fallout4.exe" }) {
			if (std::filesystem::exists(gf / e, ec)) {
				exe = gf / e;
			}
		}
	}
	job->sysInfo = platform::SystemReport(gf.empty() ? std::filesystem::path() : exe);
	job->sysInfo += std::string("ReSaver Plus: version ") + RESAVERPP_VERSION + "\r\n";
	if (_mo2) {
		job->sysInfo += "Mod manager: Mod Organizer 2 (" + platform::ToUtf8(_mo2->base) + "), profile " + _profile + "\r\n";
	} else if (_vortex) {
		job->sysInfo += "Mod manager: Vortex\r\n";
	}
	if (_save) {
		job->sysInfo += "Save open in ReSaver Plus: " + platform::ToUtf8(_path.filename()) + "\r\n";
	}

	const auto  now = std::time(nullptr);
	std::tm     tm{};
#ifdef _WIN32
	localtime_s(&tm, &now);
#else
	localtime_r(&now, &tm);
#endif
	char stamp[64], when[64];
	std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H%M", &tm);
	std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M", &tm);
	auto desk = platform::DesktopFolder();
	if (desk.empty() || !std::filesystem::is_directory(desk, ec)) {
		desk = platform::ExeFolder();
	}
	const std::string what = _game == 2 ? "Fallout 4 logs" : "Skyrim logs";
	job->zip = desk / (what + " " + stamp + ".zip");
	job->header = what + " collected by ReSaver Plus on " + when + "\r\n\r\n";
	auto* jp = job.get();
	job->thread = std::thread([jp] {
		closing::WriteGuard writing("the zip of the logs");
		try {
			ess::zip::Writer z(jp->zip);
			std::string      readme = jp->header + jp->sysInfo + "\r\nFiles:\r\n";
			for (const auto& it : jp->items) {
				if (z.addFile(it.name, it.file)) {
					readme += "  " + it.name + "\r\n";
				} else {
					readme += "  could not be read: " + platform::ToUtf8(it.file) + "\r\n";
				}
				++jp->done;
			}
			for (const auto& n : jp->notes) {
				readme += n + "\r\n";
			}
			z.add("system-info.txt", jp->header + jp->sysInfo);
			z.add("README.txt", readme);
			z.close();
			jp->files = z.count();
			jp->bytes = z.bytesWritten();
		} catch (const std::exception& e) {
			jp->error = e.what();
		}
		jp->finished = true;
	});
	_collectJob = std::move(job);
}

void App::appendCollectJob(std::vector<JobRow>& a_jobs)
{
	if (_collectJob && !_collectJob->finished) {
		JobRow r;
		r.name = tr("Collecting the logs");
		r.done = _collectJob->done.load();
		r.total = _collectJob->items.size();
		a_jobs.push_back(std::move(r));
	}
}

void App::drawCollectLogs()
{
	if (_collectAsking) {
		ImGui::SetNextWindowSize(ImVec2(ui::S(620), 0), ImGuiCond_Appearing);
		if (ImGui::Begin(trId("Collect all logs"), &_showCollect, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize)) {
			ImGui::PushTextWrapPos(ui::S(580));
			ImGui::TextUnformatted(Fmt(tr("Asking the game for its game state report (%.0f s): switch to Skyrim for a moment (it pauses when it is not "
										  "the active window), then come back."),
				ImGui::GetTime() - _collectAskStart)
									   .c_str());
			ImGui::PopTextWrapPos();
		}
		ImGui::End();
		return;
	}
	if (!_collectJob) {
		_showCollect = false;
		return;
	}
	ImGui::SetNextWindowSize(ImVec2(ui::S(620), 0), ImGuiCond_Appearing);
	const auto* vp = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.4f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	if (!ImGui::Begin(trId("Collect all logs"), &_showCollect, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::End();
		return;
	}
	auto& j = *_collectJob;
	if (!j.finished) {
		ImGui::TextUnformatted(tr("Putting your game logs, load order, INI files and PC details into one zip..."));
		ImGui::ProgressBar(j.items.empty() ? 0.0f : static_cast<float>(j.done) / static_cast<float>(j.items.size()), ImVec2(ui::S(580), 0),
			(std::to_string(j.done.load()) + tr(" of ") + std::to_string(j.items.size()) + tr(" files")).c_str());
	} else if (!j.error.empty()) {
		ImGui::PushStyleColor(ImGuiCol_Text, theme::Bad());
		ImGui::PushTextWrapPos(ui::S(580));
		ImGui::TextUnformatted((tr("The zip could not be made: ") + j.error).c_str());
		ImGui::PopTextWrapPos();
		ImGui::PopStyleColor();
	} else {
		ImGui::PushStyleColor(ImGuiCol_Text, theme::Good());
		ImGui::TextUnformatted(tr("Done: your logs are in a zip on your desktop."));
		ImGui::PopStyleColor();
		ImGui::TextUnformatted(platform::ToUtf8(j.zip.filename()).c_str());
		char b[128];
		std::snprintf(b, sizeof(b), tr("%zu files, %.1f MB"), j.files, j.bytes / 1048576.0);
		ImGui::TextDisabled("%s", b);
		ImGui::PushTextWrapPos(ui::S(580));
		ImGui::TextDisabled("%s", tr("Inside: the game state report (when the game was running with the helper: player, followers, nearby NPCs "
		                    "and their AI packages, running quests, every NPC's factions), the last 3 saves, the SKSE / F4SE folder with all "
		                    "its logs and crash logs, the Papyrus logs, your INI files and load order, Mod Organizer's logs and profile lists, "
		                    "ReSaver Plus's logs, and system-info.txt (Windows, memory, processor, video card). Not your AI key."));
		ImGui::PopTextWrapPos();
		if (!j.notes.empty()) {
			for (const auto& n : j.notes) {
				ImGui::TextDisabled("%s", n.c_str());
			}
		}
		if (ImGui::Button(tr("Show it in its folder"))) {
			platform::ShowInFolder(j.zip);
		}
		ImGui::SameLine();
		if (ImGui::Button(tr("Copy its path"))) {
			ImGui::SetClipboardText(platform::ToUtf8(j.zip).c_str());
		}
		ImGui::SameLine();
		if (ImGui::Button(tr("Close"))) {
			_showCollect = false;
		}
	}
	ImGui::End();
}
