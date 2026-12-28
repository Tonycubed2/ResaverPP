// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Transplant page for Fallout 4. The old (broken) save and the good one (the save open in ReSaver Plus) are both
// read from their files, without the game. What the old save has on top is listed with ticks, like the Skyrim
// page. What a save can hold (level, experience, S.P.E.C.I.A.L., caps, perk ranks, items with their mods, names
// and condition) is written into the open save; the rest (new perks, quest stages, quest objectives) is put into
// the running game by the Fallout 4 ReSaverHelper (13+, objectives 14+): the game makes a save first, its load
// order gives the form ids, then one APPLY record per change.
#include "App.h"
#include "Ui.h"

#include "Platform.h"
#include "Theme.h"
#include "Tips.h"

#include "imgui.h"

#include "core/TransplantFNV.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>

using namespace ess;
namespace tf4 = ess::transplant::fo4;
namespace tnv = ess::transplant::fnv;

namespace
{
	constexpr int kTransplantHelper = 13;  // the Fallout 4 helper with APPLY
	constexpr int kObjectiveHelper = 14;   // ... and the objective record
	// (New Vegas: its own helper, versions from 1, with APPLY and the objective record from 1; App::helperAtLeast maps
	// 13 and 14 to it)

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

	void TextColored(std::uint32_t col, const std::string& s)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, col);
		ImGui::TextUnformatted(s.c_str());
		ImGui::PopStyleColor();
	}

	void Wrapped(std::uint32_t col, const std::string& s)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, col);
		ImGui::TextWrapped("%s", s.c_str());
		ImGui::PopStyleColor();
	}

	// the risk mark (circle / triangle / square, theme::RiskMark): 0 safe, 1 caution, 2 risky
	void Dot(int a_level) { theme::RiskMark(a_level); }

	std::uint32_t RiskCol(int r) { return r == 0 ? theme::Good() : r == 1 ? theme::Caution() : theme::Bad(); }

	std::string Summary(const tf4::Snapshot& s)
	{
		if (!s.valid) {
			return s.error.empty() ? tr("not chosen yet") : s.error;
		}
		std::size_t items = 0, done = 0;
		for (const auto& [k, i] : s.items) {
			items += static_cast<std::size_t>(std::max<std::int64_t>(0, i.count));
		}
		for (const auto& [k, q] : s.quests) {
			done += q.completed ? 1 : 0;
		}
		return Fmt(tr("%s  level %d, %s caps, %zu perks, %zu items, %zu quests completed"), s.player.c_str(), s.level,
			s.caps >= 0 ? std::to_string(s.caps).c_str() : "?", s.perks.size(), items, done);
	}

	const char* CategoryOf(tf4::Kind k)
	{
		switch (k) {
		case tf4::Kind::kPerk: return tr("Perks");
		case tf4::Kind::kItem: return tr("Items");
		case tf4::Kind::kQuest:
		case tf4::Kind::kObjective: return tr("Quests");
		default: return tr("Character: level, experience, S.P.E.C.I.A.L., caps");
		}
	}
	int CategoryIndex(tf4::Kind k) { return k == tf4::Kind::kPerk ? 1 : k == tf4::Kind::kItem ? 2 : k == tf4::Kind::kQuest || k == tf4::Kind::kObjective ? 3 : 0; }
}

// the old save, read from its file
void App::transplantF4Load(const std::filesystem::path& a_path)
{
	try {
		auto s = SaveFile::load(a_path);
		_tf4Old = fnv() ? tnv::FromSave(*s, platform::ToUtf8(a_path.filename())) : tf4::FromSave(*s, platform::ToUtf8(a_path.filename()));
		_tf4OldPath = a_path;
		_tf4Dirty = true;
		_status = _tf4Old.valid ? tr("Read the old save ") + platform::ToUtf8(a_path.filename()) : _tf4Old.error;
	} catch (const std::exception& e) {
		_tf4Old = {};
		_tf4Old.error = tr("Could not read ") + platform::ToUtf8(a_path.filename()) + ": " + e.what();
		_status = _tf4Old.error;
	}
}

// a form's name from the plugins (the open save's load order: the good save's)
std::string App::transplantF4Name(const tf4::Change& a_c) const
{
	if (!_db || !a_c.goodFormID) {
		return {};
	}
	if (a_c.kind == tf4::Kind::kQuest || a_c.kind == tf4::Kind::kObjective) {
		if (const auto* d = _db->quest(a_c.goodFormID)) {
			std::string n = !d->name.empty() ? d->name : d->edid;
			if (a_c.kind == tf4::Kind::kObjective) {
				for (const auto& o : d->objectives) {
					if (o.index == a_c.objective && !o.text.empty()) {
						n += ": \"" + o.text + "\"";
					}
				}
			}
			return n;
		}
	}
	const auto* f = _db->find(a_c.goodFormID);
	if (!f) {
		return {};
	}
	auto n = _db->name(*f);
	return n.empty() ? _db->edid(*f) : n;
}

std::string App::transplantF4Group(const tf4::Change& a_c) const
{
	if (a_c.kind == tf4::Kind::kItem && _db && a_c.goodFormID) {
		if (const auto* f = _db->find(a_c.goodFormID)) {
			const auto t = _db->type(*f);
			return t == "WEAP" ? tr("Weapons") : t == "ARMO" ? tr("Armor and clothing") : t == "AMMO" ? tr("Ammunition") : t == "ALCH" ? tr("Aid: food, drink, chems")
				   : t == "BOOK" ? tr("Books and magazines") : t == "MISC" ? tr("Junk and miscellaneous") : t == "KEYM" ? tr("Keys") : t == "NOTE" ? tr("Holotapes and notes")
				   : t == "CMPO" ? tr("Components") : tr("Other");
		}
		return tr("Other");
	}
	if (a_c.kind == tf4::Kind::kObjective) {
		return tr("Quest objectives (after the stages)");
	}
	if (a_c.kind == tf4::Kind::kQuest && !a_c.journal) {
		return tr("~ Background quests (not in the Pip-Boy): normally leave these unticked");
	}
	return a_c.kind == tf4::Kind::kLevel || a_c.kind == tf4::Kind::kXP || a_c.kind == tf4::Kind::kSpecial || a_c.kind == tf4::Kind::kCaps ? std::string() : a_c.plugin;
}

// ---- into the running game -----------------------------------------------------------------------

// step 1: the game saves (a save to go back to), and that save's plugin list is the game's load order
void App::transplantF4StartGame(std::vector<std::size_t> a_run)
{
	_tf4Run = std::move(a_run);
	_tf4Pos = 0;
	_tf4Running = true;
	_tf4GameNote.clear();
	for (auto i : _tf4Run) {
		_tf4Results.erase(i);
	}
	_status = tr("Transplant: the game saves first (a save to go back to; its load order gives the form ids)...");
	_live.request({ "SAVEGAME", "none" }, [this](const LiveLink::Reply& r) {
		if (!LiveLink::Ok(r)) {
			_tf4Running = false;
			_status = tr("The game could not save: ") + LiveLink::Error(r);
			return;
		}
		_tf4WaitSave = LiveLink::Field(r, 0) + ".fos";
		_tf4WaitStart = ImGui::GetTime();
		_tf4WaitSize = -1;
	});
}

// each frame while waiting: the save the game made, read when it is complete
void App::transplantF4PollSave()
{
	if (_tf4WaitSave.empty()) {
		return;
	}
	std::vector<std::filesystem::path> dirs = watchFolders();
	dirs.push_back(savesFolder());
	if (!_path.empty()) {
		dirs.push_back(_path.parent_path());
	}
	std::error_code ec;
	for (const auto& d : dirs) {
		const auto p = d / platform::FromUtf8(_tf4WaitSave);
		if (!std::filesystem::is_regular_file(p, ec)) {
			continue;
		}
		const auto size = static_cast<std::int64_t>(std::filesystem::file_size(p, ec));
		if (size != _tf4WaitSize) {  // still being written: wait for the size to stay the same for a frame or two
			_tf4WaitSize = size;
			return;
		}
		try {
			auto s = SaveFile::load(p);
			_tf4GameOrder = s->plugins;
			_tf4WaitSave.clear();
			_tf4GameNote = _save && tf4::SameLoadOrder(_tf4GameOrder, _save->plugins)
							   ? tr("The game's load order is the good save's.")
							   : tr("The game's load order is not the good save's: the form ids are worked out from the game's.");
			_tf4GameNote += tr(" The game saved as ") + platform::ToUtf8(p.filename()) + tr(" first (load it to go back).");
			transplantF4Step();
		} catch (const std::exception&) {
			// not complete yet: try again next frame
		}
		return;
	}
	if (ImGui::GetTime() - _tf4WaitStart > 45.0) {
		_tf4WaitSave.clear();
		_tf4Running = false;
		_tf4NeedOrder = true;
		_status = tr("The save the game made was not found in the saves folders ReSaver Plus knows, so the game's load order could not be "
				  "checked. Choose the saves folder in Settings, or put them in with the good save's load order.");
	}
}

void App::transplantF4Step()
{
	if (_tf4Pos >= _tf4Run.size()) {
		std::size_t failed = 0;
		for (auto i : _tf4Run) {
			if (auto it = _tf4Results.find(i); it != _tf4Results.end() && !it->second.first) {
				++failed;
			}
		}
		_tf4Running = false;
		_status = Fmt(tr("Transplant: %zu of %zu sent to the game%s. Quests may keep running their scripts for a while; then save in the game, open "
					  "that save here and compare again: anything still listed did not take."),
			_tf4Run.size() - failed, _tf4Run.size(), failed ? Fmt(tr(", %zu could not be (see the list)"), failed).c_str() : "");
		_live.request({ "NOTIFY", liveNotifyMode(), Fmt("ReSaver Plus: transplant done (%zu of %zu). Save when the quests are quiet.", _tf4Run.size() - failed, _tf4Run.size()) },
			[](const LiveLink::Reply&) {});
		return;
	}
	const auto idx = _tf4Run[_tf4Pos];
	if (idx >= _tf4Changes.size()) {
		++_tf4Pos;
		transplantF4Step();
		return;
	}
	const auto& ch = _tf4Changes[idx];
	_status = Fmt(tr("Transplanting %zu of %zu: %s"), _tf4Pos + 1, _tf4Run.size(), ch.label.c_str());
	if (ch.kind == tf4::Kind::kObjective && !helperAtLeast(kObjectiveHelper)) {
		_tf4Results[idx] = { false, Fmt(tr("needs ReSaverHelper %d"), kObjectiveHelper) };
		++_tf4Pos;
		transplantF4Step();
		return;
	}
	const auto& order = _tf4GameOrder.full.empty() && _save ? _save->plugins : _tf4GameOrder;
	const auto  id = ch.kind == tf4::Kind::kCaps ? ch.goodFormID : tf4::RuntimeID(order, ch.plugin, ch.local);
	auto        records = tf4::GameRecords(ch, id, _tf4MarkCompleted);
	if (!id || records.empty()) {
		_tf4Results[idx] = { false, !id ? ch.plugin + tr(" is not in the game's load order") : tr("nothing to do") };
		++_tf4Pos;
		transplantF4Step();
		return;
	}
	transplantF4Send(idx, std::move(records), {});
}

// the records of one change one after the other (a quest: setstage, then completequest)
void App::transplantF4Send(std::size_t a_idx, std::vector<ess::transplant::Record> a_rest, std::string a_said)
{
	if (a_rest.empty()) {
		_tf4Results[a_idx] = { true, tr("sent: ") + a_said };
		++_tf4Pos;
		transplantF4Step();
		return;
	}
	std::vector<std::string> cmd{ "APPLY" };
	cmd.insert(cmd.end(), a_rest.front().begin(), a_rest.front().end());
	a_rest.erase(a_rest.begin());
	_live.request(cmd, [this, a_idx, rest = std::move(a_rest), said = std::move(a_said)](const LiveLink::Reply& r) mutable {
		if (!LiveLink::Ok(r) || LiveLink::Field(r, 0) == "0") {
			_tf4Results[a_idx] = { false, !LiveLink::Ok(r) ? LiveLink::Error(r) : LiveLink::Field(r, 1) };
			++_tf4Pos;
			transplantF4Step();
			return;
		}
		said += (said.empty() ? "" : "; ") + LiveLink::Field(r, 1);
		transplantF4Send(a_idx, std::move(rest), std::move(said));
	});
}

// ---- the window -----------------------------------------------------------------------------------

void App::drawTransplantF4()
{
	prepareWindow("Transplant", ImVec2(0.9f, 0.9f));
	if (!ImGui::Begin(trId("Transplant"), &_showTransplant, ImGuiWindowFlags_NoCollapse)) {
		ImGui::End();
		return;
	}
	maximizeControl("Transplant");
	transplantF4PollSave();
	const auto info = _live.info();
	const bool live = info.connected && info.inGame && (fnv() ? info.runtime == "NV" : liveFO4());
	const bool helperOk = live && helperAtLeast(kTransplantHelper);
	const bool busy = _tf4Running || !_tf4WaitSave.empty();

	ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x - ui::S(140));
	if (fnv()) {
		ImGui::TextWrapped("%s", tr("Bring your character's progress from an old save (one that crashes or will not load) into a good one: the save "
								 "open in ReSaver Plus. Both are read from their files, so the old save never has to load. Level, experience, "
								 "S.P.E.C.I.A.L. and caps are written into the open save; perks, items, quest stages and objectives are put into "
								 "the running game by ReSaverHelper for New Vegas (the xNVSE plugin) once the good save is loaded. Not brought "
								 "over: skills, karma, reputation, challenges, and weapon mods or condition of items (they come as the game makes them)."));
	} else
	ImGui::TextWrapped(tr("Bring your character's progress from an old save (one that crashes or will not load) into a good one: the save open in "
					   "ReSaver Plus. Both are read from their files, so the old save never has to load. What a save can hold (level, "
					   "experience, S.P.E.C.I.A.L., caps, perk ranks, items with their mods, names and condition) is written into the open "
					   "save; new perks, quest stages and objectives are put into the running game by ReSaverHelper %d or newer (the F4SE "
					   "plugin) once the good save is loaded."),
		kTransplantHelper);
	ImGui::PopTextWrapPos();

	if (_save && (_save.get() != _tf4GoodOf || _tf4GoodChanged)) {
		_tf4Good = fnv() ? tnv::FromSave(*_save, platform::ToUtf8(_path.filename())) : tf4::FromSave(*_save, platform::ToUtf8(_path.filename()));
		_tf4GoodOf = _save.get();
		_tf4GoodChanged = false;
		_tf4Dirty = true;
	}
	if (_tf4Dirty && _save && _tf4Old.valid && _tf4Good.valid) {
		_tf4Changes = fnv() ? tnv::Diff(_tf4Good, _tf4Old, *_save) : tf4::Diff(_tf4Good, _tf4Old, *_save);
		std::stable_sort(_tf4Changes.begin(), _tf4Changes.end(), [](const tf4::Change& a, const tf4::Change& b) {
			// quests in the old save's order, then the objectives (sent after every stage: a stage script sets objectives too)
			if (CategoryIndex(a.kind) != CategoryIndex(b.kind)) {
				return CategoryIndex(a.kind) < CategoryIndex(b.kind);
			}
			if (CategoryIndex(a.kind) != 3) {
				return false;
			}
			if (a.kind != b.kind) {
				return a.kind == tf4::Kind::kQuest;
			}
			return a.order != b.order ? a.order < b.order : a.objective < b.objective;
		});
		for (auto& c : _tf4Changes) {
			if (const auto n = transplantF4Name(c); !n.empty() && (c.kind == tf4::Kind::kPerk || c.kind == tf4::Kind::kItem || c.kind == tf4::Kind::kQuest || c.kind == tf4::Kind::kObjective)) {
				c.detail = c.label.substr(0, 8) + "  -  " + c.plugin;
				c.label = n + c.label.substr(8);
			} else {
				// no name (the plugins are not read): say what kind of thing it is
				c.label = (c.kind == tf4::Kind::kPerk ? tr("Perk ") : c.kind == tf4::Kind::kItem ? tr("Item ") : c.kind == tf4::Kind::kQuest || c.kind == tf4::Kind::kObjective ? tr("Quest ") : "") + c.label;
			}
		}
		_tf4Results.clear();
		_tf4Dirty = false;
	}

	// steps 1 and 2 side by side
	if (ImGui::BeginTable("steps", 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame)) {
		ImGui::TableNextColumn();
		ImGui::SeparatorText(tr("1. The old save: where the progress is"));
		ImGui::TextWrapped("%s", Summary(_tf4Old).c_str());
		if (_tf4Old.valid) {
			ImGui::TextDisabled("%s", _tf4Old.source.c_str());
		}
		ImGui::BeginDisabled(busy);
		if (ImGui::Button(tr("Choose the old save...")) && platform::HasNativeDialogs()) {
			if (auto p = platform::OpenSaveDialog(_path.empty() ? savesFolder() : _path.parent_path())) {
				transplantF4Load(*p);
			}
		}
		tips::Tip(tr("The save with the progress you want back: it may crash or not load at all, it is only read from its file."));
		// the other saves of the same folder, newest first
		if (!_path.empty()) {
			ImGui::SameLine();
			ImGui::SetNextItemWidth(-1);
			if (ImGui::BeginCombo("##tf4saves", tr("or pick one from this folder"))) {
				std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> saves;
				std::error_code ec;
				for (const auto& e : std::filesystem::directory_iterator(_path.parent_path(), ec)) {
					if (e.is_regular_file(ec) && Lower(platform::ToUtf8(e.path().extension())) == ".fos" && e.path() != _path) {
						saves.emplace_back(e.last_write_time(ec), e.path());
					}
				}
				std::sort(saves.begin(), saves.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
				for (std::size_t i = 0; i < saves.size() && i < 60; ++i) {
					if (ImGui::Selectable(platform::ToUtf8(saves[i].second.filename()).c_str())) {
						transplantF4Load(saves[i].second);
					}
				}
				ImGui::EndCombo();
			}
		}
		ImGui::EndDisabled();
		if (_tf4Old.valid && !_tf4Old.missingParts.empty()) {
			std::string parts;
			for (const auto& m : _tf4Old.missingParts) {
				parts += (parts.empty() ? "" : ", ") + m;
			}
			Wrapped(theme::Caution(), tr("Could not be read from this save: ") + parts + ".");
		}
		if (_tf4Old.valid && _tf4Old.skippedItems) {
			ImGui::TextDisabled(tr("%zu item stack(s) made in the game (no plugin) are left out."), _tf4Old.skippedItems);
		}

		ImGui::TableNextColumn();
		ImGui::SeparatorText(tr("2. The good save: the one open in ReSaver Plus"));
		ImGui::TextWrapped("%s", _save ? Summary(_tf4Good).c_str() : tr("Open the good save first (File > Open)."));
		if (_save) {
			ImGui::TextDisabled("%s", platform::ToUtf8(_path.filename()).c_str());
		}
		if (_tf4Old.valid && _tf4Good.valid && _tf4Old.player != _tf4Good.player) {
			Wrapped(theme::Bad(), tr("These are two different characters (") + _tf4Old.player + " / " + _tf4Good.player + ").");
		}
		if (_tf4Good.valid && !_tf4Good.missingParts.empty()) {
			std::string parts;
			for (const auto& m : _tf4Good.missingParts) {
				parts += (parts.empty() ? "" : ", ") + m;
			}
			Wrapped(theme::Caution(), tr("Could not be read from this save: ") + parts + ".");
		}
		ImGui::BeginDisabled(busy || !_save);
		if (ImGui::SmallButton(tr("Compare again"))) {
			_tf4GoodChanged = true;
			if (!_tf4OldPath.empty()) {
				transplantF4Load(_tf4OldPath);
			}
		}
		ImGui::EndDisabled();
		tips::Tip(tr("Read both saves again and list the differences (e.g. after a Transplant: open the save the game made afterwards and compare)."));
		ImGui::EndTable();
	}

	if (!_tf4Old.valid || !_tf4Good.valid) {
		ImGui::End();
		return;
	}

	// 3. the list
	ImGui::SeparatorText(Fmt(tr("3. What the old save has on top (%zu)"), _tf4Changes.size()).c_str());
	Dot(0);
	ImGui::TextUnformatted(tr("Safe"));
	ImGui::SameLine(0, ui::S(18));
	Dot(1);
	ImGui::TextUnformatted(tr("Caution (hover to read why)"));
	ImGui::SameLine(0, ui::S(18));
	Dot(2);
	ImGui::TextUnformatted(tr("Risky or cannot"));
	ImGui::SameLine(0, ui::S(30));
	TextColored(theme::Good(), tr("[save file]"));
	ImGui::SameLine();
	ImGui::TextDisabled("%s", tr("written into the open save"));
	ImGui::SameLine(0, ui::S(18));
	TextColored(theme::Caution(), tr("[game]"));
	ImGui::SameLine();
	ImGui::TextDisabled("%s", tr("put into the running game"));
	ImGui::SameLine(0, ui::S(30));
	ImGui::BeginDisabled(busy);
	if (ImGui::SmallButton(tr("Tick everything"))) {
		for (auto& c : _tf4Changes) {
			c.tick = c.available;
		}
	}
	ImGui::SameLine();
	if (ImGui::SmallButton(tr("Untick everything"))) {
		for (auto& c : _tf4Changes) {
			c.tick = false;
		}
	}
	ImGui::EndDisabled();
	ImGui::SameLine(0, ui::S(20));
	ImGui::SetNextItemWidth(-1);
	ImGui::InputTextWithHint("##tf4filter", tr("search"), _tf4Filter, sizeof(_tf4Filter));
	const auto needle = Lower(_tf4Filter);

	auto row = [&](std::size_t i) {
		auto& c = _tf4Changes[i];
		ImGui::PushID(static_cast<int>(i));
		ImGui::BeginDisabled(!c.available || busy);
		ImGui::Checkbox("##t", &c.tick);
		ImGui::EndDisabled();
		ImGui::SameLine();
		Dot(c.risk);
		TextColored(c.via == tf4::Via::kFile ? theme::Good() : theme::Caution(), c.via == tf4::Via::kFile ? tr("[save file]") : tr("[game]"));
		ImGui::SameLine();
		ImGui::TextUnformatted(c.label.c_str());
		if (ImGui::IsItemHovered() && !c.why.empty()) {
			ImGui::SetTooltip("%s", c.why.c_str());
		}
		if (!c.detail.empty()) {
			ImGui::SameLine();
			ImGui::TextDisabled("%s", c.detail.c_str());
		}
		if (auto it = _tf4Results.find(i); it != _tf4Results.end()) {
			ImGui::SameLine();
			TextColored(it->second.first ? theme::Good() : theme::Bad(), it->second.first ? it->second.second : tr("not done: ") + it->second.second);
		}
		ImGui::PopID();
	};
	auto counts = [&](const std::vector<std::size_t>& a_in) {
		std::size_t t = 0;
		for (auto i : a_in) {
			t += _tf4Changes[i].tick && _tf4Changes[i].available ? 1 : 0;
		}
		return Fmt(tr("%zu of %zu ticked"), t, a_in.size());
	};
	ImGui::BeginChild("##tf4list", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() * 3.6f), ImGuiChildFlags_Borders);
	for (int cat = 0; cat < 4; ++cat) {
		std::vector<std::size_t> in;
		for (std::size_t i = 0; i < _tf4Changes.size(); ++i) {
			const auto& c = _tf4Changes[i];
			if (CategoryIndex(c.kind) == cat && (needle.empty() || Lower(c.label + " " + c.detail).find(needle) != std::string::npos)) {
				in.push_back(i);
			}
		}
		if (in.empty()) {
			continue;
		}
		ImGui::PushID(cat);
		if (!needle.empty()) {
			ImGui::SetNextItemOpen(true);
		} else {
			ImGui::SetNextItemOpen(true, ImGuiCond_Appearing);
		}
		const bool open = ImGui::CollapsingHeader(Fmt("%s   (%s)###cat", CategoryOf(_tf4Changes[in[0]].kind), counts(in).c_str()).c_str());
		if (open) {
			ImGui::Indent();
			std::map<std::string, std::vector<std::size_t>> groups;
			for (auto i : in) {
				groups[transplantF4Group(_tf4Changes[i])].push_back(i);
			}
			if (groups.size() <= 1 || in.size() <= 12) {
				for (auto i : in) {
					row(i);
				}
			} else {
				for (const auto& [name, gi] : groups) {
					ImGui::PushID(name.c_str());
					if (!needle.empty()) {
						ImGui::SetNextItemOpen(true);
					}
					if (ImGui::TreeNodeEx("##grp", ImGuiTreeNodeFlags_SpanAvailWidth, "%s   (%s)", name.empty() ? tr("Other") : name.c_str(), counts(gi).c_str())) {
						for (auto i : gi) {
							row(i);
						}
						ImGui::TreePop();
					}
					ImGui::PopID();
				}
			}
			ImGui::Unindent();
		}
		ImGui::PopID();
	}
	if (_tf4Changes.empty()) {
		Wrapped(theme::Good(), tr("The good save already has everything the old one has (of what can be read from the files)."));
	}
	ImGui::EndChild();

	// 4. apply: the file part, then the game part
	std::vector<std::size_t> fileRun, gameRun;
	for (std::size_t i = 0; i < _tf4Changes.size(); ++i) {
		const auto& c = _tf4Changes[i];
		if (c.tick && c.available && !(_tf4Results.contains(i) && _tf4Results.at(i).first)) {
			(c.via == tf4::Via::kFile ? fileRun : gameRun).push_back(i);
		}
	}
	ImGui::BeginDisabled(busy || fileRun.empty() || !_save);
	if (ImGui::Button(Fmt(tr("A. Write %zu ticked thing(s) into the open save"), fileRun.size()).c_str())) {
		std::size_t done = 0;
		for (auto i : fileRun) {
			const auto why = fnv() ? tnv::ApplyToFile(*_save, _tf4Changes[i]) : tf4::ApplyToFile(*_save, _tf4Changes[i]);
			_tf4Results[i] = { why.empty(), why.empty() ? tr("written into the save") : why };
			done += why.empty() ? 1 : 0;
		}
		if (done) {
			markChanged(Fmt(tr("Transplant: %zu thing(s) written into the save"), done));
		}
		_status = Fmt(fnv() ? tr("Transplant: %zu of %zu written into the open save. Save it (File > Save), load it in New Vegas, then use B for the rest.")
		                    : tr("Transplant: %zu of %zu written into the open save. Save it (File > Save), load it in Fallout 4, then use B for the rest."), done,
			fileRun.size());
	}
	ImGui::EndDisabled();
	tips::Tip(fnv() ? tr("Level, experience, S.P.E.C.I.A.L. and caps are written into the save open here. Nothing is on disk until you use\n"
						 "File > Save (a backup of the file is kept). Then load that save in the game for step B.")
	                : tr("Level, experience, S.P.E.C.I.A.L., caps, perk ranks and items (with their mods, names and condition) are written into the\n"
			  "save open here. Nothing is on disk until you use File > Save (a backup of the file is kept). Then load that save in the game for step B."));
	ImGui::SameLine(0, ui::S(20));
	ImGui::BeginDisabled(busy || gameRun.empty() || !helperOk);
	const bool goBtn = ImGui::Button(Fmt(tr("B. Put %zu ticked thing(s) into the running game"), gameRun.size()).c_str());
	ImGui::EndDisabled();
	tips::Tip(fnv() ? tr("ReSaverHelper puts the perks, items, quest stages and objectives into the game loaded now (the good save, after step A).\n"
						 "The game saves first (a save to go back to); its load order gives the form ids.")
	                : tr("ReSaverHelper puts the perks, quest stages and objectives into the game loaded now (the good save, after step A).\n"
			  "The game saves first (a save to go back to); its load order gives the form ids."));
	if (goBtn) {
		confirm(tr("Transplant into the game"),
			Fmt(fnv() ? tr("Put %zu ticked thing(s) into the game now?\n\n"
						   "- The GOOD save (after step A, saved and loaded) must be the one loaded in New Vegas.\n"
						   "- The game makes a new save first, so you can go back.\n"
						   "- After OK, switch to New Vegas and stay there, unpaused with menus closed, until it is done.\n"
						   "- Quest stages run their scripts: give them a minute, then save in the game.")
			          : tr("Put %zu ticked thing(s) into the game now?\n\n"
				"- The GOOD save (after step A, saved and loaded) must be the one loaded in Fallout 4.\n"
				"- The game makes a new save first, so you can go back.\n"
				"- After OK, switch to Fallout 4 and stay there, unpaused with menus closed, until it is done.\n"
				"- Quest stages run their scripts: give them a minute, then save in the game."),
				gameRun.size()),
			[this, gameRun] { transplantF4StartGame(gameRun); });
	}
	if (busy) {
		ImGui::SameLine();
		if (!_tf4WaitSave.empty()) {
			TextColored(theme::Caution(), Fmt(fnv() ? tr("Waiting for the game's save (%.0f s): switch to New Vegas for a moment...")
			                                        : tr("Waiting for the game's save (%.0f s): switch to Fallout 4 for a moment..."), ImGui::GetTime() - _tf4WaitStart));
		} else {
			ImGui::ProgressBar(_tf4Run.empty() ? 0.0f : static_cast<float>(_tf4Pos) / static_cast<float>(_tf4Run.size()), ImVec2(ui::S(260), 0),
				Fmt(tr("%zu of %zu"), _tf4Pos, _tf4Run.size()).c_str());
		}
	}
	if (_tf4NeedOrder && !busy) {
		ImGui::SameLine();
		if (ImGui::SmallButton(tr("Put them in with the good save's load order"))) {
			_tf4NeedOrder = false;
			_tf4GameOrder = {};
			_tf4GameNote = tr("The game's load order was not checked: the form ids are the good save's.");
			_tf4Run = gameRun;
			_tf4Pos = 0;
			_tf4Running = true;
			transplantF4Step();
		}
		tips::Tip(tr("Only when the game runs with the same mods, in the same order, as when the good save was made."));
	}
	ImGui::Checkbox(tr("Mark quests completed in the old save as completed"), &_tf4MarkCompleted);
	tips::Tip(tr("After setting a quest's last stage, CompleteQuest marks it completed, as it was in the old save (also when the game\n"
			  "refuses the stage). Untick to only set the stage."));
	ImGui::SameLine(0, ui::S(30));
	if (!live && fnv()) {
		ImGui::TextDisabled("%s", tr("B needs New Vegas running with ReSaverHelper for New Vegas (xNVSE plugin) and a save loaded."));
	} else if (!live) {
		ImGui::TextDisabled(tr("B needs Fallout 4 running with ReSaverHelper %d+ and a save loaded."), kTransplantHelper);
	} else if (!helperOk) {
		Wrapped(theme::Caution(), Fmt(tr("ReSaverHelper %s is running: B needs version %d (Optional files on the mod page)."), info.helperVersion.c_str(), kTransplantHelper));
	} else if (!_tf4GameNote.empty()) {
		ImGui::TextDisabled("%s", _tf4GameNote.c_str());
	} else {
		ImGui::TextDisabled("%s", tr("Nothing is taken from the good save: things are only added, and values only raised."));
	}
	ImGui::End();
}
