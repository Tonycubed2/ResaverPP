// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// File > Open: the saves folder as a gallery (each save's picture, character, level, place and date, newest
// first) or as a plain list that sorts by any column. Asked for by Richard (SkyrimIstari) so the last save
// made is easy to find. Headers and pictures are read on a background thread, newest first; "Browse..."
// still opens the Windows file dialog for a save anywhere else.
// (132) The find box is a smart filter (core/SaveFilter.h, asked for by PJMail on Nexus): fields, AND / OR / NOT and
// plain English, the kind of mods a save uses (core/ModTopics.h), a visual filter builder, and a Missing mods column
// (the save's plugins that the current load order lacks). The plugin lists are read on the same background thread,
// after the pictures.
#include "App.h"
#include "Ui.h"

#include "Platform.h"
#include "Theme.h"
#include "Ai.h"
#include "Tips.h"
#include "core/ModTopics.h"
#include "core/Save.h"
#include "core/SaveFilter.h"

#include "imgui.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cfloat>
#include <cstdio>
#include <ctime>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <cstring>
#include <thread>
#include <unordered_map>

using namespace ess;

namespace
{
	std::string Fmtg(const char* f, auto... args)
	{
		char buf[1024];
		std::snprintf(buf, sizeof(buf), f, args...);
		return buf;
	}

	std::string LowerG(std::string s)
	{
		for (auto& c : s) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return s;
	}

	std::int64_t UnixTime(std::filesystem::file_time_type a_t)
	{
		const auto now = std::filesystem::file_time_type::clock::now();
		return static_cast<std::int64_t>(std::time(nullptr)) +
		       std::chrono::duration_cast<std::chrono::seconds>(a_t - now).count();
	}

	std::string WhenG(std::int64_t a_unix)
	{
		const std::time_t t = static_cast<std::time_t>(a_unix);
		std::tm           tm{};
#ifdef _WIN32
		localtime_s(&tm, &t);
#else
		localtime_r(&t, &tm);
#endif
		char b[64];
		std::strftime(b, sizeof(b), "%Y-%m-%d %H:%M", &tm);
		return b;
	}

	// (132) the plugin lists read so far, by file (and its time and size): opening the gallery again reads only new saves
	struct CachedList
	{
		std::int64_t             time = 0;
		std::uintmax_t           size = 0;
		bool                     ok = false;
		std::vector<std::string> plugins;
	};
	std::mutex                                  g_pluginCacheM;
	std::unordered_map<std::string, CachedList> g_pluginCache;

	bool CachedPlugins(const std::string& a_key, std::int64_t a_time, std::uintmax_t a_size, std::vector<std::string>& a_out, bool& a_ok)
	{
		std::lock_guard l(g_pluginCacheM);
		const auto      it = g_pluginCache.find(a_key);
		if (it == g_pluginCache.end() || it->second.time != a_time || it->second.size != a_size) {
			return false;
		}
		a_out = it->second.plugins;
		a_ok = it->second.ok;
		return true;
	}

	void KeepPlugins(const std::string& a_key, std::int64_t a_time, std::uintmax_t a_size, const std::vector<std::string>& a_list, bool a_ok)
	{
		std::lock_guard l(g_pluginCacheM);
		g_pluginCache[a_key] = CachedList{ a_time, a_size, a_ok, a_list };
	}

	std::string AgoG(std::int64_t a_unix)
	{
		const auto d = static_cast<std::int64_t>(std::time(nullptr)) - a_unix;
		if (d < 90) {
			return tr("just now");
		}
		if (d < 5400) {
			return Fmtg(tr("%lld minutes ago"), static_cast<long long>(d / 60));
		}
		if (d < 129600) {
			return Fmtg(tr("%lld hours ago"), static_cast<long long>(d / 3600));
		}
		return Fmtg(tr("%lld days ago"), static_cast<long long>(d / 86400));
	}
}

struct App::Gallery
{
	struct Entry
	{
		std::filesystem::path     path;
		std::int64_t              time = 0;  // last written (unix)
		std::uintmax_t            size = 0;
		bool                      read = false, ok = false;  // header read (on the thread) / it is a save
		std::string               name, location, gameDate, race;
		std::uint32_t             level = 0, number = 0;
		bool                      le = false;
		std::vector<std::uint8_t> rgba;  // the picture until it is uploaded
		int                       w = 0, h = 0;
		std::uint64_t             tex = 0;
		std::string               game;  // "Skyrim Special Edition", ... (the game: field)
		// (132) the save's plugins (every list), read after the pictures; lowercase copies for the filter
		bool                      pluginsRead = false, pluginsOk = false;
		std::vector<std::string>  plugins, pluginsLower;
		int                       missing = -1;  // plugins not in the load order (-1: not known)
		std::vector<std::string>  missingNames;
		std::uint64_t             loStamp = 0;   // the load order they were counted against
	};
	// (132) the load order the Missing column checks
	struct LoadOrderState
	{
		bool                                            known = false, sf = false;
		std::set<std::string>                           active;  // lowercase
		std::shared_ptr<loadorder::StarfieldOrder>      sfOrder;
		std::filesystem::path                           file;
		std::filesystem::file_time_type                 time{};
		std::string                                     source, reason;  // where it is from / why it is not known
		double                                          next = 0;
		std::uint64_t                                   stamp = 1;
		int                                             game = -1;
	} lo;
	// (132) mod topics, read on their own thread when the filter first needs them
	std::shared_ptr<topics::Database> topics;
	std::thread                       topicThread;
	std::atomic<bool>                 topicsStarted{ false }, topicsReady{ false };
	std::atomic<std::size_t>          topicsDone{ 0 };
	std::size_t                       topicsTotal = 0;
	std::atomic<bool>                 pluginsDone{ false };
	std::atomic<std::size_t>          pluginsReadCount{ 0 };
	// the parsed filter (parsed again when the text changes)
	std::string                       lastText;
	sfilter::Parsed                   parsed;
	// the visual filter builder
	struct BuilderRow
	{
		int  join = 0;     // 0 AND, 1 OR (with the row above)
		int  exclude = 0;  // 0 include, 1 exclude
		int  field = 0;    // kBuilderFields
		int  op = 0;
		char value[256] = "", value2[64] = "";
	};
	bool                    showBuilder = false;
	std::vector<BuilderRow> rows;
	char                    pluginFind[64] = "";
	// Ask AI
	std::unique_ptr<ai::Chat> ai;
	bool                      aiWaiting = false;
	std::string               aiText, aiError;
	std::filesystem::path folder;
	std::vector<Entry>    entries;  // newest first; the thread fills them in that order
	std::mutex            m;
	std::atomic<bool>     cancel{ false }, done{ false };
	std::atomic<std::size_t> readCount{ 0 };
	std::thread           thread;
	~Gallery()
	{
		cancel = true;
		if (thread.joinable()) {
			thread.join();
		}
		if (topicThread.joinable()) {
			topicThread.join();
		}
	}
};

const char* App::stopGalleryJobs()
{
	if (!_gallery) {
		return nullptr;
	}
	auto& g = *_gallery;
	g.cancel = true;
	if (g.ai) {
		g.ai->stop();
	}
	return (g.thread.joinable() && !g.pluginsDone) || (g.topicThread.joinable() && !g.topicsReady) ? "the saves' pictures and plugin lists"
	       : g.ai && g.ai->busy()                                                                   ? "the AI's answer for the saves filter"
	                                                                                                : nullptr;
}

void App::freeGallery()
{
	if (!_gallery) {
		return;
	}
	_gallery->cancel = true;
	if (_gallery->thread.joinable()) {
		_gallery->thread.join();
	}
	if (_gallery->topicThread.joinable()) {
		_gallery->topicThread.join();
	}
	for (auto& e : _gallery->entries) {
		if (e.tex && freeTexture) {
			freeTexture(e.tex);
		}
	}
	_gallery.reset();
}

// (128) a_folder is taken by value: "Refresh" passed _gallery->folder itself, and freeGallery() destroyed it before it was
// read, so the next list came from freed memory (an error the first time, a crash the second, reported on Nexus).
void App::loadGallery(std::filesystem::path a_folder)
{
	freeGallery();
	auto g = std::make_unique<Gallery>();
	g->folder = a_folder;
	std::error_code ec;
	for (std::filesystem::directory_iterator it(a_folder, ec), end; !ec && it != end; it.increment(ec)) {
		if (!it->is_regular_file(ec) || !IsSaveFile(it->path())) {
			continue;
		}
		Gallery::Entry e;
		e.path = it->path();
		e.time = UnixTime(it->last_write_time(ec));
		e.size = it->file_size(ec);
		g->entries.push_back(std::move(e));
	}
	std::sort(g->entries.begin(), g->entries.end(), [](const Gallery::Entry& a, const Gallery::Entry& b) { return a.time > b.time; });
	auto* gp = g.get();
	g->thread = std::thread([gp] {
		for (std::size_t i = 0; i < gp->entries.size() && !gp->cancel; ++i) {
			std::filesystem::path p;
			{
				std::lock_guard l(gp->m);
				p = gp->entries[i].path;
			}
			Header h;
			const bool       ok = ReadSaveHeader(p, h);
			std::vector<std::uint8_t> rgba;
			if (ok && h.shotWidth && h.shotHeight) {
				const std::size_t n = std::size_t(h.shotWidth) * h.shotHeight, bpp = (h.isLE() || h.isFNV()) ? 3 : 4;
				if (h.screenshot.size() >= n * bpp) {
					rgba.assign(n * 4, 255);
					for (std::size_t k = 0; k < n; ++k) {
						for (std::size_t c = 0; c < 3; ++c) {
							rgba[k * 4 + c] = h.screenshot[k * bpp + c];
						}
					}
				}
			}
			std::lock_guard l(gp->m);
			auto&           e = gp->entries[i];
			e.ok = ok;
			if (ok) {
				e.name = h.playerName;
				e.level = h.playerLevel;
				e.location = h.location;
				e.gameDate = h.gameDate;
				e.race = h.isFNV() ? h.fnvKarma : h.race;
				e.number = h.saveNumber;
				e.le = h.isLE();
				e.game = h.isSF() ? "Starfield" : h.isFNV() ? "Fallout New Vegas" : h.isFO4() ? "Fallout 4" : h.isLE() ? "Skyrim Legendary Edition"
				                                                                                                  : "Skyrim Special Edition";
				e.rgba = std::move(rgba);
				e.w = static_cast<int>(h.shotWidth);
				e.h = static_cast<int>(h.shotHeight);
			}
			e.read = true;
			++gp->readCount;
		}
		gp->done = true;
		// (132) then the plugin lists, newest first (kept per file while the program runs: Refresh reads only new ones)
		for (std::size_t i = 0; i < gp->entries.size() && !gp->cancel; ++i) {
			std::filesystem::path p;
			std::int64_t          t = 0;
			std::uintmax_t        sz = 0;
			bool                  ok = false;
			{
				std::lock_guard l(gp->m);
				p = gp->entries[i].path;
				t = gp->entries[i].time;
				sz = gp->entries[i].size;
				ok = gp->entries[i].ok;
			}
			std::vector<std::string> names;
			bool                     got = false;
			if (ok) {
				const auto key = platform::ToUtf8(p);
				if (!CachedPlugins(key, t, sz, names, got)) {
					PluginInfo pi;
					got = ReadSavePlugins(p, pi);
					for (auto* v : { &pi.full, &pi.lite, &pi.medium }) {
						names.insert(names.end(), v->begin(), v->end());
					}
					KeepPlugins(key, t, sz, names, got);
				}
			}
			std::lock_guard l(gp->m);
			auto&           e = gp->entries[i];
			e.pluginsOk = got;
			e.pluginsLower.clear();
			for (const auto& n : names) {
				e.pluginsLower.push_back(LowerG(n));
			}
			e.plugins = std::move(names);
			e.pluginsRead = true;
			++gp->pluginsReadCount;
		}
		gp->pluginsDone = true;
	});
	_gallery = std::move(g);
	_galleryCharacter.clear();
}

void App::appendGalleryJob(std::vector<JobRow>& a_jobs)
{
	if (_gallery && !_gallery->done && _showGallery) {
		JobRow r;
		r.name = tr("Reading the saves' pictures");
		r.done = _gallery->readCount.load();
		{
			std::lock_guard l(_gallery->m);
			r.total = _gallery->entries.size();
		}
		a_jobs.push_back(std::move(r));
	}
	if (_gallery && _gallery->done && !_gallery->pluginsDone && _showGallery) {
		JobRow r;
		r.name = tr("Reading the saves' plugin lists");
		r.done = _gallery->pluginsReadCount.load();
		{
			std::lock_guard l(_gallery->m);
			r.total = _gallery->entries.size();
		}
		a_jobs.push_back(std::move(r));
	}
	if (_gallery && _gallery->topicsStarted && !_gallery->topicsReady && _showGallery) {
		JobRow r;
		r.name = tr("Reading what kind of mods the plugins are");
		r.done = _gallery->topicsDone.load();
		r.total = _gallery->topicsTotal;
		a_jobs.push_back(std::move(r));
	}
}

void App::startOpenDialog()
{
	if (!_settingsLoaded) {
		const bool list = _galleryList;
		loadSettings();
		_galleryList = _galleryList || list;  // (test hook asked for the list)
	}
	_showGallery = true;
	const auto folder = _path.empty() ? savesFolder() : _path.parent_path();
	if (!_gallery || _gallery->folder != folder) {
		loadGallery(folder);
	}
}

void App::openWithFileDialog()
{
	auto start = _path.empty() ? savesFolder() : _path.parent_path();
	if (platform::HasNativeDialogs()) {
		if (auto p = platform::OpenSaveDialog(start)) {
			openFromGallery(*p);
		}
	} else {
		std::snprintf(_pathBuf, sizeof(_pathBuf), "%s", platform::ToUtf8(start).c_str());
		_openPathPopup = true;
		_showGallery = false;
	}
}

void App::openFromGallery(const std::filesystem::path& a_path)
{
	auto go = [this, a_path] {
		_showGallery = false;
		open(a_path);
	};
	if (_dirty) {
		confirm(tr("Unsaved changes"), tr("The edits to ") + platform::ToUtf8(_path.filename()) + tr(" have not been saved. Open ") +
		                               platform::ToUtf8(a_path.filename()) + tr(" anyway (the edits are lost)?"),
			go);
	} else {
		go();
	}
}

void App::drawGallery()
{
	if (!_gallery) {
		startOpenDialog();
	}
	prepareWindow("Open a save", ImVec2(0.85f, 0.85f));
	if (!ImGui::Begin(trId("Open a save"), &_showGallery, ImGuiWindowFlags_NoCollapse)) {
		ImGui::End();
		return;
	}
	maximizeControl("Open a save");
	auto& g = *_gallery;

	// the pictures that have arrived become textures (the UI thread owns OpenGL)
	{
		std::lock_guard l(g.m);
		for (auto& e : g.entries) {
			if (!e.tex && !e.rgba.empty() && uploadTexture) {
				e.tex = uploadTexture(e.rgba.data(), e.w, e.h);
				e.rgba.clear();
				e.rgba.shrink_to_fit();
			}
		}
	}

	// top: folder, view, character filter, search
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(tr("Folder:"));
	ImGui::SameLine();
	ImGui::TextDisabled("%s", platform::ToUtf8(g.folder).c_str());
	ImGui::SameLine();
	{
		// whose saves: the folder of each game is found by itself (Settings: Saves folder)
		int         gi = _game;
		const char* names[] = { "Skyrim", "Skyrim VR", "Fallout 4", "Starfield", "New Vegas" };
		ImGui::SetNextItemWidth(ui::S(130));
		if (ImGui::Combo("##gallerygame", &gi, names, 5) && gi != _game) {
			setGame(gi);
			loadGallery(savesFolder());
			ImGui::End();
			return;
		}
		tips::Tip(tr("Show this game's saves folder (Skyrim Special Edition / Anniversary Edition, Skyrim VR, Fallout 4, Starfield or Fallout New Vegas)."));
		ImGui::SameLine();
		// (130) the game just picked can become the one ReSaver++ always starts with (also Options > Start with)
		if (_startGame != _game) {
			if (ImGui::Button(tr("Always start with this game"))) {
				_startGame = _game;
				saveSettings();
			}
			tips::Tip(tr("From now on ReSaver++ opens with this game. Change it any time in Options > Start with."));
			ImGui::SameLine();
		}
	}
	if (ImGui::Button(tr("Other folder..."))) {
		if (auto f = platform::PickFolderDialog(tr("Folder with Skyrim or Fallout 4 saves"))) {
			loadGallery(*f);
			ImGui::End();
			return;
		}
	}
	tips::Tip(tr("Show the saves of another folder (e.g. a Mod Organizer profile's own saves)."));
	ImGui::SameLine();
	if (ImGui::Button(tr("Browse for a file..."))) {
		openWithFileDialog();
	}
	tips::Tip(tr("Pick a save anywhere with the Windows file dialog."));
	ImGui::SameLine();
	if (ImGui::Button(tr("Refresh"))) {
		loadGallery(g.folder);
		ImGui::End();
		return;
	}

	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(tr("View:"));
	ImGui::SameLine();
	if (ImGui::RadioButton(tr("Pictures"), !_galleryList)) {
		_galleryList = false;
		saveSettings();
	}
	ImGui::SameLine();
	if (ImGui::RadioButton(tr("List"), _galleryList)) {
		_galleryList = true;
		saveSettings();
	}
	tips::Tip(tr("Pictures: each save's screenshot, newest first. List: one line per save, sorted by any column (click its header)."));
	// characters seen so far
	std::vector<std::string> chars;
	std::size_t              total = 0, read = 0;
	{
		std::lock_guard l(g.m);
		total = g.entries.size();
		for (const auto& e : g.entries) {
			read += e.read ? 1 : 0;
			if (e.ok && std::find(chars.begin(), chars.end(), e.name) == chars.end()) {
				chars.push_back(e.name);
			}
		}
	}
	std::sort(chars.begin(), chars.end());
	ImGui::SameLine(0, ui::S(24));
	ImGui::SetNextItemWidth(ui::S(220));
	if (ImGui::BeginCombo(tr("Character"), _galleryCharacter.empty() ? tr("All characters") : _galleryCharacter.c_str())) {
		if (ImGui::Selectable(tr("All characters"), _galleryCharacter.empty())) {
			_galleryCharacter.clear();
		}
		for (const auto& c : chars) {
			if (ImGui::Selectable(c.c_str(), c == _galleryCharacter)) {
				_galleryCharacter = c;
			}
		}
		ImGui::EndCombo();
	}
	if (read < total) {
		ImGui::SameLine(0, ui::S(24));
		ImGui::TextDisabled(tr("reading %zu of %zu saves..."), read, total);
	} else {
		ImGui::SameLine(0, ui::S(24));
		ImGui::TextDisabled(tr("%zu saves"), total);
	}
	// (132) the smart filter: its own line (find box, builder, help, Ask AI) and what it was understood as
	drawGalleryFilterRow();
	ImGui::Separator();

	galleryLoadOrder();
	const auto& pf = g.parsed;
	if (pf.ok && !pf.empty && pf.usesTopics) {
		galleryEnsureTopics();
	}
	const bool topicsReady = g.topicsReady.load();
	auto       hasTopic = [&g](const std::string& a_p, const std::string& a_t) { return g.topics->has(a_p, a_t); };
	auto       shown = [&](const Gallery::Entry& e) {
        if (!_galleryCharacter.empty() && (!e.read || e.name != _galleryCharacter)) {
            return false;
        }
        if (pf.empty || !pf.ok) {
            return true;  // an expression not understood hides nothing
        }
        if (pf.plainText) {
            const auto hay = LowerG(e.name + " " + e.location + " " + platform::ToUtf8(e.path.filename()));
            return hay.find(LowerG(pf.root.text)) != std::string::npos;
        }
        if (!e.read) {
            return false;
        }
        sfilter::Facts f;
        f.name = e.name;
        f.place = e.location;
        f.file = platform::ToUtf8(e.path.filename());
        f.game = e.game;
        f.level = e.level;
        f.day = sfilter::LocalDay(e.time);
        f.plugins = e.pluginsRead && e.pluginsOk ? &e.pluginsLower : nullptr;
        f.missing = e.missing;
        if (topicsReady) {
            f.hasTopic = hasTopic;
        }
        return sfilter::Eval(pf.root, f);
	};
	// the save's missing plugins, as a tooltip
	auto missingTip = [&](const Gallery::Entry& e) {
		if (!e.pluginsRead) {
			ImGui::SetTooltip("%s", tr("The plugin list of this save is still being read."));
		} else if (!e.pluginsOk) {
			ImGui::SetTooltip("%s", tr("The plugin list of this save could not be read."));
		} else if (e.missing < 0) {
			ImGui::SetTooltip("%s", g.lo.reason.c_str());
		} else if (e.missing == 0) {
			ImGui::SetTooltip(tr("Every plugin of this save is in %s."), g.lo.source.c_str());
		} else {
			std::string t = Fmtg(tr("%d plugin(s) of this save are not in %s:"), e.missing, g.lo.source.c_str());
			for (std::size_t k = 0; k < e.missingNames.size(); ++k) {
				if (k == 40) {
					t += "\n" + Fmtg(tr("... and %zu more"), e.missingNames.size() - 40);
					break;
				}
				t += "\n  " + e.missingNames[k];
			}
			ImGui::SetTooltip("%s", t.c_str());
		}
	};
	std::filesystem::path clicked;

	if (total == 0) {
		ImGui::TextDisabled("%s", Fmtg(tr("No saves (%s) in this folder. Use Other folder... or Browse for a file..."), saveExtension()).c_str());
	} else if (!_galleryList) {
		// pictures, newest first
		ImGui::BeginChild("##gallery", ImVec2(0, 0));
		const float cardW = ui::S(250), picH = cardW * 0.6f, spacing = ImGui::GetStyle().ItemSpacing.x;
		const int   perRow = std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + spacing) / (cardW + spacing)));
		int         col = 0;
		std::lock_guard l(g.m);
		for (std::size_t i = 0; i < g.entries.size(); ++i) {
			const auto& e = g.entries[i];
			if (!shown(e)) {
				continue;
			}
			if (col > 0) {
				ImGui::SameLine();
			}
			ImGui::PushID(static_cast<int>(i));
			ImGui::BeginGroup();
			const bool current = _save && e.path == _path;
			const ImVec2 at = ImGui::GetCursorScreenPos();
			bool         click = false;
			if (e.tex) {
				ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
				click = ImGui::ImageButton("##pic", static_cast<ImTextureID>(e.tex), ImVec2(cardW, picH));
				ImGui::PopStyleVar();
			} else if (e.read && e.ok) {
				// no picture in the file (Starfield's .sfs keeps none: its save writer 0x14182fd70 writes no image, and the game
				// keeps none next to the save): a card with the character, the place and the play time instead
				click = ImGui::InvisibleButton("##card", ImVec2(cardW, picH));
				auto*      dl = ImGui::GetWindowDrawList();
				const bool hov = ImGui::IsItemHovered();
				dl->AddRectFilled(at, ImVec2(at.x + cardW, at.y + picH), ImGui::GetColorU32(hov ? ImGuiCol_ButtonHovered : ImGuiCol_Button), 4.0f);
				const float pad = ui::S(10), wrap = cardW - 2 * pad;
				float       y = at.y + pad;
				auto line = [&](const std::string& a_t, ImU32 a_col, float a_scale) {
					if (a_t.empty() || y > at.y + picH - pad) {
						return;
					}
					ImFont*     f = ImGui::GetFont();
					const float sz = ImGui::GetFontSize() * a_scale;
					const ImVec2 ts = f->CalcTextSizeA(sz, FLT_MAX, wrap, a_t.c_str());
					dl->PushClipRect(at, ImVec2(at.x + cardW, at.y + picH), true);
					dl->AddText(f, sz, ImVec2(at.x + pad, y), a_col, a_t.c_str(), nullptr, wrap);
					dl->PopClipRect();
					y += ts.y + ui::S(4);
				};
				line(e.name, ImGui::GetColorU32(ImGuiCol_Text), 1.35f);
				line(Fmtg(tr("Level %u"), e.level), ImGui::GetColorU32(ImGuiCol_Text), 1.0f);
				line(e.location, ImGui::GetColorU32(ImGuiCol_Text), 1.1f);
				line(e.gameDate, ImGui::GetColorU32(ImGuiCol_TextDisabled), 0.9f);
				line(e.race, ImGui::GetColorU32(ImGuiCol_TextDisabled), 0.9f);
			} else {
				click = ImGui::Button(e.read ? (e.ok ? tr("(no picture)") : tr("(not a save)")) : "...", ImVec2(cardW, picH));
			}
			if (current) {
				ImGui::GetWindowDrawList()->AddRect(at, ImVec2(at.x + cardW, at.y + picH), theme::Good(), 0, 0, ui::S(3));
			}
			// (132) a badge when plugins of the save are missing from the load order
			bool badgeHover = false;
			if (e.missing > 0) {
				auto*             dl = ImGui::GetWindowDrawList();
				const std::string b = Fmtg("! %d", e.missing);
				const ImVec2      ts = ImGui::CalcTextSize(b.c_str());
				const float       pad = ui::S(4);
				const ImVec2      b1(at.x + cardW - ts.x - 3 * pad, at.y + pad), b2(at.x + cardW - pad, at.y + pad + ts.y + pad);
				dl->AddRectFilled(b1, b2, theme::Warn(), ui::S(4));
				dl->AddText(ImVec2(b1.x + pad, b1.y + pad / 2), IM_COL32(255, 255, 255, 255), b.c_str());
				badgeHover = ImGui::IsMouseHoveringRect(b1, b2) && ImGui::IsWindowHovered();
			}
			if (badgeHover) {
				missingTip(e);
			} else if (ImGui::IsItemHovered()) {
				ImGui::SetTooltip("%s\n%s, %s", platform::ToUtf8(e.path.filename()).c_str(), WhenG(e.time).c_str(),
					Fmtg(tr("%.1f MB"), e.size / 1048576.0).c_str());
			}
			ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + cardW);
			if (e.ok) {
				ImGui::Text(tr("%s, level %u"), e.name.c_str(), e.level);
				ImGui::TextDisabled("%s", e.location.c_str());
			} else {
				ImGui::TextUnformatted(platform::ToUtf8(e.path.filename()).c_str());
				ImGui::TextDisabled(" ");
			}
			if (e.ok) {
				ImGui::Text(tr("Save %u, %s"), e.number, AgoG(e.time).c_str());
				ImGui::TextDisabled("%s", WhenG(e.time).c_str());
			} else {
				ImGui::TextDisabled("%s  (%s)", WhenG(e.time).c_str(), AgoG(e.time).c_str());
			}
			ImGui::PopTextWrapPos();
			ImGui::EndGroup();
			ImGui::PopID();
			if (click && e.read && e.ok) {
				clicked = e.path;
			}
			if (++col >= perRow) {
				col = 0;
				ImGui::Spacing();
			}
		}
		ImGui::EndChild();
	} else {
		// plain list, sortable by any column
		const ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
		                              ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp;
		if (ImGui::BeginTable("##glist", 8, flags)) {
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn(tr("Date"), ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending, 1.3f);
			ImGui::TableSetupColumn(tr("Character"), 0, 1.2f);
			ImGui::TableSetupColumn(tr("Level"), ImGuiTableColumnFlags_PreferSortDescending, 0.5f);
			ImGui::TableSetupColumn(tr("Place"), 0, 1.6f);
			ImGui::TableSetupColumn(tr("Save #"), ImGuiTableColumnFlags_PreferSortDescending, 0.5f);
			ImGui::TableSetupColumn(tr("Size"), ImGuiTableColumnFlags_PreferSortDescending, 0.6f);
			ImGui::TableSetupColumn(tr("Missing mods"), ImGuiTableColumnFlags_PreferSortDescending, 0.8f);
			ImGui::TableSetupColumn(tr("File"), 0, 3.0f);
			ImGui::TableHeadersRow();
			std::lock_guard l(g.m);
			std::vector<std::size_t> rows;
			for (std::size_t i = 0; i < g.entries.size(); ++i) {
				if (shown(g.entries[i])) {
					rows.push_back(i);
				}
			}
			if (const ImGuiTableSortSpecs* ss = ImGui::TableGetSortSpecs(); ss && ss->SpecsCount > 0) {
				const auto& sp = ss->Specs[0];
				const bool  desc = sp.SortDirection == ImGuiSortDirection_Descending;
				std::stable_sort(rows.begin(), rows.end(), [&](std::size_t a, std::size_t b) {
					const auto& x = g.entries[a];
					const auto& y = g.entries[b];
					int         c = 0;
					switch (sp.ColumnIndex) {
					case 0: c = x.time < y.time ? -1 : x.time > y.time; break;
					case 1: c = LowerG(x.name).compare(LowerG(y.name)); break;
					case 2: c = x.level < y.level ? -1 : x.level > y.level; break;
					case 3: c = LowerG(x.location).compare(LowerG(y.location)); break;
					case 4: c = x.number < y.number ? -1 : x.number > y.number; break;
					case 5: c = x.size < y.size ? -1 : x.size > y.size; break;
					case 6: c = x.missing < y.missing ? -1 : x.missing > y.missing; break;
					default: c = LowerG(platform::ToUtf8(x.path.filename())).compare(LowerG(platform::ToUtf8(y.path.filename())));
					}
					return desc ? c > 0 : c < 0;
				});
			}
			ImGuiListClipper clip;
			clip.Begin(static_cast<int>(rows.size()));
			while (clip.Step()) {
				for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r) {
					const auto& e = g.entries[rows[static_cast<std::size_t>(r)]];
					ImGui::PushID(r);
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					const bool current = _save && e.path == _path;
					if (ImGui::Selectable(WhenG(e.time).c_str(), current, ImGuiSelectableFlags_SpanAllColumns) && e.read && e.ok) {
						clicked = e.path;
					}
					if (ImGui::IsItemHovered() && e.tex) {
						ImGui::BeginTooltip();
						ImGui::Image(static_cast<ImTextureID>(e.tex), ImVec2(ui::S(320), ui::S(192)));
						ImGui::TextDisabled("%s", AgoG(e.time).c_str());
						ImGui::EndTooltip();
					}
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(e.ok ? e.name.c_str() : (e.read ? tr("(not a save)") : "..."));
					ImGui::TableNextColumn();
					if (e.ok) {
						ImGui::Text("%u", e.level);
					}
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(e.location.c_str());
					ImGui::TableNextColumn();
					if (e.ok) {
						ImGui::Text("%u", e.number);
					}
					ImGui::TableNextColumn();
					ImGui::Text(tr("%.1f MB"), e.size / 1048576.0);
					ImGui::TableNextColumn();
					if (e.ok) {
						if (!e.pluginsRead) {
							ImGui::TextDisabled("...");
						} else if (!e.pluginsOk || e.missing < 0) {
							ImGui::TextDisabled("?");
						} else if (e.missing == 0) {
							ImGui::TextDisabled("0");
						} else {
							ImGui::PushStyleColor(ImGuiCol_Text, theme::Warn());
							ImGui::Text("%d", e.missing);
							ImGui::PopStyleColor();
						}
						if (ImGui::IsItemHovered()) {
							missingTip(e);
						}
					}
					ImGui::TableNextColumn();
					ImGui::TextDisabled("%s", platform::ToUtf8(e.path.filename()).c_str());
					ImGui::PopID();
				}
			}
			ImGui::EndTable();
		}
	}
	ImGui::End();
	if (g.showBuilder) {
		drawGalleryBuilder();
	}
	if (!clicked.empty()) {
		openFromGallery(clicked);
	}
}

// ==========================================================================================
// (132) the smart filter: load order (Missing column), mod topics, the filter line, the builder, Ask AI
// ==========================================================================================

namespace
{
	// the interface names of the topics (core/ModTopics.cpp has the same ids)
	const std::pair<const char*, const char*> kTopicLabels[] = { { "combat", N_("Combat") }, { "magic", N_("Magic") },
		{ "lighting", N_("Lighting") }, { "weather", N_("Weather") }, { "castles", N_("Castles") }, { "cities", N_("Cities and towns") },
		{ "dungeons", N_("Dungeons") }, { "locations", N_("Locations") }, { "homes", N_("Player homes") }, { "npcs", N_("NPCs") },
		{ "followers", N_("Followers") }, { "quests", N_("Quests") }, { "animation", N_("Animation") }, { "armor", N_("Armor and clothing") },
		{ "weapons", N_("Weapons") }, { "items", N_("Items") }, { "ui", N_("User interface") }, { "sex", N_("Adult") },
		{ "body", N_("Body, face and hair") }, { "races", N_("Races and classes") }, { "creatures", N_("Creatures and mounts") },
		{ "audio", N_("Audio and music") }, { "visuals", N_("Visuals and graphics") }, { "environment", N_("Environment") },
		{ "gameplay", N_("Gameplay") }, { "immersion", N_("Immersion") }, { "overhauls", N_("Overhauls") }, { "fixes", N_("Bug fixes") },
		{ "patches", N_("Patches") }, { "utilities", N_("Utilities") }, { "resources", N_("Modders resources") }, { "crafting", N_("Crafting") },
		{ "stealth", N_("Stealth") }, { "skills", N_("Skills and perks") }, { "survival", N_("Survival and needs") },
		{ "factions", N_("Guilds and factions") }, { "cheats", N_("Cheats") }, { "ships", N_("Ships") } };

	const char* TopicLabel(const std::string& a_id)
	{
		for (const auto& [id, label] : kTopicLabels) {
			if (a_id == id) {
				return tr(label);
			}
		}
		return a_id.c_str();
	}

	const char* kBuilderFields[] = { N_("mods about"), N_("mod / plugin"), N_("character"), N_("place"), N_("file"), N_("level"), N_("date"),
		N_("missing mods"), N_("game") };
	const char* kTextOps[] = { N_("contains"), N_("is exactly") };
	const char* kNumOps[] = { N_("is"), N_("over"), N_("under"), N_("between") };
	const char* kDateOps[] = { N_("on"), N_("before"), N_("after"), N_("between") };
	const std::pair<const char*, const char*> kGames[] = { { "skyrim", N_("Skyrim (any)") }, { "se", "Skyrim Special Edition" },
		{ "le", "Skyrim Legendary Edition" }, { "fo4", "Fallout 4" }, { "starfield", "Starfield" }, { "fnv", "Fallout New Vegas" } };

	std::filesystem::path TagsFile() { return platform::SettingsFile().parent_path() / "resaverpp-topics.json"; }

	std::string QuoteValue(std::string a_v)
	{
		a_v.erase(std::remove(a_v.begin(), a_v.end(), '"'), a_v.end());
		const bool plain = !a_v.empty() && a_v.find_first_of(" \t()<>=:") == std::string::npos;
		return plain ? a_v : "\"" + a_v + "\"";
	}

	std::string TrimG(const std::string& s)
	{
		const auto b = s.find_first_not_of(" \t\r\n");
		if (b == std::string::npos) {
			return {};
		}
		return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
	}

	std::string SourceText(const topics::Hit& a_h)
	{
		switch (a_h.source) {
		case topics::Source::kUser: return tr("your own topic");
		case topics::Source::kCategory: return Fmtg(tr("from Mod Organizer: %s"), a_h.detail.c_str());
		case topics::Source::kContent: return Fmtg(tr("guessed from its records: %s"), a_h.detail.c_str());
		default: return Fmtg(tr("guessed from the name: %s"), a_h.detail.c_str());
		}
	}
}

std::optional<ess::Mo2Instance> App::galleryMo2(std::string& a_profile) const
{
	std::optional<Mo2Instance> mo = _mo2;
	if (!mo && !_mo2Ini.empty()) {
		mo = ReadMo2Ini(platform::FromUtf8(_mo2Ini));
	}
	if (!mo && !_sourcesPath.empty()) {
		mo = FindMo2Instance(platform::FromUtf8(_sourcesPath), mo2Inis());
	}
	if (!mo && _mo2FromSave) {
		mo = _mo2FromSave;
	}
	a_profile.clear();
	if (mo) {
		a_profile = std::find(mo->profiles.begin(), mo->profiles.end(), _profile) != mo->profiles.end() ? _profile : mo->selectedProfile;
	}
	return mo;
}

void App::galleryLoadOrder()
{
	auto&        g = *_gallery;
	auto&        lo = g.lo;
	const double now = ImGui::GetTime();
	if (!(lo.game == _game && now < lo.next)) {
		lo.next = now + 3.0;
		std::string           profile;
		const auto            mo = galleryMo2(profile);
		std::filesystem::path txt;
		std::string           source;
		if (mo && !profile.empty()) {
			txt = mo->profilesDir / platform::FromUtf8(profile) / "plugins.txt";
			source = tr("Mod Organizer profile \"") + profile + "\"";
		} else {
			bool le = false;
			{
				std::lock_guard l(g.m);
				for (const auto& e : g.entries) {
					if (e.read && e.ok) {
						le = e.le;
						break;
					}
				}
			}
			txt = loadorder::GamePluginsTxt(_game, le);
			source = tr("your load order (plugins.txt)");
		}
		std::error_code ec;
		const auto      t = std::filesystem::last_write_time(txt, ec);
		const auto      tt = ec ? std::filesystem::file_time_type{} : t;
		if (!(lo.game == _game && txt == lo.file && tt == lo.time)) {
			lo.known = false;
			lo.sf = _game == 3;
			lo.active.clear();
			lo.sfOrder.reset();
			lo.reason.clear();
			if (lo.sf) {
				auto o = std::make_shared<loadorder::StarfieldOrder>(loadorder::ReadStarfield(txt, sfDataDirs()));
				lo.known = o->installed("starfield.esm");
				lo.active = o->active;
				lo.sfOrder = o;
				if (!lo.known) {
					lo.reason = tr("The Starfield game folder was not found, so its load order is not known (Settings).");
				}
			} else {
				const auto a = loadorder::Read(txt, gameFolder(), _game);
				lo.known = a.known;
				lo.active = a.plugins;
				if (!a.known) {
					lo.reason = Fmtg(tr("No load order was found: %s could not be read. Set the game folder or Mod Organizer in Settings."),
						platform::ToUtf8(txt).c_str());
				}
			}
			lo.file = txt;
			lo.time = tt;
			lo.source = source;
			lo.game = _game;
			++lo.stamp;
		}
	}
	// count each save's missing plugins (again when the load order changed)
	std::lock_guard l(g.m);
	for (auto& e : g.entries) {
		if (!e.pluginsRead || e.loStamp == lo.stamp) {
			continue;
		}
		e.loStamp = lo.stamp;
		e.missingNames.clear();
		if (!e.pluginsOk || !lo.known) {
			e.missing = -1;
			continue;
		}
		for (std::size_t k = 0; k < e.pluginsLower.size(); ++k) {
			const auto& low = e.pluginsLower[k];
			const bool  in = lo.active.contains(low) && (!lo.sfOrder || lo.sfOrder->installed(low));
			if (!in) {
				e.missingNames.push_back(e.plugins[k]);
			}
		}
		e.missing = static_cast<int>(e.missingNames.size());
	}
}

void App::galleryEnsureTopics()
{
	auto& g = *_gallery;
	if (g.topicsStarted || !g.pluginsDone) {
		return;
	}
	g.topicsStarted = true;
	topics::Inputs in;
	std::string    profile;
	if (const auto mo = galleryMo2(profile); mo && !profile.empty()) {
		in.instanceDir = mo->ini.empty() ? mo->base : mo->ini.parent_path();
		in.modsDir = mo->modsDir;
		in.profileDir = mo->profilesDir / platform::FromUtf8(profile);
		in.overwriteDir = mo->overwriteDir;
	}
	if (_game == 3) {
		in.dataDirs = sfDataDirs();
	} else {
		in.dataDirs = { gameFolder() / "Data" };
	}
	{
		std::lock_guard       l(g.m);
		std::set<std::string> seen;
		for (const auto& e : g.entries) {
			for (const auto& p : e.plugins) {
				if (seen.insert(LowerG(p)).second) {
					in.plugins.push_back(p);
				}
			}
		}
	}
	in.cacheFile = platform::SettingsFile().parent_path() / "resaverpp-topics-cache.txt";
	g.topicsTotal = in.plugins.size();
	auto db = std::make_shared<topics::Database>();
	db->setUserTags(topics::Database::LoadUserTags(TagsFile()));
	auto* gp = &g;
	g.topicThread = std::thread([gp, db, in] {
		db->build(in, &gp->cancel, &gp->topicsDone);
		gp->topics = db;
		gp->topicsReady = true;
	});
}

namespace
{
	std::string AiExpression(const std::string& a_answer)
	{
		std::string s = a_answer;
		if (const auto a = s.find("```"); a != std::string::npos) {
			auto b = s.find('\n', a);
			const auto c = s.find("```", a + 3);
			if (b != std::string::npos && c != std::string::npos && b < c) {
				s = s.substr(b + 1, c - b - 1);
			}
		} else if (const auto a1 = s.find('`'); a1 != std::string::npos) {
			const auto b1 = s.find('`', a1 + 1);
			if (b1 != std::string::npos) {
				s = s.substr(a1 + 1, b1 - a1 - 1);
			}
		}
		std::istringstream in(s);
		for (std::string line; std::getline(in, line);) {
			line = TrimG(line);
			if (line.empty()) {
				continue;
			}
			for (const char* pre : { "Filter:", "filter:", "Expression:", "expression:" }) {
				if (line.rfind(pre, 0) == 0) {
					line = TrimG(line.substr(std::strlen(pre)));
				}
			}
			return line;
		}
		return {};
	}
}

void App::drawGalleryFilterRow()
{
	auto& g = *_gallery;
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(tr("Filter:"));
	ImGui::SameLine();
	const bool aiOk = _ai.settings().configured();
	ImGui::SetNextItemWidth(std::max(ui::S(300), ImGui::GetContentRegionAvail().x - ui::S(aiOk ? 380 : 290)));
	ImGui::InputTextWithHint("##gfind", tr("find (name, place, file) or a filter: about:combat AND NOT about:lighting, level>30..."),
		_galleryFind, sizeof(_galleryFind));
	ImGui::SameLine();
	if (ImGui::Button(tr("Filter builder..."))) {
		g.showBuilder = true;
		galleryEnsureTopics();
	}
	tips::Tip(tr("Make the filter with lists and buttons instead of typing it."));
	ImGui::SameLine();
	ImGui::TextDisabled("(?)");
	if (ImGui::IsItemHovered()) {
		ImGui::SetTooltip(tr("Words alone search the character, the place and the file name, as before.\n"
							 "A filter: fields, AND, OR, NOT, ( ) and \"quotes\" for values with spaces:\n"
							 "  mod:\"Lordbound.esp\" AND NOT mod:\"SexLab.esm\" AND date:2026-12-01..2026-12-28\n"
							 "  about:combat AND NOT about:lighting\n"
							 "  level>30 OR (missing>0 AND name:Lydia)\n"
							 "Fields: mod (a plugin's name or a part of it, light plugins too), name, place, file, level (= < > or 10..20),\n"
							 "date (the save file's day: 2026-12-01, a..b, < before, > after), missing (plugins not in your load order),\n"
							 "game (skyrim, se, le, fo4, starfield, fnv), about (what kind of mods the save uses).\n"
							 "Plain English works too:\n"
							 "  include mods about combat not lighting\n"
							 "  mods about lighting and not castles\n"
							 "  mod:\"Lordbound.esp\" and not missing>0 and date:2026-12-01..2026-12-28\n"
							 "  between Dec 1 and Dec 28 / level over 30 / missing mods / saved today / last 7 days\n"
							 "Kinds of mods: %s"),
			topics::KnownList().c_str());
	}
	if (aiOk) {
		ImGui::SameLine();
		ImGui::BeginDisabled(g.aiWaiting || !_galleryFind[0]);
		if (ImGui::Button(tr("Ask AI"))) {
			g.aiError.clear();
			g.aiText = _galleryFind;
			g.ai = std::make_unique<ai::Chat>();
			g.ai->settings() = _ai.settings();
			const auto today = sfilter::DayText(sfilter::LocalDay(static_cast<std::int64_t>(std::time(nullptr))));
			const std::string sys =
				"You turn a player's request into a filter for the save list of ReSaver Plus, a save editor for Bethesda games. Answer with the "
				"filter only, on one line, nothing else. Syntax: terms joined by AND, OR, NOT and parentheses; quote values with spaces. "
				"Fields: mod:\"File.esp\" (the save uses that plugin; a part of a name matches every plugin containing it), name:X (the "
				"character), place:X, file:X (the save's file name), level>N, level<N, level:A..B, date:YYYY-MM-DD, date:A..B, date:<YYYY-MM-DD, "
				"date:>YYYY-MM-DD (the save file's day), missing>0 (plugins of the save not in the current load order), game:skyrim|se|le|fo4|"
				"starfield|fnv, about:TOPIC (the save uses a mod of that kind). Topics: " +
				topics::KnownList() + ". Today is " + today + ".";
			g.ai->send(g.aiText, [sys] { return sys; });
			g.aiWaiting = true;
		}
		ImGui::EndDisabled();
		tips::Tip(tr("Let the AI of the AI chat (its settings) turn what you typed into a filter. The filter works without it too."));
	}
	if (_galleryFind[0]) {
		ImGui::SameLine();
		if (ImGui::Button(tr("Clear##gfind"))) {
			_galleryFind[0] = '\0';
		}
	}
	// the AI's answer
	if (g.ai) {
		g.ai->pollUi();
		if (g.aiWaiting && !g.ai->busy()) {
			g.aiWaiting = false;
			std::string answer, err;
			g.ai->read([&](const std::vector<ai::Message>& a_msgs) {
				for (auto it = a_msgs.rbegin(); it != a_msgs.rend(); ++it) {
					if (it->role == ai::Message::Role::kAssistant && !it->text.empty()) {
						answer = it->text;
						break;
					}
					if (it->role == ai::Message::Role::kNote && it->error) {
						err = it->text;
						break;
					}
				}
			});
			if (!err.empty()) {
				g.aiError = Fmtg(tr("The AI could not answer: %s"), err.c_str());
			} else {
				const auto expr = AiExpression(answer);
				const auto p = sfilter::Parse(expr, sfilter::LocalDay(static_cast<std::int64_t>(std::time(nullptr))));
				if (expr.empty() || !p.ok || p.empty || expr.size() >= sizeof(_galleryFind)) {
					g.aiError = Fmtg(tr("The AI's answer is not a filter ReSaver Plus understands: %s"), answer.substr(0, 300).c_str());
				} else {
					std::snprintf(_galleryFind, sizeof(_galleryFind), "%s", expr.c_str());
				}
			}
		}
	}
	// parsed again when the text changed
	if (g.lastText != _galleryFind) {
		g.lastText = _galleryFind;
		g.parsed = sfilter::Parse(g.lastText, sfilter::LocalDay(static_cast<std::int64_t>(std::time(nullptr))));
		if (_galleryFind[0] && g.aiText != g.lastText) {
			g.aiError.clear();
		}
	}
	const auto& p = g.parsed;
	if (!p.ok) {
		std::string why;
		switch (p.error) {
		case sfilter::Error::kUnbalanced: why = Fmtg(tr("a bracket is not closed or not opened (%s)."), p.detail.c_str()); break;
		case sfilter::Error::kMissingValue:
			why = p.detail.empty() ? std::string(tr("it ends too soon.")) : Fmtg(tr("something is missing after %s."), p.detail.c_str());
			break;
		case sfilter::Error::kUnknownField:
			why = Fmtg(tr("\"%s\" is not a field (mod, name, place, file, level, date, missing, game, about)."), p.detail.c_str());
			break;
		case sfilter::Error::kUnknownTopic:
			why = Fmtg(tr("\"%s\" is not a kind of mod it knows. Known: %s."), p.detail.c_str(), topics::KnownList().c_str());
			break;
		case sfilter::Error::kBadNumber: why = Fmtg(tr("\"%s\" is not a number."), p.detail.c_str()); break;
		case sfilter::Error::kBadDate: why = Fmtg(tr("\"%s\" is not a date (2026-12-01 or Dec 1)."), p.detail.c_str()); break;
		case sfilter::Error::kBadOperator:
			why = p.detail.find_first_not_of("<>=:") == std::string::npos ? Fmtg(tr("\"%s\" needs a field before it (level>30)."), p.detail.c_str())
			                                                               : Fmtg(tr("%s cannot use < or > (use : or =)."), p.detail.c_str());
			break;
		default: why = Fmtg(tr("%s needs something before it."), p.detail.c_str()); break;
		}
		ImGui::PushStyleColor(ImGuiCol_Text, theme::Bad());
		ImGui::TextWrapped("%s", Fmtg(tr("Filter not understood: %s Nothing is hidden."), why.c_str()).c_str());
		ImGui::PopStyleColor();
	} else if (!p.empty && !p.plainText) {
		ImGui::TextDisabled(tr("Understood as: %s"), p.canonical.c_str());
		if (p.usesPlugins && !g.pluginsDone) {
			ImGui::SameLine();
			ImGui::TextDisabled(tr("(reading the saves' plugin lists: %zu of %zu; the saves not read yet are hidden)"), g.pluginsReadCount.load(),
				g.entries.size());
		}
		if (p.usesTopics && !g.topicsReady) {
			ImGui::SameLine();
			ImGui::TextDisabled(tr("(reading what kind of mods the plugins are: %zu of %zu)"), g.topicsDone.load(), g.topicsTotal);
		}
	}
	if (g.aiWaiting) {
		ImGui::TextDisabled("%s", tr("The AI is turning your words into a filter..."));
	} else if (!g.aiError.empty()) {
		ImGui::PushStyleColor(ImGuiCol_Text, theme::Bad());
		ImGui::TextWrapped("%s", g.aiError.c_str());
		ImGui::PopStyleColor();
	}
}

void App::drawGalleryBuilder()
{
	auto& g = *_gallery;
	prepareWindow("Filter builder", ImVec2(0.62f, 0.5f));
	if (!ImGui::Begin(trId("Filter builder"), &g.showBuilder, ImGuiWindowFlags_NoCollapse)) {
		ImGui::End();
		return;
	}
	maximizeControl("Filter builder");
	galleryEnsureTopics();
	if (g.rows.empty()) {
		g.rows.emplace_back();
	}
	const bool ready = g.topicsReady.load();
	auto*      db = ready ? g.topics.get() : nullptr;
	// the plugins of this folder's saves
	std::vector<std::string> plugins;
	{
		std::lock_guard       l(g.m);
		std::set<std::string> seen;
		for (const auto& e : g.entries) {
			for (const auto& p : e.plugins) {
				if (seen.insert(LowerG(p)).second) {
					plugins.push_back(p);
				}
			}
		}
	}
	std::sort(plugins.begin(), plugins.end(), [](const std::string& a, const std::string& b) { return LowerG(a) < LowerG(b); });

	ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(ui::S(200), ImGui::GetContentRegionAvail().x - ui::S(110)));  // (Maximize)
	ImGui::TextWrapped("%s", tr("Each row is one condition. Include keeps the saves that match it, Exclude hides them. AND: this row must match "
								"too; OR: this row or the ones before it (AND goes first, as in the find box)."));
	ImGui::PopTextWrapPos();
	if (!g.pluginsDone) {
		ImGui::TextDisabled(tr("Reading the saves' plugin lists: %zu of %zu..."), g.pluginsReadCount.load(), g.entries.size());
	} else if (!ready) {
		ImGui::TextDisabled(tr("Reading what kind of mods the plugins are: %zu of %zu..."), g.topicsDone.load(), g.topicsTotal);
	} else {
		ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
		ImGui::TextWrapped("%s", Fmtg(tr("Kinds of mods: %zu plugins have a Mod Organizer / Nexus category, %zu were guessed from their records or names, "
										 "%zu are not known, %zu are the game's own."),
									 db->withCategory, db->guessedOnly, db->none, db->baseGame)
									 .c_str());
		ImGui::PopStyleColor();
		tips::Tip(tr("Mod Organizer: the Nexus category of the mod that has the plugin (meta.ini). Otherwise the kind is guessed from what "
					 "the plugin's records are (lights, weathers, NPCs...) and from its name. Right-click a plugin in the mod list to set its "
					 "kinds yourself: yours win."));
	}
	ImGui::Separator();

	// a plugin's kinds, as a tooltip, and the menu that sets them
	auto topicTip = [&](const std::string& a_plugin) {
		std::string t = a_plugin;
		const auto* pt = db ? db->find(LowerG(a_plugin)) : nullptr;
		if (!db) {
			t += "\n" + std::string(tr("Still reading what kind of mods the plugins are..."));
		} else if (!pt) {
			t += "\n" + std::string(tr("No kind known."));
		} else {
			if (!pt->mod.empty()) {
				t += "\n" + Fmtg(tr("Mod Organizer mod: %s"), pt->mod.c_str());
			}
			for (const auto& c : pt->categories) {
				t += "\n" + Fmtg(tr("Category: %s"), c.c_str());
			}
			if (pt->baseGame && pt->hits.empty()) {
				t += "\n" + std::string(tr("A file of the game itself: no kind."));
			} else if (pt->hits.empty()) {
				t += "\n" + std::string(tr("No kind known."));
			}
			for (const auto& h : pt->hits) {
				t += "\n  " + std::string(TopicLabel(h.topic)) + " - " + SourceText(h);
			}
		}
		t += "\n" + std::string(tr("Right-click to set its kinds yourself."));
		ImGui::SetTooltip("%s", t.c_str());
	};
	auto tagMenu = [&](const std::string& a_plugin) {
		ImGui::Text(tr("Kinds of %s"), a_plugin.c_str());
		if (!db) {
			ImGui::TextDisabled("%s", tr("Still reading what kind of mods the plugins are..."));
			return;
		}
		const auto  low = LowerG(a_plugin);
		const auto* pt = db->find(low);
		auto        tags = db->userTags();
		const bool  mine = tags.contains(low);
		for (const auto& td : topics::Topics()) {
			bool on = db->has(low, td.id);
			if (ImGui::Checkbox(TopicLabel(td.id), &on)) {
				auto& v = tags[low];
				if (!mine) {
					v.clear();  // start from what was found
					if (pt) {
						for (const auto& h : pt->hits) {
							v.push_back(h.topic);
						}
					}
				}
				v.erase(std::remove(v.begin(), v.end(), std::string(td.id)), v.end());
				if (on) {
					v.push_back(td.id);
				}
				db->setUserTags(tags);
				topics::Database::SaveUserTags(TagsFile(), tags);
			}
		}
		if (mine && ImGui::Button(tr("Use the kinds that were found again"))) {
			tags.erase(low);
			db->setUserTags(tags);
			topics::Database::SaveUserTags(TagsFile(), tags);
		}
		ImGui::TextDisabled("%s", tr("Your own kinds win over Mod Organizer's and the guesses (kept in resaverpp-topics.json)."));
	};

	std::vector<const char*> fields, textOps, numOps, dateOps;
	for (const char* f : kBuilderFields) {
		fields.push_back(tr(f));
	}
	for (const char* f : kTextOps) {
		textOps.push_back(tr(f));
	}
	for (const char* f : kNumOps) {
		numOps.push_back(tr(f));
	}
	for (const char* f : kDateOps) {
		dateOps.push_back(tr(f));
	}
	const char* joins[] = { tr("AND"), tr("OR") };
	const char* incl[] = { tr("Include"), tr("Exclude") };
	int         remove = -1;
	for (std::size_t i = 0; i < g.rows.size(); ++i) {
		auto& r = g.rows[i];
		ImGui::PushID(static_cast<int>(i));
		if (i == 0) {
			ImGui::Dummy(ImVec2(ui::S(70), ImGui::GetFrameHeight()));
		} else {
			ImGui::SetNextItemWidth(ui::S(70));
			ImGui::Combo("##join", &r.join, joins, 2);
		}
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ui::S(100));
		ImGui::Combo("##incl", &r.exclude, incl, 2);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ui::S(140));
		if (ImGui::Combo("##field", &r.field, fields.data(), static_cast<int>(fields.size()))) {
			r.op = 0;
			r.value[0] = r.value2[0] = '\0';
		}
		ImGui::SameLine();
		switch (r.field) {
		case 0:  // mods about
		{
			ImGui::SetNextItemWidth(ui::S(260));
			const std::string preview = r.value[0] ? TopicLabel(r.value) : tr("(pick a kind)");
			if (ImGui::BeginCombo("##topic", preview.c_str())) {
				for (const auto& td : topics::Topics()) {
					const std::string label = db ? Fmtg("%s (%zu)", TopicLabel(td.id), db->count(td.id)) : std::string(TopicLabel(td.id));
					if (ImGui::Selectable(label.c_str(), std::strcmp(r.value, td.id) == 0)) {
						std::snprintf(r.value, sizeof(r.value), "%s", td.id);
					}
					if (ImGui::IsItemHovered()) {
						std::string words;
						for (const char* w : td.words) {
							words += (words.empty() ? "" : ", ") + std::string(w);
						}
						ImGui::SetTooltip(tr("Words for it: %s\n(the number is how many plugins of these saves are of this kind)"), words.c_str());
					}
				}
				ImGui::EndCombo();
			}
			break;
		}
		case 1:  // mod
		{
			ImGui::SetNextItemWidth(ui::S(110));
			ImGui::Combo("##op", &r.op, textOps.data(), 2);
			ImGui::SameLine();
			ImGui::SetNextItemWidth(ui::S(240));
			ImGui::InputTextWithHint("##v", tr("plugin name or a part of it"), r.value, sizeof(r.value));
			if (r.value[0] && ImGui::IsItemHovered()) {
				topicTip(r.value);
			}
			ImGui::SameLine();
			if (ImGui::BeginCombo("##plugins", nullptr, ImGuiComboFlags_NoPreview | ImGuiComboFlags_HeightLarge)) {
				ImGui::SetNextItemWidth(ui::S(240));
				ImGui::InputTextWithHint("##pf", tr("find"), g.pluginFind, sizeof(g.pluginFind));
				const auto want = LowerG(g.pluginFind);
				for (const auto& p : plugins) {
					if (!want.empty() && LowerG(p).find(want) == std::string::npos) {
						continue;
					}
					if (ImGui::Selectable(p.c_str())) {
						std::snprintf(r.value, sizeof(r.value), "%s", p.c_str());
						r.op = 1;
					}
					if (ImGui::IsItemHovered()) {
						topicTip(p);
					}
					if (ImGui::BeginPopupContextItem()) {
						tagMenu(p);
						ImGui::EndPopup();
					}
				}
				if (plugins.empty()) {
					ImGui::TextDisabled("%s", tr("(no plugin lists read yet)"));
				}
				ImGui::EndCombo();
			}
			tips::Tip(tr("The plugins of the saves in this folder. Right-click one to set what kind of mod it is."));
			break;
		}
		case 2:
		case 3:
		case 4:
			ImGui::SetNextItemWidth(ui::S(110));
			ImGui::Combo("##op", &r.op, textOps.data(), 2);
			ImGui::SameLine();
			ImGui::SetNextItemWidth(ui::S(240));
			ImGui::InputText("##v", r.value, sizeof(r.value));
			break;
		case 5:
		case 7:
			ImGui::SetNextItemWidth(ui::S(110));
			ImGui::Combo("##op", &r.op, numOps.data(), 4);
			ImGui::SameLine();
			ImGui::SetNextItemWidth(ui::S(70));
			ImGui::InputText("##v", r.value, sizeof(r.value), ImGuiInputTextFlags_CharsDecimal);
			if (r.op == 3) {
				ImGui::SameLine();
				ImGui::TextUnformatted(tr("and"));
				ImGui::SameLine();
				ImGui::SetNextItemWidth(ui::S(70));
				ImGui::InputText("##v2", r.value2, sizeof(r.value2), ImGuiInputTextFlags_CharsDecimal);
			}
			break;
		case 6:
		{
			ImGui::SetNextItemWidth(ui::S(110));
			ImGui::Combo("##op", &r.op, dateOps.data(), 4);
			ImGui::SameLine();
			ImGui::SetNextItemWidth(ui::S(130));
			ImGui::InputTextWithHint("##v", "2026-12-01", r.value, sizeof(r.value));
			const auto today = sfilter::DayText(sfilter::LocalDay(static_cast<std::int64_t>(std::time(nullptr))));
			if (r.op == 3) {
				ImGui::SameLine();
				ImGui::TextUnformatted(tr("and"));
				ImGui::SameLine();
				ImGui::SetNextItemWidth(ui::S(130));
				ImGui::InputTextWithHint("##v2", today.c_str(), r.value2, sizeof(r.value2));
			}
			ImGui::SameLine();
			if (ImGui::SmallButton(tr("today"))) {
				std::snprintf(r.op == 3 && r.value[0] ? r.value2 : r.value, r.op == 3 && r.value[0] ? sizeof(r.value2) : sizeof(r.value), "%s",
					today.c_str());
			}
			tips::Tip(tr("A day as 2026-12-01 (or Dec 1, 2026-12 for a whole month). The save file's date counts."));
			break;
		}
		default:  // game
		{
			ImGui::SetNextItemWidth(ui::S(220));
			const char* cur = tr("(pick a game)");
			for (const auto& [v, label] : kGames) {
				if (std::strcmp(r.value, v) == 0) {
					cur = tr(label);
				}
			}
			if (ImGui::BeginCombo("##game", cur)) {
				for (const auto& [v, label] : kGames) {
					if (ImGui::Selectable(tr(label), std::strcmp(r.value, v) == 0)) {
						std::snprintf(r.value, sizeof(r.value), "%s", v);
					}
				}
				ImGui::EndCombo();
			}
		}
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("x")) {
			remove = static_cast<int>(i);
		}
		tips::Tip(tr("Remove this row."));
		ImGui::PopID();
	}
	if (remove >= 0) {
		g.rows.erase(g.rows.begin() + remove);
	}
	if (ImGui::Button(tr("Add a row"))) {
		g.rows.emplace_back();
	}
	ImGui::SameLine();
	if (ImGui::Button(tr("Start again"))) {
		g.rows.assign(1, Gallery::BuilderRow{});
	}

	// the rows as filter text
	std::string expr;
	for (const auto& r : g.rows) {
		const std::string v = TrimG(r.value), v2 = TrimG(r.value2);
		std::string       term;
		switch (r.field) {
		case 0:
			if (!v.empty()) {
				term = "about:" + v;
			}
			break;
		case 1:
		case 2:
		case 3:
		case 4:
		{
			static const char* names[] = { "", "mod", "name", "place", "file" };
			if (!v.empty()) {
				term = std::string(names[r.field]) + (r.op == 1 ? "=" : ":") + QuoteValue(v);
			}
			break;
		}
		case 5:
		case 7:
		{
			const std::string f = r.field == 5 ? "level" : "missing";
			if (v.empty() || (r.op == 3 && v2.empty())) {
				break;
			}
			term = r.op == 1 ? f + ">" + v : r.op == 2 ? f + "<" + v : r.op == 3 ? f + ":" + v + ".." + v2 : f + "=" + v;
			break;
		}
		case 6:
			if (v.empty() || (r.op == 3 && v2.empty())) {
				break;
			}
			term = r.op == 1 ? "date:<" + QuoteValue(v) : r.op == 2 ? "date:>" + QuoteValue(v) : r.op == 3 ? "date:" + QuoteValue(v + ".." + v2) : "date:" + QuoteValue(v);
			break;
		default:
			if (!v.empty()) {
				term = "game:" + v;
			}
		}
		if (term.empty()) {
			continue;
		}
		if (r.exclude) {
			term = "NOT " + term;
		}
		expr += expr.empty() ? term : (r.join == 1 ? " OR " : " AND ") + term;
	}
	ImGui::Separator();
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(tr("The filter:"));
	ImGui::SameLine();
	if (expr.empty()) {
		ImGui::TextDisabled("%s", tr("(nothing chosen yet)"));
	} else {
		ImGui::TextWrapped("%s", expr.c_str());
		const auto p = sfilter::Parse(expr, sfilter::LocalDay(static_cast<std::int64_t>(std::time(nullptr))));
		if (!p.ok) {
			ImGui::PushStyleColor(ImGuiCol_Text, theme::Bad());
			ImGui::TextWrapped("%s", tr("A value is not right (a date as 2026-12-01, a number for level and missing mods)."));
			ImGui::PopStyleColor();
		}
	}
	ImGui::BeginDisabled(expr.empty() || expr.size() >= sizeof(_galleryFind));
	if (ImGui::Button(tr("Put it in the find box"))) {
		std::snprintf(_galleryFind, sizeof(_galleryFind), "%s", expr.c_str());
	}
	ImGui::SameLine();
	if (ImGui::Button(tr("Put it in and close"))) {
		std::snprintf(_galleryFind, sizeof(_galleryFind), "%s", expr.c_str());
		g.showBuilder = false;
	}
	ImGui::EndDisabled();
	ImGui::End();
}

void App::testGalleryBuilder(bool a_open)
{
	if (_gallery && a_open) {
		_gallery->showBuilder = true;
		_gallery->rows.assign(3, Gallery::BuilderRow{});
		std::snprintf(_gallery->rows[0].value, sizeof(_gallery->rows[0].value), "combat");
		_gallery->rows[1].exclude = 1;
		std::snprintf(_gallery->rows[1].value, sizeof(_gallery->rows[1].value), "lighting");
		_gallery->rows[2].field = 6;
		_gallery->rows[2].op = 3;
		std::snprintf(_gallery->rows[2].value, sizeof(_gallery->rows[2].value), "2026-12-01");
		std::snprintf(_gallery->rows[2].value2, sizeof(_gallery->rows[2].value2), "2026-12-28");
	}
}
