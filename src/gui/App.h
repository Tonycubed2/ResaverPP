// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#pragma once

#include <array>
#include <chrono>
#include "core/Lang.h"
#include "core/CharEffects.h"
#include "core/Transplant.h"
#include "core/TransplantFO4.h"
#include "core/TransplantSF.h"
#include "core/WorkshopFO4.h"
#include "core/Batch.h"
#include "core/ChangeFormData.h"
#include "core/ChangeFormFO4.h"
#include "core/FNVTools.h"
#include "core/CosaveNVSE.h"
#include "core/CrashLog.h"
#include "core/Compare.h"
#include "core/SaveCopy.h"
#include "core/Extras.h"
#include "core/AssetConflicts.h"
#include "core/MergedPatch.h"
#include "core/SaveArchive.h"
#include "core/PropertyEdit.h"
#include "core/PluginEdit.h"
#include "core/LoadOrder.h"
#include "core/ModRemove.h"
#include "core/Orphans.h"
#include "core/Pex.h"
#include "core/PluginDB.h"
#include "core/Quests.h"
#include "core/Report.h"
#include "core/Mods.h"
#include "core/Ops.h"
#include "core/ScriptSources.h"
#include "Live.h"
#include "Ai.h"
#include "core/SkyrimLogs.h"
#include "imgui.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <memory>
#include <thread>
#include <tuple>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

struct ImFont;
struct ScriptDoc;   // AppScripts.cpp
struct CompileJob;  // AppScripts.cpp

struct F4WorldState;  // AppF4World.cpp

class App
{
public:
	enum class Cat
	{
		kOverview,
		kMods,
		kPlugins,
		kChangeForms,
		kStrings,
		kScripts,
		kInstances,
		kReferences,
		kArrays,
		kThreads,
		kMessages,
		kSuspended,
		kUnbinds,
		kQuests,
		kGlobals,  // Starfield: the global data tables
		kCount
	};

	~App();
	void open(const std::filesystem::path& a_path);     // on a worker thread once the window runs (setAsyncOpen), else now
	void openNow(const std::filesystem::path& a_path);  // read it before returning (the AI's open_save, start-up)
	void setAsyncOpen(bool a_on) { _openAsync = a_on; }
	void testShowArchive() { _showArchive = true; }
	void testScriptProperty(const std::string& a_script, const std::string& a_prop) { editScriptProperty(a_script, a_prop); }
	void testEditProperty(const std::string& a_spec, bool a_open = true);  // "Script@formid:property" (screenshots)
	void openAny(const std::filesystem::path& a_path);  // .ess, .pex or ModOrganizer.ini
	void openNewestAtStart();  // with "Open the newest save at start" on: opens it (main.cpp, when no file was given)
	void draw();  // whole UI for one frame
	bool wantsQuit() const { return _quit; }
	bool hasUnsavedChanges() const { return _dirty; }
	void requestQuit();
	// test hook: jump to a category, filter, and focus the first matching row
	void testSelect(int a_cat, const char* a_filter, bool a_analysis);
	void testFixLoadOrder(bool a_write);  // test hook: Fix the order's confirmation (and its button) once the check is done
	std::vector<std::string> testDumpState();  // (tests: AppBackground.cpp)
	void testMasterTree(int a_view, const char* a_filter);  // the Load order check's Master tree (RESAVERPP_TEST_LOTREE)
	void testShortcut(int a_which) { shortcut(static_cast<Sc>(a_which)); }  // (tests: a menu entry / shortcut button)
	void testOpenFromGallery(const std::filesystem::path& a_path) { openFromGallery(a_path); }  // (tests: a save clicked in File > Open)
	void testOpen(const std::string& w)
	{
		if (w == "report") {
			_reportOpen = true;
		} else if (w == "settings") {  // (131) Options > Settings (the text size and font controls)
			_showSettings = true;
		} else if (w == "check") {
			_showCheck = true;
		} else if (w == "batch") {
			_batchOpen = true;
			std::snprintf(_batchBuf, sizeof(_batchBuf), "QuickLootIEMCM\nSKI_Config* @@ only the SkyUI ones\n");
		} else if (w.rfind("lookup", 0) == 0) {
			_showLookup = true;
			if (w.size() > 7) {
				std::snprintf(_lookupBuf, sizeof(_lookupBuf), "%s", w.substr(7).c_str());
				_lookupAuto = true;
			}
		} else if (w == "watch") {
			setWatching(true);
		} else if (w == "pex") {
			if (const char* s = std::getenv("RESAVERPP_TEST_PEX")) {
				openScript(s);
			}
		} else if (w == "arrays") {
			_showArrays = true;
		} else if (w == "leftovers") {
			_showLeftovers = true;
		} else if (w == "history") {
			_showHistory = true;
		} else if (w == "crashlog") {
			_showCrashLog = true;
			_clogLoaded = false;
		} else if (w == "gallery" || w == "gallerylist") {
			_galleryList = w == "gallerylist";
			startOpenDialog();
		} else if (w.rfind("galleryfilter:", 0) == 0 || w.rfind("gallerybuilder:", 0) == 0) {  // (132) the list with this filter typed
			_galleryList = true;
			startOpenDialog();
			std::snprintf(_galleryFind, sizeof(_galleryFind), "%s", w.substr(w.find(':') + 1).c_str());
			testGalleryBuilder(w.rfind("gallerybuilder:", 0) == 0);
		} else if (w == "f4world" || w == "f4cells") {
			_showF4World = true;
			_f4WorldTab = w == "f4cells" ? 1 : 0;
		} else if (w == "livegame") {
			_showLiveGame = true;
		} else if (w == "collect") {
			startCollectLogs();
		} else if (w.rfind("bsa:", 0) == 0) {
			openBsa(w.substr(4));
		} else if (w == "skyrimlogs") {
			openSkyrimLogs();
		} else if (w.rfind("ai:", 0) == 0) {
			_showAi = true;
			if (w.size() > 3) {
				aiSend(w.substr(3));
			} else {
				_aiShowSettings = true;
			}
		} else if (w == "plog") {
			_showPapyrusLog = true;
		} else if (w == "saves") {
			_showSavesMgr = true;
		} else if (w == "merge") {
			_showMerge = true;
		} else if (w == "files") {
			_showAssets = true;
		} else if (w == "actors") {
			_showActors = true;
		} else if (w == "skyfollowers") {
			_showSkyFollowers = true;
		} else if (w == "player") {
			_showPlayer = true;
			_pvLoaded = false;
		} else if (w.rfind("transplantsf:", 0) == 0) {
			// test: Starfield Transplant, the old save read from its file (the good one is the open save)
			_showTransplant = true;
			transplantSFLoad(w.substr(13));
		} else if (w.rfind("transplantf4:", 0) == 0) {
			// test: Fallout 4 Transplant, the old save read from its file (the good one is the open save)
			_showTransplant = true;
			transplantF4Load(w.substr(13));
		} else if (w.rfind("transplant:", 0) == 0) {
			// test: bad save | good save, both read from their files
			const auto bar = w.find('|');
			transplantFromFile(w.substr(11, bar - 11));
			const auto goodPath = bar == std::string::npos ? std::string() : w.substr(bar + 1);
			if (bar == std::string::npos || goodPath.empty()) {
				// bad save only
			} else if (goodPath.size() > 4 && goodPath.substr(goodPath.size() - 4) == ".txt") {
				_tpGood = ess::transplant::ReadSnapshot(goodPath);
			} else {
				auto good = ess::SaveFile::load(goodPath);
				_tpGood = ess::transplant::FromSave(*good, "good");
			}
			_tpDirty = true;
			_showTransplant = true;
			if (const char* after = std::getenv("RESAVERPP_TEST_TPAFTER")) {
				// test: the game's journal after a run, from a snapshot file
				_tpChanges = ess::transplant::Diff(_tpGood, _tpBad);
				_tpDirty = false;
				transplantMissing(ess::transplant::ReadSnapshot(after));
			}
		} else if (w == "settings") {
			_showSettings = true;
		} else if (w == "support") {
			_showSupport = true;
		} else if (w == "log") {
			_showLog = true;
		} else if (w.rfind("script:", 0) == 0) {
			// script:Name[|function|state|instruction]
			std::vector<std::string> f;
			std::string              cur;
			for (char c : w.substr(7) + "|") {
				if (c == '|') {
					f.push_back(cur);
					cur.clear();
				} else {
					cur.push_back(c);
				}
			}
			f.resize(4);
			viewScript(f[0], f[1], f[2], f[3].empty() ? -1 : std::atoi(f[3].c_str()));
		} else if (w == "rowview") {
			_testRowView = true;
		} else if (w.rfind("quest:", 0) == 0) {
			_cat = Cat::kQuests;
			_questShow = 3;
			_questSel = static_cast<std::uint32_t>(std::strtoul(w.substr(6).c_str(), nullptr, 16));
		} else if (w == "orphans") {
			_orphansOpenWhenReady = true;
		} else if (w == "missing") {
			_missingOpenWhenReady = true;
		} else if (w == "compile") {
			_testCompile = true;
		} else if (w == "compilesettings") {
			_showCompileSettings = true;
		}
	}
	void testRemove(const char* a_mod)
	{
		if (!_save) {
			return;
		}
		_removeMod = a_mod;
		_removeOpen = true;
		_removePlan = std::make_unique<ess::modremove::Plan>(ess::modremove::MakePlan(*_save, _removeMod, _sources->empty() ? nullptr : _sources.get(), _removeOpt));
	}

	// script viewer (AppScripts.cpp): opens a script by name, preferring its .psc source; without one it
	// offers to decompile the .pex. a_function/a_state/a_instruction place the cursor (a thread's position).
	void viewScript(const std::string& a_script, const std::string& a_function = {}, const std::string& a_state = {}, int a_instruction = -1);
	void viewScriptFile(const std::filesystem::path& a_path);  // a .psc or .pex file
	ImFont* monoFont = nullptr;  // set by main.cpp: fixed-width font for the editor
	// (131) only the text size and font from resaverpp.ini (font_size=, font_file=, font_index=): main.cpp, before the
	// first font build, so the first frame already has them
	void loadFontSettings();
	// an error the frame loop caught (shown in the error box; the window keeps running)
	void    reportError(const std::string& a_text) { _error = a_text; }
	ImFont* titleFont = nullptr; // set by main.cpp: the big bold font of the start page logo (letters only)

	// set by main.cpp: uploads RGBA pixels, returns an ImTextureID-compatible handle
	std::function<std::uint64_t(const std::uint8_t*, int, int)> uploadTexture;
	std::function<void(std::uint64_t)>                          freeTexture;
	// a line for the start-up log (ReSaverPP-startup.log): what was opened and how long it took, for reports
	std::function<void(const std::string&)>                     startupLog;
	std::string                                                 statusLine() const { return _error.empty() ? _status : _status + tr("  |  error: ") + _error; }

	// Save check (AppCheck.cpp): how likely something is to break the game
	enum class Risk
	{
		kInfo,
		kSafe,
		kCaution,
		kRisky
	};
	struct CheckOption
	{
		std::string           label;
		Risk                  risk = Risk::kSafe;
		std::string           why;  // why it is safe / risky, in plain words
		bool                  enabled = true;
		std::function<void()> act;
	};
	struct CheckItem
	{
		Risk                     level = Risk::kInfo;  // how serious the finding is
		std::string              title, what;
		std::vector<CheckOption> options;
		std::function<void()>    draw;  // more of its own, drawn under `what` (before the options), when set
	};

private:
	std::vector<CheckItem> checkItems();
	std::vector<CheckItem> computeCheckItems();
	struct LoCache
	{
		bool                            known = false, le = false;
		double                          next = 0;
		int                             game = -1;
		std::filesystem::path           file, mo2;
		std::string                     profile;
		std::filesystem::file_time_type time{}, cccTime{};
		ess::loadorder::Active          active;
	};
	mutable LoCache _loCache;  // currentLoadOrder()
	std::shared_ptr<std::vector<CheckItem>> _checkCache;
	const void*                             _checkSave = nullptr;
	std::uint64_t                           _checkGen = UINT64_MAX;
	double                                  _checkNext = 0;
	void                                    invalidateCheck() { _checkNext = 0; }
	Risk                   checkWorst();
	void                   drawSaveCheck();
	void                   clearFloods(const std::set<std::string>& a_keys, std::size_t a_calls);  // Save check: script-call floods
	void                   drawCheckSummary();
	static void            TextWrappedAt(std::uint32_t a_col, const std::string& a_text, float a_x);
	void                   startLiveRefresh();
	bool                   _showCheck = false, _checkOnOpen = true;

	// Save check: ghost actors removed in the running game (helper 15 GHOSTREMOVE), or by hand with the console (AppCheck.cpp)
	struct GhostUi
	{
		const void*                            save = nullptr;  // the save this is for (reset when another opens)
		std::set<std::uint32_t>                unticked;        // ids the user left out
		bool                                   risk = false;    // "I understand the risk"
		bool                                   busy = false, saving = false;
		std::vector<ess::ghost::RemoveResult>  results;
		std::string                            error, savedAs;  // savedAs: the save the helper made afterwards
	};
	GhostUi                _ghostUi;
	void                   drawGhostRemove();
	bool                   ghostHelperReady(std::string& a_why) const;  // connected, helper 15+ for SE/AE/VR, in game
	std::filesystem::path  findSaveNamed(const std::string& a_name) const;  // in the saves folders; "" newest

	// the SKSE / F4SE co-save: each plugin's data, which plugins are no longer installed, PapyrusUtil, cleaning (AppCosave.cpp)
	struct CosaveView;
	std::shared_ptr<CosaveView> _cosaveView;
	bool                        _showCosave = false;
	bool                        _showShipsSF = false;  // Starfield: the ships window (AppStarfield.cpp)
	bool                        _showOutpostsSF = false;  // Starfield: the outposts window (AppStarfield.cpp)
	bool                        _showQuestsSF = false;  // Starfield: the quests window (AppStarfield.cpp)
	CosaveView&                 cosaveView();  // read again when the save or its edits change; the DLL search runs on its own thread
	void                        drawCosave();
	void                        drawCosaveSF();  // Starfield: the .sfse is only kept (AppCosave.cpp)
	void                        cosaveCheck(std::vector<CheckItem>& a_items);  // the Save check line
	void                        cosaveClean(const std::set<std::uint32_t>& a_uids, bool a_papu);
	bool                        cosaveWaitsForMods() const;  // v103: a mods folder is set but not read: installed DLLs cannot be told
	void                        cosaveLoadFrom(const std::filesystem::path& a_path);  // v103: an earlier save's co-save to copy from
	void                        cosaveCopyFrom(const std::set<std::uint32_t>& a_uids);

	// Character effects: paper doll, effects by source, stuck effects (AppCharEffects.cpp, core/CharEffects.h)
	struct CharFxView;
	std::shared_ptr<CharFxView> _cfx;
	bool                        _showCharFx = false;
	CharFxView&                 charFx();  // read again when the save, its edits or the plugin names change
	void                        drawCharEffects();
	void                        charFxCheck(std::vector<CheckItem>& a_items);  // the Save check line
	void                        charFxRemove(const std::vector<std::size_t>& a_effects, const std::string& a_what);
	static std::string          charFxFindingText(const ess::chfx::View& a_v, const ess::chfx::Finding& a_f);
	static const char*          charFxSlotText(ess::chfx::Slot a_slot);  // the doll place, translated
	void                        drawPlayerEquipped();  // AppCharEffects.cpp: the Equipped Items part of Edit player

	// Transplant (AppTransplant.cpp)
	void                   drawTransplant();
	void                   transplantSnapshot(bool a_bad);
	void                   transplantFromFile(const std::filesystem::path& a_path);
	void                   transplantNames(ess::transplant::Snapshot& a_snap, const ess::SaveFile& a_save);
	std::int32_t           completionStageOf(const ess::transplant::Quest& a_q) const;
	void                   transplantStep();
	void                   transplantCheckJournal();
	void                   transplantMissing(const ess::transplant::Snapshot& a_now);  // after a run: which quests of the bad save's journal the game's journal lacks
	void                   transplantOrderQuests(std::vector<std::size_t>& a_run);
	std::string            transplantGroup(const ess::transplant::Change& a_ch) const;
	bool                   _tpMarkRefused = true, _tpWaiting = false;
	struct TpMissing
	{
		std::string name, edid, why;
		bool        completed = false;
		const ess::transplant::Quest* quest = nullptr;  // in _tpBad
		std::string done;  // after "Mark as done": the outcome
	};
	std::vector<TpMissing> _tpMissing;
	bool                   _tpChecking = false, _tpChecked = false;
	double                 _tpWaitStart = 0;  // when the snapshot request was sent (no answer after a while: say so)
	// Transplant for Fallout 4 (AppTransplantF4.cpp): both saves read from their files
	void                   drawTransplantF4();
	void                   transplantF4Load(const std::filesystem::path& a_path);
	std::string            transplantF4Name(const ess::transplant::fo4::Change& a_c) const;
	std::string            transplantF4Group(const ess::transplant::fo4::Change& a_c) const;
	void                   transplantF4StartGame(std::vector<std::size_t> a_run);
	void                   transplantF4PollSave();
	void                   transplantF4Step();
	void                   transplantF4Send(std::size_t a_idx, std::vector<ess::transplant::Record> a_rest, std::string a_said);
	// Starfield (AppTransplantSF.cpp): the old save kept to compare again when the good save or the names change
	void                   drawTransplantSF();
	void                   transplantSFLoad(const std::filesystem::path& a_path);
	void                   transplantSFRead();  // both snapshots and the list again
	ess::transplant::sf::Lookup transplantSFLookup() const;
	void                   transplantSFStartGame(std::vector<std::size_t> a_run);
	void                   transplantSFPollSave();
	void                   transplantSFStep();
	void                   transplantSFSend(std::size_t a_idx, std::vector<ess::transplant::Record> a_rest, std::string a_said);
	std::shared_ptr<ess::SaveFile>            _tsfOldSave;
	ess::transplant::sf::Snapshot             _tsfOld, _tsfGood;
	std::vector<ess::transplant::sf::Change>  _tsfChanges;
	std::map<std::size_t, std::pair<bool, std::string>> _tsfResults;
	std::filesystem::path  _tsfOldPath;
	std::string            _tsfOldError;
	const ess::SaveFile*   _tsfGoodOf = nullptr;
	const void*            _tsfDbOf = nullptr;
	bool                   _tsfDbReady = false;
	std::uint64_t          _tsfGen = UINT64_MAX;
	bool                   _tsfRunning = false, _tsfNeedOrder = false;
	std::vector<std::size_t> _tsfRun;
	std::size_t            _tsfPos = 0;
	std::string            _tsfWaitSave;
	double                 _tsfWaitStart = 0;
	std::int64_t           _tsfWaitSize = -1;
	ess::PluginInfo        _tsfGameOrder;
	std::string            _tsfGameNote;
	char                   _tsfFilter[128] = "";
	ess::transplant::fo4::Snapshot             _tf4Old, _tf4Good;
	std::vector<ess::transplant::fo4::Change>  _tf4Changes;
	std::map<std::size_t, std::pair<bool, std::string>> _tf4Results;  // change -> done, what happened
	std::filesystem::path  _tf4OldPath;
	const ess::SaveFile*   _tf4GoodOf = nullptr;  // the open save the good snapshot was read from
	bool                   _tf4GoodChanged = false, _tf4Dirty = false, _tf4Running = false, _tf4MarkCompleted = true, _tf4NeedOrder = false;
	std::vector<std::size_t> _tf4Run;
	std::size_t            _tf4Pos = 0;
	std::string            _tf4WaitSave;  // the save the game is writing (file name), while waiting for it
	double                 _tf4WaitStart = 0;
	std::int64_t           _tf4WaitSize = -1;
	ess::PluginInfo        _tf4GameOrder;  // the game's load order (from that save)
	std::string            _tf4GameNote;
	char                   _tf4Filter[128] = "";
	// tool windows that can fill the whole ReSaver++ window (AppTransplant.cpp)
	void prepareWindow(const char* a_id, ImVec2 a_defaultFraction);  // before Begin
	void maximizeControl(const char* a_id);                          // right after Begin
	std::map<std::string, std::pair<ImVec2, ImVec2>> _maximized, _restoreRects;
	std::map<std::string, std::pair<ImVec2, ImVec2>> _windowRects;  // v111: each window's last position and size, kept in the settings
	std::set<std::string>                            _windowPlaced;  // windows already given their remembered rect this run
	bool                                             _windowRectsDirty = false;
	struct TpResult
	{
		std::size_t index = 0;
		bool        ok = false;
		std::string why;
	};
	bool                                 _showTransplant = false, _tpDirty = false, _tpRunning = false;
	ess::transplant::Snapshot            _tpBad, _tpGood;
	std::vector<ess::transplant::Change> _tpChanges;
	std::vector<TpResult>                _tpResults;
	std::vector<std::size_t>             _tpRun;
	std::size_t                          _tpPos = 0;
	char                                 _tpFilter[128] = "";

	struct Row
	{
		std::uint64_t key = 0;
		std::string   text;
		std::uint32_t color = 0;  // 0 = default text colour
		std::uint64_t size = 0, mass = 0;  // for sorting
	};

	// ReSaver's filters
	struct Filters
	{
		bool          noParent = false, missingParent = false;           // scripts
		bool          memberless = false, zeroedCanary = false;          // instances
		bool          withScripts = false;                               // instances on changed forms / changed forms with scripts
		bool          longStrings = false;                               // strings
		bool          nullLists = false, cellMinus1 = false, emptyRef = false;  // change forms
		int           parseLevel = 0;                                    // 0 any, 1 fully decoded, 2 partly, 3 not decoded
		std::uint32_t flagMask = 0, flagValue = 0, formFlagMask = 0, formFlagValue = 0;
		char          content[256] = "";
	};
	struct CfFact
	{
		int           parse = 0;
		bool          emptyRef = false, cellMinus1 = false, hasFormFlags = false;
		std::uint32_t formFlags = 0;
		std::size_t   nulls = 0;
	};
	const CfFact& cfFact(const ess::ChangeForm& c);

	// UI pieces
	void drawMenu();
	void drawLogo();  // the start page logo (no save open)
	void drawCategories();
	void drawList();
	void drawDetail();
	void drawOverview();
	void drawAnalysis();
	void drawModals();
	void drawStatus();

	// details per category
	void detailPlugin(std::uint64_t k);
	void detailChangeForm(std::uint64_t k);
	void detailString(std::uint64_t k);
	void detailScript(std::uint64_t k);
	void detailInstance(std::uint64_t k);
	void detailReference(std::uint64_t k);
	void detailArray(std::uint64_t k);
	void detailThread(std::uint64_t k);
	void detailMessage(std::uint64_t k);
	void detailSuspended(std::uint64_t k);
	void detailUnbind(std::uint64_t k);

	// helpers
	void        rebuildRows();
	void        markEdited(const std::string& a_what);
	// "; kept N ..." for an edit that left ActiveMagicEffect instances because their effect is running (details to the log)
	std::string keptNote(const std::vector<ess::ops::KeptInstance>& a_kept);
	void        select(Cat a_cat, std::uint64_t a_key);
	std::string describeVar(const ess::Variable& v) const;
	void        varValueWidget(const ess::Variable& v, const char* a_id);
	void        varsTable(const char* a_id, std::vector<ess::Variable>& a_vars, const std::vector<std::string>& a_names,
		const std::vector<std::string>& a_types = {});
	std::vector<std::string> memberNames(ess::TStr a_script) const;
	std::vector<std::string> memberTypes(ess::TStr a_script) const;  // declared types, same order as memberNames
	std::string formLabel(const ess::RefID& a_id) const;
	std::string instanceLabel(const ess::ScriptInstance& i) const;
	std::string threadLabel(const ess::ActiveScript& a) const;
	void        doSave(const std::filesystem::path& a_path);
	void        startOpenDialog();
	void        startSaveAsDialog();
	void        confirm(const std::string& a_title, const std::string& a_text, std::function<void()> a_action);
	void        deleteSelected();
	void        markChanged(const std::string& a_what);  // edit that keeps the current selection

	// variable editing
	void editPopup();
	void beginEdit(ess::Variable* a_var, const std::string& a_type = {});
	bool formPicker(ess::Variable& a_var);
	// the object (script instance) whose variables a table shows, and the one being edited: lets an edit also go to the plugin
	ess::EID _varsOwner = 0, _editInstance = 0;
	bool     _editIsProperty = false;  // an Auto property (kept in the plugin too), not a script variable
	// after a property is set in the save: also set it in the plugin? (asked, never done on its own)
	struct PluginAsk
	{
		bool                  active = false;
		std::string           script, property, valueName, recordName, plugin, why;  // why: empty when it can be done
		std::filesystem::path path;
		std::uint32_t         recordID = 0, valueID = 0;  // as the plugin writes them
	};
	PluginAsk _pluginAsk;
	void      preparePluginAsk(ess::EID a_instance, const std::string& a_property, std::uint32_t a_value);
	bool      pluginAskPopupBody();  // true when it is done (close the window)
	// from the script window's outline: set a property of that script in the open save
	void editScriptProperty(const std::string& a_script, const std::string& a_property);
	void propertyChooserPopup();
	struct PropTarget
	{
		ess::EID    instance = 0;
		std::size_t var = 0;
	};
	// the object a script window sets properties on: opened from an object (script instance) = that object;
	// opened from the script itself = every object that has it. Lower-case script name -> instance id.
	std::map<std::string, ess::EID> _scriptBinding;
	std::string             scriptTargetLabel(const std::string& a_script);  // "on Barrel02Static [REFR]" / "on all 4608 objects..."
	std::vector<PropTarget> scriptTargets(const std::string& a_script, std::size_t a_var, ess::TStr a_scriptName);
	std::vector<std::uint32_t> _pickerList;    // forms of the picker's type, sorted by name
	std::string                _pickerListType;
	bool                       _pickerDoubleClick = false;  // closes when the mouse button is up (else the release hits the list behind)
	std::vector<PropTarget> _propTargets;      // the objects whose value the chooser offers
	std::vector<PropTarget> _editAllTargets;   // "all of them": the picked form goes to each
	std::string             _propScript, _propName, _propType;
	bool                    _propChooserOpen = false;  // the edit window for an object property; true when it was changed

	// mods view
	void drawModsList();
	void detailMod(std::uint64_t k);
	void ensureMods();
	void scanSources(const std::filesystem::path& a_root);
	void useMo2Ini(const std::filesystem::path& a_ini, const ess::Mo2Instance& a_mo2);  // that instance from now on
	void loadSettings();
	void saveSettings();
	void drawRemoveModModal();
	// mods still in the save but no longer in the load order (AppMissing.cpp)
	void checkMissingPlugins();
	struct MissingInputs
	{
		std::shared_ptr<const ess::ScriptSources> sources;
		bool                                      installKnown = false;
		int                                       game = 0;
		std::filesystem::path                     gameFolder, pluginsTxt;
		std::string                               source, sourceUnknown;
		bool                                      sf = false;  // a Starfield save: its own rules (AppMissing.cpp)
		bool                                      sfMo2 = false;  // (Starfield: pluginsTxt is a Mod Organizer profile's)
		std::vector<std::filesystem::path>        sfDataDirs;
	};
	struct MissingResult;
	MissingInputs missingInputs() const;
	static void   ComputeMissing(const ess::SaveFile& a_save, const MissingInputs& a_in, const std::function<const ess::mods::Table*()>& a_mods,
		  MissingResult& a_out);
	void          applyMissing(MissingResult&& a_result);
	struct ProfileMatch
	{
		bool                             computed = false, tooFew = false, switchTo = false;
		std::optional<ess::Mo2Instance>  setup;  // another Mod Organizer setup won
		std::string                      profile, table;
		double                           best = 0, current = 0;
		std::size_t                      plugins = 0;
	};
	static ProfileMatch ScoreProfiles(const ess::SaveFile& a_save, const ess::Mo2Instance& a_mo2, const std::string& a_profile,
		const std::filesystem::path& a_gameFolder, int a_game);
	// MO2: switch to the profile whose enabled plugins match the open save (true if it switched); a_pre: scored already
	bool matchProfileToSave(const ProfileMatch* a_pre = nullptr);
	void drawMissingBanner();
	// (113) the open save's plugins with an out-of-date worldspace cell index (AppCellIndex.cpp)
	void drawCellIndexBanner();
	struct CellIdxJob
	{
		struct Bad
		{
			std::string           plugin;
			std::filesystem::path path;
			std::size_t           wrong = 0;
			bool                  ok = false;
			std::string           message;  // after Repair cell index
		};
		std::vector<Bad>  bad;
		std::atomic<bool> done{ false };
	};
	std::shared_ptr<CellIdxJob> _cellIdxJob;
	const void*                 _cellIdxFor = nullptr;
	const void*                 _cellIdxSources = nullptr;
	bool                        _cellIdxDismissed = false;
	void drawMissingModal();
	// AppMissing.cpp; a_installed: the mod is still installed (the game then loads it as a newly added mod)
	void replaceWithPlaceholder(const std::string& a_plugin, bool a_installed = false);
	struct MissingMod
	{
		std::string plugin, folder;
		bool        installed = false;  // the file exists (disabled, or in another profile)
		bool        selected = false;
		std::size_t changeForms = 0, scripts = 0, instances = 0, threads = 0;
		bool        planned = false, blocked = false;
		std::string planText;
		std::vector<std::string> renamedTo;  // enabled plugins that look like this one renamed (Mod.esp -> Mod.esl)
	};
	std::vector<MissingMod> _missing;
	bool missingPlugin(const std::string& a_plugin) const  // (124) in the save, not in the load order read
	{
		for (const auto& m : _missing) {
			if (m.plugin.size() == a_plugin.size() &&
				std::equal(m.plugin.begin(), m.plugin.end(), a_plugin.begin(), [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); })) {
				return true;
			}
		}
		return false;
	}
	std::string             _missingSource;  // which load order it was compared with
	bool                    _missingOpen = false, _missingDismissed = false;
	bool                    _installKnown = false, _missingOpenWhenReady = false;  // the mods were scanned: "installed" can be told
	std::vector<std::pair<std::string, std::size_t>> _missingScripts;  // scripts with no file anywhere -> instances + threads
	bool                    _removeMissingScripts = true;
	// scripts the game loaded when it saved but whose file the scan did not find (uninstalled since, or the
	// scan missed it): listed apart, never removed unless the player ticks them
	std::vector<std::pair<std::string, std::size_t>> _unfoundScripts;
	bool                    _removeUnfoundScripts = false;
	// sanity checks: the load order or the mods scan does not match this save (wrong profile, stale
	// plugins.txt, wrong mods folder). Then nothing is ticked and a warning says why.
	bool                    _orderSuspect = false, _scanSuspect = false;
	std::size_t             _sfNotFound = 0;  // Starfield: plugins.txt enables plugins no Data folder has (mods kept elsewhere)
	std::size_t             _activeInSave = 0, _activeFound = 0, _activeChecked = 0;
	std::filesystem::path   _missingFile;
	struct MissingResult
	{
		std::vector<MissingMod>                          missing;
		std::string                                      missingSource;
		std::vector<std::pair<std::string, std::size_t>> missingScripts, unfoundScripts;
		bool                                             removeMissingScripts = true, removeUnfoundScripts = false;
		bool                                             orderSuspect = false, scanSuspect = false, installKnown = false;
		std::size_t                                      activeInSave = 0, activeFound = 0, activeChecked = 0;
		std::filesystem::path                            missingFile;
		std::shared_ptr<const ess::loadorder::StarfieldOrder> sfOrder;  // Starfield: what the game loads
		std::size_t                                      sfNotFound = 0;   // Starfield: plugins.txt enables files no Data folder has
	};

	// Quests page and the live link to the running game (AppQuests.cpp)
	void                                  drawQuestsList();
	void                                  drawQuestDetail();
	void                                  drawLiveStatus();
	void                                  drawRefreshJournal(bool a_compact);
	const std::vector<ess::quests::QuestState>& questStates();
	struct QuestPreview
	{
		bool                                  done = false;
		std::string                           error;
		std::vector<std::pair<std::uint16_t, std::vector<std::string>>> bodies;  // completion stage -> script lines
	};
	const QuestPreview&                   questPreview(std::uint32_t a_formID);
	void                                  liveQuest(std::uint32_t a_formID);  // asks the game for the quest's live state
	// a_what is shown in the status bar; a_gameWhat (English) goes into the in-game notification (a_what when empty)
	void                                  liveSetStage(std::uint32_t a_formID, std::uint16_t a_stage, const std::string& a_what,
		                                      std::function<void(bool)> a_then = {}, const std::string& a_gameWhat = {});
	// earlier quests of a quest line: quests whose journal names this one as the next quest, or whose
	// completion stage script starts it / sets its stage; followed back, oldest first, not yet completed
	struct ChainItem
	{
		std::uint32_t formID = 0;
		std::uint16_t stage = 0;  // its completion stage
		std::string   name;
		bool          tick = true;
		bool          alternative = false;  // one of several quests that lead here (e.g. two factions): not ticked
		bool          done = false;          // completed in this save
	};
	std::vector<ChainItem>&               questChain(std::uint32_t a_formID);
	void                                  runChain();  // completes _chainRun one after the other
	std::map<std::uint32_t, std::vector<ChainItem>> _chains;
	std::vector<ChainItem>                _chainPending;           // shown while the scripts are still being read (not cached)
	bool                                  _previewPending = false;  // a preview was asked for before the scripts could be read
	QuestPreview                          _previewTmp;
	void                                  drawQuestNotifyChoice();
	void                                  liveComplete(std::uint32_t a_formID, const std::string& a_name);
	void                                  liveStop(std::uint32_t a_formID, const std::string& a_name);   // helper 11: Quest.Stop
	// several quests one after another (helper 11); a_done counts the answers, the summary goes to the status line at the end
	struct QuestStopBatch
	{
		std::vector<std::pair<std::uint32_t, std::string>> list;
		std::size_t                                        next = 0, stopped = 0, busy = 0;
		std::vector<std::string>                           failed;
	};
	void                                  liveStopBatch(std::shared_ptr<QuestStopBatch> a_batch);
	void                                  liveReset(std::uint32_t a_formID, const std::string& a_name);  // helper 11: Quest.Reset
	bool                                  helperAtLeast(int a_version) const;
	bool                                  liveFO4() const;
	bool                                  liveSF() const;   // the running game is Starfield (its helper: quests and the rescue set)
	void                                  liveQuestSF(const std::string& a_command, std::uint32_t a_formID, int a_stage);  // (AppStarfield.cpp)
	void                                  drawCharEffectsSF();  // Starfield: the player's active effects (AppStarfield.cpp)
	struct SfFxCache
	{
		const void*                  save = nullptr;
		std::size_t                  gen = SIZE_MAX;
		const void*                  db = nullptr;
		ess::SfActiveEffects         fx;
		std::set<std::uint32_t>      carried;  // the player's inventory items (base forms)
		std::vector<char>            tick;
		std::vector<int>             group;    // per effect (SfFxGroup)
	} _sfFx;
	int                                   sfMagicKind(std::uint32_t a_formID) const;  // 1 magic item, 0 not, -1 not known
	static constexpr int                  kSfHelperMin = 5;  // the first Starfield helper that knows when a save is loaded
	bool                                  sfHelperReady(int a_version, std::string& a_why) const;  // Starfield helper a_version+, in game
	void                                  liveMoveToSF(std::uint32_t a_formID, const std::string& a_name);  // helper 2 MOVETO
	void                                  liveFleetSF(const std::string& a_sub, std::uint32_t a_ship = 0);  // helper 4 FLEET LIST / SYNC / REMOVE
	void                                  drawOutfitSF();  // Find NPCs > Outfit...: the game's setoutfit (helper 3)
	bool                                  _showOutfitSF = false;
	std::uint32_t                         _outfitActor = 0, _outfitPick = 0;
	std::string                           _outfitName, _outfitResult;
	char                                  _outfitFind[128] = "";
	std::string                           _liveQuestSFResult;
	int                                   _liveQuestSFStage = 0;  // the running game is Fallout 4 (its helper: the rescue set only)
	std::vector<ChainItem>                _chainRun;
	std::size_t                           _chainPos = 0;
	std::string                           liveNotifyMode() const;
	LiveLink                              _live;
	bool                                  _liveEnabled = true;
	int                                   _liveNotify = 0;  // 0 notification, 1 message box, 2 none
	int                                   _compileLogsKeep = 20;  // compile logs kept in "Compile logs" (0: only PapyrusCompileLog.txt)
	std::vector<ess::quests::QuestState>  _questStates;
	std::uint64_t                         _questGen = UINT64_MAX;
	char                                  _questFilter[128] = "";
	int                                   _questShow = 0;  // 0 in the journal, 1 running, 2 completed, 3 all
	std::uint32_t                         _questSel = 0;
	std::set<std::uint32_t>               _questPicks;      // ticked in the list (Stop selected)
	bool                                  _questBatchRunning = false;
	std::map<std::uint32_t, QuestPreview> _questPreviews;
	struct LiveQuest
	{
		bool        valid = false;
		std::string error, editorID;
		int         stage = 0;
		bool        running = false, completed = false;
	};
	std::map<std::uint32_t, LiveQuest>    _liveQuests;
	int                                   _setStageIdx = 0;
	struct LiveRefresh
	{
		bool        running = false;
		std::size_t done = 0, total = 0;
		double      nextPoll = 0;
	} _liveRefresh;
	int                                   _liveAutoRefresh = -1;  // helper's bRefreshJournalOnLoad: -1 unknown, 0, 1
	bool                                  _liveOptionAsked = false;

	// enchanted / charged items in inventories, per mod, with a fix for ones that cannot be recharged (AppCharges.cpp)
	void                               drawModCharged(const std::string& a_plugin);
	const std::vector<ess::cf::ChargedItem>& chargedItems();
	std::vector<ess::cf::ChargedItem>  _charged;
	std::uint64_t                      _chargedGen = UINT64_MAX, _editGen = 0;
	// actors saved with a path follower waiting for an idle it no longer has (they crash the load)
	const std::vector<ess::cf::StuckPathIdle>& stuckPathIdles();
	std::vector<ess::cf::StuckPathIdle>        _stuckPath;  // the finished result
	std::uint64_t                              _stuckPathGen = UINT64_MAX;
	std::size_t                                _stuckPathNext = 0, _stuckPathTotal = 0;  // progress: actors read / to read
	struct PathJob;
	std::shared_ptr<PathJob>                   _pathJob;
	bool                                       _pathJobPending = false;  // to start once the mods scan and names are done  // the check's own thread (AppCharges.cpp)
	bool                                       _stuckPathDone = false;
	double                                     _stuckPathMs = 0;
	std::size_t                                _stuckPathActors = 0, _stuckPathSpawned = 0;  // actors read / of them made during play (FF)
	void stopPathJob();
	void pollPathIdles();  // runs the path idle check on its own thread (decoding every actor froze big saves for a minute)
	int                                _chargeFixValue = 3000;
	bool                               _readOnly = false;  // the open save has structural problems: it is never written

	// Clean > Remove instances on missing spawned objects, grouped by mod (AppOrphans.cpp)
	void                             buildOrphans();
	void                             openOrphans();
	void                             drawOrphansModal();
	std::vector<ess::orphans::Group> _orphans;
	std::vector<char>                _orphanSel;
	bool                             _orphansOpen = false, _orphansOpenWhenReady = false, _orphansKeepHeld = true, _orphansBuiltScanning = false;

	// plugin names, lookup, change forms, clean tools, compare, report, watcher (AppTools.cpp)
	std::string formText(std::uint32_t a_formID) const;
	std::string repeatText(const std::string& a_why) const;  // quests::QuestRepeats' reason, translated (AppQuests.cpp)
	std::string gameLanguage() const;
	void        startNames(bool a_force = false);
	void        pollNames();
	bool        namesLoading() const;
	void        drawLookup();
	void        drawPlayer();
	void        drawPlayerFO4();  // AppPlayerFO4.cpp
	// Fallout New Vegas (AppFNV.cpp): Edit player (caps, level, experience, S.P.E.C.I.A.L., skills, perks, followers) and the
	// .nvse co-save
	void        drawPlayerFNV();
	void        drawCosaveNVSE();
	ess::fnv::Player _fnvPlayer;
	int         _fnvSpecialEdit[7]{}, _fnvCapsEdit = 0, _fnvLevelEdit = 1;
	float       _fnvAVEdit[77]{};
	// (124) perks, inventory and active effects edits
	std::map<std::uint32_t, int> _fnvPerkEdit, _fnvItemEdit;
	char        _fnvAddPerk[16]{}, _fnvAddItem[16]{};
	int         _fnvAddPerkRank = 1, _fnvAddItemCount = 1;
	std::set<std::size_t> _fnvEffectPick;
	bool        _fnvFocusEffects = false;
	void        drawBatchFNV();  // (124) Batch Clean for New Vegas (AppTools.cpp)
	void        drawQuestActionsFNV(const ess::quests::QuestState& a_q);  // (125) New Vegas quests in the running game (AppQuests.cpp)
	int         _nvStageEdit = 0;  // Character effects opened the Edit player window
	std::vector<char> _nvseRemove;
	const void* _nvseFor = nullptr;
	// Fallout 4 settlements: build budget, its reset, the Save check's settlement findings (AppF4Settlements.cpp)
	struct WsState;
	std::shared_ptr<WsState> _ws;
	bool        _showSettlements = false;
	void        drawSettlementsF4();
	bool        settlementsPoll();  // true while nothing is read yet
	void        settlementCheckItems(std::vector<CheckItem>& a_items);
	std::string settlementName(const ess::fo4ws::Settlement& a_s) const;
	// Fallout 4: dropped / created items in the world and reset an area (AppF4World.cpp)
	void                               drawF4World();
	bool                               _showF4World = false;
	int                                _f4WorldTab = 0;  // 0 items, 1 areas (test hook "f4cells")
	std::shared_ptr<F4WorldState>      _f4World;
	std::size_t                        f4WorldRemovable();  // Save check: removable dropped items (cached per edit)  // AppPlayerFO4.cpp
	// Main screen shortcuts: the Clean and Tools menu entries as buttons under the overview (AppHome.cpp)
	enum class Sc
	{
		kRemoveUnattached, kRemoveUndefined, kTerminateUndefined, kMissingMods, kOrphans,
		kMcm, kHavok, kPurify, kBatch, kPurge,
		kPlayer, kActors, kTransplant, kLookup,
		kMods, kQuests, kCompare, kReport, kAnalysis, kArrays, kOpenPex,
		kLeftovers, kHistory, kPapyrusLog, kSavesMgr, kMerge, kFileConflicts, kCrashLog, kSkyrimLogs, kAskAi, kBsa, kCollectLogs,
		kLiveGame, kGather,
		kBloat, kLoadOrderCheck,  // AppF4Bloat.cpp
		kCosave,                  // AppCosave.cpp
		kCharEffects,             // AppCharEffects.cpp
		kInventorySF, kShipsSF,   // Starfield: the player's inventory, the ships window (AppStarfield.cpp)
		kOutpostsSF               // Starfield: the outposts window (AppStarfield.cpp)
	};
	void        shortcut(Sc a_which);  // what the menu entry or the button does
	// a Fallout 4 save is open: the tools built on Skyrim's data (its change forms, plugins, mods, logs) are off
	bool        fo4() const { return _save && _save->isFO4(); }
	std::string namesStatusSF() const;  // Starfield: what the plugin names reading has done (AppStarfield.cpp)
	void        openMissingSF();        // Starfield: Mods no longer installed
	bool        sf() const { return _save && _save->isSF(); }
	bool        fnv() const { return _save && _save->isFNV(); }  // a Fallout New Vegas save is open (no Papyrus; its change forms are not decoded)
	bool        logsSf() const { return _save ? _save->isSF() : sfGame(); }  // the logs read are Starfield's  // a Starfield save: its own views (AppStarfield.cpp), the rest hidden
	bool        sfPapyrus() const;                             // ... and its script data is read
	std::string sfBaseName(std::uint32_t a_formID, const ess::ChangeForm& a_cf) const;  // (AppStarfield.cpp)
	void        drawAddItemSF(const ess::RefID& a_ref);  // (AppStarfield.cpp)
	void        drawShipsSF();                           // (AppStarfield.cpp)
	void        drawShipEditMenuSF(const ess::RefID& a_ref, const std::string& a_name, std::uint32_t a_fid, int a_fleet, bool a_inAlias, bool a_inList, const ess::SfShipOwner& a_owner);
	void        drawOutpostsSF();                        // (AppStarfield.cpp)
	void        drawQuestsSF();                          // (AppStarfield.cpp)
	void        drawPlayerLevelSF();                     // (AppStarfield.cpp)
	void        drawActorValuesSF(const ess::RefID& a_ref);  // (AppStarfield.cpp)
	static bool SfAllowed(Sc a_which, bool a_papyrus);         // the shortcuts that work on a Starfield save
	static const char* SfNotYet(Sc a_which);                   // why one does not (yet): the tip of its greyed-out button
	bool        sfOk(Sc a_which) const { return fnv() ? FnvAllowed(a_which) : (!sf() || SfAllowed(a_which, sfPapyrus())); }  // a menu entry / button is on
	static bool FnvAllowed(Sc a_which);  // the shortcuts that work on a Fallout New Vegas save (AppHome.cpp)
	static constexpr const char* kFnvNotYet = N_("Not for Fallout New Vegas saves yet: this tool reads Skyrim's or Fallout 4's own data.");
	void        drawCategoriesSF();
	void        drawOverviewSF();
	void        rebuildRowsSF(const std::function<void(std::uint64_t, std::string, std::uint32_t, bool, std::uint64_t, std::uint64_t)>& a_add);
	void        detailPluginSF(std::uint64_t k);
	void        detailChangeFormSF(std::uint64_t k);
	void        detailGlobalSF(std::uint64_t k);
	std::vector<CheckItem> computeCheckItemsSF();  // before its script data is read
	std::vector<CheckItem> computeCheckItemsFNV(); // Fallout New Vegas (AppCheck.cpp)
	void                   checkItemsSF(std::vector<CheckItem>& a_items);  // Starfield-only items (AppStarfield.cpp)
	const std::vector<ess::ops::SfTypeMismatch>& sfTypeMismatches();  // cached per save, edit and names
	std::vector<ess::ops::SfTypeMismatch> _sfMismatch;
	const void*            _sfMismatchSave = nullptr;
	const void*            _sfMismatchDb = nullptr;
	std::uint64_t          _sfMismatchGen = ~0ull;
	static bool SkyrimOnly(Sc a_which);
	static constexpr const char* kSkyrimOnlyTip = N_("Skyrim saves only for now: this tool reads Skyrim's own data.");
	void        drawHome();            // the shortcut buttons
	bool        anyToolOpen() const;
	void        goHome();              // "Main menu": close the tools, back to the overview with its shortcuts
	bool        _homePanel = true;
	void        drawActors();
	// Skyrim followers, beast form, quests between stages (AppSkyFollowers.cpp)
	struct SkyFollowersView;
	std::shared_ptr<SkyFollowersView> _skyf;
	bool        _showSkyFollowers = false;
	void        drawSkyFollowers();
	void        skyfRefresh();
	void        skyfCheckItems(std::vector<CheckItem>& a_items);
	void        skyfInGame(std::uint32_t a_formID, std::function<void(std::uint32_t)> a_then);
	void        skyfAsk(std::vector<std::string> a_command, const std::string& a_what);
	void        skyfDismissInGame();
	// leftover items, save history, Papyrus log, saves folder (AppExtras.cpp)
	void        drawLeftovers();
	void        drawMergedPatch();
	void        drawFileConflicts();
	void        drawHistory();
	void        drawPapyrusLog();
	void        drawCrashLog();
	void        drawCrashLogSF();  // a Starfield (Trainwreck) crash log: no form IDs, so where and what instead (AppExtras.cpp)
	std::vector<std::filesystem::path> crashLogFolders();
	std::filesystem::path newestCrashLog(std::filesystem::file_time_type* a_time = nullptr);
	// Save check: the newest crash log, when it is newer than this save and names a spawned or leveled actor of it
	struct CrashCheck
	{
		std::filesystem::path               file;
		std::string                         time;
		std::vector<ess::crashlog::Finding> suspects;  // one per actor
	};
	const CrashCheck& crashCheck();
	CrashCheck            _crashCheck;
	const void*           _crashCheckSave = nullptr;
	std::uint64_t         _crashCheckGen = UINT64_MAX;
	// leveled actors' rebuilt base NPCs (not in the save; crash logs name them), read once per save and edit
	const std::vector<ess::crashlog::LeveledBase>& leveledBases();
	// for a form ID the save has no change form for: the hint line and the actor it means (0 if none)
	std::pair<std::string, std::uint32_t> missingFormHint(std::uint32_t a_formID);
	void        drawSavesManager();
	void        recordHistory(const ess::extras::SaveStat* a_stat = nullptr);  // adds the open save's numbers (worked out already: a_stat) to the history file
	ess::loadorder::Active currentLoadOrder() const;
	struct LeftoverGroup
	{
		std::string plugin, reason;
		bool        selected = true;
		std::map<std::uint32_t, std::vector<std::uint32_t>> items;  // item form id -> holders (change form RefIDs, raw)
		std::size_t entries = 0;
	};
	bool                       _showLeftovers = false, _leftoversDirty = true;
	std::vector<LeftoverGroup> _leftovers;
	std::string                _leftoversNote;
	bool                       _showHistory = false, _historyLoaded = false;
	std::vector<ess::extras::SaveStat> _history;
	std::string                _historyChar;
	std::thread                _historyThread;
	std::atomic<bool>          _historyBusy{ false }, _historyCancel{ false };
	std::atomic<std::size_t>   _historyDone{ 0 }, _historyTotal{ 0 };
	std::mutex                 _historyMutex;
	std::vector<ess::extras::SaveStat> _historyIncoming;
	bool                       _showCrashLog = false, _clogLoaded = false;
	ess::crashlog::Log         _clog;
	// Starfield crash log: function names looked up in the mods' .pdb files (Symbols.h), by frame; for _clogSymsFor
	std::map<std::size_t, std::string> _clogSyms;
	std::filesystem::path              _clogSymsFor;
	std::vector<ess::crashlog::Finding> _clogFindings;
	const void*                _clogSave = nullptr;
	std::uint64_t              _clogGen = UINT64_MAX;
	std::vector<ess::crashlog::LeveledBase> _leveledBases;
	const void*                _leveledSave = nullptr;
	std::uint64_t              _leveledGen = UINT64_MAX;
	bool                       _showPapyrusLog = false, _plogLoaded = false;
	ess::extras::LogSummary    _plog;
	int                        _plogOpen = -1;
	bool                       _showSavesMgr = false, _savesLoaded = false;
	std::vector<ess::extras::SaveInfo> _saves;
	std::vector<char>          _saveSel;
	int                        _keepNewest = 5;
	std::string                _savesCharFilter;
	// merged patch
	bool                                   _showMerge = false;
	// File > Restore an archived save
	struct ArchiveShot
	{
		std::uint64_t tex = 0;
		int           w = 0, h = 0;
	};
	bool                                   _showArchive = false, _archiveLoaded = false;
	std::vector<ess::archive::Entry>       _archive;
	std::vector<ArchiveShot>               _archiveShots;
	int                                    _archiveSel = 0;
	std::string                            _archiveMsg, _archiveNote;
	std::filesystem::path                  archiveFolder() const;
	void                                   loadArchive();
	void                                   freeArchiveShots();
	void                                   archiveBeforeWrite(const std::filesystem::path& a_target);
	void                                   drawArchive();
	void                                   drawArchiveButtons(const ess::archive::Entry& a_entry);
	std::thread                            _mergeThread;
	std::unique_ptr<ess::merge::Progress>  _mergeProgress;
	std::unique_ptr<ess::merge::Result>    _mergeResult, _mergeIncoming;
	std::atomic<bool>                      _mergeBusy{ false };
	std::string                            _mergeSaved;  // where the last patch was written
	std::size_t                            _mergeLoadOrder = 0;
	bool                                   _mergeWaitScan = false;  // build once the mods scan is done
	bool                                   _mergeOff[static_cast<int>(ess::merge::Category::kCount)] = {};  // kinds the player turned off
	bool                                   _mergeOptionsChanged = false;  // since the last build
	// file conflicts (loose files and BSAs)
	bool                                   _showAssets = false;
	std::thread                            _assetsThread;
	std::unique_ptr<ess::assets::Progress> _assetsProgress;
	std::unique_ptr<ess::assets::Result>   _assetsResult, _assetsIncoming;
	std::atomic<bool>                      _assetsBusy{ false };
	char                                   _assetsFilter[128] = "";
	bool                                   _assetsScriptsOnly = false, _assetsHideGame = true;
	void        drawCfNode(const ess::cf::Node& n, int a_depth, int a_index);
	void        detailChangeFormDecoded(const ess::ChangeForm& c);
	void        actorFixes(const ess::ChangeForm& c, const ess::cf::Decoded& d);
	void        resetHavok();
	void        detailChangeFormFO4(const ess::ChangeForm& c);
	void        purifyFormLists();
	void        drawBatchModal();
	void        compareWith(const std::filesystem::path& a_other);
	void        drawCompare();
	void        drawCompareCopy();      // AppSaveCopy.cpp: the "Copy between saves" tab
	void        buildCompareCopy();     // (re)reads both saves' misc stats, globals and change forms for it
	void        applyCompareCopy();
	void        drawMiscStats();        // AppSaveCopy.cpp: the Misc Stats part of Edit player
	void        drawReportModal();
	void        writeReport(const std::filesystem::path& a_path);
	std::vector<std::filesystem::path> watchFolders() const;
	void        setWatching(bool a_on);
	void        pollWatch();

	// AppMore.cpp
	bool                  drawFiltersButton();
	void                  pluginActions(const std::set<std::string>& a_plugins);
	std::set<std::string> selectedPlugins() const;
	// what a plugin's buttons would delete, listed under them (grouped, collapsible, click to open)
	void pluginContents(const std::set<std::string>& a_plugins);
	struct PluginContents
	{
		struct Row
		{
			std::uint64_t key = 0;
			std::string   text;   // first column (form ID / thread)
			std::string   right;  // second column (size), right-aligned
			std::string   rest;   // the rest (name, "on" form)
		};
		using Groups = std::vector<std::pair<std::string, std::vector<Row>>>;
		std::set<std::string> plugins;
		std::uint64_t         gen = UINT64_MAX;
		const void*           save = nullptr;
		Groups                forms, instances;  // by change form type / by script
		std::vector<Row>      threads;
		std::size_t           nForms = 0, nInstances = 0;
	};
	PluginContents _plContents;

	// actor change form fixes: which extra data entries can be removed (tried on a copy), cached per form
	std::string       _actorFixKey;
	std::vector<char> _actorExtraOk;
	void                  exportPluginList();
	void                  arrayEditor(ess::ArrayInfo& a);
	void                  drawArraysAnalysis();
	void                  logStatus();
	void                  drawLog();
	void                  drawSettings();
	void                  drawSupport();
	void                  openScript(const std::filesystem::path& a_path);
	// script viewer (AppScripts.cpp)
	void scriptItem(const std::string& a_script, const std::string& a_function = {}, const std::string& a_state = {}, int a_instruction = -1);  // after an item: double-click opens the script
	void drawScriptViewer();
	void viewRowScript(std::uint64_t a_key);  // double-click on a row of the current list
	void drawDoc(ScriptDoc& d);
	void drawDecompilePrompt();
	void drawCompileSettings();
	void openDoc(const std::string& a_script, const std::filesystem::path& a_psc, bool a_decompile, const std::string& a_function, const std::string& a_state,
		int a_instruction, const std::filesystem::path& a_pexFile = {});
	void placeCursor(ScriptDoc& d, const std::string& a_function, const std::string& a_state, int a_instruction);
	bool saveDoc(ScriptDoc& d, bool a_saveAs);
	void startCompile(ScriptDoc& d);
	void drawCompileResults();
	std::weak_ptr<ScriptDoc> _compileResultsDoc;
	bool                     _showCompileResults = false, _compileResultsFocus = false;
	void pollCompile();
	void stopScriptJobs();
	bool scriptJobsBusy() const;  // a compile is running
	std::filesystem::path gameFolder() const;
	std::filesystem::path compilerPath() const;
	std::filesystem::path compileOutputFolder(const ScriptDoc& d) const;
	bool ensureSourcesScanned();
	// interface language (Options > Language, language= in the ini): applied at once
	void                                setLanguage(const std::string& a_code);
	const std::vector<i18n::Language>& languages(bool a_rescan = false);
	void                                drawLanguageMenu();
	std::vector<i18n::Language>         _languages;
	void drawFontControls();  // (131) Options > Text size and font, and the same in Settings
	int  _fontSizeEdit = 0;   // the slider's value while it is dragged (applied when let go)
	char _fontFilter[64] = {};
	void setTheme(int a_kind);  // 0 light, 1 grey, 2 dark  // false while the mods are being scanned (in the background)
	void pollScan();
	// progress of the background work (scan of the mods, then plugin names) as a bar; false if idle.
	// a_width 0: the rest of the line.
	bool drawBackgroundProgress(float a_width);
	bool scanning() const { return _scanThread.joinable(); }
	void autoDetectPaths(bool a_force);
	bool adoptMo2FromSave(const std::filesystem::path& a_save);
	std::optional<ess::Mo2Instance> _mo2FromSave;  // v100: the setup found from a save's folder (may have no ModOrganizer.ini there)  // v99: a save in <MO2>\profiles\<name>\saves (AppScripts.cpp)  // Mod Organizer, game folder (AppScripts.cpp)
	std::filesystem::path savesFolder() const;  // where File > Open starts: the chosen saves folder, the last one used, or the one with the newest save
	void fixMcmJam();
	void killThreads(const std::set<ess::ThreadID>& a_threads, const std::set<ess::EID>& a_instances, const std::string& a_what, bool a_terminateOnly);

	// ---- AI and logs > Collect all logs (AppCollect.cpp) ------------------------------------------
	struct CollectJob;
	std::shared_ptr<CollectJob> _collectJob;
	bool                        _showCollect = false;
	void                        startCollectLogs();
	// Collect all logs, step 1 (Skyrim SE / AE / VR with ReSaverHelper 19+ and a save loaded): the helper's REPORT, the Snapshot
	// mod's game-state report; then collectZip() with it (or with why there is none)
	bool                        _collectAsking = false;
	double                      _collectAskStart = 0;
	void                        collectZip(const std::filesystem::path& a_report, const std::string& a_reportNote);
	void                        drawCollectLogs();

	// ---- Work on the running game, no save needed (AppLiveGame.cpp) ------------------------------
	bool        _showLiveGame = false;
	std::string _liveGameResult;        // what the last action did
	bool        _liveGameResultOk = true;
	bool        _liveGameBusy = false;
	int         _rescueHotkey = -1;     // the helper's bRescueHotkey (-1: not read yet)
	int         _rescueSeconds = 8;     // iRescueHoldSeconds
	bool        _rescueOptsAsked = false;
	void        drawLiveGame();
	void        liveGameAction(const std::string& a_command, const std::string& a_what, const std::string& a_ids = {});  // GATHER, CONTROLS, SAVEGAME, RESCUE
	struct LiveFollower
	{
		std::string id, key, name, why, where;  // runtime id, Plugin.esp:localid
		bool        bring = true, wasSkipped = false;
	};
	std::vector<LiveFollower> _liveFollowers;
	bool                      _liveFollowersShown = false, _liveFollowersRemember = true;
	bool                      _liveFollowersGoto = false;  // (126) the list is for "Take me to a follower", not Gather
	std::string               _gatherSkipRaw;  // the helper's sGatherSkip
	void                      liveListFollowers();  // Gather followers: the list to pick from (helper 12.2), else gathers at once
	// Starfield: the followers in the open save (in CurrentFollowerFaction), each with its actor in the world; "" or why not
	std::string               followersSF(std::vector<LiveFollower>& a_out) const;
	std::string               _sfGatherNames;  // (the names sent with the last Starfield GATHER)

	// ---- File > Unpack a BSA archive (AppBsa.cpp) ------------------------------------------------
	struct BsaView;
	std::shared_ptr<BsaView> _bsaView;
	bool                     _showBsa = false;
	void                     openBsa(const std::filesystem::path& a_path);
	void                     drawBsa();

	// ---- File > Open: the saves as pictures or a list (AppGallery.cpp) ---------------------------
	struct Gallery;
	std::shared_ptr<Gallery> _gallery;
	bool                     _showGallery = false, _galleryList = false;
	std::string              _galleryCharacter;
	char                     _galleryFind[1024] = "";  // (132) the smart filter (core/SaveFilter.h): longer expressions
	void loadGallery(std::filesystem::path a_folder);  // by value: Refresh passes the current gallery's own folder, which freeGallery destroys
	void                     freeGallery();
	void                     drawGallery();
	// (132) the smart filter of the gallery: the load order its Missing column checks, the mod topics (about:combat), the
	// visual filter builder and Ask AI (AppGallery.cpp)
	void                     galleryLoadOrder();
	void                     galleryEnsureTopics();
	void                     drawGalleryBuilder();
	void                     drawGalleryFilterRow();
	void                     testGalleryBuilder(bool a_open);
	std::optional<ess::Mo2Instance> galleryMo2(std::string& a_profile) const;
	void                     openWithFileDialog();
	void                     openFromGallery(const std::filesystem::path& a_path);

	// ---- AI chat and Skyrim logs (AppAi.cpp) ---------------------------------------------------
	void drawAiChat();
	void drawAiSettings();
	void drawSkyrimLogs();
	void openSkyrimLogs();
	void startLogAnalysis();
	void pollAi();
	void shareAiSettings();   // v87: hands the AI settings to ReSaverHelper 23+ for its F1 page "Ask the AI"
	void loadAiSetting(const std::string& a_line);
	void saveAiSettings(std::ostream& a_out);
	void aiSetup();
	void aiSend(const std::string& a_text);
	std::string aiSystemPrompt();
	std::string aiTool(const ai::ToolCall& a_call, std::string& a_shown, bool& a_error);  // on the chat's thread
	std::vector<std::filesystem::path> myGamesFolders() const;
	std::vector<ess::logs::LogFile>    findSkyrimLogs() const;
	ai::Chat                           _ai;
	std::string                        _aiSharedSig;  // what was last handed to the helper (cleared on disconnect)
	std::string                        _aiSeenSig;
	std::chrono::steady_clock::time_point _aiSeenAt{};
	bool                               _aiReady = false, _showAi = false, _aiShowSettings = false, _aiFocusInput = false;
	char                               _aiInput[16384] = "";
	std::size_t                        _aiSeenRevision = 0;
	struct AiModels;
	std::shared_ptr<AiModels>          _aiModels;
	bool                               _showSkyrimLogs = false;
	struct LogsJob;
	std::shared_ptr<LogsJob>           _logsJob;
	int                                _logsDays = 7;
	bool                               _logsPlugins = true;

	std::unique_ptr<ess::SaveFile> _save;
	std::unique_ptr<ess::ops::Report> _report;
	std::filesystem::path          _path;
	std::string                    _status = N_("Open a Skyrim or Fallout 4 save (File > Open, or drop a .ess or .fos onto this window).");
	bool                           _dirty = false;
	bool                           _quit = false;
	bool                           _quitPending = false;

	Cat                     _cat = Cat::kOverview;
	char                    _filter[256] = "";
	std::string             _lastFilter;
	Cat                     _rowsCat = Cat::kCount;
	bool                    _rowsDirty = true;
	bool                    _onlyFlagged = false;
	Filters                 _filters;
	std::string             _pluginFilter;  // ReSaver "Set filter for this plugin"
	int                     _sortMode = 1;   // 0 none (save order), 1 alphabetical, 2 size, 3 mass
	std::unordered_map<std::uint32_t, CfFact> _cfFacts;
	std::vector<Row>        _rows;
	std::set<std::uint64_t> _selected;
	std::optional<std::uint64_t> _focus;
	std::optional<std::size_t>   _anchor;  // shift-click anchor (row index)
	bool                    _scrollToFocus = false;
	bool                    _focusFirstRow = false;

	std::uint64_t _shotTex = 0;
	int           _shotW = 0, _shotH = 0;

	bool _showAnalysis = false;
	// Save bloat by mod and the load order check (AppF4Bloat.cpp); their state lives in that file
	struct BloatState;
	std::shared_ptr<BloatState> _bloatState;
	BloatState&                 bloatState();
	void                        bloatReport(bool a_allowHere);  // the open save's report: started, collected, or (edited save) made here
	std::shared_ptr<ess::ScriptSources> bloatSources();
	bool                        _showBloat = false, _showLoCheck = false;
	void                        drawBloat();
	void                        drawLoadOrderCheck();
	void                        drawLoadOrderFix();  // Fix the order: plan, confirmation, result (AppF4Bloat.cpp)
	void                        drawMasterTree();    // the Load order check's Master tree tab (AppF4Bloat.cpp)
	void                        bloatCheckItems(std::vector<CheckItem>& a_items);  // the Save check's findings of both
	bool _showAbout = false;

	// modal state
	bool                  _openPathPopup = false, _savePathPopup = false;
	char                  _pathBuf[1024] = "";
	bool                  _confirmOpen = false;
	std::string           _confirmTitle, _confirmText;
	std::function<void()> _confirmAction;
	bool                  _purgeOpen = false;
	char                  _purgeName[256] = "";
	bool                  _purgeForms = true;
	bool                  _purgeKeep = false;
	std::string           _error;

	// variable editing
	ess::Variable* _editVar = nullptr;
	bool           _editOpen = false;
	int            _editInt = 0;
	float          _editFloat = 0;
	bool           _editBool = false;
	char           _editStr[1024] = "";
	std::string    _editType;              // the variable's declared type (object properties)
	char           _editFind[128] = "";    // search text of the form picker
	char           _editFormID[96] = "";   // a typed form id
	std::uint32_t  _editPick = 0;          // the form picked
	std::string    _editMsg;
	std::string    _editDone;  // what an edit did, for the status line

	// mods view
	std::unique_ptr<ess::mods::Table> _mods;
	bool                              _modsDirty = true;
	bool                              _modsOnlyScripts = true;
	// scripts the game itself ships (base game, official DLC, Creation Club) are marked "*" in the lists; this hides them
	bool                              _hideGameScripts = false;
	std::shared_ptr<ess::ScriptSources> _sources = std::make_shared<ess::ScriptSources>();  // replaced (never changed) after each scan: worker threads share it
	// the mods scan runs on its own thread (it can take a while, much longer inside Mod Organizer)
	std::thread                                _scanThread;
	std::unique_ptr<ess::ScriptSources>        _scanResult;
	std::unique_ptr<ess::ScanProgress>         _scanProgress;
	std::atomic<bool>                          _scanDone{ false };
	std::filesystem::path                      _scanRoot;
	struct PendingView
	{
		std::string script, function, state;
		int         instruction = -1;
	};
	std::optional<PendingView> _pendingView;  // a script double-clicked while scanning
	std::string                       _sourcesPath;
	std::string                       _profile;
	std::optional<ess::Mo2Instance>   _mo2;
	std::string                       _mo2Ini;  // the ModOrganizer.ini picked in Settings (its instance is used for its mods folder)
	std::vector<std::filesystem::path> mo2Inis() const;
	std::optional<ess::VortexDeployment> _vortex;  // when the mods are managed by Vortex
	bool                              _settingsLoaded = false;
	std::vector<std::size_t>          _modOrder;  // filtered + sorted row indices
	std::unordered_map<std::string, std::pair<std::size_t, std::size_t>> _scriptTotals;  // lowercase script -> (instances, threads)
	char                              _scanPathBuf[1024] = "";

	// plugin names
	std::shared_ptr<ess::PluginDB>           _db;  // (shared with the background analysis)
	std::unique_ptr<ess::PluginDB>           _dbBuilding;

	// ---- work moved off the window's thread (AppBackground.cpp) ----
	// Opening a save: the file is read, checked and its first results (Mods table, enchanted items, quests, followers,
	// MO2 profile match) worked out on a worker; the window then only takes them over. After the mods scan and after
	// the plugin names, the results that depend on them are worked out again on a worker from a fresh read of the
	// (unedited) file, so the window never decodes the whole save itself. While the save is edited it works as before.
	struct OpenJob;
	struct AnalysisJob;
	struct Prepared;
	std::shared_ptr<OpenJob>     _openJob;
	std::shared_ptr<AnalysisJob> _analysisJob;
	unsigned                     _analysisNext = 0;  // parts to work out when the running analysis is done
	std::shared_ptr<const std::unordered_set<std::uint32_t>> _wanted;  // the open save's forms, for the plugin names
	const void*                  _wantedSave = nullptr;
	std::uint64_t                _wantedGen = UINT64_MAX;
	bool                         _openAsync = false;
	std::uintmax_t               _openSize = 0;  // the open file as it was read (the analysis reads it again only if unchanged)
	std::filesystem::file_time_type _openTime{};
	enum : unsigned
	{
		kAnMods = 1,     // the Mods table with the scanned mods
		kAnMissing = 2,  // mods no longer in the load order, scripts no longer installed
		kAnSkyf = 4,     // followers, beast form, quests between stages (with the plugin names)
		kAnFirst = 8,    // enchanted items and the quests (right after opening)
		kAnFx = 16       // Character effects (with the plugin names)
	};
	bool analysisWillProvide(unsigned a_what) const;
	bool startAnalysis(unsigned a_what);  // false: cannot (edited, file changed): the window works it out itself
	void pollOpen();
	void pollAnalysis();
	void finishOpen(OpenJob& a_job);
	void installPrepared(Prepared& a_p);
	void setMods(std::unique_ptr<ess::mods::Table> a_table);
	bool opening() const { return _openJob != nullptr; }
	void stopBackgroundJobs();
	// closing: each tells its jobs to stop and returns what is still running (nullptr: nothing); called until all are done
	const char* stopAiJobs();       // AppAi.cpp
	const char* stopGalleryJobs();  // AppGallery.cpp
	const char* stopBsaJob();       // AppBsa.cpp
	bool        collecting() const;  // AppCollect.cpp: the zip of the logs is being written
	void stopOpenAndAnalysis();  // AppBackground.cpp
	static std::shared_ptr<SkyFollowersView> ComputeSkyf(const ess::SaveFile& a_save, const ess::PluginDB* a_db);
	std::string skyfGameNote() const;
	std::string skyfSummary() const;  // (tests)
	std::string charFxSummary();      // (tests)
	void        adoptSkyf(std::shared_ptr<SkyFollowersView> a_view);  // made by a worker for the open save
	void        adoptCharFx(ess::chfx::View&& a_view, ess::loadorder::Active&& a_lo);  // the same for Character effects
	static void PrepareParts(Prepared& a_out, ess::SaveFile& a_save, unsigned a_what, const std::shared_ptr<ess::ScriptSources>& a_sources,
		const std::shared_ptr<ess::PluginDB>& a_db, const std::function<void(const char*)>& a_step, const std::function<bool()>& a_cancelled);
	void        setSkyfGameNote(const std::string& a_note);
	static void RunOpenJob(OpenJob& a_job);  // (on the worker)
	// every background job, for the status bar's list (name, done / total, cancel)
	struct JobRow
	{
		std::string           name, current;
		std::size_t           done = 0, total = 0;  // total 0: no count (a spinner)
		std::function<void()> cancel;               // empty: cannot be cancelled
	};
	std::vector<JobRow> runningJobs();
	void        appendOtherJobs(std::vector<JobRow>& a_jobs);  // the other tools' background jobs (AppBackground.cpp)
	void        appendPathJob(std::vector<JobRow>& a_jobs);     // AppCharges.cpp
	void        appendBloatJobs(std::vector<JobRow>& a_jobs);    // AppF4Bloat.cpp
	void        appendGalleryJob(std::vector<JobRow>& a_jobs);   // AppGallery.cpp
	void        appendCollectJob(std::vector<JobRow>& a_jobs);   // AppCollect.cpp
	void                drawJobsBar(float a_width);
	bool                drawJobProgress(const JobRow& a_job, float a_width, bool a_withCancel);
	bool                drawJobsInline(std::initializer_list<const char*> a_names);  // the jobs a window waits for, by name
	bool                _jobsPopup = false;
	std::unique_ptr<ess::PluginDB::Progress> _dbProgress;
	std::thread                              _dbThread;
	std::atomic<bool>                        _dbDone{ false };
	std::string                              _dbKey;
	bool                                     _autoNames = true;
	// lookup
	bool                       _showLookup = false;
	// Find NPCs window: every actor with where the save has it
	struct ActorRow
	{
		ess::cf::ActorPlace place;
		std::string         name, where, filterKey;
		float               distance = -1;  // from the player, when in the same cell or worldspace
	};
	bool                       _showActors = false;
	std::vector<ActorRow>      _actorRows;
	const void*                _actorRowsSave = nullptr;
	const void*                _actorRowsDb = nullptr;
	std::uint64_t              _actorRowsGen = UINT64_MAX;
	char                       _actorFilter[128] = {};
	bool                       _actorNearOnly = false, _actorMovedOnly = true;
	int                        _actorSortCol = 2;
	bool                       _actorSortAsc = true;
	bool                       _showPlayer = false;
	// player editor: the values read from the save, and the edits being typed
	bool                       _pvLoaded = false;
	bool                       _pvAllFactions = false;
	ess::cf::PlayerValues      _pv;
	ess::fo4cf::Actor          _f4Actor;  // Fallout 4 Edit player
	std::string                _f4Error;
	long long                  _f4Caps = -1;
	int                        _f4CapsEdit = 0;
	int                        _f4Special[7]{}, _f4SpecialEdit[7]{};
	int                        _f4Level = -1, _f4LevelEdit = 1;
	double                     _f4XP = -1;
	float                      _f4XPEdit = 0;
	std::map<std::uint32_t, int> _f4PerkEdit;
	char                       _f4PerkFilter[64]{}, _f4AddPerk[16]{};
	int                        _f4AddRank = 1;
	std::vector<ess::fo4cf::EffectSource> _f4FxSources;  // per active effect, from the plugins
	const ess::PluginDB*       _f4FxSourcesDb = nullptr;
	std::map<std::uint32_t, std::array<float, 3>> _f4ModEdit;  // Stat modifiers: what is typed, by actor value
	bool                       _f4ModZero = false;
	int                        _pvGold = 0;
	float                      _pvSkills[18]{};
	std::vector<std::array<int, 2>> _pvBounty;
	int                        _pvLevel = 0, _pvPerks = 0, _pvSouls = 0;
	float                      _pvXP = 0;
	int                        _pvLegend[18]{};
	std::map<std::uint32_t, float> _pvAVEdit;
	std::map<std::uint32_t, int>   _pvItemEdit;
	char                       _pvAVFilter[64]{}, _pvItemFilter[64]{}, _pvSpellFilter[64]{}, _pvEquipFilter[64]{};
	std::vector<ess::cf::ActiveEffectView> _pvFx;  // the player's active magic effects
	bool                       _pvJumpFx = false;  // Edit player > Magic effects link: open and scroll to Active magic effects
	std::string                _pvFxError;
	ess::cf::StuckMovement     _pvStuck;  // the player's "walk to" movement saved busy (no furniture works)
	std::set<std::size_t>      _pvFxPick;      // ticked for removal
	char                       _pvFxFilter[64]{};
	bool                       _pvFxAll = false;  // also the switched off ones and those that change no stat
	char                       _lookupBuf[256] = "";
	bool                       _lookupAuto = false;
	std::vector<std::uint32_t> _lookupResults;
	struct LookupInfo
	{
		bool          hasCf = false;
		std::uint32_t cfRaw = 0;
		std::size_t   scripts = 0;
		ess::EID      firstInstance = 0;
	};
	std::vector<LookupInfo> _lookupInfo;
	// compare
	bool                     _showCompare = false;
	std::vector<std::string> _compareLines;
	std::string              _compareTitle;
	// compare: copy between saves (AppSaveCopy.cpp). The open save gets the changes; the other save is only read.
	std::unique_ptr<ess::SaveFile>          _cmpOther;
	std::filesystem::path                   _cmpOtherPath;
	bool                                    _cmpBuilt = false;
	std::uint64_t                           _cmpGen = 0;  // _editGen the lists were built for
	std::string                             _cmpError;
	std::vector<ess::savecopy::MiscStat>    _cmpMiscThis, _cmpMiscOther;
	std::vector<int>                        _cmpMiscUse;   // per stat of this save: 0 keep, 1 other save's, 2 new game's
	struct CmpGlobal
	{
		std::uint32_t formID = 0;  // this save's load order
		bool          inThis = false, inOther = false, hasNew = false;
		float         valThis = 0, valOther = 0, valNew = 0;
		int           use = 0;
	};
	std::vector<CmpGlobal>                  _cmpGlobals;
	std::vector<ess::savecopy::FormDiff>    _cmpForms;
	std::vector<int>                        _cmpFormUse;
	bool                                    _cmpOnlyDiff = true;
	char                                    _cmpFilter[128] = "";
	std::vector<std::string>                _cmpLastResult;  // what the last Apply did
	// Edit player: Misc Stats
	std::vector<ess::savecopy::MiscStat>    _msStats;
	std::vector<int>                        _msEdit;
	std::uint64_t                           _msGen = UINT64_MAX;
	std::string                             _msError;
	char                                    _msFilter[64] = "";
	// batch clean
	bool                           _batchOpen = false, _batchResolved = false;
	char                           _batchBuf[16384] = "";
	std::vector<ess::batch::Match> _batchMatches;
	// report
	bool                _reportOpen = false;
	ess::report::Options _reportOpt;
	// watcher
	bool                                                              _watch = false;
	bool                                                              _openNewest = false;  // open the newest save at start
	int                                                               _startGame = -1;      // (130) game at start: -1 the one used last, else 0 Skyrim .. 4 New Vegas
	struct WatchJob;
	std::shared_ptr<WatchJob> _watchJob;  // the worker looking at the saves folders (AppTools.cpp)
	double                    _watchFoldersNext = 0;

	// AppMore state
	int                      _arrayIndex = 0;
	bool                     _showArrays = false, _arraysDirty = true;
	std::vector<std::tuple<std::string, std::size_t, std::size_t>> _arrStats;
	std::vector<std::pair<std::size_t, ess::EID>>                  _arrBiggest;
	std::vector<ess::EID>                                          _arrOrphans;
	std::vector<std::string> _log;
	std::string              _lastLogged, _lastLoggedError;
	bool                     _showLog = false, _showSettings = false, _showSupport = false;
	bool                     _showRiskColors = false;  // Options > Safe and risky colours (AppMore.cpp)
	void                     drawRiskColors();
	int                      _saveCompression = -1;  // -1 keep, else ess::Compression
	// script viewer
	std::vector<std::shared_ptr<ScriptDoc>> _docs;
	int                                     _docSelect = -1;  // tab to bring to front
	bool                                    _showViewer = false, _viewerFocused = false;
	std::shared_ptr<CompileJob>             _compileJob;
	std::shared_ptr<void>                   _scriptNamesCache;  // psc::Context shared by the editors
	std::size_t                             _scriptNamesKey = 0;
	bool        _decompileAsk = false, _decompileAlways = false, _editorLight = true;
	std::string _decompileScript, _decompileFn, _decompileState, _decompileWhere;
	int         _decompileInstr = -1;
	bool        _showCompileSettings = false;
	std::string _gamePath, _detectNote;
	// Skyrim SE/AE, Skyrim VR or Fallout 4: each has its own mods folder, game folder and profile. The game of
	// the opened save decides which set is active; the others are kept in _setups.
	int  _game = 0;     // 0 Skyrim SE/AE (and LE), 1 Skyrim VR, 2 Fallout 4, 3 Starfield, 4 Fallout New Vegas (the numbers platform:: and loadorder:: use)
	bool _vr = false;   // _game == 1
	struct GameSetup
	{
		std::string sourcesPath, gamePath, profile, mo2Ini;
	};
	GameSetup _setups[5];  // the games not in use (the one in use is in _sourcesPath, _gamePath, _profile, _mo2Ini)
	void      setGame(int a_game);
	bool      fo4Game() const { return _game == 2; }
	bool      sfGame() const { return _game == 3; }
	bool      fnvGame() const { return _game == 4; }
	const char* saveExtension() const { return _game == 3 ? ".sfs" : (_game == 2 || _game == 4) ? ".fos" : ".ess"; }  // this game's saves
	static bool IsSaveFile(const std::filesystem::path& a_file);                 // .ess, .fos or .sfs
	// saves folder chosen in Settings (empty: found by itself) and the folder a save was last opened from, per game
	std::string        _savesDir[5], _lastDir[5];
	std::string&       savesDirSetting() { return _savesDir[_game]; }
	const std::string& savesDirSetting() const { return _savesDir[_game]; }
	std::string&       lastOpenDir() { return _lastDir[_game]; }
	const std::string& lastOpenDir() const { return _lastDir[_game]; }
	std::vector<std::filesystem::path> iniSaveFolders() const;  // sLocalSavePath of the game's Skyrim.ini / SkyrimCustom.ini (Fallout4.ini)
	// The load order to check is Skyrim Legendary Edition's: by the mod manager's game (Mod Organizer names LE "Skyrim" and
	// Enderal "Enderal"), else by the open save, but only when LE's own plugins.txt is there (GamePluginsTxt falls back to
	// Special Edition's). (117 went by the open save alone: an LE save opened with a Special Edition load order showed
	// 1981 plugins "of 255" with no light plugins.)
	bool loadOrderIsLE() const;
	const char* gameName() const { return _game == 4 ? "Fallout New Vegas" : _game == 3 ? "Starfield" : _game == 2 ? "Fallout 4" : _vr ? "Skyrim VR" : "Skyrim Special Edition"; }
	std::string _compilerSetting, _compileOutDir, _compileFlags = "TESV_Papyrus_Flags.flg", _compileImports;
	int         _compileOutMode = 0;  // 0 the script's mod, 1 MO2 overwrite, 2 custom folder
	bool        _compileOptimize = false, _compileAnonymize = false, _compileBackup = true;
	// the script viewer's compile key: F1..F12 (_compileKey), with Ctrl or not; ini compile_key=F7 / Ctrl+F7
	int         _compileKey = 7;
	bool        _compileKeyCtrl = false;
	std::string compileKeyName() const { return (_compileKeyCtrl ? "Ctrl+F" : "F") + std::to_string(_compileKey); }
	bool        compileKeyPressed() const;                                    // exactly that key, no other modifier
	bool        compileKeyIs(int a_f) const { return !_compileKeyCtrl && _compileKey == a_f; }  // plain F<a_f>
	char        _findBuf[256] = "";
	bool        _findFocus = false, _gotoOpen = false, _testRowView = false, _testCompile = false;
	int         _gotoLine = 1;

	// remove mod from save
	bool                                    _removeOpen = false;
	std::string                             _removeMod;
	ess::modremove::Options                 _removeOpt;
	// the options for MakePlan: _removeOpt, and for a Starfield save its plugin files (to check masters)
	ess::modremove::Options removeOptions() const;
	// Starfield: the Data folders (the game's, then My Games\Starfield\Data) and what the game loads (from the last check)
	std::vector<std::filesystem::path>                     sfDataDirs() const;
	std::shared_ptr<const ess::loadorder::StarfieldOrder>  _sfOrder;
	std::unique_ptr<ess::modremove::Plan>   _removePlan;
	bool                              _scanPathPopup = false;

	// Fallout 4 companions window and save checks (AppF4Companions.cpp; core/CompanionsFO4.h, core/QuestChecksFO4.h)
	struct F4CompanionsState;
	std::shared_ptr<F4CompanionsState> _f4comp;
	bool                               _showCompanionsF4 = false;
	F4CompanionsState&                 f4companions();  // read once per save and edit
	void                               drawCompanionsF4();
	void                               appendCheckItemsF4(std::vector<CheckItem>& a_items);
	void                               f4compSend(std::vector<std::string> a_record, const std::string& a_what);  // helper 15 APPLY
	std::string                        f4compCannot() const;  // why the running game cannot take it now, "" if it can
};
