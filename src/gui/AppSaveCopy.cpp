// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// v105: Compare saves > "Copy between saves" (misc stats, global variables, changed records: this save's, the other
// save's or a new game's) and the Misc Stats part of Edit player. The work is in core/SaveCopy.
#include "App.h"
#include "Ui.h"

#include "Platform.h"
#include "Theme.h"
#include "Tips.h"

#include "core/Text.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <set>

using namespace ess;

namespace
{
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
		ImGui::TextWrapped("%s", s.c_str());
		ImGui::PopStyleColor();
	}

	std::string Num(float v) { return Fmt("%g", v); }

	// three choices in one table cell: keep this save's, take the other save's, take a new game's
	bool UseRadios(int& a_use, bool a_other, bool a_new)
	{
		bool changed = false;
		changed |= ImGui::RadioButton(tr("Keep"), &a_use, 0);
		tips::Tip(tr("Leave this save's value as it is."));
		ImGui::SameLine();
		ImGui::BeginDisabled(!a_other);
		changed |= ImGui::RadioButton(tr("Other save"), &a_use, 1);
		ImGui::EndDisabled();
		tips::Tip(tr("Take the value the other save has."));
		ImGui::SameLine();
		ImGui::BeginDisabled(!a_new);
		changed |= ImGui::RadioButton(tr("New game"), &a_use, 2);
		ImGui::EndDisabled();
		tips::Tip(tr("Put back the value a brand new game starts with."));
		return changed;
	}
}

// ==========================================================================================
// Compare saves: copy between saves
// ==========================================================================================

void App::buildCompareCopy()
{
	_cmpBuilt = true;
	_cmpGen = _editGen;
	_cmpError.clear();
	_cmpMiscThis.clear();
	_cmpMiscOther.clear();
	_cmpMiscUse.clear();
	_cmpGlobals.clear();
	_cmpForms.clear();
	_cmpFormUse.clear();
	if (!_save || !_cmpOther) {
		return;
	}
	if (_save->isFO4() || _save->isSF() || _cmpOther->isFO4() || _cmpOther->isSF() || _save->isLE() != _cmpOther->isLE()) {
		_cmpError = tr("Copying between saves works for two Skyrim saves of the same edition.");
		return;
	}
	try {
		_cmpMiscThis = savecopy::ReadMiscStats(*_save);
		_cmpMiscOther = savecopy::ReadMiscStats(*_cmpOther);
		_cmpMiscUse.assign(_cmpMiscThis.size(), 0);

		std::map<std::uint32_t, CmpGlobal> g;
		for (const auto& x : savecopy::ReadGlobals(*_save)) {
			auto& e = g[x.formID];
			e.formID = x.formID;
			e.inThis = true;
			e.valThis = x.value;
		}
		for (const auto& x : savecopy::ReadGlobals(*_cmpOther)) {
			const auto mine = savecopy::Translate(*_cmpOther, *_save, x.formID);
			if (!mine) {
				continue;  // its plugin is not in this save
			}
			auto& e = g[mine];
			e.formID = mine;
			e.inOther = true;
			e.valOther = x.value;
		}
		for (auto& [id, e] : g) {
			float v = 0;
			if (_db && _db->globalValue(id, v)) {
				e.hasNew = true;
				e.valNew = v;
			}
			_cmpGlobals.push_back(e);
		}
		_cmpForms = savecopy::DiffChangeForms(*_save, *_cmpOther);
		_cmpFormUse.assign(_cmpForms.size(), 0);
	} catch (const std::exception& e) {
		_cmpError = tr("Could not read the two saves: ") + std::string(e.what());
	}
}

void App::applyCompareCopy()
{
	if (!_save || !_cmpOther) {
		return;
	}
	_cmpLastResult.clear();
	std::size_t stats = 0, globals = 0, copied = 0, reset = 0, refused = 0, also = 0;
	try {
		// misc stats (matched by name)
		if (std::any_of(_cmpMiscUse.begin(), _cmpMiscUse.end(), [](int u) { return u != 0; })) {
			auto out = _cmpMiscThis;
			for (std::size_t i = 0; i < out.size() && i < _cmpMiscUse.size(); ++i) {
				if (_cmpMiscUse[i] == 1) {
					for (const auto& o : _cmpMiscOther) {
						if (o.name == out[i].name) {
							out[i].value = o.value;
							++stats;
							break;
						}
					}
				} else if (_cmpMiscUse[i] == 2) {
					out[i].value = 0;
					++stats;
				}
			}
			savecopy::WriteMiscStats(*_save, out);
		}
		// global variables
		if (std::any_of(_cmpGlobals.begin(), _cmpGlobals.end(), [](const CmpGlobal& x) { return x.use != 0; })) {
			auto out = savecopy::ReadGlobals(*_save);
			for (const auto& x : _cmpGlobals) {
				if (x.use == 0) {
					continue;
				}
				const float v = x.use == 1 ? x.valOther : x.valNew;
				auto it = std::find_if(out.begin(), out.end(), [&](const savecopy::Global& o) { return o.formID == x.formID; });
				if (it == out.end()) {
					out.push_back({ x.formID, v });
				} else {
					it->value = v;
				}
				++globals;
			}
			savecopy::WriteGlobals(*_save, out);
		}
		// changed records: copies first (one job), then the ones going back to a new game's
		std::vector<std::pair<std::uint32_t, std::uint8_t>> toCopy;
		std::vector<const savecopy::FormDiff*>              toReset;
		for (std::size_t i = 0; i < _cmpForms.size() && i < _cmpFormUse.size(); ++i) {
			const auto& f = _cmpForms[i];
			if (_cmpFormUse[i] == 1 && f.inOther) {
				toCopy.push_back({ f.otherFormID, f.type });
			} else if ((_cmpFormUse[i] == 2 || (_cmpFormUse[i] == 1 && !f.inOther)) && f.inThis) {
				toReset.push_back(&f);
			}
		}
		if (!toCopy.empty()) {
			for (const auto& r : savecopy::CopyChangeForms(*_cmpOther, *_save, toCopy)) {
				if (r.why.empty()) {
					++copied;
					also += r.alsoCopied.size();
				} else {
					++refused;
					_cmpLastResult.push_back(Fmt("%08X: ", r.formID) + r.why);
				}
			}
		}
		for (const auto* f : toReset) {
			const auto why = savecopy::ResetChangeForm(*_save, f->formID, f->type);
			if (why.empty()) {
				++reset;
			} else {
				++refused;
				_cmpLastResult.push_back(Fmt("%08X: ", f->formID) + why);
			}
		}
	} catch (const std::exception& e) {
		_error = tr("The copy stopped part way (File > Save As has not been used, so reopen the save to undo): ") + std::string(e.what());
	}
	if (stats + globals + copied + reset) {
		markEdited(Fmt(tr("Copy between saves: %zu misc stat(s), %zu global(s), %zu record(s) copied from %s (%zu made-in-game form(s) brought "
						  "along), %zu record(s) back to a new game's"),
			stats, globals, copied, platform::ToUtf8(_cmpOtherPath.filename()).c_str(), also, reset));
	}
	if (refused) {
		_cmpLastResult.insert(_cmpLastResult.begin(), Fmt(tr("%zu record(s) were not changed:"), refused));
	}
	buildCompareCopy();
}

void App::drawCompareCopy()
{
	if (!_cmpOther) {
		ImGui::TextDisabled("%s", tr("Open the comparison again to copy between the saves."));
		return;
	}
	if (!_cmpBuilt || _cmpGen != _editGen) {
		buildCompareCopy();
	}
	ImGui::TextWrapped("%s", Fmt(tr("Changes go into the save open now (%s). The other save (%s) is only read. Nothing is written until "
									"File > Save As."),
								 platform::ToUtf8(_path.filename()).c_str(), platform::ToUtf8(_cmpOtherPath.filename()).c_str())
								 .c_str());
	ImGui::BeginDisabled(_dirty);
	if (ImGui::Button(tr("Change the other save instead"))) {
		const auto mine = _path, other = _cmpOtherPath;
		openNow(other);
		if (_save && _path == other) {
			compareWith(mine);
		}
		ImGui::EndDisabled();
		return;
	}
	ImGui::EndDisabled();
	tips::Tip(_dirty ? tr("Save this save first (File > Save As): then the other one can be opened for changing.")
					 : tr("Open the other save to change it, with this one as the save to copy from."));
	if (!_cmpError.empty()) {
		TextColored(theme::Warn(), _cmpError);
		return;
	}
	ImGui::Checkbox(tr("Only show what differs"), &_cmpOnlyDiff);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(ui::S(260));
	ImGui::InputTextWithHint("##cmpfilter", tr("Filter"), _cmpFilter, sizeof(_cmpFilter));
	const auto filter = Lower(_cmpFilter);
	auto       shown = [&](const std::string& a_text) { return filter.empty() || Lower(a_text).find(filter) != std::string::npos; };

	std::size_t chosen = std::count_if(_cmpMiscUse.begin(), _cmpMiscUse.end(), [](int u) { return u; }) +
	                     std::count_if(_cmpGlobals.begin(), _cmpGlobals.end(), [](const CmpGlobal& x) { return x.use; }) +
	                     std::count_if(_cmpFormUse.begin(), _cmpFormUse.end(), [](int u) { return u; });
	ImGui::BeginDisabled(chosen == 0);
	if (ImGui::Button(Fmt(tr("Apply %zu change(s)"), chosen).c_str())) {
		applyCompareCopy();
	}
	ImGui::EndDisabled();
	tips::Tip(tr("Make the chosen changes in the open save. Keep the original save and test the new one before playing on with it."));
	for (std::size_t i = 0; i < _cmpLastResult.size(); ++i) {
		if (i == 0) {
			TextColored(theme::Warn(), _cmpLastResult[i]);
		} else {
			ImGui::BulletText("%s", _cmpLastResult[i].c_str());
		}
	}
	ImGui::Separator();

	ImGui::BeginChild("cmpcopy");
	const auto tableFlags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV;

	// ---- misc stats ----
	if (ImGui::CollapsingHeader(trId("Misc Stats"), ImGuiTreeNodeFlags_DefaultOpen)) {
		if (_cmpMiscThis.empty()) {
			ImGui::TextDisabled("%s", tr("This save has no Misc Stats."));
		} else if (ImGui::BeginTable("cmpmisc", 5, tableFlags)) {
			for (const char* h : { tr("Stat"), tr("Kind"), tr("This save"), tr("Other save"), tr("Use") }) {
				ImGui::TableSetupColumn(h);
			}
			ImGui::TableHeadersRow();
			for (std::size_t i = 0; i < _cmpMiscThis.size(); ++i) {
				const auto& m = _cmpMiscThis[i];
				const savecopy::MiscStat* o = nullptr;
				for (const auto& x : _cmpMiscOther) {
					if (x.name == m.name) {
						o = &x;
						break;
					}
				}
				const auto name = text::ToUtf8(m.name);
				if ((_cmpOnlyDiff && o && o->value == m.value) || !shown(name)) {
					continue;
				}
				ImGui::PushID(static_cast<int>(i));
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(name.c_str());
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(savecopy::MiscCategoryName(m.category));
				ImGui::TableNextColumn();
				ImGui::Text("%d", m.value);
				ImGui::TableNextColumn();
				o ? ImGui::Text("%d", o->value) : ImGui::TextDisabled("-");
				ImGui::TableNextColumn();
				UseRadios(_cmpMiscUse[i], o && o->value != m.value, m.value != 0);
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
	}

	// ---- global variables ----
	if (ImGui::CollapsingHeader(trId("Global variables"))) {
		if (!_db) {
			ImGui::TextDisabled("%s", tr("Read the plugins (Mods view) to see the names and the values a new game starts with."));
		}
		if (ImGui::BeginTable("cmpglob", 5, tableFlags)) {
			for (const char* h : { tr("Global"), tr("This save"), tr("Other save"), tr("New game"), tr("Use") }) {
				ImGui::TableSetupColumn(h);
			}
			ImGui::TableHeadersRow();
			ImGuiListClipper clip;
			std::vector<std::size_t> rows;
			for (std::size_t i = 0; i < _cmpGlobals.size(); ++i) {
				const auto& x = _cmpGlobals[i];
				if (_cmpOnlyDiff && x.inThis && x.inOther && x.valThis == x.valOther) {
					continue;
				}
				if (!filter.empty() && !shown(formText(x.formID))) {
					continue;
				}
				rows.push_back(i);
			}
			clip.Begin(static_cast<int>(rows.size()));
			while (clip.Step()) {
				for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r) {
					auto& x = _cmpGlobals[rows[r]];
					ImGui::PushID(static_cast<int>(rows[r]));
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(formText(x.formID).c_str());
					ImGui::TableNextColumn();
					x.inThis ? ImGui::TextUnformatted(Num(x.valThis).c_str()) : ImGui::TextDisabled("-");
					ImGui::TableNextColumn();
					x.inOther ? ImGui::TextUnformatted(Num(x.valOther).c_str()) : ImGui::TextDisabled("-");
					ImGui::TableNextColumn();
					x.hasNew ? ImGui::TextUnformatted(Num(x.valNew).c_str()) : ImGui::TextDisabled("?");
					ImGui::TableNextColumn();
					UseRadios(x.use, x.inOther && (!x.inThis || x.valOther != x.valThis), x.hasNew && (!x.inThis || x.valNew != x.valThis));
					ImGui::PopID();
				}
			}
			ImGui::EndTable();
		}
	}

	// ---- changed records ----
	const bool hForms = ImGui::CollapsingHeader(Fmt(tr("Changed records (%zu differ)###cmpforms"), _cmpForms.size()).c_str());
	tips::Tip(tr("Everything the game saved about a record (an NPC, an item placed in the world, a quest, a container...). New game: the "
				 "record goes back to how its plugin made it."));
	if (hForms) {
		ImGui::TextWrapped("%s", tr("Other save: the whole record as the other save has it; links inside it are renumbered for this save, and "
							   "made-in-game items it needs come along. The player's own records are not copied here (use Transplant)."));
		if (ImGui::BeginTable("cmpforms", 5, tableFlags)) {
			for (const char* h : { tr("Record"), tr("Kind"), tr("This save"), tr("Other save"), tr("Use") }) {
				ImGui::TableSetupColumn(h);
			}
			ImGui::TableHeadersRow();
			std::vector<std::size_t> rows;
			for (std::size_t i = 0; i < _cmpForms.size(); ++i) {
				const auto& f = _cmpForms[i];
				if (!filter.empty() && !shown(formText(f.formID ? f.formID : f.otherFormID) + " " + f.typeName)) {
					continue;
				}
				rows.push_back(i);
			}
			ImGuiListClipper clip;
			clip.Begin(static_cast<int>(rows.size()));
			while (clip.Step()) {
				for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r) {
					const auto  i = rows[r];
					const auto& f = _cmpForms[i];
					const bool  player = savecopy::IsPlayerForm(f.formID);
					ImGui::PushID(static_cast<int>(i));
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(formText(f.formID ? f.formID : f.otherFormID).c_str());
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(f.typeName.c_str());
					ImGui::TableNextColumn();
					f.inThis ? ImGui::Text(tr("%zu bytes"), f.sizeThis) : ImGui::TextDisabled("%s", tr("not changed"));
					ImGui::TableNextColumn();
					f.inOther ? ImGui::Text(tr("%zu bytes"), f.sizeOther) : ImGui::TextDisabled("%s", tr("not changed"));
					ImGui::TableNextColumn();
					ImGui::BeginDisabled(player || !f.formID);
					UseRadios(_cmpFormUse[i], true, f.inThis);
					ImGui::EndDisabled();
					if (player) {
						tips::Tip(tr("The player's own record: use Transplant to bring a character's progress over."));
					} else if (!f.formID) {
						tips::Tip(tr("Its plugin is not in this save."));
					}
					ImGui::PopID();
				}
			}
			ImGui::EndTable();
		}
	}
	ImGui::EndChild();
}

// ==========================================================================================
// Edit player: Misc Stats
// ==========================================================================================

void App::drawMiscStats()
{
	if (!_save || !savecopy::HasMiscStats(*_save)) {
		return;
	}
	const bool open = ImGui::CollapsingHeader(trId("Misc Stats"));
	tips::Tip(tr("The numbers in the game's General Stats list: locks picked, dragons killed, days passed, ..."));
	if (!open) {
		return;
	}
	if (_msGen != _editGen) {
		_msGen = _editGen;
		_msError.clear();
		try {
			_msStats = savecopy::ReadMiscStats(*_save);
		} catch (const std::exception& e) {
			_msStats.clear();
			_msError = e.what();
		}
		_msEdit.clear();
		for (const auto& m : _msStats) {
			_msEdit.push_back(m.value);
		}
	}
	if (!_msError.empty()) {
		TextColored(theme::Warn(), tr("Could not read the Misc Stats: ") + _msError);
		return;
	}
	ImGui::SetNextItemWidth(ui::S(260));
	ImGui::InputTextWithHint("##msfilter", tr("Filter"), _msFilter, sizeof(_msFilter));
	const auto filter = Lower(_msFilter);
	if (ImGui::BeginTable("miscstats", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
		for (const char* h : { tr("Stat"), tr("Kind"), tr("Value"), "" }) {
			ImGui::TableSetupColumn(h);
		}
		ImGui::TableHeadersRow();
		for (std::size_t i = 0; i < _msStats.size() && i < _msEdit.size(); ++i) {
			const auto name = text::ToUtf8(_msStats[i].name);
			if (!filter.empty() && Lower(name).find(filter) == std::string::npos) {
				continue;
			}
			ImGui::PushID(static_cast<int>(i));
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(name.c_str());
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(savecopy::MiscCategoryName(_msStats[i].category));
			ImGui::TableNextColumn();
			ImGui::SetNextItemWidth(ui::S(130));
			ImGui::InputInt("##v", &_msEdit[i]);
			ImGui::TableNextColumn();
			auto write = [&](int a_value, const std::string& a_what) {
				auto out = _msStats;
				out[i].value = a_value;
				try {
					savecopy::WriteMiscStats(*_save, out);
					markChanged(a_what);
				} catch (const std::exception& e) {
					_error = tr("Could not change the Misc Stats: ") + std::string(e.what());
				}
			};
			ImGui::BeginDisabled(_msEdit[i] == _msStats[i].value);
			if (ImGui::SmallButton(tr("Set"))) {
				write(_msEdit[i], Fmt(tr("Set the misc stat %s to %d"), name.c_str(), _msEdit[i]));
			}
			ImGui::EndDisabled();
			tips::Tip(tr("Write the new value into the loaded save."));
			ImGui::SameLine();
			ImGui::BeginDisabled(_msStats[i].value == 0);
			if (ImGui::SmallButton(tr("New game"))) {
				write(0, Fmt(tr("Set the misc stat %s back to 0 (as a new game)"), name.c_str()));
			}
			ImGui::EndDisabled();
			tips::Tip(tr("Put back 0, the value a brand new game starts with."));
			ImGui::PopID();
		}
		ImGui::EndTable();
	}
}
