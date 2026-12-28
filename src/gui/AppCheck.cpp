// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Save check: everything ReSaver++ noticed about the open save, in one window that opens with the
// save. Each finding says what it means, and each thing that can be done about it says how likely
// it is to break the game, and why:
//   green  = safe: removes only what the game can no longer use, or changes nothing in the save
//   yellow = caution: safe in the normal case, read why before doing it
//   red    = risky: likely to break a mod or quest, or ReSaver++ cannot be sure; better not
#include "App.h"
#include "Ui.h"
#include "Watchdog.h"

#include "Platform.h"
#include "Theme.h"
#include "Tips.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <set>
#include <fstream>
#include <filesystem>
#include <cstdio>

using namespace ess;

namespace
{
	// the game's limit on the player's journal list (iMaxQuestObjectives, SkyrimSE.exe 1.6.1170: 3000) and when to say so
	constexpr unsigned    kJournalLimit = 3000;

	// (123) the limit Bigger Quest Journal set the last time the game ran: its log, Documents\My Games\<game>\SKSE\
	// BiggerQuestJournal.log, has "iMaxQuestObjectives 3000 -> 20000" lines; the last one is the value in use. 0 if there
	// is no such log (the mod is not installed, or the game never ran with it).
	unsigned BiggerJournalLimit(const std::vector<std::filesystem::path>& a_skseFolders)
	{
		std::filesystem::file_time_type newest{};
		unsigned                        limit = 0;
		for (const auto& d : a_skseFolders) {
			const auto      f = d / "BiggerQuestJournal.log";
			std::error_code ec;
			const auto      t = std::filesystem::last_write_time(f, ec);
			if (ec || (limit && t <= newest)) {
				continue;
			}
			std::ifstream in(f, std::ios::binary);
			std::string   line;
			unsigned      v = 0;
			while (std::getline(in, line)) {
				const auto at = line.find("iMaxQuestObjectives ");
				const auto arrow = at == std::string::npos ? std::string::npos : line.find("-> ", at);
				if (arrow != std::string::npos) {
					v = static_cast<unsigned>(std::strtoul(line.c_str() + arrow + 3, nullptr, 10));
				}
			}
			if (v) {
				limit = v;
				newest = t;
			}
		}
		return limit;
	}

	std::string Fmt(const char* f, auto... args)
	{
		char buf[1024];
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

	void Wrapped(std::uint32_t col, const std::string& s)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, col);
		ImGui::TextWrapped("%s", s.c_str());
		ImGui::PopStyleColor();
	}

	std::uint32_t RiskColor(App::Risk r)
	{
		switch (r) {
		case App::Risk::kSafe: return theme::Good();
		case App::Risk::kCaution: return theme::Caution();
		case App::Risk::kRisky: return theme::Bad();
		default: return theme::Dim();
		}
	}

	const char* RiskWord(App::Risk r)
	{
		switch (r) {
		case App::Risk::kSafe: return tr("SAFE");
		case App::Risk::kCaution: return tr("CAUTION");
		case App::Risk::kRisky: return tr("RISKY");
		default: return tr("INFO");
		}
	}

	// the object a flood's calls are made on, with what the plugins say about it
	std::string FloodTarget(const flood::Target& t, const PluginDB* db)
	{
		if (!t.found) {
			return Fmt(tr("an object that is no longer in the save (%llX)"), static_cast<unsigned long long>(t.object));
		}
		const std::string form = (db ? db->describe(t.form) : std::string());
		const std::string formText = Fmt("%08X", t.form) + (form.empty() ? "" : " " + form) + " (" + t.plugin + ")";
		if (t.alias) {
			std::string alias;
			if (const auto* q = db ? db->quest(t.form) : nullptr) {
				if (const auto it = q->aliases.find(t.aliasID); it != q->aliases.end() && !it->second.empty()) {
					alias = " '" + it->second + "'";
				}
			}
			return Fmt(tr("the alias%s (alias %u) of quest %s"), alias.c_str(), t.aliasID, formText.c_str());
		}
		if (t.effect) {
			return Fmt(tr("a magic effect on actor %s"), formText.c_str());
		}
		return formText;
	}

	// a filled dot in the risk colour, on the current line
	void Dot(App::Risk r)
	{
		// a shape as well as a colour (circle / triangle / square), so colour-blind players can tell them apart
		theme::RiskMark(r == App::Risk::kSafe ? 0 : r == App::Risk::kCaution ? 1 : r == App::Risk::kRisky ? 2 : -1);
	}

	// a button tinted with the risk colour
	bool RiskButton(const std::string& a_label, App::Risk a_risk, bool a_enabled)
	{
		ImVec4 c = ImGui::ColorConvertU32ToFloat4(RiskColor(a_risk));
		const bool light = theme::IsLight();
		auto       mix = [&](float k, float a) { return ImVec4(c.x * k, c.y * k, c.z * k, a); };
		ImGui::PushStyleColor(ImGuiCol_Button, mix(light ? 1.0f : 0.55f, light ? 0.22f : 0.55f));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, mix(light ? 1.0f : 0.7f, light ? 0.38f : 0.75f));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, mix(light ? 1.0f : 0.85f, light ? 0.55f : 0.9f));
		ImGui::BeginDisabled(!a_enabled);
		const bool pressed = ImGui::Button(a_label.c_str(), ImVec2(ui::S(330), 0));
		ImGui::EndDisabled();
		ImGui::PopStyleColor(3);
		return pressed && a_enabled;
	}
}

// ---- what is in the save -------------------------------------------------------------------------

std::vector<App::CheckItem> App::checkItems()
{
	// Asked for up to three times a frame (menu bar, Overview, Save check): worked out at most twice a second, at once
	// after anything it shows changed (invalidateCheck). It used to read plugins.txt and stat files every time: under
	// Wine each such call is slow, and it slowed every frame.
	const double now = ImGui::GetTime();
	if (_checkCache && _checkSave == _save.get() && _checkGen == _editGen && now < _checkNext) {
		return *_checkCache;
	}
	auto v = computeCheckItems();
	_checkCache = std::make_shared<std::vector<CheckItem>>(v);
	_checkSave = _save.get();
	_checkGen = _editGen;
	_checkNext = now + 0.5;
	return v;
}

std::vector<App::CheckItem> App::computeCheckItemsFNV()
{
	std::vector<CheckItem> v;
	if (_readOnly) {
		CheckItem it;
		it.level = Risk::kRisky;
		it.title = tr("This save is damaged: opened read-only");
		std::string list;
		for (const auto& pr : _save->problems) {
			list += "\n  - " + pr;
		}
		it.what = tr("Its structure does not add up, or it uses a layout ReSaver++ does not fully understand:") + list;
		v.push_back(std::move(it));
	}
	{
		CheckItem it;
		it.level = Risk::kInfo;
		it.title = tr("Fallout New Vegas: what ReSaver Plus reads in this save");
		std::size_t bad = 0;
		for (const auto& c : _save->changeForms) {
			bad += fnv::Decode(*_save, c).ok ? 0 : 1;
		}
		it.what = Fmt(tr("Everything: the header, the screenshot, the %zu plugins and all %zu change forms (inventories, positions, quests, "
						 "actors and their AI, the player), %zu of which could not be read; it writes the save back byte for byte. New "
						 "Vegas saves have no Papyrus section: the game's scripts keep their variables inside the change forms (script "
						 "leftovers of removed mods are checked below)."),
			_save->plugins.full.size(), _save->changeForms.size(), bad);
		if (bad) {
			it.level = Risk::kCaution;
		}
		v.push_back(std::move(it));
	}
	// (124) script cleanups: scripts of removed mods and script variables that hold their forms
	if (!_missing.empty() && !_readOnly) {
		const auto r = fnv::CleanScripts(*_save, [this](const std::string& a_pl) { return missingPlugin(a_pl); }, true);
		if (r.deadScripts || r.deadVars) {
			CheckItem it;
			it.level = Risk::kCaution;
			it.title = Fmt(tr("%zu script(s) and %zu script variable(s) belong to removed mods"), r.deadScripts, r.deadVars);
			it.what = tr("New Vegas keeps a script's variables in the change form of the reference that runs it. These references still name a "
						 "script from a mod that is no longer in your load order, or keep a variable that points at one of its forms.");
			for (std::size_t i = 0; i < r.examples.size() && i < 8; ++i) {
				it.what += "\n  - " + formText(r.examples[i].first) + Fmt(tr(": script %08X"), r.examples[i].second);
			}
			CheckOption o;
			o.label = tr("Remove the dead scripts and clear those variables");
			o.risk = Risk::kCaution;
			o.why = tr("Takes the removed mods' script data off these references and sets variables holding their forms to none. Safe for mods "
					   "you removed for good; a mod you only disabled loses that script data.");
			o.act = [this] {
				const auto w = fnv::CleanScripts(*_save, [this](const std::string& a_pl) { return missingPlugin(a_pl); }, false);
				markChanged(Fmt(tr("Script cleanup: %zu script(s) removed, %zu variable(s) cleared, %zu record(s) changed"), w.deadScripts,
					w.deadVars, w.forms));
			};
			it.options.push_back(std::move(o));
			v.push_back(std::move(it));
		}
	}
	if (!_missing.empty()) {
		std::size_t gone = 0, disabled = 0;
		std::string list;
		for (std::size_t i = 0; i < _missing.size(); ++i) {
			const auto& m = _missing[i];
			(m.installed ? disabled : gone) += 1;
			if (i < 20) {
				list += "\n  - " + m.plugin;
			}
		}
		CheckItem it;
		it.level = Risk::kCaution;
		it.title = Fmt(tr("%zu mod(s) in this save are not in your load order"), _missing.size());
		it.what = (_installKnown ? Fmt(tr("Not in %s: %zu no longer installed, %zu installed but not enabled."), _missingSource.c_str(), gone, disabled)
								 : Fmt(tr("Not in %s."), _missingSource.c_str())) +
				  list;
		CheckOption o;
		o.label = tr("Review and remove their leftovers...");
		o.risk = Risk::kCaution;
		o.why = tr("Writes a NEW save without them; the original is not touched. Safe for mods you removed for good. A mod you only "
				   "disabled (for a test, or in another profile) would lose its progress and settings: those are not ticked.");
		o.act = [this] {
			_missingDismissed = false;
			for (auto& m : _missing) {
				m.planned = false;
			}
			_missingOpen = true;
		};
		it.options.push_back(std::move(o));
		v.push_back(std::move(it));
	}
	return v;
}

std::vector<App::CheckItem> App::computeCheckItems()
{
	std::vector<CheckItem> v;
	if (!_save) {
		return v;
	}
	watchdog::Step checkStep("Save check items");
	if (sf() && !sfPapyrus()) {
		return computeCheckItemsSF();  // Starfield, its script data not read (AppStarfield.cpp)
	}
	if (fnv()) {
		return computeCheckItemsFNV();  // Fallout New Vegas: no Papyrus, change forms not decoded
	}
	auto* p = _save->papyrus();
	const auto info = _live.info();

	// damaged save: nothing can be written
	if (_readOnly) {
		CheckItem it;
		it.level = Risk::kRisky;
		it.title = tr("This save is damaged: opened read-only");
		std::string list;
		for (const auto& pr : _save->problems) {
			list += "\n  - " + pr;
		}
		it.what = tr("Its structure does not add up, or it uses a layout ReSaver++ does not fully understand:") + list +
				  tr("\nYou can look at everything, but ReSaver++ will not write it back (that could lose or invent data). "
				  "Load an earlier save in the game, or report this with the file.");
		v.push_back(std::move(it));
	}

	// the game wrote this save without its script data (Papyrus::invalid)
	if (p && p->invalid && sf()) {
		CheckItem it;
		it.level = Risk::kRisky;
		it.title = tr("The game saved this file WITHOUT its script data: Starfield will not load it");
		it.what = tr("The script data of this save is only a marker that says it is invalid (the game could not pause its script engine "
				  "when it saved). Starfield's loader then reports \"The save game is corrupt and cannot be loaded.\" (Starfield.exe 1.16.244). "
				  "ReSaver Plus cannot make up the missing script data. Load an earlier save in the game.");
		v.push_back(std::move(it));
	} else if (p && p->invalid) {
		CheckItem it;
		it.level = Risk::kRisky;
		it.title = tr("The game saved this file WITHOUT its script data");
		it.what = tr("When it made this save, the game could not pause its script engine (it gives up after 30 seconds), so it marked "
				  "the script data as invalid and wrote none of it. Loading this save, the game ignores scripts' saved state entirely: "
				  "quests and mods lose what their scripts were doing and holding.\n"
				  "The usual cause is a script thread that nothing will ever resume, often left by deleting a suspended stack or a "
				  "queued call without its thread (older ReSaver Plus versions and the old ReSaver did that). Every save made in that "
				  "game session is affected.\n"
				  "Do not play on from this save. Open the save you loaded before it in ReSaver Plus: the Save check offers to remove "
				  "such threads. Then load that one in the game and save again.");
		v.push_back(std::move(it));
	}

	// change forms whose compressed data cannot be decompressed (ops::Report::damaged, cf::DamagedForms)
	if (_report && !_report->damaged.empty()) {
		CheckItem it;
		it.level = Risk::kCaution;
		it.title = Fmt(tr("%zu change form(s) could not be read: zlib data damaged"), _report->damaged.size());
		std::string list;
		for (std::size_t i = 0; i < _report->damaged.size() && i < 12; ++i) {
			const auto& d = _report->damaged[i];
			list += Fmt("\n  - %08X (%s): %s", d.formID, _save->cfTypeName(_save->changeForms[d.index]), d.why.c_str());
		}
		if (_report->damaged.size() > 12) {
			list += Fmt(tr("\n  - and %zu more"), _report->damaged.size() - 12);
		}
		it.what = tr("The compressed data of these change forms does not unpack to the size the save gives:") + list +
				  tr("\nReSaver++ shows them as unreadable and every check and tool skips them; everything else works as usual. Saving "
				  "writes them back exactly as they were. If the game misbehaves with one of these forms, load an earlier save.");
		const auto first = _save->changeForms[_report->damaged.front().index].refID.data;
		CheckOption o;
		o.label = tr("Show it in Change forms");
		o.risk = Risk::kSafe;
		o.why = tr("Only shows information.");
		o.act = [this, first] {
			select(Cat::kChangeForms, first);
			_showCheck = false;
		};
		it.options.push_back(std::move(o));

		// reset them: delete their change forms, so the game builds each again from its plugin. Not the player
		// (00000014 / 00000007: that would reset the character) and not created FF forms (they exist only in the
		// save: deleting one removes the object itself).
		std::set<std::uint32_t> reset;
		std::size_t             player = 0, created = 0, quests = 0;
		for (const auto& d : _report->damaged) {
			if (d.formID == 0x14 || d.formID == 0x7) {
				++player;
			} else if ((d.formID >> 24) == 0xFF) {
				++created;
			} else {
				reset.insert(_save->changeForms[d.index].refID.data);
				if (std::string_view(_save->cfTypeName(_save->changeForms[d.index])) == "QUST") {
					++quests;
				}
			}
		}
		if (!reset.empty()) {
			CheckOption r;
			r.label = Fmt(tr("Reset %zu damaged form(s)"), reset.size());
			r.risk = Risk::kCaution;
			std::string why = tr("Deletes their saved changes, so the game builds each one again from its plugin, as if it had never been "
								 "touched in play: an NPC's position, inventory and whether it is alive, a door's lock, a container's "
								 "contents go back to how the mod sets them up. The damaged data is gone with it.");
			if (quests) {
				why += " " + Fmt(tr("%zu of them are quests: their progress starts over."), quests);
			}
			if (player) {
				why += " " + std::string(tr("Your own character is damaged too: that one is left alone (resetting it would reset you)."));
			}
			if (created) {
				why += " " + Fmt(tr("%zu were made during play (FF forms): left alone, since deleting one removes the object itself."), created);
			}
			why += " " + std::string(tr("Keep the original save."));
			r.why = why;
			r.act = [this, reset] {
				confirm(tr("Reset damaged forms"),
					Fmt(tr("Delete the saved changes of %zu damaged form(s)? The game builds them again from their mods on the next load.\n\n"
						   "Only the save in memory changes: write it with File > Save As under a new name."),
						reset.size()),
					[this, reset] {
						markEdited(Fmt(tr("Reset %zu damaged form(s) to how their mods define them"), ops::DeleteChangeForms(*_save, reset)));
					});
			};
			it.options.push_back(std::move(r));
		}
		v.push_back(std::move(it));
	}

	// threads nothing will resume (ops::StrandedThreads): verified in SkyrimSE.exe 1.6.1170 only
	if (p && !p->invalid && !_save->isFO4() && !_save->isLE()) {
		std::optional<watchdog::Step> st(std::in_place, "stranded threads (ops::StrandedThreads)");
		const auto stranded = ops::StrandedThreads(*p);
		st.reset();
		if (!stranded.empty()) {
			CheckItem it;
			it.level = Risk::kRisky;
			it.title = Fmt(tr("%zu script thread(s) are waiting for nothing"), stranded.size());
			it.what = sf() ? tr("These threads are not suspended, have no queued call, are not waiting for a latent function or a guard and have no "
							  "latent result waiting, so nothing will ever run or end them. None of the 24 Starfield saves we have has one; "
							  "they are left by deleting a queued call or a suspended stack without its thread. In Skyrim such a thread keeps "
							  "the game from pausing its scripts to save, and later saves lose their script data; in Starfield that part was "
							  "not checked in the game's code.")
						   : tr("These threads are not suspended, have no queued call and are not waiting on a timer, so the game will never run "
					  "or end them. Worse, while one is there the game cannot pause its scripts when you save: each save takes 30 seconds "
					  "longer and is written WITHOUT any script data. A save the game made has none of these; they are left by deleting "
					  "a suspended stack or a queued call without its thread.");
			CheckOption o;
			o.label = tr("Remove the stranded threads");
			o.risk = sf() ? Risk::kCaution : Risk::kSafe;
			o.why = sf() ? tr("Nothing holds them, so the game cannot run them again. What a waiting thread is was read in Starfield.exe (its "
							  "waiting list); that removing one changes nothing else was checked in Skyrim only: keep the original save.")
						 : tr("They can never run again, so removing them changes nothing the game would do, and it can pause its scripts to save again.");
			o.act = [this, n = stranded.size()] {
				confirm(tr("Remove the stranded threads"),
					Fmt(tr("Delete %zu script thread(s) that nothing will ever resume?\n\nOnly the save in memory changes: write it with "
						   "File > Save As."),
						n),
					[this] {
						const auto r = ops::RemoveStrandedThreads(*_save->papyrus());
						markEdited(Fmt(tr("Removed %zu stranded threads"), r.threads));
					});
			};
			it.options.push_back(std::move(o));
			v.push_back(std::move(it));
		}
	}

	// the newest crash log came after this save and names one of its spawned or leveled actors
	std::optional<watchdog::Step> cst(std::in_place, "crash log check");
	static const CrashCheck noCrash;
	const auto& cc = sf() ? noCrash : crashCheck();
	cst.reset();
	if (!cc.suspects.empty()) {
		CheckItem it;
		it.level = Risk::kRisky;
		std::string ids;
		for (const auto& f : cc.suspects) {
			ids += (ids.empty() ? "" : ", ") + Fmt("%08X", f.target);
		}
		it.title = Fmt(tr("Your newest crash log names %s from this save"), cc.suspects.size() == 1 ? (tr("spawned NPC ") + ids).c_str()
		                                                                                        : Fmt(tr("%zu spawned NPCs"), cc.suspects.size()).c_str());
		it.what = Fmt(tr("The game crashed%s%s while working on %s, a spawned or leveled NPC this save has (%s). A crash while loading a "
					  "save is often one such NPC whose saved data no longer fits your mods. The log may name its base NPC first (an NPC "
					  "FF......); the game rebuilds that at every load, so it is not in the save: the NPC itself is."),
			cc.time.empty() ? "" : tr(" on "), cc.time.c_str(), ids.c_str(), platform::ToUtf8(cc.file.filename()).c_str());
		for (const auto& f : cc.suspects) {
			CheckOption o;
			o.label = Fmt(tr("Remove NPC %08X from the save"), f.target);
			o.risk = Risk::kCaution;
			o.why = tr("Deletes only this NPC's saved data; the game drops it when the save loads, and a mod that spawns it can make a new one. "
					"Write the save with File > Save As and load that.");
			const auto raw = f.refRaw;
			const auto id = f.target;
			o.act = [this, raw, id] {
				confirm(Fmt(tr("Remove NPC %08X"), id),
					Fmt(tr("Delete the saved data of spawned/leveled NPC %08X, which your newest crash log names?\n\nOnly the save in memory "
						"changes: write it with File > Save As (under a new name) and load that."),
						id),
					[this, raw, id] {
						ops::DeleteChangeForms(*_save, { raw });
						markEdited(Fmt(tr("Removed NPC %08X (named in the crash log)"), id));
					});
			};
			it.options.push_back(std::move(o));
		}
		CheckOption o;
		o.label = tr("Open the crash log...");
		o.risk = Risk::kSafe;
		o.why = tr("Only shows information: every form the log names and what this save has of each.");
		o.act = [this] {
			_showCrashLog = true;
			_clogLoaded = false;
			_showCheck = false;
		};
		it.options.push_back(std::move(o));
		v.push_back(std::move(it));
	}

	// mods no longer in the load order, scripts no longer installed
	if (!_missing.empty() || !_missingScripts.empty() || !_unfoundScripts.empty()) {
		std::size_t gone = 0, disabled = 0;
		for (const auto& m : _missing) {
			(m.installed ? disabled : gone) += 1;
		}
		CheckItem it;
		const bool suspect = _orderSuspect || _scanSuspect;
		it.level = suspect ? Risk::kRisky : Risk::kCaution;
		it.title = !_missing.empty() ? Fmt(tr("%zu mod(s) in this save are not in your load order"), _missing.size())
									 : Fmt(tr("%zu script(s) in this save are no longer installed"), _missingScripts.size() + _unfoundScripts.size());
		std::string w;
		if (!_missing.empty()) {
			w = _installKnown ? Fmt(tr("Not in %s: %zu no longer installed, %zu installed but not enabled. "), _missingSource.c_str(), gone, disabled)
							  : Fmt(tr("Not in %s. "), _missingSource.c_str());
		}
		if (!_missingScripts.empty()) {
			w += Fmt(tr("%zu script(s) the game could not load because their files are gone. "), _missingScripts.size());
		}
		if (!_unfoundScripts.empty()) {
			w += Fmt(tr("%zu script(s) were not found in your mods, but the game still had them when it saved (probably fine). "), _unfoundScripts.size());
		}
		w += tr("Their scripts and saved data are leftovers the game no longer uses.");
		if (!_installKnown && scanning()) {
			w += tr("\nStill scanning your mods: until it is done, uninstalled mods cannot be told from disabled ones.");
		}
		if (suspect) {
			w += tr("\nBUT the load order or the mods folder ReSaver++ read does not match this save (wrong MO2 profile, old plugins.txt, "
				 "or archives that could not be read). Cleaning now could remove mods you still use. Check Options > Settings first.");
		}
		it.what = w;
		CheckOption o;
		o.label = tr("Review and remove their leftovers...");
		o.risk = suspect ? Risk::kRisky : Risk::kCaution;
		o.why = suspect ? tr("The mod list looks wrong, so nothing is ticked. Removing a mod you still use deletes its progress and settings.")
						: tr("Writes a NEW save without them; the original is not touched. Safe for mods you removed for good. A mod you only "
						  "disabled (for a test, or in another profile) would lose its progress and settings: those are not ticked.");
		o.act = [this] {
			_missingDismissed = false;
			for (auto& m : _missing) {
				m.planned = false;
			}
			_missingOpen = true;
		};
		it.options.push_back(std::move(o));
		v.push_back(std::move(it));
	}

	// the player cannot use furniture: AI switched off and/or a stuck "walk to" job (cf::FindStuckPlayerMovement)
	if (_report && _report->stuck.found) {
		const auto& st = _report->stuck;
		CheckItem   it;
		it.level = Risk::kRisky;
		it.title = tr("The player cannot use furniture: chairs, beds and crafting stations do nothing");
		it.what = cf::StuckMovementText(st);
		CheckOption o;
		o.label = tr("Fix: player can use furniture again");
		const bool checked = !_save->isLE();  // confirmed in Skyrim Special Edition
		o.risk = checked ? Risk::kSafe : Risk::kCaution;
		o.why = checked ? tr("Switches the player's AI back on and sets the \"walk to\" part of the player's movement back to idle, as a new "
							 "character has them. Nothing else in the save changes. Checked in game: chairs and beds worked again.")
						: tr("Switches the player's AI back on and sets the \"walk to\" part of the player's movement back to idle, as a new "
							 "character has them. Nothing else in the save changes. Checked in game in Skyrim Special Edition only, not in this "
							 "game: keep the original save.");
		o.act = [this] {
			const std::string why = cf::ClearStuckPlayerMovement(*_save);
			if (!why.empty()) {
				_error = tr("Could not change the player: ") + why;
				return;
			}
			_pvLoaded = false;  // Edit player reads the player again
			markEdited(tr("The player can use furniture again"));
		};
		it.options.push_back(std::move(o));
		v.push_back(std::move(it));
	}

	if (_report && p) {
		const auto& r = *_report;

		// scripts stuck in wait loops
		for (const auto& s : r.loopingScripts) {
			CheckItem it;
			it.level = Risk::kCaution;
			it.title = tr("Script '") + s + tr("' is running in many copies at once");
			it.what = tr("Dozens of its threads sit in wait loops. A script that never stops (like the Firefly bug) slows the whole script "
					  "engine, and it gets worse with every save.");
			CheckOption o;
			o.label = tr("Purge ") + s;
			o.risk = Risk::kCaution;
			o.why = tr("Removes all of its threads and its data, plus the spawned objects they sit on. Right for a runaway script. If it belongs "
					"to a mod you use, that mod's feature restarts or stops until the mod starts it again.");
			const std::string name = s;
			o.act = [this, name] {
				confirm(tr("Purge ") + name,
					tr("Remove every thread, suspended stack, function message and instance of '") + name +
						tr("', plus the spawned objects they sit on?\n\nOnly the save in memory changes: write it with File > Save As."),
					[this, name] {
						auto x = ops::PurgeScript(*_save, name, true);
						markEdited(Fmt(tr("Purged %s: %zu threads, %zu instances, %zu spawned objects"), name.c_str(), x.threads, x.instances, x.forms) +
								   keptNote(x.kept));
					});
			};
			it.options.push_back(std::move(o));
			v.push_back(std::move(it));
		}

		// script-call floods: one script's event queued over and over (flood::Find)
		for (const auto& f : r.floods) {
			CheckItem it;
			it.level = Risk::kCaution;
			it.title = Fmt(tr("Script lag: %zu calls of %s are waiting in the queue"), f.total(), f.key().c_str());
			std::string on;
			if (!f.targets.empty()) {
				on = FloodTarget(f.targets.front(), _db.get());
				if (f.objects > 1) {
					on += Fmt(tr(" (%zu of them; %zu objects in all)"), f.targets.front().calls, f.objects);
				}
			}
			it.what = Fmt(tr("Events are queued faster than the game can run them: script lag. The event %s of the script %s was "
						  "queued %zu times%s%s."),
				f.event.c_str(), f.script.c_str(), f.total(), on.empty() ? "" : tr(", made on "), on.c_str());
			if (const auto* prov = _sources->providers(f.script); prov && !prov->empty()) {
				it.what += Fmt(tr(" The script comes from %s."), prov->front().mod.c_str());
			} else if (!f.targets.empty() && f.targets.front().found && !f.targets.front().plugin.empty()) {
				it.what += Fmt(tr(" The object it runs on comes from %s."), f.targets.front().plugin.c_str());
			}
			it.what += "\n" + Fmt(tr("%zu of these calls have not started: not one line of the event has run."), f.notStarted);
			if (f.runningNow) {
				it.what += Fmt(tr(" Right now %zu thread(s) are running this event; they are left alone."), f.runningNow);
			}
			it.what += "\n" + std::string(tr("Clearing drops only the events that never ran, which is usually harmless: the game behaves as if they "
										"had not fired. It comes back unless the cause is fixed."));
			if (EqualsNoCase(f.event, "OnMagicEffectApply") || EqualsNoCase(f.event, "OnMagicEffectApplyEx")) {
				it.what += " " + std::string(tr("The usual cause of an OnMagicEffectApply flood is a cloak or aura spell, or a mod applying effects "
											  "in a loop, on that actor: each effect applied fires the event once more."));
			} else if (EqualsNoCase(f.event, "OnHit")) {
				it.what += " " + std::string(tr("OnHit fires for every hit, also from spells, cloaks and auras that hit again and again."));
			} else {
				it.what += " " + std::string(tr("Look for a mod that makes this event happen over and over."));
			}
			if (f.running + f.other + f.messages) {
				it.what += "\n" + Fmt(tr("Left alone: %zu call(s) whose thread already runs, %zu that something else in the save still names, "
										"%zu queued message(s)."),
								   f.running, f.other, f.messages);
			}
			const bool verified = !fo4() && !_save->isLE() && !sf();
			CheckOption o;
			o.label = Fmt(tr("Clear %zu queued calls"), f.notStarted);
			o.risk = verified ? Risk::kSafe : Risk::kCaution;
			o.why = verified ? tr("Removes only calls that never started, each with its thread (nothing else names them). Checked in SkyrimSE.exe: "
								 "a call that has not started has run nothing, so the game is left as if the event had not fired.")
							 : tr("Removes only calls that never started, each with its thread. What the game does with such calls was checked "
								 "in Skyrim Special Edition only, not in this game.");
			o.enabled = f.notStarted > 0;
			const std::string key = f.key();
			o.act = [this, key, n = f.notStarted] { clearFloods({ key }, n); };
			it.options.push_back(std::move(o));
			if (&f == &r.floods.front() && r.floods.size() > 1) {
				std::size_t all = 0;
				for (const auto& g : r.floods) {
					all += g.notStarted;
				}
				CheckOption a;
				a.label = Fmt(tr("Clear all floods (%zu queued calls)"), all);
				a.risk = verified ? Risk::kSafe : Risk::kCaution;
				a.why = tr("The same for every flood in this list.");
				a.enabled = all > 0;
				a.act = [this, all] { clearFloods({}, all); };
				it.options.push_back(std::move(a));
			}
			v.push_back(std::move(it));
		}

		// SkyUI MCM registration jam
		if (r.mcmJam) {
			CheckItem it;
			it.level = Risk::kCaution;
			it.title = tr("SkyUI was still registering MCM menus when this save was made");
			it.what = tr("Loading replays all of that work, which can make menus missing or the game sluggish after loading.");
			CheckOption o;
			o.label = tr("Fix SkyUI MCM registration jam...");
			o.risk = Risk::kSafe;
			o.why = tr("Removes only the stuck registration work. Menus already registered keep their settings; SkyUI registers the rest "
					"again on the next load.");
			o.act = [this] { fixMcmJam(); };
			it.options.push_back(std::move(o));
			v.push_back(std::move(it));
		}

		// scripts that are no longer installed
		if (r.undefinedInstances || r.undefinedThreads) {
			CheckItem it;
			it.level = Risk::kCaution;
			it.title = Fmt(tr("%zu script instance(s) and %zu thread(s) belong to scripts the game could not load"), r.undefinedInstances, r.undefinedThreads);
			it.what = tr("Their script files were not found when this save was made, so the game cannot run them: dead data.");
			CheckOption o;
			o.label = tr("Remove undefined elements");
			o.risk = Risk::kCaution;
			o.why = tr("The game cannot use these scripts any more, but stopping their threads also ends the scripts that called them, which "
					"can leave a quest or mod waiting forever. If that mod is installed again, or a script it extends is only missing for "
					"now, its data still matters. Back up the save and check it in game.");
			o.act = [this, p] {
				confirm(tr("Remove undefined elements"),
					tr("Delete scripts whose .pex is no longer installed, their instances and references, and terminate threads running them?"
					"\n\nOnly the save in memory changes: write it with File > Save As."),
					[this] {
				const auto r = ops::RemoveUndefinedElements(*_save);
				markEdited(Fmt(tr("Removed/terminated %zu undefined elements"), r.removed) + keptNote(r.kept));
			});
			};
			it.options.push_back(std::move(o));
			v.push_back(std::move(it));
		}

		// instances on spawned objects that are gone
		if (r.createdWithoutForm && !sf()) {
			CheckItem it;
			it.level = Risk::kCaution;
			it.title = Fmt(tr("%zu script instance(s) sit on spawned objects that no longer exist"), r.createdWithoutForm);
			it.what = tr("Objects a mod created during play were deleted, but their scripts stayed in the save.");
			CheckOption o;
			o.label = tr("Review missing spawned objects...");
			o.risk = Risk::kCaution;
			o.why = tr("Shows them grouped by mod first. Ticked are those of mods that are not installed; the ones another script still points "
					"to are kept unless you choose otherwise.");
			o.act = [this] { openOrphans(); };
			it.options.push_back(std::move(o));
			v.push_back(std::move(it));
		}

		// instances attached to nothing
		if (r.unattached >= 100) {
			CheckItem it;
			it.level = Risk::kCaution;
			it.title = Fmt(tr("%zu script instance(s) are attached to nothing"), r.unattached);
			it.what = tr("Script data whose object is gone. A few are normal; many slow down loading.");
			CheckOption o;
			o.label = tr("Remove unattached instances");
			o.risk = Risk::kSafe;
			o.why = tr("Nothing in the game can reach these any more.");
			o.act = [this, p] {
				confirm(tr("Remove unattached instances"),
					Fmt(tr("Delete %zu script instances that are attached to nothing?\n\nOnly the save in memory changes: write it with File > Save As."),
						_report ? _report->unattached : 0),
					[this] {
				const auto r = ops::RemoveUnattachedInstances(*_save);
				markEdited(Fmt(tr("Removed %zu unattached instances"), r.removed) + keptNote(r.kept));
			});
			};
			it.options.push_back(std::move(o));
			v.push_back(std::move(it));
		}

		// a busy script engine with no single cause
		std::vector<std::string> heavy;
		if (r.threads >= 300) {
			heavy.push_back(Fmt(tr("%zu running script threads (a healthy save usually has under ~150)"), r.threads));
		}
		if (r.suspended >= 50) {
			heavy.push_back(Fmt(tr("%zu suspended stacks (normal is a handful)"), r.suspended));
		}
		if (r.instances >= 150000) {
			heavy.push_back(Fmt(tr("%zu script instances (very high: every load rebuilds them)"), r.instances));
		}
		if (!heavy.empty()) {
			CheckItem it;
			it.level = Risk::kCaution;
			it.title = tr("The script engine is very busy in this save");
			for (const auto& h : heavy) {
				it.what += "- " + h + "\n";
			}
			it.what += r.floods.empty() ? tr("No single cause was found. The Mods page shows which mod runs the most scripts.")
										: tr("Most of it is the script lag above. The Mods page shows which mod runs the most scripts.");
			CheckOption o;
			o.label = tr("Show the Mods page");
			o.risk = Risk::kSafe;
			o.why = tr("Only shows information.");
			o.act = [this] {
				_cat = Cat::kMods;
				_showCheck = false;
			};
			it.options.push_back(std::move(o));
			v.push_back(std::move(it));
		}
	}

	if (sf()) {
		// Starfield: forms the game will skip, mods gone that still take room, the .sfse; the rest is built on Skyrim's and
		// Fallout 4's change form data, which Starfield's is not decoded into (AppStarfield.cpp)
		checkItemsSF(v);
		{
			watchdog::Step st("bloat check");
			bloatCheckItems(v);
		}
		cosaveCheck(v);
		std::stable_sort(v.begin(), v.end(), [](const CheckItem& a, const CheckItem& b) { return static_cast<int>(a.level) > static_cast<int>(b.level); });
		return v;
	}

	// spawned actors whose base is another actor's temporary leveled base, which the save does not have (ghost::Find)
	if (_report && !_report->ghosts.empty()) {
		const auto& g = _report->ghosts;
		CheckItem   it;
		it.level = Risk::kRisky;
		it.title = Fmt(tr("%zu spawned character(s) name a base the save does not have"), g.size());
		it.what = tr("A script made each of them as a copy of another character's temporary leveled base (PlaceAtMe of "
				  "GetLeveledActorBase). The game never saves that temporary base and deletes it with the character it belongs "
				  "to, so this save names a base it does not contain. When it loads, the game gives that id to whatever has it "
				  "then: nothing (the character has no base) or another character's base (it loads as that one, and can delete "
				  "that one's base). The result differs from load to load: some loads crash (in Actor::LoadGame, in SPID, or when "
				  "a script error names the character) and some do not.\n"
				  "The fix is in the mod that spawns them: it must use GetActorBase. ReSaver Plus does not take them out of the "
				  "save file (the player's record and scripts still name them); it can remove them in the running game, below.\n"
				  "Characters:");
		for (std::size_t i = 0; i < g.size() && i < 8; ++i) {
			it.what += "\n  " + ghost::Describe(*_save, g[i]);
			if (_db && g[i].leveledTemplate) {
				if (const auto n = _db->describe(g[i].leveledTemplate); !n.empty()) {
					it.what += " - " + n;
				}
			}
		}
		if (g.size() > 8) {
			it.what += Fmt(tr(" and %zu more"), g.size() - 8);
		}
		it.draw = [this] { drawGhostRemove(); };
		CheckOption o;
		o.label = tr("Find NPCs");
		o.risk = Risk::kSafe;
		o.why = tr("Only shows information.");
		o.act = [this] {
			_showActors = true;
			_showCheck = false;
		};
		it.options.push_back(std::move(o));
		v.push_back(std::move(it));
	}

	// actors saved while waiting to play a start / stop / turn idle the save does not keep: the load crashes
	{
		std::optional<watchdog::Step> pst(std::in_place, "stuckPathIdles");
		const auto& stuck = stuckPathIdles();
		pst.reset();
		if (!stuck.empty()) {
			CheckItem it;
			it.level = Risk::kRisky;
			it.title = Fmt(tr("%zu character(s) will crash the game when this save loads"), stuck.size());
			it.what = tr("They were saved just as they were about to play a short start, stop or turn animation while walking or "
					  "fighting. The game keeps that waiting state in the save but not the animation, so right after the load it "
					  "tries to play the missing animation and crashes (Crash Logger: SkyrimSE.exe+0CEC680 on 1.6.1170, "
					  "MovementMessagePlayIdle, PathFollowerStatePlayIdle).\nCharacters:");
			for (std::size_t i = 0; i < stuck.size() && i < 8; ++i) {
				it.what += Fmt(" %08X", stuck[i].formID);
				if (_db) {
					if (const auto n = _db->describe(stuck[i].formID); !n.empty()) {
						it.what += " (" + n + ")";
					}
				}
			}
			if (stuck.size() > 8) {
				it.what += Fmt(tr(" and %zu more"), stuck.size() - 8);
			}
			CheckOption o;
			o.label = tr("Let them follow their path again");
			o.risk = Risk::kSafe;
			o.why = tr("Sets their path back to \"follow the path\", the way the game itself does when a character gets a new path "
					"(the PathIdleCrashFix plugin does the same in game). They skip that one short animation; nothing else changes.");
			o.act = [this] {
				std::vector<std::uint32_t> only;
				for (const auto& s : stuckPathIdles()) {
					only.push_back(s.refID);
				}
				const auto n = cf::FixStuckPathIdles(*_save, only);
				markEdited(Fmt(tr("Fixed the path of %zu character(s) that would crash the load"), n));
			};
			it.options.push_back(std::move(o));
			v.push_back(std::move(it));
		}
	}

	// a save whose characters take long to read: tell the user instead of only being slow
	if (_stuckPathDone && _stuckPathMs > (std::getenv("RESAVERPP_TEST_HEAVY") ? 0.0 : 10000.0)) {  // test hook: any time counts
		CheckItem it;
		it.level = Risk::kCaution;
		it.title = Fmt(tr("This save is very heavy: reading its %zu characters took %.0f seconds"), _stuckPathActors, _stuckPathMs / 1000);
		it.what = Fmt(tr("%zu of them were made while playing (spawned or leveled actors, form IDs starting with FF). "), _stuckPathSpawned);
		it.what += tr("A save this heavy loads slowly in the game too, and can crash or stutter. The usual causes are a mod that keeps "
		           "spawning NPCs or creatures that are never cleaned up, or a very long playthrough in many places.\n"
		           "Find NPCs lists every character with where it is: look for many copies of the same one. Save history shows "
		           "whether the count keeps growing from save to save. Ask the AI can look into it for you.");
		CheckOption o;
		o.label = tr("Find NPCs");
		o.risk = Risk::kSafe;
		o.why = tr("Only shows information.");
		o.act = [this] {
			_showActors = true;
			_showCheck = false;
		};
		it.options.push_back(std::move(o));
		CheckOption h;
		h.label = tr("Save history");
		h.risk = Risk::kSafe;
		h.why = tr("Only shows information.");
		h.act = [this] {
			shortcut(Sc::kHistory);
			_showCheck = false;
		};
		it.options.push_back(std::move(h));
		v.push_back(std::move(it));
	}

	// load order limits and mods gone from it that still take space (AppF4Bloat.cpp)
	{
		watchdog::Step st("bloat and load order check");
		bloatCheckItems(v);
	}

	// enchanted items that can never be recharged
	{
		std::size_t broken = 0;
		watchdog::Step st("enchanted items (chargedItems)");
		for (const auto& c : chargedItems()) {
			broken += cf::NeedsChargeFix(c.inv) ? 1 : 0;
		}
		if (broken) {
			CheckItem it;
			it.level = Risk::kCaution;
			it.title = Fmt(tr("%zu enchanted item(s) cannot be recharged"), broken);
			it.what = tr("They have an enchantment but a max charge of 0 (or more charge than their max), so soul gems do nothing.");
			CheckOption o;
			o.label = tr("Give them a max charge of 3000");
			o.risk = Risk::kSafe;
			o.why = tr("Only adds the missing max charge to those items; nothing else changes. (Per mod, with your own value: Mods page.)");
			o.act = [this] {
				std::vector<std::pair<std::uint32_t, std::uint32_t>> only;
				for (const auto& c : chargedItems()) {
					if (cf::NeedsChargeFix(c.inv)) {
						only.push_back({ c.holderRefID, c.inv.item });
					}
				}
				const auto n = cf::FixCharges(*_save, 3000, only);
				markEdited(Fmt(tr("Gave %zu item(s) a max charge of 3000"), n));
			};
			it.options.push_back(std::move(o));
			v.push_back(std::move(it));
		}
	}

	// Fallout 4: many dropped / spawned items lying in the world (AppF4World.cpp)
	if (fo4()) {
		const auto n = f4WorldRemovable();
		if (n >= 500) {
			CheckItem it;
			it.level = Risk::kInfo;
			it.title = Fmt(tr("%zu dropped or spawned items lie in the world"), n);
			it.what = tr("Each one is kept in the save. Thousands of them make the save bigger and areas slower to load.");
			CheckOption o;
			o.label = tr("Show World items and areas");
			o.risk = Risk::kSafe;
			o.why = tr("Only shows them; you choose what to remove there.");
			o.act = [this] {
				_showF4World = true;
				_f4WorldTab = 0;
				_showCheck = false;
			};
			it.options.push_back(std::move(o));
			v.push_back(std::move(it));
		}
	}

	// the journal shows stopped quests as still in progress (Skyrim's quest data). What the Journal lists was checked in
	// SkyrimSE.exe 1.6.1170 (Quests.h, leftoverObjectives): completed quests and earlier runs of a repeated quest are its
	// Completed list, so only a stopped quest whose current run is still listed is counted; quests that repeat by design
	// (radiant, Story Manager) are named apart, as normal.
	if (!fo4()) {
		watchdog::Step st("journal (questStates)");
		const auto  lo = quests::JournalLeftovers(questStates(), [this](std::uint32_t a_id) { return _db ? _db->quest(a_id) : nullptr; });
		std::size_t real = 0, realObj = 0, repeat = 0;
		std::string list, repeatList;
		for (const auto& l : lo) {
			if (l.repeats) {
				++repeat;
				if (repeat <= 8) {
					repeatList += "\n- " + formText(l.quest) + " (" + repeatText(l.why) + ")";
				}
				continue;
			}
			++real;
			realObj += l.objectives;
			if (real <= 15) {
				list += "\n- " + formText(l.quest) + Fmt(tr(": %zu objective(s)"), l.objectives);
			}
		}
		if (real > 15) {
			list += Fmt(tr("\n- and %zu more"), real - 15);
		}
		if (repeat > 8) {
			repeatList += Fmt(tr("\n- and %zu more"), repeat - 8);
		}
		if (real) {
			CheckItem it;
			it.level = Risk::kInfo;
			it.title = Fmt(tr("Your journal shows %zu stopped quest(s) as still in progress"), real);
			it.what = Fmt(tr("They stopped without being completed, but %zu of their objectives are still listed as in progress. Look at each "
							 "one on the Quests page before you change it: a quest a mod stops and starts again by itself is normal."),
						  realObj) +
					  list;
			if (repeat) {
				it.what += Fmt(tr("\n\nNot counted: %zu stopped quest(s) that repeat by design, so their entries are normal (the next run "
								  "moves them to Completed). Do not close these out:"),
							   repeat) +
						   repeatList;
			}
			it.what += tr("\n\nCompleted quests and earlier runs of repeated quests are your journal's Completed list and are not counted.");
			CheckOption q;
			q.label = tr("Show the Quests page");
			q.risk = Risk::kSafe;
			q.why = tr("Only shows information. Each quest's page says whether it repeats before you complete or stop it there.");
			std::uint32_t first = 0;
			for (const auto& l : lo) {
				if (!l.repeats) {
					first = l.quest;
					break;
				}
			}
			q.act = [this, first] {
				_cat = Cat::kQuests;
				_questSel = first;
				_showCheck = false;
			};
			it.options.push_back(std::move(q));
			v.push_back(std::move(it));
		}
		// the player's journal list is (nearly) full: PlayerCharacter's objective list (SkyrimSE.exe 1.6.1170 40510 0x737cd0)
		// drops the oldest quest's entries once it holds more than iMaxQuestObjectives (3000 in the exe, 0x20140f8)
		// (123) with Bigger Quest Journal the limit is its own (the save does not record it): read from its log
		std::vector<std::filesystem::path> skse;
		for (auto p = _path.parent_path(); !p.empty() && p.has_parent_path() && p.parent_path() != p; p = p.parent_path()) {
			skse.push_back(p / "SKSE");  // the save's own My Games folder (Saves is next to SKSE)
			if (skse.size() >= 3) {
				break;
			}
		}
		for (const auto& mg : myGamesFolders()) {
			for (const char* g : { "Skyrim Special Edition", "Skyrim Special Edition GOG", "Skyrim Special Edition MS", "Skyrim VR" }) {
				skse.push_back(mg / g / "SKSE");
			}
		}
		const unsigned    bigger = _save->isLE() ? 0 : BiggerJournalLimit(skse);
		const unsigned    limit = bigger ? bigger : kJournalLimit;
		const std::size_t fullAt = limit > 50 ? limit - 50 : limit;
		std::size_t entries = 0;
		for (const auto& q : questStates()) {
			entries += q.journal.size();
		}
		// what the game dropped from the list and the quests' own data still has (their current run)
		const auto  lost = quests::LostJournalEntries(*_save, questStates());
		std::size_t lostQuests = 0;
		{
			std::set<std::uint32_t> lq;
			for (const auto& e : lost) {
				lq.insert(e.quest);
			}
			lostQuests = lq.size();
		}
		if (entries >= fullAt || !lost.empty()) {
			CheckItem it;
			it.level = Risk::kInfo;
			it.title = entries >= fullAt ? Fmt(tr("Your journal's list is full: %zu of %u entries"), entries, limit)
			                             : Fmt(tr("Your journal's list has %zu entries"), entries);
			if (bigger) {
				it.what = Fmt(tr("Bigger Quest Journal is installed: the journal now keeps up to %u objectives (its log from the last time the "
								 "game ran). Entries the game removed before it was installed stay removed until you put them back here."),
					bigger);
			} else {
				it.what = tr("The game keeps at most 3000 objectives in the journal (iMaxQuestObjectives, unless a mod changes it). When a new "
							 "objective is shown, it removes the oldest quest's entries to make room: old quests, mostly completed ones, leave the "
							 "journal. Quests themselves are not changed.");
			}
			if (!lost.empty()) {
				it.what += "\n";
				it.what += Fmt(tr("%zu quest(s) lost %zu journal entries this way. Their own saved data still has those objectives, so "
								  "they can be put back. Entries of earlier runs of repeating quests (radiant quests) cannot: the save no "
								  "longer has them."),
					lostQuests, lost.size());
				CheckOption r;
				r.label = Fmt(tr("Put back %zu lost journal entries (%zu quests)"), lost.size(), lostQuests);
				r.risk = Risk::kCaution;
				r.why = bigger ? Fmt(tr("Adds them at the old end of the journal's list, as the game keeps them. Bigger Quest Journal (limit "
										"%u) keeps them there."), bigger)
				               : tr("Adds them at the old end of the journal's list, as the game keeps them. Install the Bigger Quest Journal "
						   "mod first: it raises the game's limit. Without it the game removes them again, one quest at each new objective.");
				r.act = [this] {
					const auto n = quests::RestoreLostJournal(*_save);
					markEdited(Fmt(tr("Put back %zu lost journal entries"), n));
				};
				it.options.push_back(std::move(r));
			}
			CheckOption q;
			q.label = tr("Show the Quests page");
			q.risk = Risk::kSafe;
			q.why = tr("Only shows information.");
			q.act = [this] {
				_cat = Cat::kQuests;
				_showCheck = false;
			};
			it.options.push_back(std::move(q));
			v.push_back(std::move(it));
		}
	}

	// Fallout 4 settlements: over budget, broken workshop links, settlers' workshop data (AppF4Settlements.cpp)
	if (fo4()) {
		settlementCheckItems(v);
	}
	{
		watchdog::Step st("followers, beast form, quests (skyfCheckItems)");
		skyfCheckItems(v);
	}  // followers, beast form, quests between stages (AppSkyFollowers.cpp)
	// Fallout 4: companions, quests whose stage script stopped early (AppF4Companions.cpp)
	appendCheckItemsF4(v);
	{
		watchdog::Step st("co-save check");
		cosaveCheck(v);  // data of SKSE / F4SE plugins no longer installed (AppCosave.cpp)
	}
	{
		watchdog::Step st("character effects (charFxCheck)");
		charFxCheck(v);  // effects stuck on the character (AppCharEffects.cpp)
	}

	std::stable_sort(v.begin(), v.end(), [](const CheckItem& a, const CheckItem& b) { return static_cast<int>(a.level) > static_cast<int>(b.level); });
	return v;
}

App::Risk App::checkWorst()
{
	Risk worst = Risk::kSafe;
	for (const auto& it : checkItems()) {
		if (static_cast<int>(it.level) > static_cast<int>(worst)) {
			worst = it.level;
		}
	}
	return worst;
}

// clear the not-started calls of some floods (empty: all), then read the result back and check every thread is held
void App::clearFloods(const std::set<std::string>& a_keys, std::size_t a_calls)
{
	const bool verified = !fo4() && !_save->isLE() && !sf();
	confirm(tr("Clear queued calls"),
		Fmt(tr("Remove %zu queued event call(s) that never started, each with its thread?\n\nThreads that already run are left alone. %s"
			   "\n\nOnly the save in memory changes: write it with File > Save As."),
			a_calls,
			verified ? "" : tr("What the game does with such calls was checked in Skyrim Special Edition only.")),
		[this, a_keys] {
			const auto r = flood::Clear(*_save, a_keys);
			const auto back = flood::ReadBack(*_save);
			std::string check;
			if (!back.ok) {
				check = Fmt(tr("; reading it back FAILED: %s"), back.error.c_str());
			} else if (!fo4() && !_save->isLE()) {
				check = Fmt(tr("; read back: %zu threads, %zu suspended stacks, %zu stranded threads"), back.threads, back.suspended, back.stranded);
			} else {
				check = Fmt(tr("; read back: %zu threads, %zu suspended stacks"), back.threads, back.suspended);
			}
			markEdited(Fmt(tr("Cleared %zu queued calls that never started (%zu threads); left alone %zu"), r.calls, r.threads,
						   r.leftRunning + r.leftOther) +
					   check);
		});
}

// ---- the window ----------------------------------------------------------------------------------

void App::drawSaveCheck()
{
	if (!_save) {
		_showCheck = false;
		return;
	}
	prepareWindow("Save check", ImVec2(0.62f, 0.72f));
	if (!ImGui::Begin(trId("Save check"), &_showCheck, ImGuiWindowFlags_NoCollapse)) {
		ImGui::End();
		return;
	}
	maximizeControl("Save check");
	ImGui::TextUnformatted((tr("Save check:  ") + platform::ToUtf8(_path.filename())).c_str());
	// legend
	Dot(Risk::kSafe);
	ImGui::TextUnformatted(tr("Safe"));
	ImGui::SameLine(0, ui::S(24));
	Dot(Risk::kCaution);
	ImGui::TextUnformatted(tr("Caution: read why first"));
	ImGui::SameLine(0, ui::S(24));
	Dot(Risk::kRisky);
	ImGui::TextUnformatted(tr("Risky: can break a mod or quest"));
	ImGui::TextDisabled("%s", tr("Nothing here changes your save file until you use File > Save or Save As (the previous file is kept as .bak).\n"
						"Removing mods writes a NEW save next to the old one. Make a backup of saves you care about anyway."));
	if (scanning() || _analysisJob || _openJob) {
		ImGui::TextDisabled("%s", tr("Reading your mods in the background: this list updates when it is done."));
		drawBackgroundProgress(0);
	}
	ImGui::Separator();
	if (_save && _pathJobPending) {
		ImGui::TextDisabled("%s", tr("The check for characters that crash a save on load starts when your mods have been read."));
	} else if (_save && !_stuckPathDone && _stuckPathTotal) {
		ImGui::TextDisabled(tr("Still checking the characters for the crash-on-load problem: %zu of %zu"), _stuckPathNext, _stuckPathTotal);
	}

	const auto items = checkItems();
	ImGui::BeginChild("##items", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() * 1.4f));
	if (items.empty()) {
		ImGui::Spacing();
		Dot(Risk::kSafe);
		Wrapped(theme::Good(), tr("No problems found in this save."));
		ImGui::TextDisabled("%s", tr("Everything else (scripts, threads, quests, plugins) is on the pages on the left."));
	}
	int id = 0;
	for (const auto& it : items) {
		ImGui::PushID(id++);
		ImGui::Spacing();
		Dot(it.level);
		ImGui::PushStyleColor(ImGuiCol_Text, it.level == Risk::kInfo ? ImGui::GetColorU32(ImGuiCol_Text) : RiskColor(it.level));
		ImGui::TextWrapped("%s", it.title.c_str());
		ImGui::PopStyleColor();
		ImGui::Indent(ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.x);
		ImGui::TextWrapped("%s", it.what.c_str());
		if (it.draw) {
			it.draw();
		}
		for (const auto& o : it.options) {
			if (RiskButton(o.label, o.risk, o.enabled)) {
				o.act();
			}
			tips::Tip(o.risk == Risk::kRisky ? tr("Risky: this can break a mod or a quest. Read the note beside it, and keep a backup of the save.") : o.risk == Risk::kCaution ? tr("Look first: usually fine, but read the note beside it before using it.") : tr("Safe: does not harm the game. Nothing is written until you save (File > Save or Save As)."));
			ImGui::SameLine();
			const float x = ImGui::GetCursorPosX();
			TextWrappedAt(RiskColor(o.risk), std::string(RiskWord(o.risk)) + ": " + o.why, x);
		}
		ImGui::Unindent(ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.x);
		ImGui::Spacing();
		ImGui::Separator();
		ImGui::PopID();
	}
	ImGui::EndChild();
	if (ImGui::Checkbox(tr("Show this when a save opens"), &_checkOnOpen)) {
		saveSettings();
	}
	tips::Tip(tr("Open this save check window by itself every time you open a save."));
	ImGui::SameLine();
	ImGui::SetCursorPosX(ImGui::GetWindowWidth() - ui::S(140));
	if (ImGui::Button(tr("Close"), ImVec2(ui::S(120), 0))) {
		_showCheck = false;
	}
	tips::Tip(tr("Close the save check. Open it again with Tools > Save check (F2) or the button on the Overview page."));
	ImGui::End();
}

// ---- ghost actors: remove them in the running game ---------------------------------------------------------------

bool App::ghostHelperReady(std::string& a_why) const
{
	const auto info = _live.info();
	if (!info.connected) {
		a_why = tr("Needs the game running with ReSaverHelper and \"Connect to the running game\" on (Settings). Not connected now.");
		return false;
	}
	if (info.runtime == "LE" || info.runtime == "NV" || info.runtime.rfind("F4", 0) == 0) {
		a_why = tr("Needs the Skyrim SE / AE helper (ReSaverHelper 15 or later). The connected helper cannot do it.");
		return false;
	}
	if (!helperAtLeast(15)) {
		a_why = Fmt(tr("Needs ReSaverHelper 15 or later (the game has version %s): update the helper."), info.helperVersion.c_str());
		return false;
	}
	if (!info.inGame) {
		a_why = tr("Load the save in the game first (the helper is connected, but no save is loaded).");
		return false;
	}
	return true;
}

std::filesystem::path App::findSaveNamed(const std::string& a_name) const
{
	std::error_code                 ec;
	std::filesystem::path           best;
	std::filesystem::file_time_type bestTime = std::filesystem::file_time_type::min();
	for (const auto& dir : watchFolders()) {
		if (!a_name.empty()) {
			const auto f = dir / platform::FromUtf8(a_name + saveExtension());
			if (std::filesystem::is_regular_file(f, ec)) {
				return f;
			}
			continue;
		}
		for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
			if (e.is_regular_file(ec) && Lower(platform::ToUtf8(e.path().extension())) == saveExtension()) {
				const auto t = e.last_write_time(ec);
				if (t > bestTime) {
					bestTime = t;
					best = e.path();
				}
			}
		}
	}
	return best;
}

void App::drawGhostRemove()
{
	if (!_report || _report->ghosts.empty() || !_save) {
		return;
	}
	auto& u = _ghostUi;
	if (u.save != _save.get()) {
		u = GhostUi{};
		u.save = _save.get();
	}
	const auto& g = _report->ghosts;
	ImGui::PushID("ghostremove");
	ImGui::Spacing();
	ImGui::SeparatorText(tr("Remove them in the running game"));
	if (ImGui::SmallButton(tr("Select all"))) {
		u.unticked.clear();
	}
	ImGui::SameLine();
	if (ImGui::SmallButton(tr("Select none"))) {
		for (const auto& a : g) {
			u.unticked.insert(a.formID);
		}
	}
	std::vector<std::uint32_t> picked;
	for (const auto& a : g) {
		ImGui::PushID(static_cast<int>(a.formID));
		bool tick = !u.unticked.contains(a.formID);
		std::string label = Fmt("%08X", a.formID);
		if (_db && a.leveledTemplate) {
			if (const auto n = _db->describe(a.leveledTemplate); !n.empty()) {
				label += " - " + n;
			}
		}
		if (ImGui::Checkbox(label.c_str(), &tick)) {
			if (tick) {
				u.unticked.erase(a.formID);
			} else {
				u.unticked.insert(a.formID);
			}
		}
		tips::Tip(ghost::Describe(*_save, a));
		for (const auto& r : u.results) {
			if (r.id == a.formID) {
				ImGui::SameLine();
				ImGui::PushStyleColor(ImGuiCol_Text, r.done() ? theme::Good() : theme::Caution());
				ImGui::TextUnformatted(r.done()                       ? tr("removed")
									   : r.word == "not found"           ? tr("not in the running game")
									   : r.word == "not a created actor" ? tr("not a spawned character in the running game: left alone")
									   : r.word == "not marked"          ? tr("the game did not mark it for delete")
																		 : r.word.c_str());
				ImGui::PopStyleColor();
			}
		}
		if (tick) {
			picked.push_back(a.formID);
		}
		ImGui::PopID();
	}

	// the risk, plainly
	Wrapped(theme::Bad(), tr("Risk: touching a broken character can crash the game. Removing it is the console's disable and "
							 "markfordelete on it, nothing more, but the character itself may already be damaged."));
	ImGui::TextWrapped("%s", tr("Before you start: make a save in the game (a new save, not over an old one).\n"
								"If the game crashes: load that save again, open ReSaverHelper.log in the SKSE log folder (its last lines "
								"name the character it was working on), untick that one here and try again with the others. Or use the "
								"console commands below one character at a time."));
	ImGui::Checkbox(tr("I understand the risk"), &u.risk);
	std::string why;
	const bool  ready = ghostHelperReady(why);
	if (!ready) {
		Wrapped(theme::Dim(), why);
	}
	ImGui::BeginDisabled(!u.risk || picked.empty() || !ready || u.busy);
	if (ImGui::Button(Fmt(tr("Remove the selected in the running game (%zu)"), picked.size()).c_str())) {
		u.busy = true;
		u.error.clear();
		u.savedAs.clear();
		_status = tr("Asking the game to remove the selected characters...");
		_live.request({ "GHOSTREMOVE", ghost::RemoveArgument(picked), liveNotifyMode() }, [this, picked](const LiveLink::Reply& r) {
			auto& v = _ghostUi;
			v.busy = false;
			if (!LiveLink::Ok(r)) {
				v.error = tr("The game said: ") + LiveLink::Error(r);
				_status = v.error;
				return;
			}
			const auto res = ghost::ParseRemoveReply(std::vector<std::string>(r.begin() + 1, r.end()));
			if (res.empty()) {
				v.error = tr("The helper's answer could not be read. Look in ReSaverHelper.log.");
				_status = v.error;
				return;
			}
			for (const auto& x : res) {
				std::erase_if(v.results, [&](const ghost::RemoveResult& o) { return o.id == x.id; });
				v.results.push_back(x);
				if (x.done()) {
					v.unticked.insert(x.id);
				}
			}
			const auto done = std::count_if(res.begin(), res.end(), [](const ghost::RemoveResult& x) { return x.done(); });
			_status = Fmt(tr("%d of %zu character(s) removed in the game. Now save the game."), static_cast<int>(done), res.size());
		});
	}
	ImGui::EndDisabled();
	tips::Tip(tr("For each ticked character, in the running game: the console's disable, then markfordelete (as prid <id>, disable, "
				 "markfordelete), one at a time. ReSaverHelper writes each step to its log first. Needs ReSaverHelper 15 or later."));
	if (u.busy) {
		ImGui::SameLine();
		ImGui::TextDisabled("%s", tr("working..."));
	}
	if (!u.error.empty()) {
		Wrapped(theme::Bad(), u.error);
	}

	// afterwards: save in the game, then check the new save
	if (!u.results.empty()) {
		const auto done = std::count_if(u.results.begin(), u.results.end(), [](const ghost::RemoveResult& x) { return x.done(); });
		Wrapped(theme::Good(), Fmt(tr("%d character(s) removed in the running game. Now save the game as a NEW save (the removal "
									   "is only kept in a save made after it), then open that save here to check it."),
								   static_cast<int>(done)));
		ImGui::BeginDisabled(u.saving || !helperAtLeast(12) || liveFO4());
		if (ImGui::Button(tr("Save the game now (a new save)"))) {
			u.saving = true;
			_live.request({ "SAVEGAME", liveNotifyMode() }, [this](const LiveLink::Reply& r) {
				_ghostUi.saving = false;
				if (LiveLink::Ok(r)) {
					_ghostUi.savedAs = LiveLink::Field(r, 0);
					_status = tr("The game was saved as ") + _ghostUi.savedAs + tr(" (a new save: nothing was overwritten).");
				} else {
					_ghostUi.error = tr("The game said: ") + LiveLink::Error(r);
				}
			});
		}
		ImGui::EndDisabled();
		tips::Tip(tr("The helper saves the game as ReSaverPP_Rescue_<date>_<time>. Or save in the game yourself."));
		ImGui::SameLine();
		if (ImGui::Button(u.savedAs.empty() ? tr("Check the newest save") : tr("Check the new save"))) {
			auto f = findSaveNamed(u.savedAs);
			if (f.empty() && !u.savedAs.empty()) {
				f = findSaveNamed("");
			}
			if (f.empty()) {
				_status = tr("No save found in the saves folder.");
			} else {
				open(f);
			}
		}
		tips::Tip(tr("Opens that save here: its Save check should no longer list the removed characters. (Give the game a few "
					 "seconds to finish writing the save first.)"));
	}

	// without the helper: the console commands to type
	if (ImGui::TreeNode(tr("Without the helper: the console commands"))) {
		ImGui::TextWrapped("%s", tr("Make a save first. In the game, right after loading, open the console (~) and type these lines, "
									"one at a time (prid selects the character, disable hides it, markfordelete lets the game delete it). "
									"Then save as a new save and open it here to check."));
		const auto text = ghost::ConsoleText(picked);
		ImGui::TextUnformatted(text.empty() ? tr("(tick the characters above)") : text.c_str());
		ImGui::BeginDisabled(text.empty());
		if (ImGui::Button(tr("Copy the console commands"))) {
			ImGui::SetClipboardText(text.c_str());
			_status = tr("Copied: the console commands for the ticked characters.");
		}
		ImGui::EndDisabled();
		ImGui::TreePop();
	}
	ImGui::PopID();
}

void App::TextWrappedAt(std::uint32_t a_col, const std::string& a_text, float a_x)
{
	// wrapped text that keeps its left edge at a_x on every line (beside a button)
	ImGui::PushStyleColor(ImGuiCol_Text, a_col);
	ImGui::PushTextWrapPos(0.0f);
	ImGui::BeginGroup();
	ImGui::SetCursorPosX(a_x);
	ImGui::TextWrapped("%s", a_text.c_str());
	ImGui::EndGroup();
	ImGui::PopTextWrapPos();
	ImGui::PopStyleColor();
}

// one line for the Overview page and the menu bar: how the save looks, and the way back to the window
void App::drawCheckSummary()
{
	const auto  items = checkItems();
	std::size_t red = 0, yellow = 0;
	for (const auto& it : items) {
		red += it.level == Risk::kRisky ? 1 : 0;
		yellow += it.level == Risk::kCaution ? 1 : 0;
	}
	const Risk worst = red ? Risk::kRisky : yellow ? Risk::kCaution : Risk::kSafe;
	Dot(worst);
	if (items.empty()) {
		Wrapped(theme::Good(), tr("Save check: no problems found."));
	} else {
		ImGui::PushStyleColor(ImGuiCol_Text, RiskColor(worst));
		ImGui::TextUnformatted(Fmt(tr("Save check: %zu thing(s) to look at%s"), items.size(),
								   red ? Fmt(tr(" (%zu risky)"), red).c_str() : yellow ? Fmt(tr(" (%zu to read first)"), yellow).c_str() : "")
								   .c_str());
		ImGui::PopStyleColor();
	}
	ImGui::SameLine();
	if (ImGui::Button(tr("Open save check"))) {
		_showCheck = true;
		ImGui::SetWindowFocus("Save check");
	}
	tips::Tip(tr("Open the list of everything ReSaver++ noticed about this save, with what can safely be done about each (F2)."));
}
