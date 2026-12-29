// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Quests page: every quest in the save with its stages, journal entries and objectives (read from the
// plugins and the save), what its completion stage's script does, and - with ReSaverHelper.dll in the
// running game - completing a quest, setting a stage and refreshing the journal in game.
#include "App.h"
#include "Ui.h"
#include "Watchdog.h"

#include "Theme.h"
#include "Tips.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <set>
#include <unordered_set>
#include <unordered_map>
#include <functional>

using namespace ess;

namespace
{
	std::string Fmt(const char* f, auto... args)
	{
		char buf[2048];
		std::snprintf(buf, sizeof(buf), f, args...);
		return buf;
	}

	std::string Lower(std::string s)
	{
		for (auto& c : s) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return s;
	}

	void TextColored(std::uint32_t col, const std::string& s)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, col);
		ImGui::TextWrapped("%s", s.c_str());
		ImGui::PopStyleColor();
	}

	void Dim(const std::string& s) { TextColored(theme::Dim(), s); }

	// "needs the running game" hint on a disabled button
	void LiveHint(const LiveLink::Info& a_info)
	{
		tips::Tipf("%s", !a_info.connected ? tr("Start Skyrim with ReSaverHelper.dll installed to use this (an optional download on the ReSaver Plus page; "
															 "Legendary Edition has its own ReSaverHelper on the LE page).")
														: tr("Load a save in the game first."));
	}
}

// ---- data ---------------------------------------------------------------------------------------

const std::vector<quests::QuestState>& App::questStates()
{
	if (_questGen != _editGen) {
		if (analysisWillProvide(kAnFirst)) {
			static const std::vector<quests::QuestState> kNone;
			return kNone;  // worked out in the background (AppBackground.cpp)
		}
		watchdog::Step st("quests (quests::ReadStates)");
		_questStates = _save ? quests::ReadStates(*_save) : std::vector<quests::QuestState>{};  // (Skyrim and Fallout 4)
		_questGen = _editGen;
		_questPreviews.clear();
		_chains.clear();
	}
	return _questStates;
}

const App::QuestPreview& App::questPreview(std::uint32_t a_formID)
{
	if (auto it = _questPreviews.find(a_formID); it != _questPreviews.end()) {
		return it->second;
	}
	// not ready yet: answer without keeping the answer, so it is read again once the plugins and scripts are in
	if (!_db) {
		_previewPending = true;
		_previewTmp = QuestPreview{};
		_previewTmp.error = namesLoading() ? tr("Reading your plugins...") : tr("The plugins are not read yet (Options > Settings: mods folder, then names are read automatically).");
		return _previewTmp;
	}
	if (!ensureSourcesScanned()) {
		_previewPending = true;
		_previewTmp = QuestPreview{};
		_previewTmp.error = tr("Reading your mods' scripts (in the background)...");
		return _previewTmp;
	}
	auto& pv = _questPreviews[a_formID];
	pv.done = true;
	const auto* def = _db->quest(a_formID);
	if (!def) {
		pv.error = tr("This quest is not in your plugins.");
		return pv;
	}
	if (def->fragmentScript.empty()) {
		pv.error = tr("This quest has no stage scripts.");
		return pv;
	}
	try {
		const auto px = _sources->findPex(def->fragmentScript);
		if (!px) {
			pv.error = tr("Its stage script ") + def->fragmentScript + tr(".pex was not found in your mods.");
			return pv;
		}
		const auto file = pex::Read(ScriptSources::readPex(*px));
		const auto code = pex::Decompile(file);
		for (auto st : def->completionStages()) {
			if (const auto* fr = def->fragmentFor(st)) {
				pv.bodies.push_back({ st, quests::FunctionBody(code, fr->function) });
			} else {
				pv.bodies.push_back({ st, {} });
			}
		}
	} catch (const std::exception& e) {
		pv.error = std::string(tr("Could not read its stage script: ")) + e.what();
	}
	return pv;
}

std::string App::liveNotifyMode() const
{
	switch (_liveNotify) {
	case 1: return "box";
	case 2: return "none";
	default: return "hud";
	}
}

void App::liveQuest(std::uint32_t a_formID)
{
	_live.request({ "QUEST", Fmt("%08X", a_formID) }, [this, a_formID](const LiveLink::Reply& r) {
		auto& lq = _liveQuests[a_formID];
		lq = LiveQuest{};
		if (!LiveLink::Ok(r)) {
			lq.error = LiveLink::Error(r);
			return;
		}
		lq.valid = true;
		lq.editorID = LiveLink::Field(r, 0);
		lq.stage = std::atoi(LiveLink::Field(r, 2).c_str());
		lq.running = LiveLink::Field(r, 3) == "1";
		lq.completed = LiveLink::Field(r, 4) == "1";
	});
}

void App::liveSetStage(std::uint32_t a_formID, std::uint16_t a_stage, const std::string& a_what, std::function<void(bool)> a_then,
	const std::string& a_gameWhat)
{
	// (the in-game notification stays English: the game's font may not have the letters of the interface language)
	const auto msg = "ReSaver++: " + (a_gameWhat.empty() ? a_what : a_gameWhat);
	_status = tr("Asking the game: ") + a_what + "...";
	_live.request({ "SETSTAGE", Fmt("%08X", a_formID), std::to_string(a_stage), liveNotifyMode(), msg },
		[this, a_formID, a_what, a_then](const LiveLink::Reply& r) {
			if (!LiveLink::Ok(r)) {
				_status = tr("The game could not do it: ") + LiveLink::Error(r);
				if (a_then) {
					a_then(false);
				}
				return;
			}
			const auto f = LiveLink::Field(r, 0);
			std::string why;
			if (f == "0") {
				// helper 3 also tells where the quest stands after the refusal
				const auto running = LiveLink::Field(r, 1), completed = LiveLink::Field(r, 2), stage = LiveLink::Field(r, 3);
				if (completed == "1") {
					why = tr(" The quest is already completed in the game.");
				} else if (running == "0") {
					why = tr(" The quest could not start: the game could not find the people, places or items it needs (they are set up by "
						  "the quest's normal beginning). \"Mark completed\" can still mark it done in the journal.");
				} else if (!stage.empty()) {
					why = tr(" The quest is running at stage ") + stage + tr("; that stage's conditions were not met. \"Mark completed\" can still mark it done.");
				}
			}
			_status = f == "1" ? tr("Done in game: ") + a_what + tr(". Save in the game to keep it.") :
			          f == "?" ? tr("The game is still running that stage's script: ") + a_what + "." :
			                     tr("The game refused that stage: ") + a_what + "." + why;
			liveQuest(a_formID);
			if (a_then) {
				a_then(f != "0");
			}
		});
}

bool App::helperAtLeast(int a_version) const
{
	const auto info = _live.info();
	if (info.connected && info.runtime == "SF") {
		// the Starfield helper (its own versions from 1): version 1 speaks Skyrim's 11 quest commands (QUEST, SETSTAGE,
		// COMPLETE, STOP, RESET) and 12's rescue set without GATHER; nothing else
		// (versions 1 to 4 never see that a save is loaded, so they can do none of it: 5 is the least)
		// (its version 2 adds APPLY, MOVETO and GATHER with ids: asked for with sfHelperReady, not here)
		return (a_version == 11 || a_version == 12) && std::atoi(info.helperVersion.c_str()) >= kSfHelperMin;
	}
	if (info.connected && info.runtime == "NV") {
		// the New Vegas helper (its own versions from 1): version 12's SAVEGAME / CONTROLS / RESCUE (no GATHER), and the
		// Transplant APPLY records with objectives (13, 14)
		// version 2: Skyrim's quest commands (QUEST, SETSTAGE, COMPLETE, STOP, RESET: 3 and 11) and START
		const int v = std::atoi(info.helperVersion.c_str());
		return (a_version >= 12 && a_version <= 14 && v >= 1) || ((a_version == 3 || a_version == 11) && v >= 2);
	}
	if (info.connected && info.runtime.rfind("F4", 0) == 0) {
		// the Fallout 4 helper speaks version 12's rescue set (no quests or journal: the Skyrim features below 12), then its
		// own: 13 Transplant APPLY, 14 objectives, 15 the companion records
		return a_version >= 12 && std::atoi(info.helperVersion.c_str()) >= a_version;
	}
	return info.connected && std::atoi(info.helperVersion.c_str()) >= a_version;
}

bool App::liveSF() const
{
	const auto info = _live.info();
	return info.connected && info.runtime == "SF";
}

bool App::liveFO4() const
{
	const auto info = _live.info();
	return info.connected && info.runtime.rfind("F4", 0) == 0;
}

void App::liveComplete(std::uint32_t a_formID, const std::string& a_name)
{
	const std::string what = Fmt(tr("marked \"%s\" completed"), a_name.c_str());
	_status = tr("Asking the game: ") + what + "...";
	_live.request({ "COMPLETE", Fmt("%08X", a_formID), liveNotifyMode(), "ReSaver++: " + Fmt("marked \"%s\" completed", a_name.c_str()) }, [this, a_formID, what](const LiveLink::Reply& r) {
		if (!LiveLink::Ok(r)) {
			_status = tr("The game could not do it: ") + LiveLink::Error(r);
			return;
		}
		const auto f = LiveLink::Field(r, 0);
		_status = f == "1" ? tr("Done in game: ") + what + tr(". Save in the game to keep it.") :
		          f == "?" ? tr("The game is busy; it does it as soon as it can: ") + what + "." :
		                     tr("The game did not mark it completed: ") + what + ".";
		liveQuest(a_formID);
	});
}

void App::liveStop(std::uint32_t a_formID, const std::string& a_name)
{
	const std::string what = Fmt(tr("stopped \"%s\""), a_name.c_str());
	_status = tr("Asking the game: ") + what + "...";
	_live.request({ "STOP", Fmt("%08X", a_formID), liveNotifyMode(), "ReSaver++: stopped \"" + a_name + "\"" }, [this, a_formID, what](const LiveLink::Reply& r) {
		if (!LiveLink::Ok(r)) {
			_status = tr("The game could not do it: ") + LiveLink::Error(r);
			return;
		}
		const auto f = LiveLink::Field(r, 0);
		_status = f == "1" ? tr("Done in game: ") + what + tr(". Save in the game to keep it.") :
		          f == "?" ? tr("The game is busy; it stops the quest as soon as it can: ") + what + "." :
		                     tr("The game did not stop it: ") + what + tr(" (a quest with no script at all: use \"Copy stop command\" and the console).");
		liveQuest(a_formID);
	});
}

void App::liveStopBatch(std::shared_ptr<QuestStopBatch> a_b)
{
	if (a_b->next >= a_b->list.size()) {
		_questBatchRunning = false;
		std::string sum = Fmt(tr("Stopped %zu of %zu quest(s) in game."), a_b->stopped, a_b->list.size());
		if (a_b->busy) {
			sum += " " + Fmt(tr("%zu more when the game is free."), a_b->busy);
		}
		if (!a_b->failed.empty()) {
			std::string names;
			for (std::size_t i = 0; i < a_b->failed.size() && i < 8; ++i) {
				names += (i ? ", " : "") + a_b->failed[i];
			}
			if (a_b->failed.size() > 8) {
				names += ", ...";
			}
			sum += " " + Fmt(tr("Not stopped (%zu): %s (a quest with no script at all: use \"Copy stop command\" and the console)."),
							 a_b->failed.size(), names.c_str());
		}
		_status = sum + tr(" Save in the game to keep it.");
		if (startupLog) {
			startupLog("quests: " + sum);
		}
		return;
	}
	const auto [id, name] = a_b->list[a_b->next];
	_status = Fmt(tr("Stopping quest %zu of %zu in game: %s..."), a_b->next + 1, a_b->list.size(), name.c_str());
	_live.request({ "STOP", Fmt("%08X", id), "none", "" }, [this, a_b, id, name](const LiveLink::Reply& r) {
		const auto f = LiveLink::Ok(r) ? LiveLink::Field(r, 0) : std::string();
		if (f == "1") {
			++a_b->stopped;
			_questPicks.erase(id);
		} else if (f == "?") {
			++a_b->busy;
			_questPicks.erase(id);
		} else {
			a_b->failed.push_back(LiveLink::Ok(r) ? name : name + " (" + LiveLink::Error(r) + ")");
		}
		++a_b->next;
		liveStopBatch(a_b);
	});
}

void App::liveReset(std::uint32_t a_formID, const std::string& a_name)
{
	const std::string what = Fmt(tr("reset \"%s\""), a_name.c_str());
	_status = tr("Asking the game: ") + what + "...";
	_live.request({ "RESET", Fmt("%08X", a_formID), liveNotifyMode(), "ReSaver++: reset \"" + a_name + "\"" }, [this, a_formID, what](const LiveLink::Reply& r) {
		if (!LiveLink::Ok(r)) {
			_status = tr("The game could not do it: ") + LiveLink::Error(r);
			return;
		}
		const auto f = LiveLink::Field(r, 0);
		_status = f == "1" ? tr("Done in game: ") + what + tr(". Save in the game to keep it.") :
		          f == "?" ? tr("The game is busy; it resets the quest as soon as it can: ") + what + "." :
		                     tr("The game did not reset it: ") + what + tr(" (a quest with no script at all: use \"Copy reset command\" and the console).");
		liveQuest(a_formID);
	});
}

std::vector<App::ChainItem>& App::questChain(std::uint32_t a_formID)
{
	if (auto it = _chains.find(a_formID); it != _chains.end()) {
		return it->second;
	}
	if (!_db) {
		static std::vector<ChainItem> none;
		none.clear();
		return none;  // not cached: the plugins are read later
	}
	std::vector<ChainItem> out;
	_previewPending = false;
	const auto& defs = _db->questDefs();
	std::unordered_map<std::uint32_t, const quests::QuestState*> state;
	for (const auto& q : questStates()) {
		state[q.formID] = &q;
	}
	auto nameOf = [&](std::uint32_t id) {
		const auto* d = _db->quest(id);
		return d ? (d->name.empty() ? d->edid : d->name + " (" + d->edid + ")") : Fmt("%08X", id);
	};
	auto predecessors = [&](std::uint32_t a_target) {
		return quests::LeadsInto(a_target, defs, [this](std::uint32_t id) { return questPreview(id).bodies; });
	};
	// walk back, oldest first; stop at quests already completed
	std::set<std::uint32_t> seen{ a_formID };
	std::function<void(std::uint32_t, int)> walk = [&](std::uint32_t a_target, int a_depth) {
		if (a_depth > 12) {
			return;
		}
		std::vector<std::uint32_t> pre;
		for (auto id : predecessors(a_target)) {
			if (!seen.contains(id)) {
				pre.push_back(id);  // quests already on the list (reached another way) do not count as alternatives
			}
		}
		for (auto id : pre) {
			if (!seen.insert(id).second) {
				continue;
			}
			auto       it = state.find(id);
			const bool done = it != state.end() && it->second->completed();
			if (!done) {
				walk(id, a_depth + 1);  // its own earlier quests come first
			}
			ChainItem c;
			c.formID = id;
			c.stage = _db->quest(id)->completionStages().front();
			c.name = nameOf(id);
			c.done = done;
			c.alternative = pre.size() > 1;
			c.tick = !done && !c.alternative;
			out.push_back(std::move(c));
		}
	};
	walk(a_formID, 0);
	if (_previewPending) {
		// some stage scripts could not be read yet: show what is known, look again next frame
		_chainPending = std::move(out);
		return _chainPending;
	}
	return _chains[a_formID] = std::move(out);
}

void App::runChain()
{
	if (_chainPos >= _chainRun.size()) {
		_status = Fmt(tr("Quest line done in game (%zu quest(s)). Save in the game to keep it."), _chainRun.size());
		_chainRun.clear();
		_chainPos = 0;
		return;
	}
	const auto c = _chainRun[_chainPos];
	liveSetStage(c.formID, c.stage, Fmt(tr("completed \"%s\" (stage %u, %zu of %zu)"), c.name.c_str(), c.stage, _chainPos + 1, _chainRun.size()),
		[this](bool ok) {
			if (!ok) {
				_status += tr("  Stopped the quest line here.");
				_chainRun.clear();
				_chainPos = 0;
				return;
			}
			++_chainPos;
			runChain();
		},
		Fmt("completed \"%s\" (stage %u, %zu of %zu)", c.name.c_str(), c.stage, _chainPos + 1, _chainRun.size()));
}

void App::drawQuestNotifyChoice()
{
	const char* modes[] = { tr("Top-left notification"), tr("Message box"), tr("No message") };
	ImGui::SetNextItemWidth(ui::S(200));
	if (ImGui::Combo("##qnotify", &_liveNotify, modes, 3)) {
		saveSettings();
	}
	tips::Tip(tr("How the game tells you what ReSaver++ did (also in Options > Settings > Live game)."));
}

// ---- live status (status bar) -------------------------------------------------------------------

void App::drawLiveStatus()
{
	_live.poll();
	const auto info = _live.info();
	if (!info.connected) {
		ImGui::TextDisabled("%s", tr("Live game: not connected"));
		tips::Tip(tr("Start Skyrim with ReSaverHelper.dll installed to complete, stop or reset quests, set stages and refresh the journal from here "
				  "(Legendary Edition has its own ReSaverHelper)."));
		return;
	}
	const bool oldSf = info.runtime == "SF" && std::atoi(info.helperVersion.c_str()) < kSfHelperMin;  // (always says main menu)
	TextColored(oldSf ? theme::Caution() : theme::Good(),
		Fmt(tr("Live game: %s %s%s"), info.runtime.c_str(), info.gameVersion.c_str(),
			oldSf ? Fmt(tr(" (ReSaverHelper %s: update it)"), info.helperVersion.c_str()).c_str()
			: info.inGame ? "" : info.state == "loading" ? tr(" (loading screen)") : tr(" (main menu)")));
	if (std::string why; info.runtime == "SF" && !sfHelperReady(1, why)) {
		tips::Tip(why.c_str());
	}
}

// ---- journal refresh (live) -----------------------------------------------------------------------

void App::startLiveRefresh()
{
	_live.request({ "REFRESH", liveNotifyMode() }, [this](const LiveLink::Reply& r) {
		if (!LiveLink::Ok(r)) {
			_status = tr("The game could not refresh the journal: ") + LiveLink::Error(r);
			return;
		}
		const auto n = std::strtoull(LiveLink::Field(r, 0).c_str(), nullptr, 10);
		if (n == 0) {
			_status = tr("Nothing to refresh: the journal already lists every objective the running quests show.");
			return;
		}
		_liveRefresh = LiveRefresh{ true, 0, n, 0 };
	});
}

void App::drawRefreshJournal(bool a_compact)
{
	const auto info = _live.info();
	const bool can = info.connected && info.inGame;
	// progress of a refresh started from here (or by the helper on load)
	if (_liveRefresh.running && ImGui::GetTime() > _liveRefresh.nextPoll) {
		_liveRefresh.nextPoll = ImGui::GetTime() + 0.7;
		_live.request({ "PROGRESS" }, [this](const LiveLink::Reply& r) {
			if (!LiveLink::Ok(r)) {
				_liveRefresh.running = false;
				return;
			}
			_liveRefresh.done = std::strtoull(LiveLink::Field(r, 0).c_str(), nullptr, 10);
			_liveRefresh.total = std::strtoull(LiveLink::Field(r, 1).c_str(), nullptr, 10);
			if (LiveLink::Field(r, 2) != "1") {
				_liveRefresh.running = false;
				_status = Fmt(tr("Journal refreshed in game: %zu objective(s). Save in the game to keep it."), _liveRefresh.done);
			}
		});
	}
	ImGui::BeginDisabled(!can || _liveRefresh.running);
	if (ImGui::Button(tr("Refresh journal in game"))) {
		startLiveRefresh();
	}
	ImGui::EndDisabled();
	if (!can) {
		LiveHint(info);
	} else tips::Tip(tr("Brings back quests and objectives the journal stopped showing: each objective a running quest shows that is\n"
						  "missing from the journal's list is hidden and shown again (completed / failed put back), so the game lists it\n"
						  "again. Helper 15 leaves the objectives the journal already lists alone, so only those put back appear on screen;\n"
						  "older helpers redo every objective, and the screen then shows each one again for many minutes.\n\n"
						  "Make a save in the game first and keep menus closed until it is done (helper 4 waits for them)."));
	if (_liveRefresh.running) {
		ImGui::SameLine();
		const float frac = _liveRefresh.total ? float(_liveRefresh.done) / float(_liveRefresh.total) : 0.0f;
		ImGui::ProgressBar(frac, ImVec2(ui::S(a_compact ? 160.0f : 240.0f), 0), Fmt(tr("%zu / %zu"), _liveRefresh.done, _liveRefresh.total).c_str());
	}
	// the helper's own option: refresh after every save load
	if (info.connected && !_liveOptionAsked) {
		_liveOptionAsked = true;
		_live.request({ "GETOPTION", "bRefreshJournalOnLoad" }, [this](const LiveLink::Reply& r) {
			_liveAutoRefresh = LiveLink::Ok(r) ? (LiveLink::Field(r, 0) == "1" ? 1 : 0) : -1;
		});
	}
	if (!info.connected) {
		_liveOptionAsked = false;
		_liveAutoRefresh = -1;
	}
	if (!a_compact) {
		ImGui::SameLine();
	}
	bool autoOn = _liveAutoRefresh == 1;
	ImGui::BeginDisabled(!info.connected || _liveAutoRefresh < 0);
	if (ImGui::Checkbox(tr("Refresh automatically after every save load"), &autoOn)) {
		_live.request({ "SETOPTION", "bRefreshJournalOnLoad", autoOn ? "1" : "0" }, [this, autoOn](const LiveLink::Reply& r) {
			if (LiveLink::Ok(r)) {
				_liveAutoRefresh = autoOn ? 1 : 0;
				_status = autoOn ? tr("ReSaverHelper will refresh the journal after every save load (saved in ReSaverHelper.ini).")
				                 : tr("ReSaverHelper will no longer refresh the journal on load.");
			} else {
				_status = tr("Could not change the helper's setting: ") + LiveLink::Error(r);
			}
		});
	}
	ImGui::EndDisabled();
	tips::Tipf("%s", info.connected ? tr("Saved in ReSaverHelper.ini (bRefreshJournalOnLoad). The helper waits a few seconds after the load,\n"
											   "then refreshes and tells you when it is done.")
											   : tr("Start the game with ReSaverHelper.dll to change this, or set bRefreshJournalOnLoad=1 in ReSaverHelper.ini."));
}

// ---- list -----------------------------------------------------------------------------------------

void App::drawQuestsList()
{
	const auto& states = questStates();
	if (analysisWillProvide(kAnFirst)) {
		drawBackgroundProgress(0);  // (read in the background right after opening)
	}
	std::size_t shown = 0, leftover = 0;
	for (const auto& q : states) {
		shown += q.shownObjectives();
	}
	// stopped quests the Journal still shows as in progress, without those that repeat by design (Quests.h)
	std::unordered_set<std::uint32_t> leftoverQuests;
	if (!fo4()) {
		for (const auto& l : quests::JournalLeftovers(states, [this](std::uint32_t a_id) { return _db ? _db->quest(a_id) : nullptr; })) {
			if (!l.repeats) {
				leftover += l.objectives;
				leftoverQuests.insert(l.quest);
			}
		}
	}
	ImGui::TextUnformatted(Fmt(fo4() ? tr("Your Pip-Boy shows %zu objective(s).") : tr("Your journal shows %zu objective(s)."), shown).c_str());
	if (leftover) {
		ImGui::SameLine();
		TextColored(theme::Warn(), Fmt(tr("%zu of them belong to stopped quests it still shows as in progress."), leftover));
		tips::Tip(tr("Completed quests and earlier runs of a repeated quest are the journal's Completed list: normal, not counted. Quests "
				  "that repeat by design (radiant, started by the Story Manager) are not counted either."));
	}
	if (!fo4()) {
		drawRefreshJournal(true);  // (Skyrim's journal; the Fallout 4 helper does not do this)
	}
	if (!_db) {
		Dim(namesLoading() ? tr("Reading your plugins for quest names, stages and journal text...")
						   : tr("Quest names, stages and journal text come from your plugins: set your mods folder in Options > Settings."));
	}
	ImGui::Separator();

	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(tr("Show"));
	ImGui::SameLine();
	ImGui::SetNextItemWidth(-1);
	const char* shows[] = { fo4() ? tr("In the Pip-Boy") : tr("In the journal"), trc("quests", "Running"), tr("Completed"), tr("All in this save"), tr("Every quest in the game") };
	ImGui::Combo("##qshow", &_questShow, shows, 5);
	tips::Tip(tr("Which quests to list: those your journal shows, running ones, completed ones, every quest in this save, or every quest in your plugins."));
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(tr("Search"));
	ImGui::SameLine();
	ImGui::SetNextItemWidth(_questFilter[0] ? -ui::S(60) : -1.0f);
	ImGui::InputTextWithHint("##qfilter", tr("any word of the quest name, its editor ID or form ID"), _questFilter, sizeof(_questFilter));
	tips::Tip(tr("Type any word of a quest's name, its editor ID or its form ID to find it."));
	if (_questFilter[0]) {
		ImGui::SameLine();
		if (ImGui::Button(tr("Clear"), ImVec2(-1, 0))) {
			_questFilter[0] = 0;
		}
		tips::Tip(tr("Clear the search."));
	}
	if (_questShow == 4 && !_db) {
		Dim(tr("Every quest in the game comes from your plugins: they are not read yet."));
	}

	struct Row
	{
		std::uint32_t             formID = 0;
		const quests::QuestState* q = nullptr;  // null: never started in this save
		const quests::QuestDef*   def = nullptr;
		std::string               label, status;
		int                       stage = -1;
		std::size_t               shown = 0;
	};
	std::vector<Row> rows;
	const auto       needle = Lower(_questFilter);
	auto             add = [&](std::uint32_t a_formID, const quests::QuestState* q) {
        const auto* def = _db ? _db->quest(a_formID) : nullptr;
        if (q) {
            switch (_questShow) {
            case 0:
                if (q->shownObjectives() == 0) {
                    return;
                }
                break;
            case 1:
                if (!q->running() || q->completed()) {
                    return;
                }
                break;
            case 2:
                if (!q->completed()) {
                    return;
                }
                break;
            default:
                break;
            }
        }
        // name and editor ID from the plugins; until they are read, the plugin the quest comes from
        std::string label = def ? (def->name.empty() ? def->edid : def->name + "  (" + def->edid + ")") : "(" + _save->pluginOf(a_formID) + ")";
        if (!needle.empty()) {
            // every word typed must appear somewhere in the name, editor ID or form ID
            const auto hay = Lower(label) + " " + Lower(Fmt("%08X", a_formID));
            std::size_t pos = 0;
            while (pos < needle.size()) {
                const auto start = needle.find_first_not_of(' ', pos);
                if (start == std::string::npos) {
                    break;
                }
                const auto end = std::min(needle.find(' ', start), needle.size());
                if (hay.find(needle.substr(start, end - start)) == std::string::npos) {
                    return;
                }
                pos = end;
            }
        }
        Row r;
        r.formID = a_formID;
        r.q = q;
        r.def = def;
        r.label = std::move(label);
        r.status = q ? q->statusText() : tr("not started (not in this save)");
        r.stage = q ? q->highestDoneStage() : -1;
        r.shown = q ? q->shownObjectives() : 0;
        rows.push_back(std::move(r));
	};
	std::unordered_map<std::uint32_t, const quests::QuestState*> byID;
	for (const auto& q : states) {
		byID[q.formID] = &q;
	}
	if (_questShow == 4 && _db) {
		// every QUST record of the load order, started or not
		for (const auto& [id, def] : _db->questDefs()) {
			auto it = byID.find(id);
			add(id, it == byID.end() ? nullptr : it->second);
		}
	} else {
		for (const auto& q : states) {
			add(q.formID, &q);
		}
	}

	// several quests at once: tick them, then stop them all in the running game (helper 11)
	{
		const auto info = _live.info();
		const bool live = info.connected && info.inGame;
		ImGui::BeginDisabled(_questPicks.empty() || !live || !helperAtLeast(11) || _questBatchRunning);
		if (ImGui::Button(Fmt(tr("Stop selected (%zu) in game"), _questPicks.size()).c_str())) {
			auto        b = std::make_shared<QuestStopBatch>();
			std::string names;
			std::size_t mq = 0;
			for (const auto id : _questPicks) {
				const auto* d = _db ? _db->quest(id) : nullptr;
				std::string n = d ? (d->name.empty() ? d->edid : d->name) : Fmt("%08X", id);
				if (d && d->edid.size() >= 2 && (d->edid[0] == 'M' || d->edid[0] == 'm') && (d->edid[1] == 'Q' || d->edid[1] == 'q')) {
					++mq;
				}
				if (b->list.size() < 25) {
					names += "\n  - " + n;
				}
				b->list.emplace_back(id, n);
			}
			if (b->list.size() > 25) {
				names += Fmt(tr("\n  - and %zu more"), b->list.size() - 25);
			}
			std::string text = Fmt(tr("Stop these %zu quest(s) in the running game, one after another?"), b->list.size()) + names + "\n\n" +
							   tr("The game stops each the normal way (Quest.Stop): its scripts are told, the people and items it held are let "
								  "go, and its objectives leave the journal. None is completed or gives rewards. Quests that start by "
								  "themselves can start again later. Make a save in the game first.");
			if (mq) {
				text += "\n\n" + Fmt(tr("CAREFUL: %zu of them look like main quests (editor ID MQ...). Stopping the main quest can break the game."), mq);
			}
			confirm(tr("Stop selected quests"), text, [this, b] {
				_questBatchRunning = true;
				liveStopBatch(b);
			});
		}
		ImGui::EndDisabled();
		if (!live) {
			LiveHint(info);
		} else if (!helperAtLeast(11) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
			ImGui::SetTooltip(tr("Needs ReSaverHelper version 11 (you have version %s)."), info.helperVersion.c_str());
		} else {
			tips::Tip(tr("Tick quests in the list (the box in front of each), then stop them all in the running game, one after another."));
		}
		if (!_questPicks.empty()) {
			ImGui::SameLine();
			if (ImGui::Button(tr("Untick all"))) {
				_questPicks.clear();
			}
		}
	}

	if (ImGui::BeginTable("quests", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
										   ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Sortable)) {
		ImGui::TableSetupScrollFreeze(0, 1);
		ImGui::TableSetupColumn("##pick", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_NoResize,
			ImGui::GetFrameHeight(), 99);
		ImGui::TableSetupColumn(tr("Quest"), ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_DefaultSort, 4.0f, 0);
		ImGui::TableSetupColumn(tr("Form ID"), ImGuiTableColumnFlags_WidthStretch, 1.0f, 1);
		ImGui::TableSetupColumn(tr("Status"), ImGuiTableColumnFlags_WidthStretch, 1.6f, 2);
		ImGui::TableSetupColumn(tr("Stage"), ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_PreferSortDescending, 0.7f, 3);
		ImGui::TableSetupColumn(tr("Shown"), ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_PreferSortDescending, 0.7f, 4);
		ImGui::TableHeadersRow();
		// click a column header to sort by it (again to reverse); ties keep the name order
		int  col = 0;
		bool asc = true;
		if (const ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs(); specs && specs->SpecsCount > 0) {
			col = static_cast<int>(specs->Specs[0].ColumnUserID);
			asc = specs->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
		}
		std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return Lower(a.label) < Lower(b.label); });
		std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
			auto cmp = [&]() -> int {
				switch (col) {
				case 1: return a.formID < b.formID ? -1 : a.formID > b.formID ? 1 : 0;
				case 2: return a.status < b.status ? -1 : a.status > b.status ? 1 : 0;
				case 3: return a.stage < b.stage ? -1 : a.stage > b.stage ? 1 : 0;
				case 4: return a.shown < b.shown ? -1 : a.shown > b.shown ? 1 : 0;
				default:
					{
						const auto la = Lower(a.label), lb = Lower(b.label);
						return la < lb ? -1 : la > lb ? 1 : 0;
					}
				}
			}();
			return asc ? cmp < 0 : cmp > 0;
		});
		ImGuiListClipper clip;
		clip.Begin(static_cast<int>(rows.size()));
		while (clip.Step()) {
			for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
				const auto& r = rows[i];
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::PushID(static_cast<int>(r.formID));
				// the row (spans every column) first, then the tick box over its first cell (AllowOverlap: the box gets the click)
				const bool rowClicked = ImGui::Selectable("##row", _questSel == r.formID, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap);
				ImGui::SameLine(0, 0);
				bool pick = _questPicks.contains(r.formID);
				if (ImGui::Checkbox("##pick", &pick)) {
					if (pick) {
						_questPicks.insert(r.formID);
					} else {
						_questPicks.erase(r.formID);
					}
				}
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(r.label.c_str());
				if (rowClicked) {
					_questSel = r.formID;
					_setStageIdx = 0;
					if (_live.info().inGame) {
						liveQuest(_questSel);
					}
				}
				ImGui::PopID();
				ImGui::TableNextColumn();
				ImGui::TextDisabled("%08X", r.formID);
				ImGui::TableNextColumn();
				const bool odd = r.q && leftoverQuests.contains(r.formID);
				if (odd) {
					TextColored(theme::Warn(), r.status);
				} else if (!r.q) {
					ImGui::TextDisabled("%s", r.status.c_str());
				} else {
					ImGui::TextUnformatted(r.status.c_str());
				}
				ImGui::TableNextColumn();
				if (r.stage >= 0) {
					ImGui::Text("%d", r.stage);
				}
				ImGui::TableNextColumn();
				if (r.shown) {
					ImGui::Text(tr("%zu"), r.shown);
				}
			}
		}
		ImGui::EndTable();
	}
}

std::string App::repeatText(const std::string& a_why) const
{
	static const std::string sm = "started by the Story Manager (";
	if (a_why.rfind(sm, 0) == 0 && a_why.size() > sm.size()) {
		return Fmt(tr("started by the Story Manager (%s)"), a_why.substr(sm.size(), a_why.size() - sm.size() - 1).c_str());
	}
	if (a_why == "allows repeated stages") {
		return tr("allows repeated stages");
	}
	if (a_why == "the journal lists an earlier run of it") {
		return tr("the journal lists an earlier run of it");
	}
	return a_why;
}

// ---- detail ---------------------------------------------------------------------------------------

void App::drawQuestDetail()
{
	const auto& states = questStates();
	const quests::QuestState* q = nullptr;
	for (const auto& s : states) {
		if (s.formID == _questSel) {
			q = &s;
		}
	}
	quests::QuestState notStarted;  // a quest of the load order this save never touched
	if (!q && _db && _db->quest(_questSel)) {
		notStarted.formID = _questSel;
		q = &notStarted;
	}
	if (!q) {
		Dim(tr("Click a quest to see its stages, journal entries and objectives, and what completing it gives."));
		return;
	}
	const auto* def = _db ? _db->quest(q->formID) : nullptr;
	const auto  info = _live.info();
	const bool  live = info.connected && info.inGame;

	ImGui::TextUnformatted(def && !def->name.empty() ? def->name.c_str() : (def ? def->edid.c_str() : Fmt("%08X", q->formID).c_str()));
	Dim(Fmt("%s  |  %08X  |  %s", def ? def->edid.c_str() : "?", q->formID, def ? _db->plugins()[def->plugin].c_str() : _save->pluginOf(q->formID).c_str()));
	ImGui::Text(tr("In this save: %s, highest stage done %d, %zu objective(s) shown in the journal"), q->statusText(), q->highestDoneStage(), q->shownObjectives());
	if (q->journalKnown) {
		std::string js;
		for (const auto& o : q->journal) {
			js += (js.empty() ? "" : ",  ") + Fmt(tr("objective %d %s"), o.index, quests::ObjectiveStateText(o.state)) +
				  (o.instance != q->currentInstance ? tr(" (earlier run)") : "");
		}
		Dim(js.empty() ? std::string(tr("The journal does not list it.")) : tr("The journal lists: ") + js);
	}
	// a quest meant to stop and start again (radiant, Story Manager): stopped is its normal state between runs
	std::string repeatWhy;
	const bool  repeats = !fo4() && quests::QuestRepeats(q, def, &repeatWhy);
	if (repeats) {
		TextColored(theme::Warn(), Fmt(tr("This quest repeats (%s): its mod or the game stops it and starts it again. Stopped with objectives in "
										  "the journal is normal between runs; completing or stopping it yourself can keep it from starting again."),
									   repeatText(repeatWhy).c_str()));
	} else if (const auto n = q->leftoverObjectives(def ? def->type : -1)) {
		TextColored(theme::Warn(), Fmt(tr("Stopped without being completed, but the journal still shows %zu of its objectives as in progress."), n));
	}
	const std::string repeatNote = repeats ? Fmt(tr("\n\nCAREFUL: this quest repeats (%s). Its mod or the game stops it and starts it again; "
													 "closing it out yourself can keep it from ever starting again."),
												 repeatText(repeatWhy).c_str())
										   : std::string();
	// the quest's scripts with their property values (editable, like in the Creation Kit's quest window)
	if (auto* pp = _save ? _save->papyrus() : nullptr) {
		auto&       p = *pp;
		std::size_t count = 0;
		for (const auto& i : p.instances) {
			if (i.data && _save->formIDOf(i.refID) == q->formID) {
				++count;
			}
		}
		if (count && ImGui::CollapsingHeader(Fmt(tr("Scripts on this quest and their properties (%zu)"), count).c_str())) {
			Dim(tr("Click edit to change a property's value in this save; an object property (a Spell, an Actor, a Quest...) can be pointed at "
				"any form. Then save (File > Save As)."));
			for (std::size_t idx = 0; idx < p.instances.size(); ++idx) {
				auto& i = p.instances[idx];
				if (!i.data || _save->formIDOf(i.refID) != q->formID) {
					continue;
				}
				ImGui::PushID(static_cast<int>(idx));
				if (ImGui::TreeNodeEx(Fmt(tr("%s  (%zu values)"), p.str(i.script).c_str(), i.data->vars.size()).c_str(), count == 1 ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
					_varsOwner = i.id;
					varsTable("qvars", i.data->vars, memberNames(i.script), memberTypes(i.script));
					_varsOwner = 0;
					ImGui::TreePop();
				}
				ImGui::PopID();
			}
		}
	}
	if (live) {
		auto it = _liveQuests.find(q->formID);
		if (it != _liveQuests.end() && it->second.valid) {
			TextColored(theme::Good(), Fmt(tr("In the running game: stage %d, %s"), it->second.stage,
										   it->second.completed ? tr("completed") : it->second.running ? tr("running") : tr("not running")));
		} else if (it != _liveQuests.end()) {
			Dim(tr("In the running game: ") + it->second.error);
		}
		ImGui::SameLine();
		if (ImGui::SmallButton(tr("Check in game"))) {
			liveQuest(q->formID);
		}
		tips::Tip(tr("Ask the running game for this quest's current stage and state."));
	}

	// ---- actions
	if (fnv()) {
		drawQuestActionsFNV(*q);
		return;
	}
	const auto completion = def ? def->completionStages() : std::vector<std::uint16_t>{};
	const std::string name = def ? (def->name.empty() ? def->edid : def->name) : Fmt("%08X", q->formID);
	ImGui::Spacing();
	ImGui::BeginDisabled(!live || completion.empty());
	if (ImGui::Button(tr("Complete quest in game"))) {
		const auto st = completion.front();
		const auto& pv = questPreview(q->formID);
		std::string effects;
		for (const auto& [s, body] : pv.bodies) {
			if (s != st) {
				continue;
			}
			for (const auto& e : quests::ScanEffects(body)) {
				effects += "\n    " + e.line;
			}
		}
		std::string earlier;
		for (const auto& c : questChain(q->formID)) {
			if (!c.done) {
				earlier += "\n    " + c.name;
			}
		}
		if (!earlier.empty()) {
			earlier = tr("\n\nEarlier quests of this quest line are not completed:") + earlier +
					  tr("\nThis button completes only this quest. To complete them too, use \"Complete ... earlier quest(s) and this one\" below.");
		}
		confirm(tr("Complete quest"),
			Fmt(tr("Set \"%s\" to its completion stage %u in the running game?\n\nThe game runs that stage's own script, so its rewards are given and "
				"follow-up quests start the normal way.%s\n\nSkipping a quest's earlier stages can leave things unfinished (items not "
				"collected, people not met). Make a save in the game first.%s"),
				name.c_str(), st, effects.empty() ? "" : (tr("\n\nWhat the stage script does:") + effects).c_str(),
				q->hasFlags ? "" :
				              tr("\n\nThis quest has not started in this save: setting the stage starts it and completes it at once. Its people and "
				              "places are not set up yet, so parts of its script may do nothing, and quests that come after it may still start.")) + earlier + repeatNote,
			[this, fid = q->formID, st, name] { liveSetStage(fid, st, Fmt(tr("completed \"%s\" (stage %u)"), name.c_str(), st), {},
				                                                     Fmt("completed \"%s\" (stage %u)", name.c_str(), st)); });
	}
	ImGui::EndDisabled();
	if (!live) {
		LiveHint(info);
	} else if (completion.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
		ImGui::SetTooltip("%s", tr("No stage of this quest is marked as completing it."));
	} else if (live) {
		tips::Tip(tr("Set the quest to its completion stage in the running game. The stage's own script runs, so rewards are given and "
				  "follow-up quests start the normal way. Make a save in the game first."));
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(!live || !helperAtLeast(3));
	if (ImGui::Button(tr("Mark completed"))) {
		confirm(tr("Mark completed"),
			Fmt(tr("Mark \"%s\" as completed in the running game, without running its stage script?\n\nIts objectives are completed and it moves to "
				"the completed quests in the journal. Unlike \"Complete quest in game\", no rewards are given and quests that normally "
				"follow it are NOT started. Use it when the game refuses the completion stage. Make a save in the game first."),
				name.c_str()) + repeatNote,
			[this, fid = q->formID, name] { liveComplete(fid, name); });
	}
	ImGui::EndDisabled();
	if (!live) {
		LiveHint(info);
	} else if (!helperAtLeast(3) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
		ImGui::SetTooltip(tr("Needs ReSaverHelper version 3 (you have version %s)."), info.helperVersion.c_str());
	} else if (live) {
		tips::Tip(tr("Mark the quest completed in the running game without running its stage script: no rewards, and follow-up quests do "
				  "not start. Use it when the game refuses the completion stage."));
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(!live || !helperAtLeast(11));
	if (ImGui::Button(tr("Stop quest in game"))) {
		confirm(tr("Stop quest"),
			Fmt(tr("Stop \"%s\" in the running game?\n\nThe game stops it the normal way (Quest.Stop): its scripts are told, the people and "
				"items it held are let go, and its objectives leave the journal. It is not completed and gives no rewards. A quest that "
				"starts by itself can start again later. Make a save in the game first."),
				name.c_str()) + repeatNote,
			[this, fid = q->formID, name] { liveStop(fid, name); });
	}
	ImGui::EndDisabled();
	if (!live) {
		LiveHint(info);
	} else if (!helperAtLeast(11) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
		ImGui::SetTooltip(tr("Needs ReSaverHelper version 11 (you have version %s)."), info.helperVersion.c_str());
	} else if (live) {
		tips::Tip(tr("Stop the quest in the running game, the way the game itself stops a quest: no rewards, its objectives leave the journal."));
	}
	// second row: reset, any stage; third row: the console commands
	ImGui::BeginDisabled(!live || !helperAtLeast(11));
	if (ImGui::Button(tr("Reset quest in game"))) {
		confirm(tr("Reset quest"),
			Fmt(tr("Reset \"%s\" in the running game, as if it was never done?\n\nThe game's own reset (Quest.Reset): its stages, objectives "
				"and the people and items it held are cleared, and it leaves the journal. A quest that normally starts with the game starts "
				"again from its beginning; others can be started again the normal way (talking to the quest giver, reading the note...).\n\n"
				"Not undone: rewards and items you already got, and anything other quests or mods did because of it. Values the quest's own "
				"scripts keep are not cleared either, so a few mods' quests may still remember parts. Make a save in the game first."),
				name.c_str()),
			[this, fid = q->formID, name] { liveReset(fid, name); });
	}
	ImGui::EndDisabled();
	if (!live) {
		LiveHint(info);
	} else if (!helperAtLeast(11) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
		ImGui::SetTooltip(tr("Needs ReSaverHelper version 11 (you have version %s)."), info.helperVersion.c_str());
	} else if (live) {
		tips::Tip(tr("Reset the quest in the running game so it acts as if it was never done: stages and objectives cleared, out of the journal."));
	}
	ImGui::SameLine();
	// set any stage
	std::vector<std::uint16_t> stageList;
	if (def) {
		for (const auto& s : def->stages) {
			stageList.push_back(s.index);
		}
	}
	_setStageIdx = std::clamp(_setStageIdx, 0, std::max(0, static_cast<int>(stageList.size()) - 1));
	ImGui::SetNextItemWidth(ui::S(110));
	ImGui::BeginDisabled(stageList.empty());
	const bool tipOpen722 = ImGui::BeginCombo("##stage", stageList.empty() ? tr("stage") : Fmt(tr("stage %u"), stageList[_setStageIdx]).c_str());
	tips::Tip(tr("The stage \"Set stage in game\" and \"Copy console command\" use. Stages come from the quest's plugin."));
	if (tipOpen722) {
		for (int i = 0; i < static_cast<int>(stageList.size()); ++i) {
			if (ImGui::Selectable(Fmt(tr("stage %u"), stageList[i]).c_str(), i == _setStageIdx)) {
				_setStageIdx = i;
			}
		}
		ImGui::EndCombo();
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!live || stageList.empty());
	if (ImGui::Button(tr("Set stage in game")) && !stageList.empty()) {
		const auto st = stageList[_setStageIdx];
		confirm(tr("Set stage"), Fmt(tr("Set \"%s\" to stage %u in the running game? The stage's script runs. Make a save in the game first."), name.c_str(), st),
			[this, fid = q->formID, st, name] { liveSetStage(fid, st, Fmt(tr("\"%s\" set to stage %u"), name.c_str(), st), {},
				                                                     Fmt("\"%s\" set to stage %u", name.c_str(), st)); });
	}
	ImGui::EndDisabled();
	if (!live) {
		LiveHint(info);
	} else {
		tips::Tip(tr("Set the quest to the stage picked on the left in the running game. That stage's script runs. Skipping stages can "
				  "leave things unfinished; make a save in the game first."));
	}
	// third row
	ImGui::BeginDisabled(!def || def->edid.empty() || (completion.empty() && stageList.empty()));
	if (ImGui::Button(tr("Copy console command")) && def) {
		const auto st = completion.empty() ? stageList[_setStageIdx] : completion.front();
		ImGui::SetClipboardText(Fmt("setstage %s %u", def->edid.c_str(), st).c_str());
		_status = Fmt(tr("Copied: setstage %s %u  (paste it into the game's console with Ctrl+V)"), def->edid.c_str(), st);
	}
	ImGui::EndDisabled();
	tips::Tip(tr("Copies the console command that completes the quest (its completion stage), or sets the stage picked on the left."));
	ImGui::SameLine();
	ImGui::BeginDisabled(!def || def->edid.empty());
	if (ImGui::Button(tr("Copy stop command")) && def) {
		ImGui::SetClipboardText(Fmt("stopquest %s", def->edid.c_str()).c_str());
		_status = Fmt(tr("Copied: stopquest %s  (paste it into the game's console with Ctrl+V)"), def->edid.c_str());
	}
	ImGui::EndDisabled();
	tips::Tip(tr("Copies the console command that stops the quest (no helper needed): open the console in the game and paste it with Ctrl+V."));
	ImGui::SameLine();
	ImGui::BeginDisabled(!def || def->edid.empty());
	if (ImGui::Button(tr("Copy reset command")) && def) {
		ImGui::SetClipboardText(Fmt("resetquest %s", def->edid.c_str()).c_str());
		_status = Fmt(tr("Copied: resetquest %s  (paste it into the game's console with Ctrl+V)"), def->edid.c_str());
	}
	ImGui::EndDisabled();
	tips::Tip(tr("Copies the console command that resets the quest as if never done (no helper needed): paste it into the game's console."));
	ImGui::TextDisabled("%s", tr("The game confirms with:"));
	ImGui::SameLine();
	drawQuestNotifyChoice();

	if (!def) {
		ImGui::Spacing();
		Dim(tr("Stages, journal entries and objectives are read from your plugins once your mods folder is set."));
		return;
	}

	// ---- earlier quests of the quest line
	if (!completion.empty()) {
		auto&       chain = questChain(q->formID);
		std::size_t open = 0;
		for (const auto& c : chain) {
			open += c.done ? 0 : 1;
		}
		if (open) {
			ImGui::SeparatorText(Fmt(tr("Earlier quests in this quest line (%zu not completed)"), open).c_str());
			Dim(tr("These quests lead to this one: their journal names it as the next quest, or their last stage starts it. Ticked ones are "
				"completed first, oldest first, then this quest. Quests that are one of several ways to get here (two factions, two "
				"endings) are not ticked: tick the one you want."));
			for (auto& c : chain) {
				if (c.done) {
					continue;
				}
				ImGui::PushID(static_cast<int>(c.formID));
				ImGui::Checkbox(c.name.c_str(), &c.tick);
				tips::Tip(tr("Ticked quests are completed first, oldest first, before this one."));
				ImGui::SameLine();
				ImGui::TextDisabled(tr("stage %u%s"), c.stage, c.alternative ? tr("   (one of several ways here)") : "");
				ImGui::PopID();
			}
			std::vector<ChainItem> run;
			for (const auto& c : chain) {
				if (c.tick && !c.done) {
					run.push_back(c);
				}
			}
			ChainItem self;
			self.formID = q->formID;
			self.stage = completion.front();
			self.name = name;
			run.push_back(self);
			ImGui::BeginDisabled(!live || run.size() < 2 || !_chainRun.empty());
			if (ImGui::Button(Fmt(tr("Complete %zu earlier quest(s) and this one in game"), run.size() - 1).c_str())) {
				std::string list;
				for (const auto& c : run) {
					list += Fmt(tr("\n    %s (stage %u)"), c.name.c_str(), c.stage);
				}
				confirm(tr("Complete quest line"),
					tr("Complete these quests in the running game, one after the other, in this order?") + list +
						tr("\n\nEach stage's own script runs (rewards, follow-up quests). If the game refuses a stage, it stops there. "
						"Skipping quests can leave things unfinished. Make a save in the game first."),
					[this, run] {
						_chainRun = run;
						_chainPos = 0;
						runChain();
					});
			}
			tips::Tip(tr("Complete the ticked earlier quests of this quest line one after the other, then this one, each through its own completion stage. Stops if the game refuses a stage."));
			ImGui::EndDisabled();
			if (!live) {
				LiveHint(info);
			}
			if (!_chainRun.empty()) {
				ImGui::SameLine();
				ImGui::TextDisabled(tr("working: %zu of %zu"), _chainPos + 1, _chainRun.size());
			}
		} else if (_previewPending) {
			Dim(tr("Looking for earlier quests of this quest line (your mods' scripts are still being read)..."));
		}
	}

	// ---- what completing it does
	if (!completion.empty()) {
		ImGui::SeparatorText(tr("What completing it does"));
		const auto& pv = questPreview(q->formID);
		if (!pv.error.empty()) {
			Dim(pv.error);
		}
		for (const auto& [st, body] : pv.bodies) {
			ImGui::Text(tr("Stage %u completes the quest."), st);
			const auto effects = quests::ScanEffects(body);
			if (body.empty()) {
				Dim(tr("  Its stage has no script."));
			} else if (effects.empty()) {
				Dim(tr("  Its script gives nothing directly (rewards, if any, come from other scripts or dialogue)."));
			}
			for (const auto& e : effects) {
				const auto col = e.kind == quests::Effect::Kind::kReward ? theme::Good() : e.kind == quests::Effect::Kind::kQuest ? theme::Warn() : theme::Dim();
				TextColored(col, (e.kind == quests::Effect::Kind::kReward ? tr("  gives / changes:  ") : e.kind == quests::Effect::Kind::kQuest ? tr("  quests:  ") : tr("  calls:  ")) + e.line);
			}
			if (!body.empty() && ImGui::TreeNode(Fmt("##body%u", st).c_str(), tr("Its full script (%zu lines)"), body.size())) {
				if (monoFont) {
					ImGui::PushFont(monoFont);
				}
				for (const auto& l : body) {
					ImGui::TextUnformatted(l.c_str());
				}
				if (monoFont) {
					ImGui::PopFont();
				}
				ImGui::TreePop();
			}
		}
		// the properties the script uses, so names like JarlRewardLightArmor can be looked up
		if (!def->properties.empty() && ImGui::TreeNode("props", tr("Properties of its stage script (%zu)"), def->properties.size())) {
			for (const auto& p : def->properties) {
				std::string v = p.type == 1 ? formText(p.form) : p.text;
				if (p.type == 1 && p.alias >= 0) {
					v = Fmt(tr("alias %d of this quest"), p.alias);
				}
				ImGui::BulletText("%s = %s", p.name.c_str(), v.c_str());
			}
			ImGui::TreePop();
		}
	}

	// ---- stages
	ImGui::SeparatorText(Fmt(tr("Stages (%zu)"), def->stages.size()).c_str());
	if (ImGui::BeginTable("stages", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
		ImGui::TableSetupColumn(tr("Stage"), ImGuiTableColumnFlags_WidthStretch, 0.7f);
		ImGui::TableSetupColumn(tr("Done"), ImGuiTableColumnFlags_WidthStretch, 0.5f);
		ImGui::TableSetupColumn(tr("Journal entry"), ImGuiTableColumnFlags_WidthStretch, 6.0f);
		ImGui::TableHeadersRow();
		for (const auto& s : def->stages) {
			bool done = false;
			for (const auto& [st, d] : q->stages) {
				done |= st == static_cast<std::int16_t>(s.index) && d;
			}
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::Text("%u", s.index);
			ImGui::TableNextColumn();
			if (done) {
				TextColored(theme::Good(), tr("done"));
			}
			ImGui::TableNextColumn();
			std::string text;
			for (const auto& l : s.logs) {
				if (!l.text.empty()) {
					text += (text.empty() ? "" : "\n") + l.text;
				}
			}
			if (s.completes()) {
				TextColored(theme::Good(), tr("[completes the quest]"));
			}
			if (s.fails()) {
				TextColored(theme::Bad(), tr("[fails the quest]"));
			}
			if (!text.empty()) {
				ImGui::TextWrapped("%s", text.c_str());
			}
		}
		ImGui::EndTable();
	}

	// ---- objectives
	ImGui::SeparatorText(Fmt(tr("Objectives (%zu)"), def->objectives.size()).c_str());
	if (ImGui::BeginTable("objs", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
		ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthStretch, 0.5f);
		ImGui::TableSetupColumn(tr("In this save"), ImGuiTableColumnFlags_WidthStretch, 1.4f);
		ImGui::TableSetupColumn(tr("Objective"), ImGuiTableColumnFlags_WidthStretch, 5.0f);
		ImGui::TableHeadersRow();
		for (const auto& o : def->objectives) {
			int state = 0;
			for (const auto& os : q->objectives) {
				if (os.index == o.index) {
					state = os.state;
				}
			}
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::Text("%u", o.index);
			ImGui::TableNextColumn();
			const bool shown = state == 1 || state == 3 || state == 5;
			if (shown && (q->completed() || !q->running())) {
				TextColored(theme::Warn(), quests::ObjectiveStateText(state));
			} else {
				ImGui::TextUnformatted(quests::ObjectiveStateText(state));
			}
			ImGui::TableNextColumn();
			ImGui::TextWrapped("%s", o.text.c_str());
		}
		ImGui::EndTable();
	}
}

// (124) New Vegas: the quest's actions in the running game through ReSaverHelper for New Vegas 2 (the game's own console
// commands: SetStage, StartQuest, StopQuest, ResetQuest, CompleteAllObjectives + CompleteQuest, SetObjectiveDisplayed /
// SetObjectiveCompleted). Stage scripts run as the game runs them; nothing here changes the save file.
void App::drawQuestActionsFNV(const quests::QuestState& a_q)
{
	const auto info = _live.info();
	const bool live = info.connected && info.inGame && info.runtime == "NV" && std::atoi(info.helperVersion.c_str()) >= 2;
	const auto id = a_q.formID;
	const auto hex = Fmt("%08X", id);
	ImGui::Spacing();
	ImGui::SeparatorText(tr("In the running game"));
	if (!info.connected || info.runtime != "NV") {
		Dim(tr("Start New Vegas with xNVSE and ReSaverHelper for New Vegas (the optional file on ReSaver Plus's New Vegas page), and load your "
			"save: the buttons below then change this quest in the game, the way the game's own console commands do."));
	} else if (std::atoi(info.helperVersion.c_str()) < 2) {
		TextColored(theme::Caution(), Fmt(tr("The game has ReSaverHelper for New Vegas %s: quests need version 2. Update it from the New Vegas page."),
										  info.helperVersion.c_str()));
	} else if (!info.inGame) {
		TextColored(theme::Caution(), tr("Connected, but no save is loaded in the game yet."));
	}
	auto simple = [this, id](const char* a_cmd, const std::string& a_what) {
		_status = tr("Asking the game: ") + a_what + "...";
		_live.request({ a_cmd, Fmt("%08X", id), liveNotifyMode(), "ReSaver++: " + a_what }, [this, id, a_what](const LiveLink::Reply& r) {
			if (!LiveLink::Ok(r)) {
				_status = tr("The game could not do it: ") + LiveLink::Error(r);
			} else {
				const auto f = LiveLink::Field(r, 0);
				_status = f == "1" ? tr("Done in game: ") + a_what + tr(". Save in the game to keep it.")
				        : f == "?" ? tr("The game is still busy with it: ") + a_what + "."
				                   : tr("The game did not do it: ") + a_what + ".";
			}
			liveQuest(id);
		});
	};
	ImGui::BeginDisabled(!live);
	ImGui::TextUnformatted(tr("Set stage:"));
	ImGui::SameLine();
	ImGui::SetNextItemWidth(ui::S(120));
	ImGui::InputInt("##nvstage", &_nvStageEdit, 1, 10);
	_nvStageEdit = std::clamp(_nvStageEdit, 0, 255);
	ImGui::SameLine();
	if (ImGui::Button(tr("Set stage in game"))) {
		liveSetStage(id, static_cast<std::uint16_t>(_nvStageEdit), Fmt(tr("quest %s set to stage %d"), hex.c_str(), _nvStageEdit));
	}
	tips::Tip(tr("SetStage: the game runs that stage's script (its rewards, journal entries and follow-up quests happen as normal). The "
				 "stages this save has done are listed above; the quest's own stages are in FNVEdit."));
	if (ImGui::Button(tr("Start quest in game"))) {
		simple("START", Fmt(tr("started quest %s"), hex.c_str()));
	}
	tips::Tip(tr("StartQuest: the quest starts running (its start-up script runs)."));
	ImGui::SameLine();
	if (ImGui::Button(tr("Mark completed"))) {
		simple("COMPLETE", Fmt(tr("marked quest %s completed"), hex.c_str()));
	}
	tips::Tip(tr("CompleteAllObjectives, then CompleteQuest: the quest is marked done in the Pip-Boy. No stage script runs, so no reward is given."));
	ImGui::SameLine();
	if (ImGui::Button(tr("Stop quest in game"))) {
		simple("STOP", Fmt(tr("stopped quest %s"), hex.c_str()));
	}
	tips::Tip(tr("StopQuest: the quest stops running; its stages done and objectives stay as they are."));
	ImGui::SameLine();
	if (ImGui::Button(tr("Reset quest in game"))) {
		simple("RESET", Fmt(tr("reset quest %s"), hex.c_str()));
	}
	tips::Tip(tr("ResetQuest: the quest goes back to how its plugin starts it (stages not done, variables reset), as if it never ran."));
	if (!a_q.objectives.empty()) {
		ImGui::Spacing();
		Dim(tr("Objectives (as this save has them): show, hide, complete or un-complete one in the game."));
		for (const auto& o : a_q.objectives) {
			ImGui::PushID(static_cast<int>(o.index));
			ImGui::BulletText(tr("objective %d: %s"), o.index, quests::ObjectiveStateText(o.state));
			auto set = [&](int a_shown, int a_done, const std::string& a_what) {
				_status = tr("Asking the game: ") + a_what + "...";
				_live.request({ "APPLY", "objectiveset", Fmt("%08X", id), std::to_string(o.index), std::to_string(a_shown), std::to_string(a_done) },
					[this, id, a_what](const LiveLink::Reply& r) {
						_status = LiveLink::Ok(r) && LiveLink::Field(r, 0) == "1" ? tr("Done in game: ") + a_what + tr(". Save in the game to keep it.")
						                                                          : tr("The game could not do it: ") + (LiveLink::Ok(r) ? LiveLink::Field(r, 1) : LiveLink::Error(r));
						liveQuest(id);
					});
			};
			ImGui::SameLine();
			if (ImGui::SmallButton(tr("show"))) {
				set(1, 0, Fmt(tr("objective %d of %s shown"), o.index, hex.c_str()));
			}
			ImGui::SameLine();
			if (ImGui::SmallButton(tr("complete"))) {
				set(1, 1, Fmt(tr("objective %d of %s completed"), o.index, hex.c_str()));
			}
			ImGui::SameLine();
			if (ImGui::SmallButton(tr("hide"))) {
				set(0, 0, Fmt(tr("objective %d of %s hidden"), o.index, hex.c_str()));
			}
			ImGui::PopID();
		}
	}
	ImGui::EndDisabled();
}
