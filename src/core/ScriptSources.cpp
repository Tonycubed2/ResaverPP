// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "ScriptSources.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include "Text.h"

#include "Bsa.h"
#include "Json.h"
#include "ByteIO.h"

#include <algorithm>
#include <chrono>
#include <thread>
#include <cctype>
#include <cstdlib>
#include <optional>
#include <fstream>
#include <set>
#include <cstring>

namespace ess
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

		// a folder that is a link (junction or symbolic link): not entered, it can point back up and never end
		bool IsLinkFolder(const std::filesystem::path& a_dir)
		{
#ifdef _WIN32
			const DWORD a = GetFileAttributesW(a_dir.wstring().c_str());
			return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
			std::error_code ec;
			return std::filesystem::is_symlink(std::filesystem::symlink_status(a_dir, ec));
#endif
		}

		std::string U8(const std::filesystem::path& p)
		{
			const auto s = p.u8string();
			return std::string(s.begin(), s.end());
		}

		bool IsPlugin(const std::string& lowerExt) { return lowerExt == ".esp" || lowerExt == ".esm" || lowerExt == ".esl"; }
	}

	std::vector<std::string> ListBSA(const std::filesystem::path& a_bsa)
	{
		BsaArchive               bsa(a_bsa);
		std::vector<std::string> out;
		out.reserve(bsa.entries().size());
		for (const auto& e : bsa.entries()) {
			out.push_back(e.path);
		}
		return out;
	}

	void ScriptSources::scanFolder(const std::filesystem::path& a_dir, const std::string& a_modName, bool a_enabled)
	{
		if (a_enabled) {
			enabledFolders.insert(a_modName);
		}
		std::error_code          ec;
		std::vector<std::string> plugins;
		std::vector<std::filesystem::path> bsas;
		const bool vanillaOnly = gameDataVanillaOnly && a_modName == "Game Data";
		auto       vanillaArchive = [](const std::string& n) {
            for (const char* v : { "update.bsa", "dawnguard.bsa", "hearthfires.bsa", "dragonborn.bsa", "_resourcepack.bsa", "marketplacetextures.bsa" }) {
                if (n == v) {
                    return true;
                }
            }
            // (Fallout 4: "Fallout4 - *.ba2", the DLC's "DLC* - *.ba2" and Creation Club "cc*.ba2")
            return n.rfind("skyrim - ", 0) == 0 || n.rfind("skyrim_vr - ", 0) == 0 || n.rfind("cc", 0) == 0 || n.rfind("fallout4 - ", 0) == 0 ||
                   n.rfind("dlc", 0) == 0;
		};
		// the game's own folder (Game Data, or the Data folder scanned on its own): its official archives ship the game's scripts
		const bool gameFolder = a_modName == "Game Data" || a_modName == "Data";
		for (const auto& e : std::filesystem::directory_iterator(a_dir, ec)) {
			if (!e.is_regular_file(ec)) {
				continue;
			}
			const auto ext = Lower(U8(e.path().extension()));
			if (IsPlugin(ext)) {
				plugins.push_back(Lower(U8(e.path().filename())));
				pluginFileName.emplace(a_modName + "|" + plugins.back(), U8(e.path().filename()));
			} else if (ext == ".bsa" || ext == ".ba2") {
				// Every archive is read (Fallout 4's are .ba2), "... - Textures.bsa" too: some mods pack their scripts in it, and
				// the game loads scripts from any archive it loads. Only the file list is read (fast).
				const auto name = Lower(U8(e.path().filename()));
				if (a_modName != "Game Data") {
					if (a_enabled) {
						_modBsas.insert(name);
					}
					bsas.push_back(e.path());
				} else if (_gameDataSkip.contains(name)) {
					// Vortex: the deployed copy of a mod's archive, already read in the mod's folder
				} else if (vanillaOnly && !vanillaArchive(name) && _modBsas.contains(name)) {
					// inside Mod Organizer the Data folder also shows every enabled mod's archives; those
					// were read in their mod folders. Archives installed into Data by hand are read here.
				} else {
					bsas.push_back(e.path());
				}
			}
		}
		for (const auto& p : plugins) {
			pluginFolder.emplace(p, a_modName);
		}

		auto add = [&](const std::string& scriptLower, bool bsa, const std::filesystem::path& archive = {}, const std::string& shown = {}) {
			auto& v = _byScript[scriptLower];
			for (const auto& x : v) {
				if (x.mod == a_modName) {
					return;
				}
			}
			scriptsByMod[a_modName].push_back(shown.empty() ? scriptLower : shown);
			v.push_back({ a_modName, plugins, bsa, archive, a_enabled });
			++pexFound;
		};

		// v98: the game's Data folder is one step of the scan; name what in it is being read, so a slow archive shows
		if (_gameDataProgress) {
			_gameDataProgress->setCurrent("the game's Data folder: loose scripts");
		}
		// loose scripts: <mod>\Scripts\*.pex (folder name case varies); loose Strings\*.strings
		for (const auto& e : std::filesystem::directory_iterator(a_dir, ec)) {
			if (e.is_directory(ec) && (Lower(U8(e.path().filename())) == "source" || Lower(U8(e.path().filename())) == "scripts")) {
				// Source\Scripts\*.psc (SE layout) or Scripts\Source\*.psc (LE layout)
				const char* sub = Lower(U8(e.path().filename())) == "source" ? "scripts" : "source";
				for (const auto& d : std::filesystem::directory_iterator(e.path(), ec)) {
					// v129: the name first: is_directory asks the file system about every file in Scripts (slow in
					// Mod Organizer's virtual Data folder, where Scripts holds every enabled mod's scripts)
					if (Lower(U8(d.path().filename())) == sub && d.is_directory(ec)) {
						bool any = false;
						for (const auto& s : std::filesystem::directory_iterator(d.path(), ec)) {
							if (s.is_regular_file(ec) && Lower(U8(s.path().extension())) == ".psc") {
								const auto key = Lower(U8(s.path().stem()));
								if (sourceFiles.emplace(key, s.path()).second) {
									sourceMods.emplace(key, a_modName);
								}
								any = true;
							}
						}
						if (any) {
							sourceDirs.push_back({ d.path(), a_enabled });
						}
					}
				}
			}
			if (e.is_directory(ec) && Lower(U8(e.path().filename())) == "strings") {
				for (const auto& s : std::filesystem::directory_iterator(e.path(), ec)) {
					if (s.is_regular_file(ec) && Lower(U8(s.path().extension())).ends_with("strings")) {
						stringsFiles.emplace(Lower(U8(s.path().filename())), AssetLocation{ s.path(), {} });
					}
				}
			}
			if (!e.is_directory(ec) || Lower(U8(e.path().filename())) != "scripts") {
				continue;
			}
			// Scripts\*.pex, and Fallout 4's namespaced scripts: Scripts\DLC01\Foo.pex is the script "DLC01:Foo".
			// v129: walked by hand. A .pex is taken by its name alone and only entries without an extension are asked
			// whether they are folders, so the file system is not asked about each of the (often 100,000+) scripts:
			// in Mod Organizer's virtual Data folder every such question is slow, and the old walk asked several per file
			// (and relative() asked again for each), which can make "the game's Data folder: loose scripts" seem to hang. Folders that are links (junctions) are not
			// entered, sub-folders only 4 deep, and an error ends that folder instead of being tried again.
			std::vector<std::pair<std::filesystem::path, int>> todo{ { e.path(), 0 } };
			std::size_t looked = 0;
			while (!todo.empty()) {
				const auto [dir, depth] = todo.back();
				todo.pop_back();
				std::error_code dec;
				std::filesystem::directory_iterator it(dir, dec), end;
				for (; !dec && it != end; it.increment(dec)) {
					if (cancelled()) {
						return;
					}
					const auto& p = it->path();
					const auto  ext = Lower(U8(p.extension()));
					if (ext == ".pex") {
						auto rel = U8(p.lexically_relative(e.path()).replace_extension());
						for (auto& c : rel) {
							if (c == '/' || c == '\\') {
								c = ':';
							}
						}
						add(Lower(rel), false, {}, rel);
					} else if (ext.empty() && depth < 4 && Lower(U8(p.filename())) != "source" && it->is_directory(ec) && !IsLinkFolder(p)) {
						todo.push_back({ p, depth + 1 });
					}
					if (++looked % 2000 == 0 && _gameDataProgress) {
						_gameDataProgress->setCurrent("the game's Data folder: loose scripts (" + std::to_string(looked) + " files read)");
					}
				}
			}
		}
		if (_folderProgress) {
			_folderProgress->total = bsas.size() + 1;
			_folderProgress->done = 1;  // (the loose scripts)
		}
		for (const auto& b : bsas) {
			if (cancelled()) {
				return;
			}
			if (_folderProgress) {
				_folderProgress->setCurrent(U8(b.filename()));
				++_folderProgress->done;
			}
			if (_gameDataProgress) {
				_gameDataProgress->setCurrent("the game's Data folder: " + U8(b.filename()));
			}
			const bool official = gameFolder && vanillaArchive(Lower(U8(b.filename())));
			try {
				for (const auto& f : ListBSA(b)) {
					if (f.rfind("scripts\\", 0) == 0 && f.size() > 12 && f.ends_with(".pex") && f.rfind("scripts\\source\\", 0) != 0) {
						auto name = f.substr(8, f.size() - 12);
						std::replace(name.begin(), name.end(), '\\', ':');  // (Fallout 4 namespaces)
						if (official) {
							gameScripts.insert(name);
						}
						add(name, true, b);
					} else if (f.rfind("strings\\", 0) == 0 && f.ends_with("strings")) {
						stringsFiles.emplace(f.substr(8), AssetLocation{ b, f });
					}
				}
				++bsasRead;
			} catch (const std::exception& e) {
				errors.push_back(U8(b.filename()) + ": " + e.what());
			}
		}
	}

	void ScriptSources::scan(const std::filesystem::path& a_root, const std::vector<std::string>* a_modOrder, const std::filesystem::path& a_overwrite,
		const std::filesystem::path& a_gameData, ScanProgress* a_progress)
	{
		auto step = [&] {
			if (a_progress) {
				++a_progress->done;
				if (a_progress->testDelayMs) {
					std::this_thread::sleep_for(std::chrono::milliseconds(a_progress->testDelayMs));
				}
			}
		};
		auto cancelled = [&] { return a_progress && a_progress->cancel.load(); };
		reset();
		_cancel = a_progress ? &a_progress->cancel : nullptr;
		_scanProgressNow = a_progress;
		if (a_progress) {
			a_progress->setCurrent("");
		}
		struct Clear
		{
			const std::atomic<bool>*& c;
			~Clear() { c = nullptr; }
		} clear{ _cancel };
		struct ClearP
		{
			ScanProgress*& p;
			~ClearP() { p = nullptr; }
		} clearP{ _scanProgressNow };
		root = a_root;
		overwriteDir = a_overwrite;
		gameData = a_gameData;

		std::error_code ec;
		if (!std::filesystem::is_directory(a_root, ec)) {
			// the game's own Data folder is still read (its plugins, archives and scripts), as with an empty mods folder
			errors.push_back("not a folder: " + U8(a_root));
			scanGameData();
			return;
		}
		if (a_progress) {
			std::size_t n = 2;  // overwrite + the game's Data folder
			for (const auto& e : std::filesystem::directory_iterator(a_root, ec)) {
				n += e.is_directory(ec) ? 1 : 0;
			}
			a_progress->total = n;
		}
		if (a_modOrder && !a_modOrder->empty()) {
			// MO2 priority order: overwrite first, then modlist.txt from the top. The first
			// provider recorded for a script is therefore the one the game loads.
			ranked = true;
			if (!a_overwrite.empty() && std::filesystem::is_directory(a_overwrite, ec)) {
				if (a_progress) {
					a_progress->setCurrent("Overwrite");
				}
				scanFolder(a_overwrite, "Overwrite");
				++modsScanned;
				step();
			}
			std::set<std::string> listed;
			for (const auto& name : *a_modOrder) {
				listed.insert(name);
				const auto dir = a_root / text::PathFrom(name);
				if (a_progress) {
					a_progress->setCurrent(name);
				}
				if (std::filesystem::is_directory(dir, ec)) {
					scanFolder(dir, name);
					++modsScanned;
				}
				step();
				if (cancelled()) {
					return;
				}
			}
			// the game's own Data folder (vanilla BSAs) has the lowest priority of the loaded files
			if (a_progress) {
				a_progress->setCurrent("the game's Data folder");
			}
			scanGameData();
			step();
			// disabled mods after that: only credited for scripts nothing loaded provides
			std::vector<std::filesystem::path> disabled;
			for (const auto& e : std::filesystem::directory_iterator(a_root, ec)) {
				if (e.is_directory(ec) && !listed.contains(U8(e.path().filename()))) {
					disabled.push_back(e.path());
				}
			}
			std::sort(disabled.begin(), disabled.end());
			for (const auto& d : disabled) {
				if (a_progress) {
					a_progress->setCurrent(U8(d.filename()) + " (disabled)");
				}
				scanFolder(d, U8(d.filename()), false);
				++disabledScanned;
				step();
				if (cancelled()) {
					return;
				}
			}
			return;
		}
		// A Data folder has Scripts\ or plugins directly inside; an MO2 mods folder has one
		// sub-folder per mod.
		bool looksLikeData = false;
		for (const auto& e : std::filesystem::directory_iterator(a_root, ec)) {
			const auto n = Lower(U8(e.path().filename()));
			// (a plugin or an archive right in it: a Data folder; a mods folder holds only mod folders)
			const bool file = e.is_regular_file(ec);
			if (n == "skyrim.esm" || n == "fallout4.esm" || (e.is_directory(ec) && n == "scripts") ||
				(file && (n.ends_with(".esm") || n.ends_with(".esp") || n.ends_with(".esl") || n.ends_with(".bsa") || n.ends_with(".ba2")))) {
				looksLikeData = true;
				break;
			}
		}
		if (looksLikeData) {
			_folderProgress = a_progress;  // (the progress counts its archives: it is one folder)
			scanFolder(a_root, "Data");
			_folderProgress = nullptr;
			modsScanned = 1;
			gameDataScanned = true;
			return;
		}
		for (const auto& e : std::filesystem::directory_iterator(a_root, ec)) {
			if (e.is_directory(ec)) {
				if (a_progress) {
					a_progress->setCurrent(U8(e.path().filename()));
				}
				scanFolder(e.path(), U8(e.path().filename()));
				++modsScanned;
				step();
				if (cancelled()) {
					return;
				}
			}
		}
		scanGameData();
	}

	void ScriptSources::reset()
	{
		_byScript.clear();
		_modBsas.clear();
		pluginFolder.clear();
		pluginFileName.clear();
		scriptsByMod.clear();
		errors.clear();
		enabledFolders.clear();
		stringsFiles.clear();
		sourceFiles.clear();
		sourceMods.clear();
		sourceDirs.clear();
		gameScripts.clear();
		_gameDataSkip.clear();
		modsScanned = disabledScanned = pexFound = bsasRead = 0;
		root.clear();
		overwriteDir.clear();
		gameData.clear();
		ranked = false;
		vortex = false;
		gameDataScanned = false;
	}

	void ScriptSources::scanVortex(const VortexDeployment& v, ScanProgress* a_progress)
	{
		reset();
		_scanProgressNow = a_progress;
		struct ClearP
		{
			ScanProgress*& p;
			~ClearP() { p = nullptr; }
		} clearP{ _scanProgressNow };
		root = v.stagingPath;
		gameData = v.dataPath;
		ranked = true;
		vortex = true;
		std::error_code ec;
		if (!std::filesystem::is_directory(root, ec)) {
			errors.push_back("Vortex staging folder not found: " + U8(root));
			return;
		}
		std::set<std::string> deployed(v.mods.begin(), v.mods.end());
		std::vector<std::filesystem::path> disabled;
		for (const auto& e : std::filesystem::directory_iterator(root, ec)) {
			if (e.is_directory(ec) && !deployed.contains(U8(e.path().filename()))) {
				disabled.push_back(e.path());
			}
		}
		std::sort(disabled.begin(), disabled.end());
		// a mod missing from the manifest is disabled - unless every file of it lost a conflict: then it is
		// enabled but has nothing deployed. Its files then appear in the manifest under other mods.
		std::vector<std::filesystem::path> overridden;
		std::erase_if(disabled, [&](const std::filesystem::path& d) {
			std::size_t n = 0;
			for (auto it = std::filesystem::recursive_directory_iterator(d, ec); it != std::filesystem::recursive_directory_iterator() && n < 5000;
				 it.increment(ec), ++n) {
				if (!it->is_regular_file(ec)) {
					continue;
				}
				auto rel = Lower(U8(std::filesystem::relative(it->path(), d, ec)));
				for (auto& c : rel) {
					if (c == '/') {
						c = '\\';
					}
				}
				if (rel != "meta.ini" && v.winner.contains(rel)) {
					overridden.push_back(d);
					return true;
				}
			}
			return false;
		});
		if (a_progress) {
			a_progress->total = v.mods.size() + overridden.size() + disabled.size() + 1;
		}
		auto step = [&] {
			if (a_progress) {
				++a_progress->done;
				if (a_progress->testDelayMs) {
					std::this_thread::sleep_for(std::chrono::milliseconds(a_progress->testDelayMs));
				}
			}
		};
		for (const auto& m : v.mods) {
			const auto dir = root / text::PathFrom(m);
			if (a_progress) {
				a_progress->setCurrent(m);
			}
			if (std::filesystem::is_directory(dir, ec)) {
				scanFolder(dir, m);
				++modsScanned;
			}
			step();
			if (a_progress && a_progress->cancel) {
				return;
			}
		}
		for (const auto& d : overridden) {
			if (a_progress) {
				a_progress->setCurrent(U8(d.filename()));
			}
			scanFolder(d, U8(d.filename()));
			++modsScanned;
			step();
		}
		// the Data folder holds the deployed copies of the mods' archives too: read only the others
		for (const auto& [rel, mod] : v.winner) {
			if (rel.find('\\') == std::string::npos && (rel.ends_with(".bsa") || rel.ends_with(".ba2"))) {
				_gameDataSkip.insert(rel);
			}
		}
		if (a_progress) {
			a_progress->setCurrent("the game's Data folder");
		}
		scanGameData();
		step();
		for (const auto& d : disabled) {
			if (a_progress) {
				a_progress->setCurrent(U8(d.filename()) + " (disabled)");
			}
			scanFolder(d, U8(d.filename()), false);
			++disabledScanned;
			step();
			if (a_progress && a_progress->cancel) {
				return;
			}
		}
		// Vortex decides conflicts with its own rules: the deployed copy wins. Plugins too: the staging folder keeps
		// every installed mod's files, so two mods can ship the same plugin (e.g. a mod and an ESL-flagged
		// replacement of it); the game loads the one Vortex deployed (vortex.deployment.json's "source").
		for (const auto& [rel, mod] : v.winner) {
			if (rel.find('\\') != std::string::npos) {
				continue;
			}
			const auto dot = rel.rfind('.');
			if (dot != std::string::npos && IsPlugin(rel.substr(dot)) && std::filesystem::is_directory(root / text::PathFrom(mod), ec)) {
				pluginFolder.insert_or_assign(rel, mod);
			}
		}
		auto modPath = [&](const std::string& mod) { return root / text::PathFrom(mod); };
		for (auto& [script, list] : _byScript) {
			auto it = v.winner.find("scripts\\" + script + ".pex");
			if (it == v.winner.end()) {
				continue;
			}
			auto w = std::find_if(list.begin(), list.end(), [&](const ScriptProvider& p) { return p.mod == it->second && !p.fromBSA; });
			if (w != list.end() && w != list.begin()) {
				std::rotate(list.begin(), w, w + 1);
			}
		}
		for (const auto& [rel, mod] : v.winner) {
			for (const char* dir : { "source\\scripts\\", "scripts\\source\\" }) {
				if (rel.rfind(dir, 0) == 0 && rel.ends_with(".psc") && rel.find('\\', std::strlen(dir)) == std::string::npos) {
					const auto name = rel.substr(std::strlen(dir), rel.size() - std::strlen(dir) - 4);
					// the file's real name: look it up in that mod's scan
					if (auto sit = sourceFiles.find(name); sit != sourceFiles.end() && sourceMods[name] != mod) {
						const auto rp = modPath(mod);
						for (const auto& [d, en] : sourceDirs) {
							const auto cand = d / sit->second.filename();
							if (U8(d).rfind(U8(rp), 0) == 0 && std::filesystem::exists(cand, ec)) {
								sit->second = cand;
								sourceMods[name] = mod;
								break;
							}
						}
					}
				}
			}
			if (rel.rfind("strings\\", 0) == 0 && rel.ends_with("strings")) {
				const auto name = rel.substr(8);
				const auto p = modPath(mod) / "Strings";
				std::error_code ec2;
				for (const auto& e : std::filesystem::directory_iterator(p, ec2)) {
					if (Lower(U8(e.path().filename())) == name) {
						stringsFiles[name] = AssetLocation{ e.path(), {} };
					}
				}
			}
		}
	}

	std::optional<VortexDeployment> ReadVortexDeployment(const std::filesystem::path& a_manifest)
	{
		std::ifstream in(a_manifest, std::ios::binary);
		if (!in) {
			return std::nullopt;
		}
		const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		json::Value       j;
		try {
			j = json::Parse(text);
		} catch (const std::exception&) {
			return std::nullopt;
		}
		VortexDeployment v;
		v.manifest = a_manifest;
		const auto staging = j.str("stagingPath");
		const auto target = j.str("targetPath");
		v.method = j.str("deploymentMethod");
		v.gameId = j.str("gameId");
		v.stagingPath = text::PathFrom(staging);
		v.dataPath = target.empty() ? a_manifest.parent_path() : text::PathFrom(target);
		std::set<std::string> seen;
		if (const auto* files = j.get("files"); files && files->type == json::Value::Type::kArray) {
			for (const auto& f : files->a) {
				const auto rel = f.str("relPath");
				const auto src = f.str("source");
				if (rel.empty() || src.empty()) {
					continue;
				}
				std::string key = Lower(rel);
				for (auto& c : key) {
					if (c == '/') {
						c = '\\';
					}
				}
				v.winner[key] = src;
				if (seen.insert(src).second) {
					v.mods.push_back(src);
				}
				++v.files;
			}
		}
		std::sort(v.mods.begin(), v.mods.end());
		if (v.stagingPath.empty()) {
			return std::nullopt;
		}
		return v;
	}

	std::optional<VortexDeployment> FindVortexDeployment(const std::filesystem::path& a_folder)
	{
		std::error_code ec;
		for (const auto& cand : { a_folder / "vortex.deployment.json", a_folder / "Data" / "vortex.deployment.json" }) {
			if (!std::filesystem::exists(cand, ec)) {
				continue;
			}
			auto v = ReadVortexDeployment(cand);
			if (!v) {
				continue;
			}
			// the copy in the staging folder is a backup: prefer the one in the Data folder
			const auto live = v->dataPath / "vortex.deployment.json";
			if (!std::filesystem::equivalent(live, cand, ec) && std::filesystem::exists(live, ec)) {
				if (auto lv = ReadVortexDeployment(live)) {
					return lv;
				}
			}
			return v;
		}
		return std::nullopt;
	}

	void ScriptSources::scanGameData()
	{
		std::error_code ec;
		if (!gameData.empty() && std::filesystem::is_directory(gameData, ec)) {
			struct Clear
			{
				ScanProgress*& p;
				~Clear() { p = nullptr; }
			} clear{ _gameDataProgress };
			_gameDataProgress = _scanProgressNow;
			scanFolder(gameData, "Game Data");
			gameDataScanned = true;
		}
	}

	std::filesystem::path ScriptSources::folderPath(const std::string& a_folder) const
	{
		if (a_folder == "Overwrite") {
			return overwriteDir;
		}
		if (a_folder == "Game Data") {
			return gameData;
		}
		if (a_folder == "Data") {
			return root;
		}
		return root / text::PathFrom(a_folder);
	}

	std::optional<std::filesystem::path> ScriptSources::pluginPath(const std::string& a_plugin) const
	{
		auto it = pluginFolder.find(Lower(a_plugin));
		if (it == pluginFolder.end()) {
			return std::nullopt;
		}
		const auto dir = folderPath(it->second);
		// the name the scan saw in that folder (no file system call)
		if (auto n = pluginFileName.find(it->second + "|" + it->first); n != pluginFileName.end()) {
			return dir / text::PathFrom(n->second);
		}
		std::error_code ec;
		// exact name first, then a case-insensitive match
		auto p = dir / text::PathFrom(a_plugin);
		if (std::filesystem::exists(p, ec)) {
			return p;
		}
		for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
			if (Lower(U8(e.path().filename())) == Lower(a_plugin)) {
				return e.path();
			}
		}
		return std::nullopt;
	}

	namespace
	{
		std::string NormPath(std::string s)
		{
			for (auto& c : s) {
				c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			while (!s.empty() && s.back() == '/') {
				s.pop_back();
			}
			return s;
		}

		std::string IniValue(std::string v)
		{
			// @ByteArray(x) -> x ; "\\" -> "\\" once
			if (v.rfind("@ByteArray(", 0) == 0 && v.back() == ')') {
				v = v.substr(11, v.size() - 12);
			}
			std::string out;
			for (std::size_t i = 0; i < v.size(); ++i) {
				if (v[i] == '\\' && i + 1 < v.size() && v[i + 1] == '\\') {
					++i;
				}
				out.push_back(v[i]);
			}
			return out;
		}

		// a folder written relative to the instance ("mods", ".\\mods"): not "C:\\...", "C:/...", "\\\\server\\..." or "/..."
		bool Relative(const std::string& a_v)
		{
			if (a_v.size() >= 2 && std::isalpha(static_cast<unsigned char>(a_v[0])) && a_v[1] == ':') {
				return false;
			}
			return a_v.empty() || (a_v[0] != '\\' && a_v[0] != '/');
		}

		std::optional<Mo2Instance> ReadIni(const std::filesystem::path& a_ini)
		{
			std::ifstream f(a_ini);
			if (!f) {
				return std::nullopt;
			}
			Mo2Instance m;
			m.ini = a_ini;
			m.base = a_ini.parent_path();
			std::string mods, profiles, overwrite, game, line;
			bool        general = false, settings = false;
			while (std::getline(f, line)) {
				if (!line.empty() && line.back() == '\r') {
					line.pop_back();
				}
				if (!line.empty() && line.front() == '[') {
					general = line == "[General]";
					settings = line == "[Settings]";
					continue;
				}
				const auto eq = line.find('=');
				if (eq == std::string::npos) {
					continue;
				}
				const auto key = line.substr(0, eq);
				const auto val = IniValue(line.substr(eq + 1));
				if (general && key == "gameName") {
					m.gameName = val;
				} else if (general && key == "selected_profile") {
					m.selectedProfile = val;
				} else if (general && key == "gamePath") {
					game = val;
				} else if (settings && key == "base_directory") {
					if (!val.empty()) {
						m.base = Relative(val) ? a_ini.parent_path() / text::PathFrom(val) : text::PathFrom(val);
					}
				} else if (settings && key == "mod_directory") {
					mods = val;
				} else if (settings && key == "profiles_directory") {
					profiles = val;
				} else if (settings && key == "overwrite_directory") {
					overwrite = val;
				}
			}
			auto resolve = [&](std::string v, const char* def) {
				if (v.empty()) {
					return m.base / def;
				}
				if (auto p = Lower(v).find("%base_dir%"); p != std::string::npos) {
					v.replace(p, 10, U8(m.base));
				}
				auto path = text::PathFrom(v);
				if (Relative(v)) {
					path = m.base / path;  // a relative folder is relative to the instance's base folder
				}
				return path;
			};
			m.modsDir = resolve(mods, "mods");
			m.profilesDir = resolve(profiles, "profiles");
			m.overwriteDir = resolve(overwrite, "overwrite");
			if (!game.empty()) {
				// Wabbajack lists ("Stock Game") can write it relative to Mod Organizer's folder, e.g. ".\\StockGame";
				// Mod Organizer reads it from its own folder, so the game folder (and its Skyrim.ccc) is there
				if (auto p = Lower(game).find("%base_dir%"); p != std::string::npos) {
					game.replace(p, 10, U8(m.base));
				}
				m.gamePath = Relative(game) ? (a_ini.parent_path() / text::PathFrom(game)).lexically_normal() : text::PathFrom(game);
			}
			std::error_code ec;
			for (const auto& e : std::filesystem::directory_iterator(m.profilesDir, ec)) {
				if (e.is_directory(ec)) {
					m.profiles.push_back(U8(e.path().filename()));
				}
			}
			std::sort(m.profiles.begin(), m.profiles.end());
			return m;
		}
	}

	std::optional<Mo2Instance> ReadMo2Ini(const std::filesystem::path& a_ini) { return ReadIni(a_ini); }

	std::vector<Mo2Instance> FindMo2Instances(const std::vector<std::filesystem::path>& a_extraDirs)
	{
		std::vector<std::filesystem::path> inis;
		std::error_code                    ec;
		if (const auto la = text::EnvPath("LOCALAPPDATA"); !la.empty()) {
			for (const auto& e : std::filesystem::directory_iterator(la / "ModOrganizer", ec)) {
				inis.push_back(e.path() / "ModOrganizer.ini");
			}
		}
		for (auto d : a_extraDirs) {
			for (int up = 0; up < 4 && !d.empty(); ++up) {
				inis.push_back(d / "ModOrganizer.ini");
				if (d.parent_path() == d) {
					break;
				}
				d = d.parent_path();
			}
		}
		std::vector<Mo2Instance> out;
		std::vector<std::string> seen;
		for (const auto& ini : inis) {
			if (!std::filesystem::exists(ini, ec)) {
				continue;
			}
			auto m = ReadIni(ini);
			if (!m) {
				continue;
			}
			const auto key = NormPath(U8(m->modsDir));
			if (std::find(seen.begin(), seen.end(), key) != seen.end()) {
				continue;
			}
			seen.push_back(key);
			out.push_back(std::move(*m));
		}
		return out;
	}

	std::optional<Mo2Instance> FindMo2Instance(const std::filesystem::path& a_modsFolder, const std::vector<std::filesystem::path>& a_extraInis)
	{
		std::vector<std::filesystem::path> inis;
		for (const auto& i : a_extraInis) {
			if (!i.empty()) {
				inis.push_back(i);
			}
		}
		inis.push_back(a_modsFolder.parent_path() / "ModOrganizer.ini");
		if (const auto la = text::EnvPath("LOCALAPPDATA"); !la.empty()) {
			std::error_code ec;
			for (const auto& e : std::filesystem::directory_iterator(la / "ModOrganizer", ec)) {
				inis.push_back(e.path() / "ModOrganizer.ini");
			}
		}
		const auto want = NormPath(U8(a_modsFolder));
		for (const auto& ini : inis) {
			std::error_code ec;
			if (!std::filesystem::exists(ini, ec)) {
				continue;
			}
			if (auto m = ReadIni(ini); m && NormPath(U8(m->modsDir)) == want) {
				return m;
			}
		}
		return std::nullopt;
	}

	std::vector<std::string> LoadModList(const std::filesystem::path& a_profileDir)
	{
		std::vector<std::string> out;
		std::ifstream            f(a_profileDir / "modlist.txt");
		for (std::string line; std::getline(f, line);) {
			if (!line.empty() && line.back() == '\r') {
				line.pop_back();
			}
			if (line.size() > 1 && line[0] == '+') {
				out.push_back(line.substr(1));
			}
		}
		return out;
	}

	const std::vector<ScriptProvider>* ScriptSources::providers(const std::string& a_script) const
	{
		auto it = _byScript.find(Lower(a_script));
		return it == _byScript.end() ? nullptr : &it->second;
	}

	std::vector<std::string> ScriptSources::scriptNames() const
	{
		std::vector<std::string> out;
		out.reserve(_byScript.size() + sourceFiles.size());
		for (const auto& [k, v] : _byScript) {
			out.push_back(k);
		}
		for (const auto& [k, v] : sourceFiles) {
			if (!_byScript.contains(k)) {
				out.push_back(k);
			}
		}
		return out;
	}

	bool ScriptSources::isGameScript(const std::string& a_script) const
	{
		return !gameScripts.empty() && gameScripts.contains(Lower(a_script));
	}

	std::optional<ScriptSources::PexFile> ScriptSources::findPex(const std::string& a_script) const
	{
		const auto* list = providers(a_script);
		if (!list || list->empty()) {
			return std::nullopt;
		}
		auto want = Lower(a_script) + ".pex";
		std::replace(want.begin(), want.end(), ':', '\\');  // Fallout 4: "DLC01:Foo" is Scripts\DLC01\Foo.pex
		std::error_code ec;
		// the copy the game loads first (providers are in priority order), then any other copy
		for (const auto& pr : *list) {
			const auto dir = folderPath(pr.mod);
			if (!pr.fromBSA) {
				for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
					if (!e.is_directory(ec) || Lower(U8(e.path().filename())) != "scripts") {
						continue;
					}
					for (auto it = std::filesystem::recursive_directory_iterator(e.path(), ec); it != std::filesystem::recursive_directory_iterator();
						 it.increment(ec)) {
						if (!it->is_regular_file(ec)) {
							continue;
						}
						auto rel = Lower(U8(std::filesystem::relative(it->path(), e.path(), ec)));
						std::replace(rel.begin(), rel.end(), '/', '\\');
						if (rel == want) {
							return PexFile{ pr.mod, it->path(), {} };
						}
					}
				}
				continue;
			}
			// the archive was recorded during the scan: open only that one (a mod or the game's Data folder
			// can hold many large BSAs)
			if (!pr.bsa.empty()) {
				return PexFile{ pr.mod, pr.bsa, "scripts\\" + want };
			}
		}
		return std::nullopt;
	}

	std::vector<std::uint8_t> ScriptSources::readPex(const PexFile& a_pex)
	{
		if (a_pex.bsaEntry.empty()) {
			std::ifstream in(a_pex.file, std::ios::binary);
			if (!in) {
				throw std::runtime_error("cannot open " + U8(a_pex.file));
			}
			return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		}
		BsaArchive bsa(a_pex.file);
		const auto* e = bsa.find(a_pex.bsaEntry);
		if (!e) {
			throw std::runtime_error(a_pex.bsaEntry + " is not in " + U8(a_pex.file.filename()));
		}
		return bsa.extract(*e);
	}
}
