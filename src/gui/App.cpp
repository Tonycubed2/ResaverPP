// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "App.h"
#include "Ui.h"
#include "Fonts.h"
#include "Watchdog.h"

#include "Platform.h"
#include "Theme.h"
#include "Tips.h"

#include "core/Placeholder.h"
#include "core/Text.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <thread>
#include <chrono>
#include <cctype>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

using namespace ess;

namespace
{

	const char* CatName(App::Cat c)
	{
		switch (c) {
		case App::Cat::kOverview: return N_("Overview");
		case App::Cat::kMods: return N_("Mods");
		case App::Cat::kPlugins: return N_("Plugins");
		case App::Cat::kChangeForms: return N_("Change Forms");
		case App::Cat::kStrings: return N_("Strings");
		case App::Cat::kScripts: return N_("Scripts");
		case App::Cat::kInstances: return N_("Script Instances");
		case App::Cat::kReferences: return N_("References");
		case App::Cat::kArrays: return N_("Arrays");
		case App::Cat::kThreads: return N_("Active Scripts (threads)");
		case App::Cat::kMessages: return N_("Function Messages");
		case App::Cat::kSuspended: return N_("Suspended Stacks");
		case App::Cat::kUnbinds: return N_("Queued Unbinds");
		case App::Cat::kQuests: return N_("Quests");
		case App::Cat::kGlobals: return N_("Global Data");
		default: return "?";
		}
	}

	std::string Lower(std::string s)
	{
		for (auto& c : s) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return s;
	}

	std::string Fmt(const char* f, auto... args)
	{
		char buf[1024];
		std::snprintf(buf, sizeof(buf), f, args...);
		return buf;
	}

	std::string Hex64(std::uint64_t v) { return Fmt("%016" PRIX64, v); }

	void TextColored(std::uint32_t col, const std::string& s)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, col);
		ImGui::TextUnformatted(s.c_str());
		ImGui::PopStyleColor();
	}

	void KV(const char* k, const std::string& v)
	{
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		ImGui::TextUnformatted(k);
		ImGui::TableSetColumnIndex(1);
		ImGui::TextWrapped("%s", v.c_str());
	}

	bool BeginKV(const char* id)
	{
		if (ImGui::BeginTable(id, 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
			ImGui::TableSetupColumn("k", ImGuiTableColumnFlags_WidthFixed, ui::S(170.0f));
			ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch);
			return true;
		}
		return false;
	}
}

// ==========================================================================================
// file handling
// ==========================================================================================

// App::open, openNow, finishOpen: AppBackground.cpp (the file is read on a worker thread)

void App::doSave(const std::filesystem::path& a_path)
{
	if (!_save) {
		return;
	}
	if (_readOnly) {
		_error = tr("This save was opened read-only because it is damaged (see the message shown when it was opened); it cannot be saved from ReSaver++.");
		return;
	}
	try {
		if (_saveCompression >= 0 && _save->header.hasCompressionField()) {  // Legendary Edition and Fallout 4 saves are never compressed
			_save->header.compression = static_cast<Compression>(_saveCompression);
		}
		// the save as it was opened goes to the archive first (File > Restore an archived save)
		archiveBeforeWrite(a_path);
		// staged, read back, previous files kept as name.ess.bak + name.skse.bak (one generation each),
		// rolled back if the co-save cannot be written
		const auto wr = _save->write(a_path, true);
		// read it straight back: a save we cannot read is never left silently behind
		auto check = SaveFile::load(a_path);
		if (!check->papyrus()) {
			throw std::runtime_error(tr("verification failed: written save has no Papyrus section"));
		}
		if (startupLog) {
			startupLog("saved " + platform::ToUtf8(a_path) + " and read it back: " + std::to_string(check->papyrus()->instances.size()) +
					   " instances, " + std::to_string(check->papyrus()->activeScripts.size()) + " threads, " +
					   std::to_string(check->changeForms.size()) + " change forms" +
					   (check->problems.empty() ? "" : ", " + std::to_string(check->problems.size()) + " problem(s)") +
					   (wr.backup.empty() ? "" : "; previous file kept as " + platform::ToUtf8(wr.backup.filename())));
			if (check->isFO4()) {
				for (const auto& line : DescribeSave(*check, false)) {
					startupLog("  fo4 written: " + line);
				}
			}
		}
		_path = a_path;
		_save->path = a_path;
		_dirty = false;
		_status = tr("Saved and verified ") + platform::ToUtf8(a_path.filename()) +
				  (wr.backup.empty() ? std::string() : tr("  (previous file kept as ") + platform::ToUtf8(wr.backup.filename()) +
															   (wr.cosaveBackup.empty() ? "" : " + " + platform::ToUtf8(wr.cosaveBackup.filename())) + ")") + _archiveNote;
	} catch (const std::exception& e) {
		_error = std::string(tr("Save failed:\n\n")) + e.what();
		if (startupLog) {
			startupLog("save failed (" + platform::ToUtf8(a_path) + "): " + e.what() + (_save->isFO4() ? " [Fallout 4 save]" : ""));
		}
	}
}


void App::startSaveAsDialog()
{
	if (!_save) {
		return;
	}
	const auto suggested = EditedSaveName(_path, "edited", false);  // the game reads this name correctly (see Save.h)
	if (platform::HasNativeDialogs()) {
		if (auto p = platform::SaveAsDialog(suggested)) {
			doSave(*p);
		}
	} else {
		std::snprintf(_pathBuf, sizeof(_pathBuf), "%s", platform::ToUtf8(suggested).c_str());
		_savePathPopup = true;
	}
}

void App::requestQuit()
{
	if (_dirty) {
		confirm(tr("Unsaved changes"), tr("The edited save has not been written. Quit anyway?"), [this] { _quit = true; });
	} else {
		_quit = true;
	}
}

void App::confirm(const std::string& a_title, const std::string& a_text, std::function<void()> a_action)
{
	_confirmTitle = a_title;
	_confirmText = a_text;
	_confirmAction = std::move(a_action);
	_confirmOpen = true;
}

std::string App::keptNote(const std::vector<ops::KeptInstance>& a_keptIn)
{
	std::vector<ops::KeptInstance> a_kept;  // one entry per instance (two steps of one edit can both keep it)
	std::set<EID>                  seen;
	for (const auto& k : a_keptIn) {
		if (seen.insert(k.id).second) {
			a_kept.push_back(k);
		}
	}
	if (a_kept.empty()) {
		return {};
	}
	if (startupLog) {
		startupLog("edit detail: " + ops::KeptText(a_kept));
	}
	return Fmt(tr("; kept %zu script instance(s) of magic effects still running on an actor (removing only the script would leave the "
				  "effect without it)"),
		a_kept.size());
}

void App::markEdited(const std::string& a_what)
{
	++_editGen;
	_cfFacts.clear();
	_dirty = true;
	_rowsDirty = true;
	_selected.clear();
	_focus.reset();
	_report = std::make_unique<ops::Report>(ops::Analyze(*_save, _report ? &_report->damaged : nullptr));
	_modsDirty = true;
	_status = a_what + tr("  (not saved yet: File > Save As)");
	if (startupLog) {
		startupLog(std::string("edit") + (_save->isFO4() ? " (Fallout 4)" : "") + ": " + a_what);
	}
}

void App::markChanged(const std::string& a_what)
{
	if (startupLog) {
		startupLog(std::string("edit") + (_save && _save->isFO4() ? " (Fallout 4)" : "") + ": " + a_what);
	}
	++_editGen;
	_cfFacts.clear();
	_dirty = true;
	_rowsDirty = true;
	_modsDirty = true;
	_status = a_what + tr("  (not saved yet: File > Save As)");
}

void App::select(Cat a_cat, std::uint64_t a_key)
{
	if (_cat != a_cat) {
		_cat = a_cat;
		_filter[0] = 0;
		_rowsDirty = true;
	}
	_selected = { a_key };
	_focus = a_key;
	_scrollToFocus = true;
}

// ==========================================================================================
// labels
// ==========================================================================================

std::string App::formLabel(const RefID& a_id) const
{
	if (a_id.isZero()) {
		return "None";
	}
	const auto fid = _save->formIDOf(a_id);
	if (!fid) {
		return Fmt(tr("RefID %06X (unresolved)"), a_id.data);
	}
	std::string s = Fmt("%08X (%s)", fid, _save->pluginOf(fid).c_str());
	if (_db) {
		const auto d = _db->describe(fid);
		if (!d.empty()) {
			s += " " + d;
		}
	}
	return s;
}

std::string App::instanceLabel(const ScriptInstance& i) const
{
	const auto& p = *_save->papyrus();
	std::string s = p.str(i.script) + "  on  " + formLabel(i.refID);
	if (ops::IsUnattached(i)) {
		s += "  [UNATTACHED]";
	}
	if (ops::IsInstanceUndefined(p, i.script)) {
		s += "  [UNDEFINED]";
	}
	return s;
}

std::string App::threadLabel(const ActiveScript& a) const
{
	const auto& p = *_save->papyrus();
	std::string s = Fmt("#%08X  ", a.id);
	if (!a.data || a.data->frames.empty()) {
		s += tr("(no frames)");
	} else {
		const auto& f0 = a.data->frames.front();
		const auto& fn = a.data->frames.back();
		s += p.str(f0.scriptName) + "." + p.str(f0.event);
		if (a.data->frames.size() > 1) {
			s += "  ->  " + p.str(fn.baseName) + "." + p.str(fn.event);
		}
	}
	if (ops::IsThreadTerminated(p, a)) {
		s += "  [TERMINATED]";
	} else if (ops::IsThreadSuspended(p, a.id)) {
		s += "  [SUSPENDED]";
	}
	if (ops::IsThreadUndefined(p, a)) {
		s += "  [UNDEFINED]";
	}
	return s;
}

std::vector<std::string> App::memberNames(TStr a_script) const
{
	// ReSaver's "extended members": the parent's members come first.
	const auto&              p = *_save->papyrus();
	std::vector<const Script*> chain;
	for (const Script* s = p.findScript(a_script); s && chain.size() < 32; s = p.findScript(s->parent)) {
		chain.push_back(s);
		if (p.str(s->parent).empty()) {
			break;
		}
	}
	std::vector<std::string> names;
	for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
		for (const auto& m : (*it)->members) {
			names.push_back(p.str(m.name));
		}
	}
	return names;
}

namespace
{
	std::string LowerStr(std::string a)
	{
		for (auto& c : a) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return a;
	}
	// a declared type that is not an object: int, float, bool, string, or any array
	bool IsBaseType(const std::string& a_type)
	{
		std::string t;
		for (char c : a_type) {
			t += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return t == "int" || t == "float" || t == "bool" || t == "string" || t == "var" || (t.size() > 2 && t.ends_with("[]"));
	}
}

std::vector<std::string> App::memberTypes(TStr a_script) const
{
	const auto&                p = *_save->papyrus();
	std::vector<const Script*> chain;
	for (const Script* s = p.findScript(a_script); s && chain.size() < 32; s = p.findScript(s->parent)) {
		chain.push_back(s);
		if (p.str(s->parent).empty()) {
			break;
		}
	}
	std::vector<std::string> types;
	for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
		for (const auto& m : (*it)->members) {
			types.push_back(p.str(m.type));
		}
	}
	return types;
}

std::string App::describeVar(const Variable& v) const
{
	const auto& p = *_save->papyrus();
	switch (v.type) {
	case VType::kNull: return "None";
	case VType::kInt: return std::to_string(static_cast<std::int32_t>(v.value));
	case VType::kFloat: return Fmt("%g", v.asFloat());
	case VType::kBool: return v.value ? "True" : "False";
	case VType::kString: return "\"" + text::ToUtf8(p.str(static_cast<TStr>(v.value))) + "\"";
	case VType::kVariant: return v.inner ? tr("Variant: ") + describeVar(*v.inner) : tr("Variant: None");
	case VType::kRef:
	case VType::kStruct:
		{
			if (v.value == 0) {
				return p.str(v.refType) + ": None";
			}
			std::string s = p.str(v.refType) + ": ";
			if (const auto* i = p.findInstance(v.value)) {
				return s + formLabel(i->refID);
			}
			return s + "id " + Hex64(v.value);
		}
	default:
		{
			std::string s = std::string(VTypeName(v.type));
			if (IsRefType(v.type)) {
				s = p.str(v.refType) + "[]";
			}
			if (v.value == 0) {
				return s + " None";
			}
			if (const auto* a = p.findArray(v.value)) {
				return s + Fmt(tr(" (%zu elements)"), a->vars.size());
			}
			return s + " id " + Hex64(v.value) + tr(" (missing)");
		}
	}
}

void App::varValueWidget(const Variable& v, const char* a_id)
{
	const auto& p = *_save->papyrus();
	const Variable* x = &v;
	if (x->type == VType::kVariant && x->inner) {
		x = x->inner.get();
	}
	const std::string text = describeVar(v);
	ImGui::PushID(a_id);
	if ((x->type == VType::kRef || x->type == VType::kStruct) && x->value != 0) {
		if (p.findInstance(x->value)) {
			if (ImGui::SmallButton(tr("go"))) {
				select(Cat::kInstances, x->value);
			}
			tips::Tip(tr("Go: jump to what this points at, in its own list."));
			ImGui::SameLine();
		}
	} else if (IsArrayType(x->type) && x->value != 0 && p.findArray(x->value)) {
		if (ImGui::SmallButton(tr("go"))) {
			select(Cat::kArrays, x->value);
		}
		tips::Tip(tr("Go: jump to what this points at, in its own list."));
		ImGui::SameLine();
	}
	ImGui::TextWrapped("%s", text.c_str());
	ImGui::PopID();
}

void App::varsTable(const char* a_id, std::vector<Variable>& a_vars, const std::vector<std::string>& a_names, const std::vector<std::string>& a_types)
{
	if (a_vars.empty()) {
		ImGui::TextDisabled("%s", tr("(no variables)"));
		return;
	}
	if (ImGui::BeginTable(a_id, 3, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
		ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, ui::S(40.0f));
		ImGui::TableSetupColumn(tr("Name"), ImGuiTableColumnFlags_WidthFixed, ui::S(230.0f));
		ImGui::TableSetupColumn(tr("Value"), ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableHeadersRow();
		ImGuiListClipper clip;
		clip.Begin(static_cast<int>(a_vars.size()));
		while (clip.Step()) {
			for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::Text("%d", i);
				ImGui::TableSetColumnIndex(1);
				ImGui::TextUnformatted(i < static_cast<int>(a_names.size()) ? a_names[i].c_str() : "");
				ImGui::TableSetColumnIndex(2);
				ImGui::PushID(i);
				if (ImGui::SmallButton(tr("edit"))) {
					_propName = i < static_cast<int>(a_names.size()) ? a_names[i] : std::string();
					const bool isProp = _propName.starts_with("::") && _propName.ends_with("_var") && _propName.size() > 6;
					if (isProp) {
						_propName = _propName.substr(2, _propName.size() - 6);  // an Auto property's hidden variable: show the property's name
					}
					_propScript.clear();
					beginEdit(&a_vars[i], i < static_cast<int>(a_types.size()) ? a_types[i] : std::string());
					_editInstance = _varsOwner;
					_editIsProperty = isProp;
				}
				tips::Tip(tr("Change this variable's value; an object property (a spell, a weapon, a quest...) can be pointed at any form, like "
						  "filling a property in the Creation Kit. Scripts read the new value when the save loads. Back up your save first."));
				ImGui::PopID();
				ImGui::SameLine();
				varValueWidget(a_vars[i], std::to_string(i).c_str());
			}
		}
		ImGui::EndTable();
	}
}

// ==========================================================================================
// rows
// ==========================================================================================

void App::rebuildRows()
{
	_rows.clear();
	_anchor.reset();
	if (!_save) {
		return;
	}
	auto&       p = *_save->papyrus();
	const auto  needle = Lower(_filter);
	const auto& F = _filters;
	// "show only" filters of this category are alternatives: a row passes if any checked one matches
	auto add = [&](std::uint64_t key, std::string text, std::uint32_t col, bool shown, std::uint64_t size, std::uint64_t mass) {
		if (!shown) {
			return;
		}
		if (!needle.empty() && Lower(text).find(needle) == std::string::npos) {
			return;
		}
		_rows.push_back({ key, std::move(text), col, size, mass });
	};
	// the game's own scripts (base game, official DLC, Creation Club): marked "* ", or left out with "hide game scripts"
	auto gameScript = [&](const std::string& a_script) { return !a_script.empty() && _sources->isGameScript(a_script); };
	auto mark = [&](const std::string& a_script, std::string& a_text) {
		if (!gameScript(a_script)) {
			return true;
		}
		if (_hideGameScripts) {
			return false;
		}
		a_text = "* " + a_text;
		return true;
	};
	auto pluginOk = [&](const RefID& id) {
		if (_pluginFilter.empty()) {
			return true;
		}
		return !id.isZero() && id.type() != RefID::Type::kCreated && EqualsNoCase(_save->pluginOf(_save->formIDOf(id)), _pluginFilter);
	};

	if (sf() && (_cat == Cat::kPlugins || _cat == Cat::kChangeForms || _cat == Cat::kGlobals)) {
		rebuildRowsSF(add);  // Starfield (AppStarfield.cpp)
	} else switch (_cat) {
	case Cat::kPlugins:
		for (std::size_t i = 0; i < _save->plugins.full.size(); ++i) {
			add(i, Fmt("%02zX     %s", i, _save->plugins.full[i].c_str()), 0, true, i, i);
		}
		for (std::size_t i = 0; i < _save->plugins.lite.size(); ++i) {
			add(0x10000 + i, Fmt("FE:%03zX  %s", i, _save->plugins.lite[i].c_str()), theme::Dim(), true, 0x10000 + i, 0x10000 + i);
		}
		break;
	case Cat::kChangeForms:
		{
			const bool anyShow = F.nullLists || F.cellMinus1 || F.emptyRef || F.withScripts;
			const bool needFacts = anyShow || F.parseLevel || F.flagMask || F.formFlagMask;
			std::unordered_set<std::uint32_t> withScripts;
			if (F.withScripts) {
				for (const auto& i : p.instances) {
					withScripts.insert(i.refID.data);
				}
			}
			for (const auto& c : _save->changeForms) {
				if (!pluginOk(c.refID)) {
					continue;
				}
				// change flags: (flags & mask) == (value & mask)
				if (F.flagMask && (c.changeFlags & F.flagMask) != (F.flagValue & F.flagMask)) {
					continue;
				}
				const CfFact* fact = needFacts ? &cfFact(c) : nullptr;
				if (fact) {
					if (F.parseLevel && fact->parse != F.parseLevel) {
						continue;
					}
					if (F.formFlagMask && (!fact->hasFormFlags || (fact->formFlags & F.formFlagMask) != (F.formFlagValue & F.formFlagMask))) {
						continue;
					}
					if (anyShow && !((F.nullLists && fact->nulls) || (F.cellMinus1 && fact->cellMinus1) || (F.emptyRef && fact->emptyRef) ||
										(F.withScripts && withScripts.contains(c.refID.data)))) {
						continue;
					}
				}
				if (F.content[0]) {
					const auto d = cf::Decode(*_save, c);
					if (!cf::ContentMatches(d.root, F.content)) {
						continue;
					}
				}
				const auto  fid = _save->formIDOf(c.refID);
				std::string name = _db ? _db->describe(fid) : std::string();
				const auto  nulls = fact ? fact->nulls : 0;
				add(c.refID.data,
					Fmt("%s  %08X  %-28s  flags %08X  %u bytes", _save->cfTypeName(c), fid, _save->pluginOf(fid).c_str(), c.changeFlags,
						static_cast<unsigned>(c.data.size())) +
						(name.empty() ? "" : "  " + name) + (nulls ? Fmt("  [%zu NULL ENTRIES]", nulls) : std::string()),
					nulls ? theme::Warn() : 0, true, c.data.size(), c.length2 ? c.length2 : c.data.size());
			}
			break;
		}
	case Cat::kStrings:
		for (std::size_t i = 0; i < p.strings.size(); ++i) {
			const auto len = p.strings[i].size();
			add(i, Fmt("%6zu  ", i) + text::ToUtf8(p.strings[i]), len >= 512 ? theme::Warn() : 0, !F.longStrings || len >= 512, len, len);
		}
		break;
	case Cat::kScripts:
		{
			std::unordered_map<TStr, std::size_t> counts, vars;
			for (const auto& i : p.instances) {
				counts[i.script]++;
				vars[i.script] += i.data ? i.data->vars.size() : 0;
			}
			const bool anyShow = _onlyFlagged || F.noParent || F.missingParent;
			for (const auto& s : p.scripts) {
				const bool undef = ops::IsScriptUndefined(p, s);
				const bool noParent = ops::IsNoParent(p, s);
				const bool missingParent = ops::IsMissingParent(p, s);
				std::string t = p.str(s.name) + Fmt("  (%zu)", counts[s.name]);
				if (!p.str(s.parent).empty()) {
					t += "  extends " + p.str(s.parent);
				}
				if (undef) {
					t += "  [UNDEFINED]";
				} else if (missingParent) {
					t += "  [MISSING PARENT]";
				}
				const bool shown = (!anyShow || (_onlyFlagged && undef) || (F.noParent && noParent) || (F.missingParent && missingParent)) &&
								   mark(p.str(s.name), t);
				add(s.name, t, undef ? theme::Bad() : missingParent ? theme::Warn() : 0, shown, counts[s.name], counts[s.name] + vars[s.name]);
			}
			break;
		}
	case Cat::kInstances:
		{
			const bool anyShow = _onlyFlagged || F.memberless || F.zeroedCanary || F.withScripts;
			for (const auto& i : p.instances) {
				if (!pluginOk(i.refID)) {
					continue;
				}
				const bool unatt = ops::IsUnattached(i);
				const bool undef = ops::IsInstanceUndefined(p, i.script);
				const bool missing = !sf() && ops::IsCreatedWithoutForm(*_save, i);  // (Starfield: not checked)
				const bool memberless = (F.memberless || anyShow) && ops::IsMemberless(p, i);  // (Starfield too: see AppMore.cpp)
				const bool zeroed = F.zeroedCanary && ops::HasCanary(p, i) && ops::CanaryValue(p, i) == 0;
				const bool hasForm = F.withScripts && _save->findChangeForm(i.refID);
				std::string t = instanceLabel(i);
				if (missing) {
					t += "  [CREATED FORM MISSING]";
				}
				if (memberless) {
					t += "  [MEMBERLESS]";
				}
				if (zeroed) {
					t += "  [ZEROED CANARY]";
				}
				const bool shown = (!anyShow || (_onlyFlagged && (unatt || undef || missing)) || (F.memberless && memberless) ||
									   (F.zeroedCanary && zeroed) || (F.withScripts && hasForm)) &&
								   mark(p.str(i.script), t);
				std::uint64_t arr = 0;
				if (i.data) {
					for (const auto& v : i.data->vars) {
						if (IsArrayType(v.type)) {
							if (const auto* a = p.findArray(v.value)) {
								arr += a->vars.size();
							}
						}
					}
				}
				const std::uint64_t n = i.data ? i.data->vars.size() : 0;
				add(i.id, t, undef ? theme::Bad() : (unatt || missing || memberless || zeroed) ? theme::Warn() : 0, shown, n, n + arr);
			}
			break;
		}
	case Cat::kReferences:
		for (const auto& r : p.references) {
			const bool          undef = ops::IsInstanceUndefined(p, r.script);
			const std::uint64_t n = r.data ? r.data->vars.size() : 0;
			std::string         t = p.str(r.script) + "  id " + Hex64(r.id) + (undef ? "  [UNDEFINED]" : "");
			const bool          shown = (!_onlyFlagged || undef) && mark(p.str(r.script), t);
			add(r.id, t, undef ? theme::Bad() : 0, shown, n, n);
		}
		break;
	case Cat::kArrays:
		for (const auto& a : p.arrays) {
			std::string t = IsRefType(a.type) ? p.str(a.refType) + "[]" : std::string(VTypeName(a.type));
			add(a.id, Fmt(tr("%-24s  %6zu elements   id %s"), t.c_str(), a.vars.size(), Hex64(a.id).c_str()), 0, true, a.vars.size(), a.vars.size());
		}
		break;
	case Cat::kThreads:
		for (const auto& a : p.activeScripts) {
			if (!_pluginFilter.empty()) {
				bool ok = false;
				if (a.data && !a.data->frames.empty() && a.data->frames.front().owner.type == VType::kRef) {
					if (const auto* inst = p.findInstance(a.data->frames.front().owner.value)) {
						ok = pluginOk(inst->refID);
					}
				}
				if (!ok) {
					continue;
				}
			}
			const bool    undef = ops::IsThreadUndefined(p, a);
			const bool    term = ops::IsThreadTerminated(p, a);
			const bool    susp = ops::IsThreadSuspended(p, a.id);
			std::uint64_t frames = a.data ? a.data->frames.size() : 0, vars = 0;
			if (a.data) {
				for (const auto& f : a.data->frames) {
					vars += f.vars.size();
				}
			}
			std::string t = threadLabel(a);
			const bool  shown = (!_onlyFlagged || undef || susp) && mark(a.data && !a.data->frames.empty() ? p.str(a.data->frames.front().scriptName) : std::string(), t);
			add(a.id, t, undef ? theme::Bad() : term ? theme::Dim() : susp ? theme::Warn() : 0, shown, frames, frames + vars);
		}
		break;
	case Cat::kMessages:
		for (std::size_t i = 0; i < p.functionMessages.size(); ++i) {
			const auto& m = p.functionMessages[i];
			std::string t = Fmt("%4zu  ", i);
			t += m.data ? p.str(m.data->scriptName) + "." + p.str(m.data->event) : std::string(tr("(no data)"));
			if (m.id) {
				t += Fmt("   thread #%08X", *m.id);
			}
			const std::uint64_t n = m.data ? m.data->vars.size() : 0;
			const bool          shown = mark(m.data ? p.str(m.data->scriptName) : std::string(), t);
			add(i, t, 0, shown, n, n);
		}
		break;
	case Cat::kSuspended:
		for (int table = 1; table <= 2; ++table) {
			const auto& list = table == 1 ? p.suspended1 : p.suspended2;
			for (const auto& s : list) {
				std::string t = Fmt("table %d  #%08X  ", table, s.id);
				t += s.data ? p.str(s.data->scriptName) + "." + p.str(s.data->event) : std::string(tr("(no data)"));
				const std::uint64_t n = s.data ? s.data->vars.size() : 0;
				const bool          shown = mark(s.data ? p.str(s.data->scriptName) : std::string(), t);
				add((std::uint64_t(table) << 32) | s.id, t, 0, shown, n, n);
			}
		}
		break;
	case Cat::kUnbinds:
		for (const auto& u : p.unbinds) {
			const auto* i = p.findInstance(u.id);
			add(u.id, Hex64(u.id) + "  " + (i ? instanceLabel(*i) : std::string(tr("(instance gone)"))), i ? 0 : theme::Warn(), !_onlyFlagged || !i, 1, 1);
		}
		break;
	default:
		break;
	}

	// sorting (ReSaver: Alphabetical / Size / Mass / None); plugins always stay in load order
	switch (_cat == Cat::kPlugins ? 0 : _sortMode) {
	case 1:
		std::stable_sort(_rows.begin(), _rows.end(), [](const Row& a, const Row& b) {
			return std::lexicographical_compare(a.text.begin(), a.text.end(), b.text.begin(), b.text.end(),
				[](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) < std::tolower(static_cast<unsigned char>(y)); });
		});
		break;
	case 2:
		std::stable_sort(_rows.begin(), _rows.end(), [](const Row& a, const Row& b) { return a.size > b.size; });
		break;
	case 3:
		std::stable_sort(_rows.begin(), _rows.end(), [](const Row& a, const Row& b) { return a.mass > b.mass; });
		break;
	default:
		break;
	}

	_rowsCat = _cat;
	_lastFilter = _filter;
	_rowsDirty = false;
	if (_focusFirstRow && !_rows.empty()) {
		_focus = _rows.front().key;
		_selected = { _rows.front().key };
		_focusFirstRow = false;
	}
}

const App::CfFact& App::cfFact(const ChangeForm& c)
{
	auto it = _cfFacts.find(c.refID.data);
	if (it != _cfFacts.end()) {
		return it->second;
	}
	CfFact     f;
	const auto d = cf::Decode(*_save, c);
	f.parse = !d.supported ? 3 : d.complete ? 1 : d.consumed > 0 ? 2 : 3;
	f.emptyRef = d.isEmptyRef;
	f.cellMinus1 = d.inCellMinus1;
	f.hasFormFlags = d.hasFormFlags;
	f.formFlags = d.formFlags;
	for (auto v : d.listRaw) {
		f.nulls += v == 0;
	}
	if (!d.complete) {
		f.nulls = 0;
	}
	return _cfFacts.emplace(c.refID.data, f).first->second;
}

void App::testSelect(int a_cat, const char* a_filter, bool a_analysis)
{
	_cat = static_cast<Cat>(a_cat);
	std::snprintf(_filter, sizeof(_filter), "%s", a_filter ? a_filter : "");
	_rowsDirty = true;
	_focusFirstRow = true;
	_showAnalysis = a_analysis;
}

// ==========================================================================================
// main layout
// ==========================================================================================

void App::draw()
{
	if (!_settingsLoaded) {
		loadSettings();
	}
	_live.setEnabled(_liveEnabled);
	watchdog::Section("_live.start");
	_live.start();
	watchdog::Section("_live.poll");
	_live.poll();
	watchdog::Section("pollAi");
	pollAi();
	shareAiSettings();
	watchdog::Section("pollPathIdles");
	pollPathIdles();
	watchdog::g_scanDone = scanning() && _scanProgress ? _scanProgress->done.load() : 0;
	watchdog::g_scanTotal = scanning() && _scanProgress ? _scanProgress->total.load() : 0;
	watchdog::g_pathDone = _stuckPathDone ? 0 : _stuckPathNext;
	watchdog::g_pathTotal = _stuckPathDone ? 0 : _stuckPathTotal;
	watchdog::g_namesLoading = namesLoading();
	watchdog::Section("pollOpen");
	pollOpen();
	watchdog::Section("pollScan");
	pollScan();
	watchdog::Section("pollAnalysis");
	pollAnalysis();
	watchdog::Section("pollNames");
	pollNames();
	watchdog::Section("pollWatch");
	pollWatch();
	const ImGuiViewport* vp = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(vp->WorkPos);
	ImGui::SetNextWindowSize(vp->WorkSize);
	ImGui::Begin("##main", nullptr,
		ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar |
			ImGuiWindowFlags_NoBringToFrontOnFocus);
	watchdog::Section("drawMenu");
	drawMenu();

	const float statusH = ImGui::GetFrameHeightWithSpacing();
	ImGui::BeginChild("##body", ImVec2(0, -statusH));
	if (!_save) {
		watchdog::Section("drawLogo");
		drawLogo();
		auto centered = [](const char* a_text, bool a_dim) {
			ImGui::SetCursorPosX((ImGui::GetWindowWidth() - ImGui::CalcTextSize(a_text).x) * 0.5f);
			a_dim ? ImGui::TextDisabled("%s", a_text) : ImGui::TextUnformatted(a_text);
		};
		centered(tr("Skyrim Special Edition / Anniversary Edition / VR / Legendary Edition save editor"), true);
		ImGui::Spacing();
		ImGui::Spacing();
		// button widths: at least the English layout's, wider when a translation needs it (and the rows stay centred)
		auto fit = [](const char* a_label, float a_min) {
			return std::max(a_min, ImGui::CalcTextSize(a_label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f);
		};
		const float wOpen = fit(tr("Open save..."), ui::S(180));
		ImGui::SetCursorPosX((ImGui::GetWindowWidth() - wOpen) * 0.5f);
		if (ImGui::Button(tr("Open save..."), ImVec2(wOpen, 0))) {
			startOpenDialog();
		}
		tips::Tip(tr("Pick a Skyrim save (.ess) to inspect and clean."));
		ImGui::Spacing();
		centered(tr("or drag a .ess file onto this window (a .pex script shows its code)"), true);
		ImGui::Spacing();
		ImGui::Spacing();
		const char* logsLabel = fo4Game() ? tr("Analyze Fallout 4 logs") : tr("Analyze Skyrim logs");
		const float wLogs = fit(logsLabel, ui::S(180)), wAi = fit(tr("Ask the AI"), ui::S(180));
		ImGui::SetCursorPosX((ImGui::GetWindowWidth() - (wLogs + ui::S(8) + wAi)) * 0.5f);
		if (ImGui::Button(logsLabel, ImVec2(wLogs, 0))) {
			openSkyrimLogs();
		}
		tips::Tip(fo4Game() ? tr("Read your F4SE logs, Buffout 4 crash logs, the Papyrus log and the mods' own logs, and list the problems "
		                      "found. No save needed.")
		                    : tr("Read your SKSE logs, crash logs, the Papyrus log and the mods' own logs, and list the problems found. "
		                      "No save needed."));
		ImGui::SameLine(0, ui::S(8));
		if (ImGui::Button(tr("Ask the AI"), ImVec2(wAi, 0))) {
			_showAi = true;
		}
		tips::Tip(tr("Chat with an AI engine that can use ReSaver Plus for you: describe the problem in plain English."));
		ImGui::Spacing();
		ImGui::Spacing();
		centered(tr("No save needed: work on the game while it runs"), true);
		const float wLive = fit(tr("Work on the running game"), ui::S(220)), wGather = fit(tr("Gather followers"), ui::S(220));
		ImGui::SetCursorPosX((ImGui::GetWindowWidth() - (wLive + ui::S(8) + wGather)) * 0.5f);
		if (ImGui::Button(tr("Work on the running game"), ImVec2(wLive, 0))) {
			_showLiveGame = true;
		}
		tips::Tip(tr("Act in the game while it runs, with no save open (needs ReSaverHelper, the optional SKSE plugin): gather your "
		          "followers, get your controls back, save the game."));
		ImGui::SameLine(0, ui::S(8));
		if (ImGui::Button(tr("Gather followers"), ImVec2(wGather, 0))) {
			shortcut(Sc::kGather);
		}
		tips::Tip(tr("Bring every follower next to you in the running game, wherever they are (lost, stuck, left behind). Needs "
		          "ReSaverHelper in the game."));
	} else {
		watchdog::Section("drawCategories");
		if (sf()) {
			drawCategoriesSF();
		} else {
			drawCategories();
		}
		ImGui::SameLine();
		if (_cat == Cat::kOverview) {
			if (anyToolOpen()) {
				_homePanel = false;  // a tool was opened (menu or shortcut): it gets the screen
			}
			if (_homePanel) {
				ImGui::BeginGroup();  // both halves in the right-hand column
				const float topH = std::max(ImGui::GetContentRegionAvail().y * 0.5f, ui::S(200));
				ImGui::BeginChild("##overview", ImVec2(0, topH), ImGuiChildFlags_Borders);
				watchdog::Section("drawOverview");
				sf() ? drawOverviewSF() : drawOverview();
				ImGui::EndChild();
				ImGui::BeginChild("##home", ImVec2(0, 0), ImGuiChildFlags_Borders);
				watchdog::Section("drawHome");
				drawHome();
				ImGui::EndChild();
				ImGui::EndGroup();
			} else {
				ImGui::BeginChild("##overview", ImVec2(0, 0), ImGuiChildFlags_Borders);
				watchdog::Section("drawOverview");
				sf() ? drawOverviewSF() : drawOverview();
				ImGui::EndChild();
			}
		} else {
			const float listW = ImGui::GetContentRegionAvail().x * 0.48f;
			ImGui::BeginChild("##list", ImVec2(listW, 0), ImGuiChildFlags_Borders);
			if (_cat == Cat::kMods) {
				watchdog::Section("drawModsList");
				drawModsList();
			} else if (_cat == Cat::kQuests) {
				watchdog::Section("drawQuestsList");
				drawQuestsList();
			} else {
				watchdog::Section("drawList");
				drawList();
			}
			ImGui::EndChild();
			ImGui::SameLine();
			ImGui::BeginChild("##detail", ImVec2(0, 0), ImGuiChildFlags_Borders);
			if (_cat == Cat::kMods) {
				if (_focus) {
					watchdog::Section("detailMod");
					detailMod(*_focus);
				} else {
					ImGui::TextDisabled("%s", tr("Click a mod to see its scripts."));
				}
			} else if (_cat == Cat::kQuests) {
				watchdog::Section("drawQuestDetail");
				drawQuestDetail();
			} else {
				watchdog::Section("drawDetail");
				drawDetail();
			}
			ImGui::EndChild();
		}
	}
	ImGui::EndChild();
	watchdog::Section("drawStatus");
	drawStatus();
	ImGui::End();

	if (_showCheck) {
		watchdog::Section("drawSaveCheck");
		drawSaveCheck();
	}
	if (_showTransplant) {
		watchdog::Section("drawTransplant");
		drawTransplant();
	}
	if (_showF4World && _save) {
		watchdog::Section("drawF4World");
		drawF4World();
	}
	if (_showAnalysis) {
		watchdog::Section("drawAnalysis");
		drawAnalysis();
	}
	if (_showLookup && _save) {
		watchdog::Section("drawLookup");
		drawLookup();
	}
	if (_showPlayer && _save) {
		watchdog::Section("drawPlayer");
		if (fo4()) {
			drawPlayerFO4();
		} else if (fnv()) {
			drawPlayerFNV();
		} else {
			drawPlayer();
		}
	}
	if (_showSettlements || !_ws) {
		watchdog::Section("drawSettlementsF4");
		drawSettlementsF4();
	}
	if (_showActors && _save) {
		watchdog::Section("drawActors");
		drawActors();
	}
	if (_showOutfitSF && _save && _save->isSF()) {
		watchdog::Section("drawOutfitSF");
		drawOutfitSF();
	}
	if (_showSkyFollowers && _save && !fo4() && !fnv()) {
		watchdog::Section("drawSkyFollowers");
		drawSkyFollowers();
	}
	if (_showCompanionsF4 && _save) {
		watchdog::Section("drawCompanionsF4");
		drawCompanionsF4();
	}
	if (_showLeftovers && _save) {
		watchdog::Section("drawLeftovers");
		drawLeftovers();
	}
	if (_showHistory) {
		watchdog::Section("drawHistory");
		drawHistory();
	}
	if (_showBloat && _save) {
		watchdog::Section("drawBloat");
		drawBloat();
	}
	if (_showLoCheck) {
		watchdog::Section("drawLoadOrderCheck");
		drawLoadOrderCheck();
	}
	if (_showCrashLog && _save) {
		watchdog::Section("drawCrashLog");
		drawCrashLog();
	}
	if (_showPapyrusLog) {
		watchdog::Section("drawPapyrusLog");
		drawPapyrusLog();
	}
	if (_showLiveGame) {
		watchdog::Section("drawLiveGame");
		drawLiveGame();
	}
	if (_showCollect) {
		watchdog::Section("drawCollectLogs");
		drawCollectLogs();
	}
	if (_showCosave && _save) {
		watchdog::Section("drawCosave");
		drawCosave();
	}
	if (_showQuestsSF && _save && _save->isSF()) {
		watchdog::Section("drawQuestsSF");
		drawQuestsSF();
	}
	if (_showShipsSF && _save && _save->isSF()) {
		watchdog::Section("drawShipsSF");
		drawShipsSF();
	}
	if (_showOutpostsSF && _save && _save->isSF()) {
		watchdog::Section("drawOutpostsSF");
		drawOutpostsSF();
	}
	if (_showCharFx && _save) {
		watchdog::Section("drawCharEffects");
		drawCharEffects();
	}
	if (_showBsa) {
		watchdog::Section("drawBsa");
		drawBsa();
	}
	if (_showGallery) {
		watchdog::Section("drawGallery");
		drawGallery();
	}
	if (_showSkyrimLogs) {
		watchdog::Section("drawSkyrimLogs");
		drawSkyrimLogs();
	}
	if (_showAi) {
		watchdog::Section("drawAiChat");
		drawAiChat();
	}
	if (_showSavesMgr) {
		watchdog::Section("drawSavesManager");
		drawSavesManager();
	}
	if (_showArchive) {
		watchdog::Section("drawArchive");
		drawArchive();
	}
	if (_showMerge) {
		watchdog::Section("drawMergedPatch");
		drawMergedPatch();
	}
	if (_showAssets) {
		watchdog::Section("drawFileConflicts");
		drawFileConflicts();
	}
	if (_showCompare && _save) {
		watchdog::Section("drawCompare");
		drawCompare();
	}
	if (_showArrays && _save) {
		watchdog::Section("drawArraysAnalysis");
		drawArraysAnalysis();
	}
	if (_showLog) {
		watchdog::Section("drawLog");
		drawLog();
	}
	if (_showSettings) {
		watchdog::Section("drawSettings");
		drawSettings();
	}
	if (_showRiskColors) {
		drawRiskColors();
	}
	if (_showSupport) {
		watchdog::Section("drawSupport");
		drawSupport();
	}
	if (_showViewer) {
		watchdog::Section("drawScriptViewer");
		drawScriptViewer();
	} else {
		_viewerFocused = false;
	}
	if (_showCompileResults) {
		watchdog::Section("drawCompileResults");
		drawCompileResults();
	}
	if (_showCompileSettings) {
		watchdog::Section("drawCompileSettings");
		drawCompileSettings();
	}
	watchdog::Section("drawDecompilePrompt");
	drawDecompilePrompt();
	if (_save) {
		watchdog::Section("drawMissingModal");
		drawMissingModal();
	}
	watchdog::Section("pollCompile");
	pollCompile();
	if (_testCompile && !_docs.empty()) {
		_testCompile = false;
		startCompile(*_docs.back());
	}
	if (_testRowView && _focus) {
		_testRowView = false;
		viewRowScript(*_focus);
	}
	watchdog::Section("drawModals");
	drawModals();
	logStatus();
}

void App::drawMenu()
{
	if (!ImGui::BeginMenuBar()) {
		return;
	}
	if (ImGui::BeginMenu(trId("File"))) {
		if (ImGui::MenuItem(tr("Open..."), "Ctrl+O")) {
			startOpenDialog();
		}
		tips::Tip(tr("Open a save (.ess) to inspect and clean: your saves with their pictures, newest first (or as a list). You can also "
		          "drag a save onto the window."));
		if (ImGui::MenuItem(tr("Open with the file dialog..."))) {
			openWithFileDialog();
		}
		tips::Tip(tr("Pick a save anywhere with the Windows file dialog."));
		if (ImGui::MenuItem(tr("Unpack a BSA or BA2 archive..."))) {
			shortcut(Sc::kBsa);
		}
		tips::Tip(tr("See the files inside a mod's or the game's BSA archive, unpack them into a folder, read a packed script."));
		if (ImGui::MenuItem(tr("Save"), "Ctrl+S", false, _save != nullptr)) {
			confirm(tr("Overwrite save"), tr("Write the edits over ") + platform::ToUtf8(_path.filename()) +
										  tr("?\n\nThe current file is kept next to it as a .bak copy."),
				[this] { doSave(_path); });
		}
		tips::Tip(tr("Write your edits over the open save. The old file is kept next to it as a .bak copy."));
		if (ImGui::MenuItem(tr("Save As..."), "Ctrl+Shift+S", false, _save != nullptr)) {
			startSaveAsDialog();
		}
		tips::Tip(tr("Write your edits to a new save file and leave the original untouched. The safest way to try a cleanup."));
		if (ImGui::MenuItem(tr("Restore an archived save..."), nullptr, &_showArchive)) {
			_archiveLoaded = false;
			_archiveMsg.clear();
		}
		tips::Tip(tr("The last 10 saves ReSaver Plus wrote over or edited, kept before every save it writes. See each one's screenshot and put "
				  "one back. Works without a save open."));
		ImGui::Separator();
		if (ImGui::MenuItem(tr("Compare to another save..."), nullptr, false, _save != nullptr && !sf())) {
			shortcut(Sc::kCompare);
		}
		tips::Tip(tr("Compare this save with another one (e.g. an older, healthy save) to see which scripts, threads and change forms grew or appeared."));
		bool watch = _watch;
		if (ImGui::MenuItem(tr("Watch saves folder (open new saves automatically)"), nullptr, &watch)) {
			setWatching(watch);
		}
		tips::Tip(tr("When the game writes a new save (quicksave, autosave...), open it here automatically. Handy for watching script load while you play."));
		if (ImGui::BeginMenu(trId("Compression when saving"), !sf())) {
			const char* comp[] = { tr("Keep the save's compression"), tr("LZ4 (game default)"), "zlib", tr("Uncompressed") };
			for (int i = 0; i < 4; ++i) {
				if (ImGui::MenuItem(comp[i], nullptr, _saveCompression == i - 1)) {
					_saveCompression = i - 1;
					saveSettings();
				}
				tips::Tip(tr("How the save's data is compressed when ReSaver++ writes it. LZ4 is what the game uses; all of them load in the game."));
			}
			ImGui::EndMenu();
		}
		if (ImGui::MenuItem(tr("Export plugin list..."), nullptr, false, _save != nullptr)) {
			exportPluginList();
		}
		tips::Tip(tr("Write the save's load order (every plugin it was made with) to a text file, e.g. to share when asking for help."));
		ImGui::Separator();
		if (ImGui::MenuItem(tr("Open script (.pex)..."), nullptr, false, true)) {
			shortcut(Sc::kOpenPex);
		}
		tips::Tip(tr("Open a compiled Papyrus script (.pex) and read its decompiled code, without a save."));
		ImGui::Separator();
		if (ImGui::MenuItem(tr("Exit"))) {
			requestQuit();
		}
		tips::Tip(tr("Close ReSaver++. You are asked first if there are unsaved edits."));
		ImGui::EndMenu();
	}
	// the Clean and Tools menus: the same for every game; an entry that does not work for the open save's game is greyed out
	// (sfOk: Starfield, SfNotYet says why), and Starfield's own versions take its place (shortcut)
	if (ImGui::BeginMenu(trId("Clean"), _save != nullptr)) {
		if (ImGui::MenuItem(tr("Remove unattached instances"), nullptr, false, sfOk(Sc::kRemoveUnattached))) {
			shortcut(Sc::kRemoveUnattached);
		}
		tips::Tip(tr("Delete script instances that are attached to no object (their object is gone). They do nothing but take space. Usually safe; back up your save first."));
		if (ImGui::MenuItem(tr("Remove undefined elements"), nullptr, false, sfOk(Sc::kRemoveUndefined))) {
			shortcut(Sc::kRemoveUndefined);
		}
		tips::Tip(tr("Delete scripts whose .pex file is no longer installed (a removed mod), with their instances and references, and end threads running them. Back up your save first."));
		if (ImGui::MenuItem(tr("Terminate undefined threads"), nullptr, false, sfOk(Sc::kTerminateUndefined))) {
			shortcut(Sc::kTerminateUndefined);
		}
		tips::Tip(tr("End running scripts whose .pex is no longer installed. They can never finish and keep the script engine busy."));
		{
			const bool any = !_missing.empty() || !_missingScripts.empty() || !_unfoundScripts.empty();
			if (ImGui::MenuItem(tr("Mods and scripts no longer installed..."), nullptr, false, sf() ? !_missing.empty() : any)) {
				shortcut(Sc::kMissingMods);
			}
			if (!any && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
				ImGui::SetTooltip("%s", _installKnown ? tr("Nothing to remove: every mod in this save is in your load order and every script was found.")
												: tr("Your mods are not scanned yet (or are still being scanned)."));
			}
		}
		if (ImGui::MenuItem(tr("Remove instances on missing spawned objects..."), nullptr, false, sfOk(Sc::kOrphans))) {
			shortcut(Sc::kOrphans);
		}
		tips::Tip(tr("Find script instances sitting on spawned (FF......) objects that no longer exist, and remove them."));
		if (ImGui::MenuItem(tr("Leftover items from removed mods..."), nullptr, false, sfOk(Sc::kLeftovers))) {
			shortcut(Sc::kLeftovers);
		}
		tips::Tip(tr("Items in the player's, NPCs' and containers' inventories whose mod is gone: find them and remove them."));
		ImGui::Separator();
		if (ImGui::MenuItem(tr("Fix SkyUI MCM registration jam..."), nullptr, false, !fo4() && !sf() && !fnv())) {
			shortcut(Sc::kMcm);
		}
		tips::Tip(tr("Clear a stuck SkyUI mod-menu (MCM) registration, the usual cause of mod menus that never appear."));
		if (ImGui::MenuItem(tr("Reset Havok..."), nullptr, false, sfOk(Sc::kHavok))) {
			shortcut(Sc::kHavok);
		}
		tips::Tip(tr("Clear the saved physics state of objects, so they settle again when loaded. Fixes objects that fly around or jitter."));
		if (ImGui::MenuItem(tr("Purify FormLists..."), nullptr, false, sfOk(Sc::kPurify))) {
			shortcut(Sc::kPurify);
		}
		tips::Tip(tr("Remove entries in form lists that point at things that no longer exist (left by removed mods)."));
		ImGui::Separator();
		if (ImGui::MenuItem(tr("Batch Clean..."), nullptr, false, sfOk(Sc::kBatch))) {
			shortcut(Sc::kBatch);
		}
		tips::Tip(tr("Run several cleanup steps in one go, with a preview of what each will remove."));
		if (ImGui::MenuItem(tr("Purge a script..."), nullptr, false, sfOk(Sc::kPurge))) {
			shortcut(Sc::kPurge);
		}
		tips::Tip(tr("Remove everything of one script by name: its running threads, queued calls and instances. Use for a script that floods the save."));
		ImGui::EndMenu();
	}
	if (ImGui::BeginMenu(trId("Tools"), _save != nullptr)) {
		if (ImGui::MenuItem(tr("Save check..."), "F2", false, _save != nullptr)) {
			_showCheck = true;
		}
		tips::Tip(tr("Everything ReSaver++ noticed about this save, and what can safely be done about it."));
		ImGui::MenuItem(tr("Transplant progress from a bad save..."), nullptr, &_showTransplant, !sf());
		tips::Tip(tr("Carry your progress (quests, stats, inventory...) from a broken save into a healthy older one."));
		if (fo4()) {
			ImGui::MenuItem(tr("World items and areas..."), nullptr, &_showF4World);
			tips::Tip(tr("Items dropped or spawned in the world, by place and by mod, and remove them; or reset an area as the game's "
						 "ResetInterior does."));
		}
		ImGui::MenuItem(tr("Analysis"), nullptr, &_showAnalysis, sfOk(Sc::kAnalysis));
		tips::Tip(tr("A text report of the save: which mods and scripts take the most space and run the most."));
		if (ImGui::MenuItem(tr("Report..."), nullptr, false, sfOk(Sc::kReport))) {
			shortcut(Sc::kReport);
		}
		tips::Tip(tr("Write a report of the save (mods, scripts, anomalies) as text or PDF, e.g. to share when asking for help."));
		ImGui::Separator();
		ImGui::MenuItem(tr("Find form by name / editor ID..."), nullptr, &_showLookup);
		if (sf()) {
			// Starfield's own: the character, inventory, quests, ships
			if (ImGui::MenuItem(tr("Your character (name, level and XP, face and body)..."))) {
				shortcut(Sc::kPlayer);
			}
			if (ImGui::MenuItem(tr("Your inventory and actor values..."))) {
				shortcut(Sc::kInventorySF);
			}
			if (ImGui::MenuItem(tr("Quests..."))) {
				shortcut(Sc::kQuests);
			}
			if (ImGui::MenuItem(tr("Ships and their cargo..."))) {
				shortcut(Sc::kShipsSF);
			}
			if (ImGui::MenuItem(tr("Outposts..."))) {
				shortcut(Sc::kOutpostsSF);
			}
		}
		tips::Tip(tr("Search the installed plugins for a form by its in-game name or editor ID, and see whether this save changed it."));
		if (!sf() && ImGui::MenuItem(fnv() ? tr("Edit player (level, caps, S.P.E.C.I.A.L., skills, followers)...") : fo4() ? tr("Edit player (level, caps, S.P.E.C.I.A.L., perks)...") : tr("Edit player (gold, skills, bounty)..."), nullptr, &_showPlayer)) {
			_pvLoaded = false;
			_homePanel = false;
		}
		tips::Tip(tr("Edit your character: gold, level, skills, perk points, stats, inventory, spells and bounties."));
		ImGui::MenuItem(tr("Find NPCs (where they are, bring one to you)..."), nullptr, &_showActors, !fo4());
		if (fo4()) {
			ImGui::MenuItem(tr("Settlements (build budget)..."), nullptr, &_showSettlements);
			tips::Tip(tr("Every settlement with its build budget, population and happiness; reset the used budget of a settlement whose "
			          "build meter is full."));
		}
		tips::Tip(tr("Every NPC and creature with where the save has them. Find a lost follower and bring them next to you."));
		ImGui::MenuItem(tr("Followers and beast form..."), nullptr, &_showSkyFollowers, !fo4() && !sf() && !fnv());
		tips::Tip(tr("Your followers (dismissed, lost, \"you already have a follower\"), a werewolf or Vampire Lord form you are stuck in, "
					 "and quests that were between stages, with the fixes."));
		if (fo4()) {
			ImGui::MenuItem(tr("Companions (affinity, romance, won't follow)..."), nullptr, &_showCompanionsF4);
			tips::Tip(tr("Fallout 4: every companion with affinity, romance, whether it left for good and where it is; set affinity, and "
			          "console commands to make one your companion again."));
		}
		ImGui::Separator();
		if (ImGui::MenuItem(tr("Save history (growth over time)..."), nullptr, false, sfOk(Sc::kHistory))) {
			shortcut(Sc::kHistory);
		}
		tips::Tip(tr("Script instances, spawned objects and size of each of this character's saves, and the mods whose numbers keep climbing."));
		if (ImGui::MenuItem(tr("Crash log (what crashed)..."), nullptr, false, sfOk(Sc::kCrashLog))) {
			shortcut(Sc::kCrashLog);
		}
		tips::Tip(tr("Read your newest crash log and find the objects it names in this save. A spawned or leveled NPC that crashes the "
		          "game while the save loads can be removed here."));
		if (ImGui::MenuItem(tr("Papyrus log..."), nullptr, false, sfOk(Sc::kPapyrusLog))) {
			shortcut(Sc::kPapyrusLog);
		}
		tips::Tip(tr("Read Papyrus.0.log: errors grouped by script and mod, so you see which mod is spamming errors."));
		if (ImGui::MenuItem(tr("Manage saves folder..."), nullptr, false, sfOk(Sc::kSavesMgr))) {
			shortcut(Sc::kSavesMgr);
		}
		tips::Tip(tr("All saves by character with size and date; delete old ones (with their .skse files) in bulk."));
		if (ImGui::MenuItem(tr("Character effects (worn items, stuck effects)..."), nullptr, false, sfOk(Sc::kCharEffects))) {
			shortcut(Sc::kCharEffects);
		}
		tips::Tip(tr("A paper doll of what your character wears, every magic effect grouped by where it comes from, and the effects stuck "
				  "on you (an enchantment of an item you no longer wear), with a button to remove them."));
		if (ImGui::MenuItem(sf() ? tr("SFSE co-save (.sfse)...") : fnv() ? tr("NVSE co-save (.nvse)...") : fo4() ? tr("F4SE co-save (.f4se)...") : tr("SKSE co-save (.skse)..."))) {
			shortcut(Sc::kCosave);
		}
		tips::Tip(tr("What each script extender plugin keeps in the save's co-save, which of them are no longer installed, PapyrusUtil's "
				  "data by mod and key, and removing the data of plugins that are gone."));
		if (ImGui::MenuItem(tr("Merged patch (combine mod conflicts)..."), nullptr, &_showMerge, !sf() && !fnv())) {
			_homePanel = false;
		}
		tips::Tip(tr("Read every plugin in your load order and build one patch that combines the changes of mods that edit the same "
				  "leveled lists, containers, NPCs, keywords, form lists and outfits."));
		if (ImGui::MenuItem(fo4() ? tr("File conflicts (loose files and BA2s)...") : tr("File conflicts (loose files and BSAs)..."), nullptr, &_showAssets, sfOk(Sc::kFileConflicts))) {
			_homePanel = false;
		}
		tips::Tip(tr("Which mods override which mods' files, loose and inside archives (BSAs), in the order the game uses them. "
				  "Scripts overridden by another mod's copy are listed first."));
		if (ImGui::MenuItem(tr("Analyze arrays block..."), nullptr, &_showArrays, sfOk(Sc::kArrays))) {
			_arraysDirty = true;
			_homePanel = false;
		}
		tips::Tip(tr("Look at the save's script arrays: which are biggest, and which nothing points at any more."));
		if (ImGui::MenuItem(tr("Save bloat by mod..."), nullptr, false, sfOk(Sc::kBloat))) {
			shortcut(Sc::kBloat);
		}
		tips::Tip(tr("What each mod takes in this save (scripts, changed and created forms, inventory entries), the biggest causes and how "
		          "they grew since an older save."));
		if (ImGui::MenuItem(tr("Load order check..."), nullptr, false, sfOk(Sc::kLoadOrderCheck))) {
			shortcut(Sc::kLoadOrderCheck);
		}
		tips::Tip(tr("Full and light plugins against the game's limits, light plugins with form IDs out of range, missing or late masters, "
		          "plugins the game will not load."));
		if (ImGui::MenuItem(_db ? tr("Read plugin names again") : tr("Read plugin names"), nullptr, false,
				(sf() ? !gameFolder().empty() : _sources->scanned()) && !namesLoading())) {
			startNames(true);
		}
		tips::Tip(tr("Read your installed plugins so forms show their in-game names and editor IDs instead of bare numbers."));
		if (ImGui::MenuItem(tr("Read plugin names automatically"), nullptr, &_autoNames)) {
			saveSettings();
		}
		tips::Tip(tr("Read plugin names every time a save is opened."));
		ImGui::EndMenu();
	}
	if (sf() && ImGui::BeginMenu(trId("AI and logs"))) {
		// Starfield: the chat (its own lesson book and tools, core/AiGame) and the running game; the log tools read Skyrim's and Fallout 4's
		ImGui::MenuItem(tr("Work on the running game (no save needed)..."), nullptr, &_showLiveGame);
		tips::Tip(tr("In the game while it runs, through the Starfield ReSaverHelper: quests, your controls back, a rescue save."));
		ImGui::MenuItem(tr("Ask the AI..."), nullptr, &_showAi);
		tips::Tip(tr("Chat with an AI engine that can use everything ReSaver Plus does for Starfield: describe it in plain English."));
		if (ImGui::MenuItem(tr("Analyze Starfield logs..."))) {
			openSkyrimLogs();
		}
		if (ImGui::MenuItem(tr("Collect all logs (zip on the desktop)"))) {
			startCollectLogs();
		}
		tips::Tip(tr("Read your SFSE logs, the Papyrus log and the SFSE plugins' own logs, and list the problems found: plugins that did "
					 "not load, and why."));
		if (ImGui::MenuItem(tr("AI engine settings..."))) {
			_showAi = true;
			_aiShowSettings = true;
		}
		tips::Tip(tr("Which AI engine the chat uses (Claude, ChatGPT, Gemini, OpenRouter, or a free one on your PC), its key and model."));
		ImGui::EndMenu();
	}
	if (!sf() && ImGui::BeginMenu(trId("AI and logs"))) {
		ImGui::MenuItem(tr("Work on the running game (no save needed)..."), nullptr, &_showLiveGame);
		tips::Tip(tr("In the game while it runs, through ReSaverHelper: gather your followers, get your controls back, save the game."));
		if (ImGui::MenuItem(tr("Gather followers in the running game"))) {
			shortcut(Sc::kGather);
		}
		tips::Tip(tr("Bring every follower next to you in the running game, wherever they are."));
		ImGui::Separator();
		ImGui::MenuItem(tr("Ask the AI..."), nullptr, &_showAi);
		tips::Tip(tr("Chat with an AI engine that can use everything ReSaver Plus does: describe the problem in plain English."));
		if (ImGui::MenuItem(fo4Game() || fo4() ? tr("Analyze Fallout 4 logs...") : tr("Analyze Skyrim logs..."))) {
			openSkyrimLogs();
		}
		tips::Tip(fo4Game() || fo4() ? tr("Read your F4SE logs, Buffout 4 crash logs, the Papyrus log and the mods' own logs, and list the problems found.")
		                             : tr("Read your SKSE logs, crash logs, the Papyrus log and the mods' own logs, and list the problems found."));
		if (ImGui::MenuItem(tr("Collect all logs (zip on the desktop)"))) {
			startCollectLogs();
		}
		tips::Tip(tr("Put every Skyrim and Fallout 4 log (the SKSE / F4SE folder with all its folders, crash logs, Papyrus), your load order and INI files, "
		          "and what PC this is (Windows, memory, processor, video card) into one dated zip on your desktop, ready to send "
		          "with a report."));
		if (ImGui::MenuItem(tr("AI engine settings..."))) {
			_showAi = true;
			_aiShowSettings = true;
		}
		tips::Tip(tr("Which AI engine the chat uses (Claude, ChatGPT, Gemini, OpenRouter, or a free one on your PC), its key and model."));
		ImGui::EndMenu();
	}
	if (ImGui::BeginMenu(trId("Options"))) {
		ImGui::MenuItem(tr("Settings..."), nullptr, &_showSettings);
		tips::Tip(tr("Game folder, saves folders, live-game options and more."));
		if (ImGui::BeginMenu(trId("Theme"))) {
			for (int k = 0; k < 3; ++k) {
				if (ImGui::MenuItem(theme::Name(static_cast<theme::Kind>(k)), nullptr, static_cast<int>(theme::Current()) == k)) {
					setTheme(k);
				}
				tips::Tip(tr("Change the colours of ReSaver++."));
			}
			ImGui::EndMenu();
		}
		ImGui::MenuItem(tr("Safe and risky colours..."), nullptr, &_showRiskColors);
		tips::Tip(tr("Pick your own colours for safe, caution and risky (for colour-blind players), or use the colour-blind preset."));
		if (ImGui::BeginMenu(trId("Start with"))) {
			// (130) which game ReSaver++ opens with: its saves folder, mod setup and the Open a save window
			if (ImGui::MenuItem(tr("The game used last"), nullptr, _startGame < 0)) {
				_startGame = -1;
				saveSettings();
			}
			tips::Tip(tr("Start with whichever game you had open when you closed ReSaver++."));
			const char* names[] = { "Skyrim", "Skyrim VR", "Fallout 4", "Starfield", "New Vegas" };
			for (int k = 0; k < 5; ++k) {
				if (ImGui::MenuItem(names[k], nullptr, _startGame == k)) {
					_startGame = k;
					saveSettings();
				}
				tips::Tip(tr("Always start with this game, whichever game you used last."));
			}
			ImGui::EndMenu();
		}
		tips::Tip(tr("Which game ReSaver++ starts with."));
		drawLanguageMenu();
		if (ImGui::BeginMenu(trId("Text size and font"))) {
			drawFontControls();
			ImGui::EndMenu();
		}
		tips::Tip(tr("Make all the text of ReSaver++ bigger or smaller, and choose its font. Windows, buttons and lists grow with it."));
		if (ImGui::MenuItem(tr("Show hover tips"), nullptr, &tips::g_enabled)) {
			saveSettings();
		}
		tips::Tip(tr("Explanations that appear when you rest the mouse on something for 3 seconds. Untick to turn them off."));
		ImGui::EndMenu();
	}
	if (ImGui::BeginMenu(trId("Help"))) {
		ImGui::MenuItem(tr("Show log"), nullptr, &_showLog);
		tips::Tip(tr("What ReSaver++ did and found, step by step. Useful when something goes wrong."));
		ImGui::MenuItem(tr("Support..."), nullptr, &_showSupport);
		tips::Tip(tr("Where to get help, and what to include when you ask."));
		if (ImGui::MenuItem(tr("About"))) {
			_showAbout = true;
		}
		tips::Tip(tr("Version and licences."));
		ImGui::EndMenu();
	}

	// keyboard shortcuts
	// the way back to the Save check, always in sight, in the colour of its worst finding
	if (_save) {
		// a fat, bold button that stands out on the menu bar
		bool home = false;
		{
			const char*  label = tr("MAIN MENU");
			const ImVec2 ts = ImGui::CalcTextSize(label);
			const ImVec2 pad(ImGui::GetFontSize() * 1.1f, ui::S(2));
			const ImVec2 size(ts.x + pad.x * 2 + 1, ImGui::GetFrameHeight() - 2);
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 0.5f);
			const ImVec2 at = ImGui::GetCursorScreenPos();
			home = ImGui::InvisibleButton("##mainmenu", size);
			const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
			auto*      dl = ImGui::GetWindowDrawList();
			const ImU32 bg = ImGui::GetColorU32(held ? ImGuiCol_ButtonActive : hov ? ImGuiCol_ButtonHovered : ImGuiCol_Button);
			dl->AddRectFilled(at, ImVec2(at.x + size.x, at.y + size.y), bg, 4.0f);
			dl->AddRect(at, ImVec2(at.x + size.x, at.y + size.y), ImGui::GetColorU32(ImGuiCol_Text, 0.55f), 4.0f, 0, 1.5f);
			const ImVec2 tp(at.x + pad.x, at.y + (size.y - ts.y) * 0.5f);
			const ImU32  tc = ImGui::GetColorU32(ImGuiCol_Text);
			dl->AddText(tp, tc, label);
			dl->AddText(ImVec2(tp.x + 1.0f, tp.y), tc, label);  // drawn twice, a pixel apart: bold
			ImGui::SameLine(0, ImGui::GetFontSize() * 0.8f);
		}
		tips::Tip(tr("Back to the main screen: closes the open tools and shows the overview with the shortcut buttons again."));
		if (home) {
			goHome();
		}
		const Risk  worst = checkWorst();
		const auto  col = worst == Risk::kRisky ? theme::Bad() : worst == Risk::kCaution ? theme::Caution() : theme::Good();
		ImGui::PushStyleColor(ImGuiCol_Text, col);
		const bool  click = ImGui::MenuItem(worst == Risk::kRisky ? tr("Save check (risky)") : worst == Risk::kCaution ? tr("Save check (look)") : tr("Save check (OK)"));
		ImGui::PopStyleColor();
		tips::Tip(tr("Everything ReSaver++ noticed about this save, and what can safely be done about it (F2)."));
		if (click) {
			_showCheck = true;
		}
	}
	auto& io = ImGui::GetIO();
	if (_save && ImGui::IsKeyPressed(ImGuiKey_F2, false) && !(_viewerFocused && compileKeyIs(2) && !io.KeyCtrl)) {  // F2 as the compile key: the script viewer's
		_showCheck = true;
	}
	if (!_viewerFocused && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) {
		startOpenDialog();
	}
	if (_viewerFocused) {
		// the script viewer has its own Ctrl+S
	} else if (_save && io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
		startSaveAsDialog();
	} else if (_save && io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
		confirm(tr("Overwrite save"), tr("Write the edits over ") + platform::ToUtf8(_path.filename()) + tr("?\n\nThe current file is kept next to it as a .bak copy."),
			[this] { doSave(_path); });
	}
	ImGui::EndMenuBar();
}

void App::drawCategories()
{
	ImGui::BeginChild("##cats", ImVec2(ui::S(250), 0), ImGuiChildFlags_Borders);
	auto& p = *_save->papyrus();
	auto  item = [&](Cat c, std::size_t n, bool warn = false) {
        std::string label = tr(CatName(c));
        if (c != Cat::kOverview) {
            label += Fmt(tr("  (%zu)"), n);
        }
        if (warn) {
            ImGui::PushStyleColor(ImGuiCol_Text, theme::Warn());
        }
        if (ImGui::Selectable(label.c_str(), _cat == c)) {
            if (_cat != c) {
                _cat = c;
                _filter[0] = 0;
                _onlyFlagged = false;
                _selected.clear();
                _focus.reset();
                _rowsDirty = true;
            }
        }
        tips::Tip(tips::Explain(CatName(c)));
        if (warn) {
            ImGui::PopStyleColor();
        }
	};
	item(Cat::kOverview, 0, _report && !_report->warnings.empty());
	ensureMods();
	{
		std::size_t withScripts = 0;
		for (const auto& r : _mods->rows) {
			if (!r.scripts.empty()) {
				++withScripts;
			}
		}
		item(Cat::kMods, withScripts);
	}
	{
		std::size_t inJournal = 0, stale = 0;
		for (const auto& q : questStates()) {
			if (q.shownObjectives()) {
				++inJournal;
				stale += (q.completed() || !q.running()) ? 1 : 0;
			}
		}
		item(Cat::kQuests, inJournal, stale > 0);
	}
	ImGui::SeparatorText(trc("sidebar", "Save"));
	item(Cat::kPlugins, _save->plugins.full.size() + _save->plugins.lite.size());
	item(Cat::kChangeForms, _save->changeForms.size());
	if (fnv()) {
		ImGui::EndChild();  // (Fallout New Vegas saves have no Papyrus section)
		return;
	}
	ImGui::SeparatorText(tr("Papyrus"));
	item(Cat::kStrings, p.strings.size());
	item(Cat::kScripts, p.scripts.size(), _report && _report->undefinedScripts > 0);
	item(Cat::kInstances, p.instances.size(), _report && (_report->unattached > 0 || _report->undefinedInstances > 0));
	item(Cat::kReferences, p.references.size());
	item(Cat::kArrays, p.arrays.size());
	item(Cat::kThreads, p.activeScripts.size(), _report && !_report->loopingScripts.empty());
	item(Cat::kMessages, p.functionMessages.size());
	item(Cat::kSuspended, p.suspended1.size() + p.suspended2.size(), p.suspended1.size() + p.suspended2.size() >= 50);
	item(Cat::kUnbinds, p.unbinds.size());
	ImGui::EndChild();
}

void App::drawList()
{
	if (_rowsDirty || _rowsCat != _cat || _lastFilter != _filter) {
		rebuildRows();
	}
	ImGui::SetNextItemWidth(ui::S(-330));
	if (ImGui::InputTextWithHint("##filter", tr("filter (case-insensitive)"), _filter, sizeof(_filter))) {
		_rowsDirty = true;
	}
	tips::Tip(tr("Show only rows containing this text (any case). Matches names, IDs and the other text shown in each row."));
	const bool flaggable = _cat == Cat::kScripts || _cat == Cat::kInstances || _cat == Cat::kReferences || _cat == Cat::kThreads || _cat == Cat::kUnbinds;
	if (flaggable) {
		ImGui::SameLine();
		if (ImGui::Checkbox(tr("problems only"), &_onlyFlagged)) {
			_rowsDirty = true;
		}
		tips::Tip(tr("Show only elements ReSaver++ flagged: undefined (mod removed), unattached, or otherwise suspect."));
	}
	const bool sfPlain = sf() && (_cat == Cat::kPlugins || _cat == Cat::kChangeForms || _cat == Cat::kGlobals);  // (no filters there)
	bool       filtersActive = false;
	if (!sfPlain) {
		ImGui::SameLine();
		filtersActive = drawFiltersButton();
	}
	ImGui::SameLine();
	ImGui::SetNextItemWidth(ui::S(110));
	const char* sorts[] = { tr("Save order"), tr("Alphabetical"), tr("Size"), tr("Mass") };
	if (ImGui::Combo("##sort", &_sortMode, sorts, 4)) {
		_rowsDirty = true;
		saveSettings();
	}
	tips::Tip(tr("Sorting (ReSaver's Data > Sorting):\nSize = the element's own size (variables, elements, frames, bytes)\n"
						  "Mass = size including what it owns (arrays of an instance, variables of a thread's frames, ...)"));
	if (!_pluginFilter.empty()) {
		TextColored(theme::Warn(), tr("Only elements of ") + _pluginFilter);
		ImGui::SameLine();
		if (ImGui::SmallButton(tr("clear plugin filter"))) {
			_pluginFilter.clear();
			_rowsDirty = true;
		}
		tips::Tip(tr("Show elements of every plugin again."));
	}
	if (filtersActive) {
		TextColored(theme::Warn(), tr("Filters are active (see Filters)."));
	}
	if (_cat == Cat::kChangeForms && _rows.empty() && _filter[0] && !sf()) {
		// a form ID the save has no change form for: a leveled actor's base NPC is rebuilt at every load and never
		// saved; point at the actor that uses it
		std::string t = _filter;
		t.erase(0, t.find_first_not_of(" \t"));
		t.erase(t.find_last_not_of(" \t") + 1);
		if (t.size() > 2 && (t[0] == '0') && (t[1] == 'x' || t[1] == 'X')) {
			t = t.substr(2);
		}
		if (t.size() == 8 && t.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos) {
			const auto id = static_cast<std::uint32_t>(std::stoul(t, nullptr, 16));
			const auto [hint, actor] = missingFormHint(id);
			if (!hint.empty()) {
				ImGui::PushTextWrapPos(0);
				TextColored(theme::Warn(), hint);
				ImGui::PopTextWrapPos();
				if (actor) {
					if (ImGui::SmallButton(Fmt(tr("Show actor %08X"), actor).c_str())) {
						std::snprintf(_filter, sizeof(_filter), "%08X", actor);
						_rowsDirty = true;
						_focusFirstRow = true;
					}
					tips::Tip(tr("List the actor's change form instead. If a crash log names it at the crash, Tools > Crash log can remove it."));
				}
			}
		}
	}
	const bool scriptLists = _cat == Cat::kScripts || _cat == Cat::kInstances || _cat == Cat::kReferences || _cat == Cat::kThreads ||
							 _cat == Cat::kMessages || _cat == Cat::kSuspended;
	if (scriptLists) {
		ImGui::BeginDisabled(_sources->gameScripts.empty());
		if (ImGui::Checkbox(tr("hide game scripts (*)"), &_hideGameScripts)) {
			_rowsDirty = true;
			_modOrder.clear();
			saveSettings();
		}
		ImGui::EndDisabled();
		tips::Tip(_sources->gameScripts.empty()
					  ? tr("Scripts the game itself ships are marked * once ReSaver Plus has read the game's Data folder (Options > Settings: "
						"the game folder), so it is not known yet which scripts are the game's.")
					  : tr("Scripts marked * are the game's own: the base game's, the official DLC's and the Creation Club's (read from the "
						"game's own archives). Tick to hide them and see only your mods' scripts."));
		ImGui::SameLine();
	}
	ImGui::TextDisabled(tr("%zu shown, %zu selected  (Ctrl/Shift-click to multi-select, Ctrl+A selects all shown)"), _rows.size(), _selected.size());

	// actions
	if (_cat == Cat::kPlugins && !sf()) {
		const auto sel = selectedPlugins();
		if (sel.size() > 1) {
			pluginActions(sel);
		}
	}
	if (_cat == Cat::kPlugins) {
		if (ImGui::Button(tr("Export plugin list..."))) {
			exportPluginList();
		}
		tips::Tip(tr("Write the save's load order to a text file."));
	}
	const bool deletable = _cat != Cat::kStrings && _cat != Cat::kPlugins && _cat != Cat::kGlobals;
	if (deletable) {
		ImGui::BeginDisabled(_rows.empty());
		if (ImGui::Button(Fmt(tr("Delete all listed (%zu)"), _rows.size()).c_str())) {
			// ReSaver's "Kill Listed": everything the filter shows
			_selected.clear();
			for (const auto& r : _rows) {
				_selected.insert(r.key);
			}
			deleteSelected();
		}
		ImGui::EndDisabled();
		tips::Tip(tr("Delete every element the list shows right now (after your filter). Check the filter first. Back up your save first."));
		ImGui::SameLine();
		ImGui::BeginDisabled(_selected.empty());
		if (ImGui::Button(tr("Delete selected"))) {
			deleteSelected();
		}
		tips::Tip(tr("Delete the selected elements from the save. Ctrl/Shift-click to select several. Back up your save first."));
		if (_cat == Cat::kThreads) {
			ImGui::SameLine();
			if (ImGui::Button(tr("Terminate selected"))) {
				auto ids = std::set<ThreadID>();
				for (auto k : _selected) {
					ids.insert(static_cast<ThreadID>(k));
				}
				confirm(tr("Terminate threads"), Fmt(tr("Terminate %zu thread(s)? They finish as soon as the game resumes them."), ids.size()),
					[this, ids] { markEdited(Fmt(tr("Terminated %zu threads"), ops::TerminateThreads(*_save->papyrus(), ids))); });
			}
			tips::Tip(tr("End the selected running scripts. They stop the moment the game resumes them; the scripts and their data stay."));
		}
		if (_cat == Cat::kInstances && !sf()) {
			ImGui::SameLine();
			if (ImGui::Button(tr("Delete + their spawned objects"))) {
				std::set<EID>           ids;
				std::set<std::uint32_t> forms;
				for (auto k : _selected) {
					ids.insert(k);
					if (const auto* i = _save->papyrus()->findInstance(k); i && i->refID.type() == RefID::Type::kCreated) {
						forms.insert(i->refID.data);
					}
				}
				confirm(tr("Delete instances and spawned objects"),
					Fmt(tr("Delete %zu instance(s) and the %zu in-game-created object(s) they are attached to?\n\nObjects from plugins are never "
						"deleted, only spawned (FF......) ones."),
						ids.size(), forms.size()),
					[this, ids, forms] {
						const auto a = ops::DeleteInstances(*_save->papyrus(), ids);
						const auto b = ops::DeleteChangeForms(*_save, forms);
						markEdited(Fmt(tr("Deleted %zu instances and %zu spawned objects"), a, b));
					});
			}
			tips::Tip(tr("Delete the selected instances and also the in-game-created (FF......) objects they sit on. Objects from plugins are never deleted."));
		}
		if (_cat == Cat::kScripts) {
			ImGui::SameLine();
			if (ImGui::Button(tr("Purge selected scripts"))) {
				std::vector<std::string> names;
				for (auto k : _selected) {
					names.push_back(_save->papyrus()->str(static_cast<TStr>(k)));
				}
				confirm(tr("Purge scripts"),
					Fmt(tr("Remove every thread, suspended stack, function message and instance of %zu script(s), plus the spawned objects they "
						"sit on? The script definitions stay."),
						names.size()),
					[this, names] {
						ops::PurgeResult tot;
						for (const auto& n : names) {
							auto r = ops::PurgeScript(*_save, n, true);
							tot.threads += r.threads;
							tot.instances += r.instances;
							tot.forms += r.forms;
							tot.stacks += r.stacks;
							tot.messages += r.messages;
							tot.kept.insert(tot.kept.end(), r.kept.begin(), r.kept.end());
						}
						markEdited(Fmt(tr("Purged: %zu threads, %zu stacks, %zu messages, %zu instances, %zu spawned objects"), tot.threads,
									   tot.stacks, tot.messages, tot.instances, tot.forms) +
								   keptNote(tot.kept));
					});
			}
			tips::Tip(tr("Remove every running thread, queued call and instance of the selected scripts. The scripts themselves stay defined."));
		}
		ImGui::EndDisabled();
	}
	ImGui::Separator();

	ImGui::BeginChild("##rows");
	if (ImGui::IsWindowFocused() && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A, false)) {
		for (const auto& r : _rows) {
			_selected.insert(r.key);
		}
	}
	int focusRow = -1;
	if (_scrollToFocus && _focus) {
		for (std::size_t i = 0; i < _rows.size(); ++i) {
			if (_rows[i].key == *_focus) {
				focusRow = static_cast<int>(i);
				break;
			}
		}
		if (focusRow >= 0) {
			ImGui::SetScrollY(focusRow * ImGui::GetTextLineHeightWithSpacing() - ImGui::GetWindowHeight() * 0.4f);
		}
		_scrollToFocus = false;
	}
	ImGuiListClipper clip;
	clip.Begin(static_cast<int>(_rows.size()));
	if (focusRow >= 0) {
		clip.IncludeItemByIndex(focusRow);
	}
	while (clip.Step()) {
		for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
			const auto& r = _rows[i];
			ImGui::PushID(i);
			if (r.color) {
				ImGui::PushStyleColor(ImGuiCol_Text, r.color);
			}
			const bool sel = _selected.contains(r.key);
			if (ImGui::Selectable(r.text.c_str(), sel)) {
				auto& io = ImGui::GetIO();
				if (io.KeyShift && _anchor) {
					const auto a = std::min<std::size_t>(*_anchor, i), b = std::max<std::size_t>(*_anchor, i);
					if (!io.KeyCtrl) {
						_selected.clear();
					}
					for (std::size_t k = a; k <= b && k < _rows.size(); ++k) {
						_selected.insert(_rows[k].key);
					}
				} else if (io.KeyCtrl) {
					if (sel) {
						_selected.erase(r.key);
					} else {
						_selected.insert(r.key);
					}
					_anchor = i;
				} else {
					_selected = { r.key };
					_anchor = i;
				}
				_focus = r.key;
			}
			tips::Tip(tr("Click to see the details. Ctrl-click adds to the selection, Shift-click selects a range."));
			if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
				viewRowScript(r.key);  // double-click: the script viewer
			}
			if (r.color) {
				ImGui::PopStyleColor();
			}
			ImGui::PopID();
		}
	}
	ImGui::EndChild();
}

void App::deleteSelected()
{
	auto&      p = *_save->papyrus();
	const auto n = _selected.size();
	std::function<void()> act;
	std::string           extra;  // what else goes with the selection
	switch (_cat) {
	case Cat::kChangeForms:
		{
			std::set<std::uint32_t> ids;
			for (auto k : _selected) {
				ids.insert(static_cast<std::uint32_t>(k));
			}
			act = [this, ids] { markEdited(Fmt(tr("Deleted %zu change forms"), ops::DeleteChangeForms(*_save, ids))); };
			break;
		}
	case Cat::kScripts:
		{
			std::set<TStr> ids;
			for (auto k : _selected) {
				ids.insert(static_cast<TStr>(k));
			}
			act = [this, ids] { markEdited(Fmt(tr("Deleted %zu scripts/instances"), ops::DeleteScripts(*_save->papyrus(), ids))); };
			break;
		}
	case Cat::kInstances:
		act = [this, ids = std::set<EID>(_selected.begin(), _selected.end())] {
			markEdited(Fmt(tr("Deleted %zu script instances"), ops::DeleteInstances(*_save->papyrus(), ids)));
		};
		break;
	case Cat::kReferences:
		act = [this, ids = std::set<EID>(_selected.begin(), _selected.end())] {
			markEdited(Fmt(tr("Deleted %zu references"), ops::DeleteReferences(*_save->papyrus(), ids)));
		};
		break;
	case Cat::kArrays:
		act = [this, ids = std::set<EID>(_selected.begin(), _selected.end())] {
			markEdited(Fmt(tr("Deleted %zu arrays"), ops::DeleteArrays(*_save->papyrus(), ids)));
		};
		break;
	case Cat::kThreads:
		{
			std::set<ThreadID> ids;
			for (auto k : _selected) {
				ids.insert(static_cast<ThreadID>(k));
			}
			// with their suspended stacks and queued calls: an entry left naming a deleted thread is dropped by the game
			// with a load error
			act = [this, ids] {
				const auto r = ops::RemoveThreads(*_save->papyrus(), ids);
				markEdited(Fmt(tr("Deleted %zu threads (with %zu suspended stacks and %zu queued calls of theirs)"), r.threads, r.stacks, r.messages));
			};
			extra = tr("\n\nTheir suspended stacks and queued calls are deleted with them.");
			break;
		}
	case Cat::kMessages:
		{
			std::set<std::size_t> ids(_selected.begin(), _selected.end());
			// a queued call made for a thread goes with that thread: nothing else would ever run or end it
			act = [this, ids] {
				const auto r = ops::RemoveFunctionMessages(*_save->papyrus(), ids);
				markEdited(Fmt(tr("Deleted %zu function messages and the %zu threads waiting on them"), r.messages, r.threads));
			};
			extra = tr("\n\nThe thread each call was made for is deleted with it. Left alone, such a thread would never run or end, "
					   "and the game could no longer pause its scripts to save: every later save would lose all its script data.");
			break;
		}
	case Cat::kSuspended:
		{
			std::set<ThreadID> ids;
			for (auto k : _selected) {
				ids.insert(static_cast<ThreadID>(k & 0xFFFFFFFF));
			}
			// a suspended stack goes with its thread (and anything else naming that thread): a thread left without it is
			// never resumed, and the game can then never pause its scripts to save (see ops::StrandedThreads)
			act = [this, ids] {
				const auto r = ops::RemoveSuspendedStacks(*_save->papyrus(), ids);
				markEdited(Fmt(tr("Deleted %zu suspended stacks and the %zu threads waiting in them"), r.stacks, r.threads));
			};
			extra = tr("\n\nThe thread each one belongs to is deleted with it. Left alone, such a thread would never be resumed, "
					   "and the game could no longer pause its scripts to save: every later save would lose all its script data.");
			break;
		}
	case Cat::kUnbinds:
		act = [this, ids = std::set<EID>(_selected.begin(), _selected.end())] {
			markEdited(Fmt(tr("Deleted %zu queued unbinds"), ops::DeleteUnbinds(*_save->papyrus(), ids)));
		};
		break;
	default:
		return;
	}
	(void)p;
	confirm(tr("Delete"), Fmt(tr("Delete %zu selected %s?"), n, tr(CatName(_cat))) + extra, act);
}

// ==========================================================================================
// detail pane
// ==========================================================================================

void App::drawDetail()
{
	if (!_focus) {
		ImGui::TextDisabled("%s", tr("Select an item to see its details."));
		return;
	}
	const auto k = *_focus;
	if (sf() && (_cat == Cat::kPlugins || _cat == Cat::kChangeForms || _cat == Cat::kGlobals)) {
		_cat == Cat::kPlugins ? detailPluginSF(k) : _cat == Cat::kChangeForms ? detailChangeFormSF(k) : detailGlobalSF(k);
		return;
	}
	switch (_cat) {
	case Cat::kPlugins: detailPlugin(k); break;
	case Cat::kChangeForms: detailChangeForm(k); break;
	case Cat::kStrings: detailString(k); break;
	case Cat::kScripts: detailScript(k); break;
	case Cat::kInstances: detailInstance(k); break;
	case Cat::kReferences: detailReference(k); break;
	case Cat::kArrays: detailArray(k); break;
	case Cat::kThreads: detailThread(k); break;
	case Cat::kMessages: detailMessage(k); break;
	case Cat::kSuspended: detailSuspended(k); break;
	case Cat::kUnbinds: detailUnbind(k); break;
	default: break;
	}
}

void App::detailPlugin(std::uint64_t k)
{
	const bool  lite = k >= 0x10000;
	const auto  i = lite ? k - 0x10000 : k;
	const auto& list = lite ? _save->plugins.lite : _save->plugins.full;
	if (i >= list.size()) {
		return;
	}
	ImGui::TextUnformatted(list[i].c_str());
	ImGui::TextDisabled(lite ? tr("Light plugin (ESL), index FE:%03X") : tr("Full plugin, load index %02X"), static_cast<unsigned>(i));
	std::size_t forms = 0;
	for (const auto& c : _save->changeForms) {
		const auto fid = _save->formIDOf(c.refID);
		if (lite ? ((fid >> 24) == 0xFE && ((fid >> 12) & 0xFFF) == i) : (fid >> 24) == i) {
			++forms;
		}
	}
	ImGui::Text(tr("%zu change forms belong to this plugin."), forms);
	ImGui::Spacing();
	pluginActions({ list[i] });
	ImGui::Spacing();
	auto sel = selectedPlugins();
	if (sel.size() < 2 || !sel.count(list[i])) {
		sel = { list[i] };
	}
	pluginContents(sel);
}

void App::detailChangeForm(std::uint64_t k)
{
	RefID id;
	id.data = static_cast<std::uint32_t>(k);
	const auto* c = _save->findChangeForm(id);
	if (!c) {
		return;
	}
	const auto fid = _save->formIDOf(c->refID);
	ImGui::Text("%s  %08X", _save->cfTypeName(*c), fid);
	if (BeginKV("cf")) {
		KV(tr("Plugin"), _save->pluginOf(fid));
		KV(tr("RefID"), Fmt("%06X (%s)", c->refID.data,
						c->refID.type() == RefID::Type::kCreated ? tr("created in game") : c->refID.type() == RefID::Type::kDefault ? "Skyrim.esm" : tr("form index")));
		KV(tr("Change flags"), Fmt("%08X", c->changeFlags));
		KV(tr("Version"), std::to_string(c->version));
		KV(tr("Data"), Fmt(tr("%zu bytes%s"), c->data.size(), c->length2 ? Fmt(tr(" (zlib, %u bytes unpacked)"), c->length2).c_str() : ""));
		ImGui::EndTable();
	}
	// scripts attached to this form
	std::vector<const ScriptInstance*> attached;
	for (const auto& i : _save->papyrus()->instances) {
		if (i.refID == c->refID) {
			attached.push_back(&i);
		}
	}
	ImGui::SeparatorText(Fmt(tr("Scripts attached (%zu)"), attached.size()).c_str());
	for (const auto* i : attached) {
		ImGui::PushID(i);
		if (ImGui::SmallButton(tr("go"))) {
			select(Cat::kInstances, i->id);
		}
		tips::Tip(tr("Go: jump to what this points at, in its own list."));
		ImGui::SameLine();
		ImGui::TextUnformatted(_save->papyrus()->str(i->script).c_str());
		ImGui::PopID();
	}
	detailChangeFormDecoded(*c);
	const bool rawOpen = ImGui::CollapsingHeader(trId("Raw data (first 512 bytes, as stored)"));
	tips::Tip(tr("The record's bytes exactly as the save stores them (after decompression), in hex. For checking by hand."));
	if (rawOpen) {
		std::string hex;
		for (std::size_t i = 0; i < c->data.size() && i < 512; ++i) {
			hex += Fmt("%02X%s", c->data[i], (i % 16 == 15) ? "\n" : " ");
		}
		ImGui::TextUnformatted(hex.c_str());
	}
}

void App::detailString(std::uint64_t k)
{
	const auto& p = *_save->papyrus();
	if (k >= p.strings.size()) {
		return;
	}
	ImGui::TextUnformatted(Fmt(tr("String #%llu"), static_cast<unsigned long long>(k)).c_str());
	ImGui::TextWrapped("%s", text::ToUtf8(p.strings[k]).c_str());
}

void App::detailScript(std::uint64_t k)
{
	auto&       p = *_save->papyrus();
	const auto* s = p.findScript(static_cast<TStr>(k));
	if (!s) {
		return;
	}
	ImGui::TextUnformatted(p.str(s->name).c_str());
	scriptItem(p.str(s->name));
	ImGui::SameLine();
	if (ImGui::SmallButton(tr("View script"))) {
		_scriptBinding.erase(LowerStr(p.str(s->name)));  // from the script itself: its properties are set on every object with it
		viewScript(p.str(s->name));
	}
	tips::Tip(tr("Show this script's decompiled code."));
	if (ops::IsScriptUndefined(p, *s)) {
		TextColored(theme::Bad(), tr("UNDEFINED: the game could not load this script's .pex when the save was made (mod removed?)."));
	}
	std::size_t n = 0;
	for (const auto& i : p.instances) {
		if (i.script == s->name) {
			++n;
		}
	}
	std::size_t threads = 0;
	for (const auto& a : p.activeScripts) {
		if (a.data) {
			for (const auto& f : a.data->frames) {
				if (f.scriptName == s->name) {
					++threads;
					break;
				}
			}
		}
	}
	if (BeginKV("script")) {
		KV(tr("Extends"), p.str(s->parent).empty() ? tr("(nothing)") : p.str(s->parent));
		scriptItem(p.str(s->parent));
		KV(tr("Instances"), std::to_string(n));
		KV(tr("Threads running it"), std::to_string(threads));
		ImGui::EndTable();
	}
	if (ImGui::Button(tr("Show its instances"))) {
		_cat = Cat::kInstances;
		std::snprintf(_filter, sizeof(_filter), "%s  on", p.str(s->name).c_str());
		_rowsDirty = true;
		_selected.clear();
		_focus.reset();
		return;
	}
	tips::Tip(tr("List every place this script is attached (its instances)."));
	ImGui::SameLine();
	if (ImGui::Button(tr("Show its threads"))) {
		_cat = Cat::kThreads;
		std::snprintf(_filter, sizeof(_filter), "%s.", p.str(s->name).c_str());
		_rowsDirty = true;
		_selected.clear();
		_focus.reset();
		return;
	}
	tips::Tip(tr("List the running copies (threads) of this script."));
	// the values: each object this script is attached to keeps its own, and they can be edited here
	ImGui::SeparatorText(tr("Property values in this save"));
	if (n == 0) {
		ImGui::TextWrapped("%s", tr("Nothing in this save has this script attached, so there are no values to edit. The game stores a script's "
						   "property values with each object it is attached to."));
	if (ImGui::CollapsingHeader(Fmt(tr("Its properties and variables: names and types (%zu own)###members"), s->members.size()).c_str(), n == 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0) &&
		ImGui::BeginTable("members", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
		ImGui::TableSetupColumn(tr("Name"));
		ImGui::TableSetupColumn(tr("Type"));
		ImGui::TableHeadersRow();
		for (const auto& m : s->members) {
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::TextUnformatted(p.str(m.name).c_str());
			ImGui::TableSetColumnIndex(1);
			ImGui::TextUnformatted(p.str(m.type).c_str());
		}
		ImGui::EndTable();
	}

		return;
	}
	ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
	ImGui::TextWrapped("%s", tr("Each object this script is attached to keeps its own values. Click edit to change one: numbers, text and true/false "
					   "directly; an object property (a Spell, a Weapon, a Quest...) can be pointed at any form, like filling it in the "
					   "Creation Kit. Then save (File > Save As)."));
	ImGui::PopStyleColor();
	const auto names = memberNames(s->name);
	const auto types = memberTypes(s->name);
	const TStr sname = s->name;  // s stays valid; instances can move when an edit adds an object
	std::size_t shown = 0;
	for (std::size_t idx = 0; idx < p.instances.size(); ++idx) {
		auto& i = p.instances[idx];
		if (i.script != sname || !i.data) {
			continue;
		}
		if (++shown > 100) {
			ImGui::TextDisabled(tr("... %zu more: use Show its instances to find one"), n - 100);
			break;
		}
		ImGui::PushID(static_cast<int>(idx));
		const auto header = tr("on ") + formLabel(i.refID) + Fmt(tr("  (%zu values)"), i.data->vars.size());
		if (ImGui::CollapsingHeader(header.c_str(), n == 1 ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
			if (ImGui::SmallButton(tr("Open the script for this object"))) {
				_scriptBinding[LowerStr(p.str(i.script))] = i.id;
				viewScript(p.str(i.script));
			}
			tips::Tip(tr("Open the script; the properties you click on its left side are set on this object only."));
			_varsOwner = i.id;
			varsTable("svars", i.data->vars, names, types);
			_varsOwner = 0;
		}
		ImGui::PopID();
	}
	ImGui::Spacing();
	if (ImGui::CollapsingHeader(Fmt(tr("Its properties and variables: names and types (%zu own)###members"), s->members.size()).c_str(), n == 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0) &&
		ImGui::BeginTable("members", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
		ImGui::TableSetupColumn(tr("Name"));
		ImGui::TableSetupColumn(tr("Type"));
		ImGui::TableHeadersRow();
		for (const auto& m : s->members) {
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::TextUnformatted(p.str(m.name).c_str());
			ImGui::TableSetColumnIndex(1);
			ImGui::TextUnformatted(p.str(m.type).c_str());
		}
		ImGui::EndTable();
	}

}

void App::detailInstance(std::uint64_t k)
{
	auto& p = *_save->papyrus();
	auto* i = p.findInstance(k);
	if (!i) {
		return;
	}
	ImGui::TextUnformatted(p.str(i->script).c_str());
	scriptItem(p.str(i->script));
	ImGui::SameLine();
	if (ImGui::SmallButton(tr("View script"))) {
		_scriptBinding[LowerStr(p.str(i->script))] = i->id;  // from this object: properties clicked in the script window are set on it
		viewScript(p.str(i->script));
	}
	tips::Tip(tr("Show this script's decompiled code."));
	if (ops::IsUnattached(*i)) {
		TextColored(theme::Warn(), tr("UNATTACHED: not attached to any object. Clean > Remove unattached instances deletes these."));
	}
	if (ops::IsInstanceUndefined(p, i->script)) {
		TextColored(theme::Bad(), tr("UNDEFINED: its script is no longer installed."));
	}
	if (ops::IsCreatedWithoutForm(*_save, *i)) {
		TextColored(theme::Warn(), tr("Its spawned object no longer exists in the save. Clean > Remove instances on missing spawned objects shows "
								   "which mod it comes from and whether that mod is still installed."));
	}
	if (BeginKV("inst")) {
		KV(tr("Instance id"), Hex64(i->id));
		KV(tr("Attached to"), formLabel(i->refID));
		if (i->data) {
			KV(tr("State"), p.str(i->data->state).empty() ? tr("(default)") : p.str(i->data->state));
			KV(tr("Flags"), Fmt(tr("%02X  unknown %08X"), i->data->flag, i->data->unknown1));
		}
		ImGui::EndTable();
	}
	if (i->refID.type() == RefID::Type::kCreated || i->refID.type() == RefID::Type::kFormIdx) {
		if (_save->findChangeForm(i->refID) && ImGui::Button(tr("Go to its change form"))) {
			select(Cat::kChangeForms, i->refID.data);
			return;
		}
		if (_save->findChangeForm(i->refID)) {
			tips::Tip(tr("Show the saved state of the object this script is attached to."));
		}
	}
	if (i->data) {
		ImGui::SeparatorText(Fmt(tr("Variables (%zu)"), i->data->vars.size()).c_str());
		_varsOwner = i->id;
		varsTable("vars", i->data->vars, memberNames(i->script), memberTypes(i->script));
		_varsOwner = 0;
	}
	const auto refs = ops::FindReferrers(p, i->id);
	ImGui::SeparatorText(Fmt(tr("Referenced by (%zu)"), refs.size()).c_str());
	int n = 0;
	for (const auto& r : refs) {
		if (++n > 200) {
			ImGui::TextDisabled("...");
			break;
		}
		ImGui::PushID(n);
		if (ImGui::SmallButton(tr("go"))) {
			switch (r.kind) {
			case ops::Referrer::Kind::kInstance: select(Cat::kInstances, r.id); break;
			case ops::Referrer::Kind::kReference: select(Cat::kReferences, r.id); break;
			case ops::Referrer::Kind::kArray: select(Cat::kArrays, r.id); break;
			case ops::Referrer::Kind::kThread: select(Cat::kThreads, r.id); break;
			default: break;
			}
		}
		tips::Tip(tr("Go: jump to what this points at, in its own list."));
		ImGui::SameLine();
		ImGui::TextUnformatted(r.where.c_str());
		ImGui::PopID();
	}
}

void App::detailReference(std::uint64_t k)
{
	auto& p = *_save->papyrus();
	auto* r = p.findReference(k);
	if (!r) {
		return;
	}
	ImGui::TextUnformatted(p.str(r->script).c_str());
	if (BeginKV("ref")) {
		KV(tr("Reference id"), Hex64(r->id));
		if (r->data) {
			KV(tr("Type"), p.str(r->data->state));
		}
		ImGui::EndTable();
	}
	if (r->data) {
		ImGui::SeparatorText(tr("Variables"));
		varsTable("rvars", r->data->vars, memberNames(r->script), memberTypes(r->script));
	}
}

void App::detailArray(std::uint64_t k)
{
	auto& p = *_save->papyrus();
	auto* a = p.findArray(k);
	if (!a) {
		return;
	}
	ImGui::Text(tr("%s array, %zu elements"), IsRefType(a->type) ? (p.str(a->refType) + "[]").c_str() : VTypeName(a->type), a->vars.size());
	ImGui::TextDisabled(tr("id %s"), Hex64(a->id).c_str());
	const auto refs = ops::FindReferrers(p, a->id);
	ImGui::SeparatorText(Fmt(tr("Held by (%zu)"), refs.size()).c_str());
	int n = 0;
	for (const auto& r : refs) {
		if (++n > 100) {
			break;
		}
		ImGui::PushID(n);
		if (ImGui::SmallButton(tr("go"))) {
			select(r.kind == ops::Referrer::Kind::kThread ? Cat::kThreads : r.kind == ops::Referrer::Kind::kArray ? Cat::kArrays : Cat::kInstances, r.id);
		}
		tips::Tip(tr("Go: jump to what this points at, in its own list."));
		ImGui::SameLine();
		ImGui::TextUnformatted(r.where.c_str());
		ImGui::PopID();
	}
	if (!refs.empty()) {
		if (ImGui::Button(tr("Find owner"))) {
			const auto& r = refs.front();
			select(r.kind == ops::Referrer::Kind::kThread ? Cat::kThreads : r.kind == ops::Referrer::Kind::kArray ? Cat::kArrays : Cat::kInstances, r.id);
			return;
		}
		tips::Tip(tr("Jump to the first thing that holds this array."));
	} else {
		TextColored(theme::Warn(), tr("Nothing holds this array (Tools > Analyze arrays block lists all such arrays)."));
	}
	ImGui::SeparatorText(tr("Elements"));
	varsTable("avars", a->vars, {});
	arrayEditor(*a);
}

void App::detailThread(std::uint64_t k)
{
	auto& p = *_save->papyrus();
	auto* a = p.findActive(static_cast<ThreadID>(k));
	if (!a) {
		return;
	}
	ImGui::TextUnformatted(threadLabel(*a).c_str());
	if (ops::IsThreadTerminated(p, *a)) {
		TextColored(theme::Dim(), tr("TERMINATED: all its code was replaced by no-ops; it ends when the game resumes it."));
	}
	if (ops::IsThreadSuspended(p, a->id)) {
		TextColored(theme::Warn(), tr("SUSPENDED: it is waiting on a queued call (see Suspended Stacks)."));
	}
	if (ops::IsThreadUndefined(p, *a)) {
		TextColored(theme::Bad(), tr("UNDEFINED: runs a script that is no longer installed."));
	}
	if (!a->data) {
		return;
	}
	auto& d = *a->data;
	if (BeginKV("thr")) {
		KV(tr("Thread id"), Fmt(tr("%08X  type %u"), a->id, a->type));
		KV(tr("Version"), Fmt("%d.%d", d.major, d.minor));
		KV(tr("Flags"), Fmt(tr("%02X  unknown3 %u"), d.flag, d.unknown3));
		if (d.fragment) {
			KV(tr("Fragment"), d.fragment->typeCode.empty() ? tr("kind 2") : d.fragment->typeCode);
		}
		KV(tr("Frames"), std::to_string(d.frames.size()));
		ImGui::EndTable();
	}
	for (std::size_t fi = 0; fi < d.frames.size(); ++fi) {
		auto& f = d.frames[fi];
		const auto  title = Fmt(tr("Frame %zu: %s.%s  (%s)%s##f%zu"), fi, p.str(f.baseName).c_str(), p.str(f.event).c_str(), p.str(f.scriptName).c_str(),
			 ops::IsFrameNative(f) ? tr("  native") : ops::IsFrameZeroed(f) ? tr("  zeroed") : "", fi);
		const bool frameOpen = ImGui::CollapsingHeader(title.c_str(), fi + 1 == d.frames.size() || fi == 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0);
		tips::Tip(tr("One call on this thread's stack: Frame 0 is the first call, the last frame is where the thread is right now. "
				  "\"native\" = waiting on the game engine; \"zeroed\" = its data was cleared."));
		if (frameOpen) {
			ImGui::PushID(static_cast<int>(fi));
			if (ImGui::SmallButton(fi + 1 == d.frames.size() ? tr("View script where it is stopped") : tr("View script at this call"))) {
				viewScript(p.str(f.baseName), p.str(f.event), f.status ? p.str(*f.status) : std::string(), static_cast<int>(f.ptr));
			}
			tips::Tip(tr("Show the script's code at the line this call was at when you saved."));
			if (BeginKV("frame")) {
				KV(tr("Owner"), describeVar(f.owner));
				KV(tr("Returns"), p.str(f.returnType));
				KV(tr("Instruction"), Fmt(tr("%u of %zu"), f.ptr, f.code.size()));
				if (!p.str(f.docString).empty()) {
					KV(tr("Doc"), p.str(f.docString));
				}
				ImGui::EndTable();
			}
			std::vector<std::string> names;
			for (const auto& m : f.params) {
				names.push_back(p.str(m.name) + tr(" (param)"));
			}
			for (const auto& m : f.locals) {
				names.push_back(p.str(m.name));
			}
			varsTable("fvars", f.vars, names);
			ImGui::PopID();
		}
	}
}

void App::detailMessage(std::uint64_t k)
{
	auto& p = *_save->papyrus();
	if (k >= p.functionMessages.size()) {
		return;
	}
	auto& m = p.functionMessages[k];
	if (BeginKV("fm")) {
		KV(tr("Flag"), Fmt("%u / %02X", m.flag, m.flags));
		KV(tr("Thread"), m.id ? Fmt("%08X", *m.id) : std::string(tr("(none)")));
		if (m.data) {
			KV(tr("Call"), p.str(m.data->scriptName) + "." + p.str(m.data->event));
			KV(tr("Self"), describeVar(m.data->unknownVar));
		}
		ImGui::EndTable();
	}
	if (m.data && ImGui::Button(tr("View script"))) {
		viewScript(p.str(m.data->scriptName), p.str(m.data->event));
	}
	if (m.data) {
		tips::Tip(tr("Show the code of the function this call will run."));
	}
	if (m.data) {
		ImGui::SameLine();
	}
	if (m.id && p.findActive(*m.id) && ImGui::Button(tr("Go to thread"))) {
		select(Cat::kThreads, *m.id);
		return;
	}
	if (m.id && p.findActive(*m.id)) {
		tips::Tip(tr("Show the running thread this call belongs to."));
	}
	if (m.data) {
		ImGui::SeparatorText(tr("Arguments"));
		varsTable("fmv", m.data->vars, {});
	}
}

void App::detailSuspended(std::uint64_t k)
{
	auto&       p = *_save->papyrus();
	const auto  table = static_cast<int>(k >> 32);
	const auto  id = static_cast<ThreadID>(k & 0xFFFFFFFF);
	auto& list = table == 1 ? p.suspended1 : p.suspended2;
	for (auto& s : list) {
		if (s.id != id) {
			continue;
		}
		if (BeginKV("ss")) {
			KV(tr("Table"), std::to_string(table));
			KV(tr("Thread"), Fmt("%08X", s.id));
			if (s.data) {
				KV(tr("Call"), p.str(s.data->scriptName) + "." + p.str(s.data->event));
				KV(tr("Self"), describeVar(s.data->unknownVar));
			}
			ImGui::EndTable();
		}
		if (s.data && ImGui::Button(tr("View script"))) {
			viewScript(p.str(s.data->scriptName), p.str(s.data->event));
		}
		if (s.data) {
			tips::Tip(tr("Show the code where this paused call will continue."));
		}
		if (s.data) {
			ImGui::SameLine();
		}
		if (p.findActive(id) && ImGui::Button(tr("Go to thread"))) {
			select(Cat::kThreads, id);
			return;
		}
		if (p.findActive(id)) {
			tips::Tip(tr("Show the running thread this paused call belongs to."));
		}
		if (s.data) {
			ImGui::SeparatorText(tr("Arguments"));
			varsTable("ssv", s.data->vars, {});
		}
		return;
	}
}

void App::detailUnbind(std::uint64_t k)
{
	auto&       p = *_save->papyrus();
	const auto* i = p.findInstance(k);
	ImGui::Text(tr("Queued unbind of %s"), Hex64(k).c_str());
	if (i) {
		ImGui::TextUnformatted(instanceLabel(*i).c_str());
		if (ImGui::Button(tr("Go to instance"))) {
			select(Cat::kInstances, k);
		}
		tips::Tip(tr("Show the script instance waiting to be detached."));
	} else {
		TextColored(theme::Warn(), tr("The instance it refers to is not in the save."));
	}
}

// ==========================================================================================
// overview, analysis, modals, status
// ==========================================================================================

void App::drawOverview()
{
	const auto& h = _save->header;
	drawCheckSummary();
	ImGui::Spacing();
	if (_shotTex) {
		const float w = std::min(ImGui::GetContentRegionAvail().x * 0.45f, ui::S(480));
		ImGui::Image(static_cast<ImTextureID>(_shotTex), ImVec2(w, w * _shotH / std::max(1, _shotW)));
		ImGui::SameLine();
	}
	ImGui::BeginGroup();
	ImGui::Text(tr("%s, level %u"), text::ToUtf8(h.playerName).c_str(), h.playerLevel);
	ImGui::TextUnformatted(text::ToUtf8(h.location).c_str());
	if (_save->isFNV()) {
		ImGui::TextDisabled("%s  |  %s", text::ToUtf8(h.fnvKarma).c_str(), text::ToUtf8(h.gameDate).c_str());
	} else {
		ImGui::TextDisabled("%s  |  %s", text::ToUtf8(h.race).c_str(), text::ToUtf8(h.gameDate).c_str());
	}
	ImGui::Spacing();
	if (BeginKV("hdr")) {
		KV(tr("File"), platform::ToUtf8(_path.filename()));
		KV(tr("Save number"), std::to_string(h.saveNumber));
		if (_save->isFO4()) {
			KV(tr("Game"), "Fallout 4" + (_save->gameVersion.empty() ? std::string() : " " + _save->gameVersion) +
						   tr("  (the Skyrim-only tools, Find NPCs and the MCM fix, are greyed out)"));
		}
		if (_save->isFNV()) {
			KV(tr("Game"), std::string("Fallout New Vegas") + tr("  (no Papyrus section in these saves: the scripts keep their variables in the change forms)"));
			KV(tr("Karma"), text::ToUtf8(h.fnvKarma));
			KV(tr("Play time"), text::ToUtf8(h.gameDate));
		}
		KV(tr("Format"), Fmt(tr("%ssave version %u, form version %u, %s"), h.isLE() ? "Skyrim Legendary Edition, " : "", h.version, _save->formVersion,
						 h.compression == Compression::kLZ4 ? "LZ4" : h.compression == Compression::kZlib ? "zlib" : tr("uncompressed")));
		KV(tr("Plugins"), _save->plugins.hasLite ? Fmt(tr("%zu full + %zu light"), _save->plugins.full.size(), _save->plugins.lite.size())
											: Fmt("%zu", _save->plugins.full.size()));
		KV(tr("Body size"), Fmt(tr("%.1f MB"), _save->originalBodySize / 1048576.0));
		ImGui::EndTable();
	}
	ImGui::EndGroup();

	if (!_report) {
		return;
	}
	const auto& r = *_report;
	ImGui::NewLine();
	ImGui::SeparatorText(tr("Counts"));
	if (BeginKV("counts")) {
		KV(tr("Script instances"), Fmt(tr("%zu  (%zu unattached, %zu undefined, %zu on missing spawned objects)"), r.instances, r.unattached,
								   r.undefinedInstances, r.createdWithoutForm));
		KV(tr("Scripts"), Fmt(tr("%zu  (%zu undefined)"), r.scripts, r.undefinedScripts));
		KV(tr("Threads"), Fmt(tr("%zu  (%zu undefined, %zu terminated)"), r.threads, r.undefinedThreads, r.terminatedThreads));
		KV(tr("Suspended stacks"), std::to_string(r.suspended));
		KV(tr("Function messages"), std::to_string(r.functionMessages));
		KV(tr("Arrays"), std::to_string(r.arrays));
		KV(tr("Change forms"), std::to_string(r.changeForms));
		KV(tr("Strings"), std::to_string(r.strings));
		ImGui::EndTable();
	}
}

void App::drawAnalysis()
{
	prepareWindow("Analysis", ImVec2(0.7f, 0.75f));
	if (!ImGui::Begin(trId("Analysis"), &_showAnalysis, ImGuiWindowFlags_NoCollapse)) {
		ImGui::End();
		return;
	}
	maximizeControl("Analysis");
	if (_report) {
		if (ImGui::Button(tr("Copy report to clipboard"))) {
			ImGui::SetClipboardText(ops::FormatReport(*_report, 40).c_str());
		}
		tips::Tip(tr("Copy this report so you can paste it into a post or a message."));
		ImGui::Separator();
		ImGui::BeginChild("rep");
		ImGui::TextUnformatted(ops::FormatReport(*_report, 40).c_str());
		ImGui::EndChild();
	}
	ImGui::End();
}

void App::drawModals()
{
	propertyChooserPopup();
	editPopup();
	if (_scanPathPopup) {
		ImGui::OpenPopup(trId("Script sources folder"));
		_scanPathPopup = false;
	}
	if (ImGui::BeginPopupModal(trId("Script sources folder"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::TextUnformatted(tr("Mod Organizer mods folder (or the game's Data folder):"));
		ImGui::SetNextItemWidth(ui::S(700));
		ImGui::InputText("##scanpath", _scanPathBuf, sizeof(_scanPathBuf));
		tips::Tip(tr("Your Mod Organizer 'mods' folder, or the game's Data folder. ReSaver++ reads which mod ships which script from here."));
		if (ImGui::Button(tr("Scan"), ImVec2(ui::S(120), 0))) {
			ImGui::CloseCurrentPopup();
			scanSources(platform::FromUtf8(_scanPathBuf));
		}
		tips::Tip(tr("Read every mod in this folder (nothing is changed)."));
		ImGui::SameLine();
		if (ImGui::Button(tr("Cancel"), ImVec2(ui::S(120), 0))) {
			ImGui::CloseCurrentPopup();
		}
		tips::Tip(tr("Close this without changing anything."));
		ImGui::EndPopup();
	}
	if (_confirmOpen) {
		ImGui::OpenPopup("##confirm");
		_confirmOpen = false;
	}
	ImGui::SetNextWindowSize(ImVec2(ui::S(520), 0));
	if (ImGui::BeginPopupModal("##confirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
		ImGui::TextUnformatted(_confirmTitle.c_str());
		ImGui::Separator();
		ImGui::TextWrapped("%s", _confirmText.c_str());
		ImGui::Spacing();
		if (ImGui::Button(tr("OK"), ImVec2(ui::S(120), 0)) || ImGui::IsKeyPressed(ImGuiKey_Enter)) {
			auto act = std::move(_confirmAction);
			_confirmAction = nullptr;
			ImGui::CloseCurrentPopup();
			if (act) {
				act();
			}
		}
		tips::Tip(tr("Go ahead (Enter). Nothing is written to disk until you save."));
		ImGui::SameLine();
		if (ImGui::Button(tr("Cancel"), ImVec2(ui::S(120), 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
			_confirmAction = nullptr;
			ImGui::CloseCurrentPopup();
		}
		tips::Tip(tr("Close this without changing anything."));
		ImGui::EndPopup();
	}

	if (!_error.empty()) {
		ImGui::OpenPopup(tr("Error##err"));
	}
	ImGui::SetNextWindowSize(ImVec2(ui::S(560), 0));
	if (ImGui::BeginPopupModal(tr("Error##err"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		// the save could not be opened and was looked at the forgiving way: a glowing stop sign above the report
		if (_error.find(tr("What is wrong with this save:")) != std::string::npos) {
			const float  size = ui::S(110);  // the sign's width, corner to corner
			const float  glowPad = ui::S(26);
			const float  availW = ImGui::GetContentRegionAvail().x;
			const ImVec2 top = ImGui::GetCursorScreenPos();
			const ImVec2 c(top.x + availW * 0.5f, top.y + glowPad + size * 0.5f);
			ImDrawList*  dl = ImGui::GetWindowDrawList();
			const float  pulse = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 3.0f);  // breathing glow
			auto octagon = [&](float a_r, ImU32 a_col, bool a_fill, float a_thick = 1.0f) {
				ImVec2 pts[8];
				for (int i = 0; i < 8; ++i) {
					const float a = (22.5f + 45.0f * i) * 3.14159265f / 180.0f;  // flat top and sides, like a real stop sign
					pts[i] = ImVec2(c.x + a_r * std::cos(a), c.y + a_r * std::sin(a));
				}
				if (a_fill) {
					dl->AddConvexPolyFilled(pts, 8, a_col);
				} else {
					dl->AddPolyline(pts, 8, a_col, ImDrawFlags_Closed, a_thick);
				}
			};
			const float r = size * 0.5f / std::cos(22.5f * 3.14159265f / 180.0f);
			// the glow: soft red rings fading outward, brighter and wider with the pulse
			for (int i = 14; i >= 1; --i) {
				const float t = i / 14.0f;
				const float alpha = (1.0f - t) * (0.10f + 0.22f * pulse);
				octagon(r + t * (glowPad * (0.7f + 0.3f * pulse)), IM_COL32(255, 40, 30, static_cast<int>(alpha * 255)), true);
			}
			octagon(r, IM_COL32(255, 255, 255, 255), true);                       // white rim
			octagon(r * 0.91f, IM_COL32(200 + static_cast<int>(40 * pulse), 16, 20, 255), true);  // red face
			octagon(r * 0.84f, IM_COL32(255, 255, 255, 200), false, 2.0f);       // thin inner line
			const char* word = tr("STOP");
			ImFont*     font = ImGui::GetFont();
			const float fs = size * 0.30f;
			const ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, word);
			dl->AddText(font, fs, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), IM_COL32(255, 255, 255, 255), word);
			ImGui::Dummy(ImVec2(availW, size + glowPad * 2.0f));
			const char* head = tr("This save is badly damaged.");
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (availW - ImGui::CalcTextSize(head).x) * 0.5f);
			ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.3f, 1.0f), "%s", head);
			ImGui::Separator();
		}
		// a long message (what is wrong with a save that cannot be opened) scrolls, and can be copied for a support request
		const bool longText = std::count(_error.begin(), _error.end(), '\n') > 12;
		if (longText) {
			ImGui::BeginChild("##errtext", ImVec2(ImGui::GetContentRegionAvail().x, ui::S(420)), ImGuiChildFlags_Borders);
		}
		ImGui::TextWrapped("%s", _error.c_str());
		if (longText) {
			ImGui::EndChild();
		}
		if (ImGui::Button(tr("OK"), ImVec2(ui::S(120), 0))) {
			_error.clear();
			ImGui::CloseCurrentPopup();
		}
		tips::Tip(tr("Close this message."));
		ImGui::SameLine();
		if (ImGui::Button(tr("Copy##err"), ImVec2(ui::S(120), 0))) {
			ImGui::SetClipboardText(_error.c_str());
		}
		tips::Tip(tr("Copy this message, to paste it in a bug report or a post."));
		ImGui::EndPopup();
	}

	drawRemoveModModal();
	drawOrphansModal();
	if (_save) {
		drawBatchModal();
		drawReportModal();
	}

	if (_purgeOpen) {
		ImGui::OpenPopup(trId("Purge a script"));
		_purgeOpen = false;
	}
	ImGui::SetNextWindowSize(ImVec2(ui::S(520), 0));
	if (ImGui::BeginPopupModal(trId("Purge a script"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::TextWrapped("%s", tr("Removes every thread, suspended stack, function message and instance of the script. The script itself stays defined."));
		ImGui::InputTextWithHint("##pname", tr("script name, e.g. Firefly"), _purgeName, sizeof(_purgeName));
		tips::Tip(tr("The script's name as shown in the Scripts list, without .pex."));
		ImGui::Checkbox(tr("Only stop its running and queued work; keep its instances and their data"), &_purgeKeep);
		tips::Tip(tr("Use this for a mod you keep installed, e.g. a stuck MCM registration (QuickLootIEMCM).\n"
							  "Other scripts' properties that point at the script stay valid, and its settings are kept."));
		ImGui::BeginDisabled(_purgeKeep);
		ImGui::Checkbox(tr("Also delete the spawned (FF......) objects its instances sit on"), &_purgeForms);
		ImGui::EndDisabled();
		tips::Tip(tr("Also delete in-game-created objects its instances sit on. Objects from plugins are never deleted."));
		if (ImGui::Button(tr("Purge"), ImVec2(ui::S(120), 0)) && _purgeName[0]) {
			auto x = ops::PurgeScript(*_save, _purgeName, _purgeForms && !_purgeKeep, _purgeKeep);
			ImGui::CloseCurrentPopup();
			markEdited(Fmt(tr("Purged %s: %zu threads, %zu stacks, %zu messages, %zu instances, %zu spawned objects"), _purgeName, x.threads, x.stacks,
						   x.messages, x.instances, x.forms) +
					   keptNote(x.kept));
		}
		tips::Tip(tr("Remove it now. Nothing is written to disk until you save."));
		ImGui::SameLine();
		if (ImGui::Button(tr("Cancel"), ImVec2(ui::S(120), 0))) {
			ImGui::CloseCurrentPopup();
		}
		tips::Tip(tr("Close this without changing anything."));
		ImGui::EndPopup();
	}

	if (_openPathPopup) {
		ImGui::OpenPopup(trId("Open save"));
		_openPathPopup = false;
	}
	if (ImGui::BeginPopupModal(trId("Open save"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::SetNextItemWidth(ui::S(700));
		ImGui::InputText("##path", _pathBuf, sizeof(_pathBuf));
		tips::Tip(tr("Full path of the save file to open."));
		if (ImGui::Button(tr("Open"), ImVec2(ui::S(120), 0))) {
			ImGui::CloseCurrentPopup();
			open(platform::FromUtf8(_pathBuf));
		}
		tips::Tip(tr("Open this save."));
		ImGui::SameLine();
		if (ImGui::Button(tr("Cancel"), ImVec2(ui::S(120), 0))) {
			ImGui::CloseCurrentPopup();
		}
		tips::Tip(tr("Close this without changing anything."));
		ImGui::EndPopup();
	}
	if (_savePathPopup) {
		ImGui::OpenPopup(trId("Save as"));
		_savePathPopup = false;
	}
	if (ImGui::BeginPopupModal(trId("Save as"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::SetNextItemWidth(ui::S(700));
		ImGui::InputText("##spath", _pathBuf, sizeof(_pathBuf));
		tips::Tip(tr("Full path of the new save file."));
		if (ImGui::Button(tr("Save"), ImVec2(ui::S(120), 0))) {
			ImGui::CloseCurrentPopup();
			doSave(platform::FromUtf8(_pathBuf));
		}
		tips::Tip(tr("Write the save to this path."));
		ImGui::SameLine();
		if (ImGui::Button(tr("Cancel"), ImVec2(ui::S(120), 0))) {
			ImGui::CloseCurrentPopup();
		}
		tips::Tip(tr("Close this without changing anything."));
		ImGui::EndPopup();
	}

	if (_showAbout) {
		ImGui::OpenPopup(trId("About ReSaver++"));
		_showAbout = false;
	}
	if (ImGui::BeginPopupModal(trId("About ReSaver++"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::TextUnformatted(Fmt(tr("ReSaver++ version %s  -  Skyrim SE/AE/VR/LE save editor"), RESAVERPP_VERSION).c_str());
		ImGui::Spacing();
		ImGui::TextUnformatted(tr("A C++ port of ReSaver (FallrimTools) by Mark Fairchild."));
		ImGui::TextUnformatted(tr("Licensed under the Apache License 2.0, like the original."));
		ImGui::Spacing();
		ImGui::TextDisabled("%s", tr("Uses Dear ImGui (MIT), GLFW (zlib), LZ4 (BSD-2), miniz (MIT), ImGuiColorTextEdit (MIT)."));
		if (ImGui::Button(tr("Close"), ImVec2(ui::S(120), 0))) {
			ImGui::CloseCurrentPopup();
		}
		tips::Tip(tr("Close this window."));
		ImGui::EndPopup();
	}
}

void App::drawStatus()
{
	// one line in three parts that never overlap: the status on the left, the open save in the middle, the
	// background work (or the live game) on the right. Long texts are shortened with "..." (whole text in a
	// tooltip) instead of running into each other.
	ImGui::Separator();
	const float pad = ImGui::GetStyle().WindowPadding.x;
	const float gap = ui::S(24);
	const float winW = ImGui::GetWindowWidth();
	if (static std::string last; std::getenv("RESAVERPP_TIMING") && last != _status && startupLog) {  // (measuring: each status line in the log)
		last = _status;
		startupLog("status: " + _status);
	}
	const auto  jobs = runningJobs();  // (atomic reads only)
	const bool  progress = !jobs.empty();
	const float rightW = progress ? std::min(ui::S(560), winW * 0.40f) : (_watch ? ui::S(160) : 0.0f) + ui::S(330);
	const float rightX = winW - rightW - pad;
	auto fitEnd = [](std::string t, float a_w) {  // cut at the end
		if (ImGui::CalcTextSize(t.c_str()).x <= a_w) {
			return t;
		}
		while (t.size() > 1 && ImGui::CalcTextSize((t + "...").c_str()).x > a_w) {
			t.pop_back();
		}
		return t + "...";
	};

	// left: unsaved edits and the status, at most 45% of the room before the right part
	float x = ImGui::GetCursorPosX();
	const float leftMax = std::max(ui::S(80), (rightX - x) * 0.45f);
	if (_dirty) {
		TextColored(theme::Warn(), tr("UNSAVED EDITS"));
		ImGui::SameLine();
	}
	const float statusW = std::max(ui::S(40), leftMax - (ImGui::GetCursorPosX() - x));
	const auto  status = fitEnd(_status, statusW);
	ImGui::TextUnformatted(status.c_str());
	if (status != _status && ImGui::IsItemHovered()) {
		ImGui::SetTooltip("%s", _status.c_str());
	}
	const float afterStatus = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + gap;

	// middle: the open save (name, then its folder shortened from the left), centred in the room left
	if (_save && !_path.empty()) {
		const float avail = rightX - gap - afterStatus;
		auto        name = platform::ToUtf8(_path.filename());
		std::string folder = platform::ToUtf8(_path.parent_path());
		auto        width = [&] { return ImGui::CalcTextSize((folder.empty() ? name : name + "   " + folder).c_str()).x; };
		while (folder.size() > 8 && width() > avail) {
			folder = "..." + folder.substr(std::min<std::size_t>(folder.size(), 12));
		}
		if (width() > avail) {
			folder.clear();
			name = fitEnd(name, avail);
		}
		const float w = width();
		if (avail > ui::S(60) && w <= avail) {
			const float cx = std::max(afterStatus, std::min((winW - w) * 0.5f, rightX - gap - w));
			ImGui::SameLine(cx);
			ImGui::TextUnformatted(name.c_str());
			if (ImGui::IsItemHovered()) {
				ImGui::SetTooltip("%s", platform::ToUtf8(_path).c_str());
			}
			if (!folder.empty()) {
				ImGui::SameLine();
				ImGui::TextDisabled("%s", folder.c_str());
				if (ImGui::IsItemHovered()) {
					ImGui::SetTooltip("%s", platform::ToUtf8(_path).c_str());
				}
			}
		}
	}

	// right: the background work, or whether the game is connected
	if (progress) {
		ImGui::SameLine(rightX);
		drawJobsBar(rightW);
	} else {
		ImGui::SameLine(rightX);
		drawLiveStatus();
		if (_watch) {
			ImGui::SameLine(winW - pad - ui::S(150));
			TextColored(theme::Good(), tr("watching saves"));
		}
	}
}

// ==========================================================================================
// variable editing
// ==========================================================================================

void App::beginEdit(Variable* a_var, const std::string& a_type)
{
	_editAllTargets.clear();  // "all of them" is set again by the chooser right after
	_editDone.clear();
	_editInstance = 0;
	_editIsProperty = false;
	_pluginAsk = {};
	_editVar = a_var;
	_editType = a_type;
	_editFind[0] = 0;
	_editFormID[0] = 0;
	_editPick = 0;
	_editMsg.clear();
	{
		const Variable* x = a_var;
		if (x->type == VType::kVariant && x->inner) {
			x = x->inner.get();
		}
		if (x->type == VType::kRef && _save->papyrus()) {
			_editType = _save->papyrus()->str(x->refType);  // what the variable holds
		}
	}
	Variable* v = a_var;
	if (v->type == VType::kVariant && v->inner) {
		v = v->inner.get();
	}
	_editInt = static_cast<std::int32_t>(v->value);
	_editFloat = v->asFloat();
	_editBool = v->value != 0;
	std::snprintf(_editStr, sizeof(_editStr), "%s", v->type == VType::kString ? text::ToUtf8(_save->papyrus()->str(static_cast<TStr>(v->value))).c_str() : "");
	_editOpen = true;
}

void App::editPopup()
{
	if (_editOpen) {
		ImGui::OpenPopup(trId("Edit value"));
		_editOpen = false;
	}
	ImGui::SetNextWindowSize(ImVec2(_editType.empty() ? ui::S(520) : ImGui::GetFontSize() * 44, 0));  // object properties: room for the form picker
	if (!ImGui::BeginPopupModal(trId("Edit value"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		return;
	}
	if (_pluginAsk.active) {  // set in the save; now the question about the plugin
		if (pluginAskPopupBody()) {
			_pluginAsk = {};
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
		return;
	}
	if (!_editVar || !_save) {
		ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
		return;
	}
	auto&     p = *_save->papyrus();
	Variable* v = _editVar;
	if (v->type == VType::kVariant && v->inner) {
		v = v->inner.get();
	}
	const bool picker = (v->type == VType::kRef || v->type == VType::kNull) && !_editType.empty() &&
						!(v->type == VType::kNull && IsBaseType(_editType));
	if (!picker) {  // the form picker shows the property and its value itself
		if (!_propName.empty()) {
			ImGui::TextUnformatted(_propName.c_str());
		}
		ImGui::Text(tr("Type: %s"), VTypeName(v->type));
		ImGui::TextWrapped(tr("Current: %s"), describeVar(*_editVar).c_str());
		if (!_editAllTargets.empty()) {
			ImGui::TextDisabled(tr("Set on all %zu objects that have this script"), _editAllTargets.size());
		}
		ImGui::Separator();
	}

	bool apply = false;
	switch (v->type) {
	case VType::kInt:
		ImGui::InputInt("##int", &_editInt);
		tips::Tip(tr("The new whole-number value."));
		apply = ImGui::Button(tr("Apply"), ImVec2(ui::S(120), 0));
		tips::Tip(tr("Use this value. Nothing is written to disk until you save."));
		if (apply) {
			v->value = static_cast<std::uint32_t>(_editInt);
		}
		break;
	case VType::kFloat:
		ImGui::InputFloat("##flt", &_editFloat, 0, 0, "%.6g");
		tips::Tip(tr("The new decimal value."));
		apply = ImGui::Button(tr("Apply"), ImVec2(ui::S(120), 0));
		tips::Tip(tr("Use this value. Nothing is written to disk until you save."));
		if (apply) {
			std::uint32_t bits;
			std::memcpy(&bits, &_editFloat, 4);
			v->value = bits;
		}
		break;
	case VType::kBool:
		ImGui::Checkbox(tr("True"), &_editBool);
		tips::Tip(tr("Ticked = True, unticked = False."));
		apply = ImGui::Button(tr("Apply"), ImVec2(ui::S(120), 0));
		tips::Tip(tr("Use this value. Nothing is written to disk until you save."));
		if (apply) {
			v->value = _editBool ? 1 : 0;
		}
		break;
	case VType::kString:
		ImGui::SetNextItemWidth(ui::S(480));
		ImGui::InputText("##str", _editStr, sizeof(_editStr));
		tips::Tip(tr("The new text."));
		apply = ImGui::Button(tr("Apply"), ImVec2(ui::S(120), 0));
		tips::Tip(tr("Use this value. Nothing is written to disk until you save."));
		if (apply) {
			// back in the encoding the old text had; for a new text after plain English, the encoding the save's other
			// texts use (UTF-8 for Skyrim SE and Fallout 4, which write UTF-8 themselves; a code page for Legendary
			// Edition unless its texts are UTF-8)
			std::size_t utf8 = 0, codePage = 0;
			for (const auto& t : p.strings) {
				if (!text::IsAscii(t)) {
					++(text::IsUtf8(t) ? utf8 : codePage);
				}
			}
			const bool preferUtf8 = utf8 || codePage ? utf8 >= codePage : !_save->isLE();
			v->value = p.internString(text::FromUtf8(_editStr, p.str(static_cast<TStr>(v->value)), preferUtf8));
		}
		break;
	case VType::kRef:
	case VType::kNull:
		if (picker && !IsArrayType(v->type)) {
			apply = formPicker(*v);
			break;
		}
		if (v->type == VType::kNull) {
			ImGui::TextDisabled("%s", tr("This variable holds nothing, and its type is not known here; there is no value to edit."));
			break;
		}
		[[fallthrough]];
	default:
		ImGui::TextWrapped("%s", tr("Array and struct links can only be cleared. Clearing makes the script see None here."));
		apply = v->value != 0 && ImGui::Button(tr("Set to None"), ImVec2(ui::S(160), 0));
		if (v->value != 0) {
			tips::Tip(tr("Clear the link: the script will see None here. Scripts not expecting None may log errors."));
		}
		if (apply) {
			v->value = 0;
		}
		break;
	}
	if (apply && !picker && !_editAllTargets.empty() && _save->papyrus()) {
		// opened from the script itself: the same value on every object that has it
		const Variable value = *_editVar;
		for (const auto& t : _editAllTargets) {
			if (auto* inst = _save->papyrus()->findInstance(t.instance); inst && inst->data && t.var < inst->data->vars.size()) {
				inst->data->vars[t.var] = value;
			}
		}
		_editDone = Fmt(tr("%s set on %zu objects"), _propName.c_str(), _editAllTargets.size());
		_editAllTargets.clear();
	}
	if (apply) {
		markChanged(_editDone.empty() ? std::string(tr("Edited a variable")) : _editDone);
		_editDone.clear();
		_editVar = nullptr;
		if (!_pluginAsk.active) {
			ImGui::CloseCurrentPopup();
		}
	}
	ImGui::SameLine();
	if (ImGui::Button(tr("Cancel"), ImVec2(ui::S(120), 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
		_editVar = nullptr;
		_editAllTargets.clear();
		ImGui::CloseCurrentPopup();
	}
	tips::Tip(tr("Close this without changing anything."));
	ImGui::EndPopup();
}

// ==========================================================================================
// settings and script sources
// ==========================================================================================

void App::loadSettings()
{
	GameSetup se, vr, f4, sf, nv;
	_settingsLoaded = true;
	int active = -1;  // (older ini files only have vr=)
	i18n::SetLangFolder(platform::ToUtf8(platform::ExeFolder() / "lang"));  // lang/<code>.txt next to the exe override the built-in ones
	std::ifstream f(platform::SettingsFile());
	for (std::string line; std::getline(f, line);) {
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}
		if (line.rfind("sources=", 0) == 0) {
			se.sourcesPath = line.substr(8);
		} else if (line.rfind("profile=", 0) == 0) {
			se.profile = line.substr(8);
		} else if (line.rfind("mo2_ini=", 0) == 0) {
			se.mo2Ini = line.substr(8);
		} else if (line.rfind("mo2_ini_vr=", 0) == 0) {
			vr.mo2Ini = line.substr(11);
		} else if (line.rfind("sources_vr=", 0) == 0) {
			vr.sourcesPath = line.substr(11);
		} else if (line.rfind("profile_vr=", 0) == 0) {
			vr.profile = line.substr(11);
		} else if (line.rfind("game_vr=", 0) == 0) {
			vr.gamePath = line.substr(8);
		} else if (line.rfind("vr=", 0) == 0) {
			_vr = line.substr(3) == "1";
		} else if (line.rfind("hide_game_scripts=", 0) == 0) {
			_hideGameScripts = line.substr(18) == "1";
		} else if (line.rfind("active_game=", 0) == 0) {
			active = std::clamp(std::atoi(line.c_str() + 12), 0, 4);
		} else if (line.rfind("sources_f4=", 0) == 0) {
			f4.sourcesPath = line.substr(11);
		} else if (line.rfind("profile_f4=", 0) == 0) {
			f4.profile = line.substr(11);
		} else if (line.rfind("game_f4=", 0) == 0) {
			f4.gamePath = line.substr(8);
		} else if (line.rfind("mo2_ini_f4=", 0) == 0) {
			f4.mo2Ini = line.substr(11);
		} else if (line.rfind("game_nv=", 0) == 0) {
			nv.gamePath = line.substr(8);
		} else if (line.rfind("sources_nv=", 0) == 0) {
			nv.sourcesPath = line.substr(11);
		} else if (line.rfind("profile_nv=", 0) == 0) {
			nv.profile = line.substr(11);
		} else if (line.rfind("mo2_ini_nv=", 0) == 0) {
			nv.mo2Ini = line.substr(11);
		} else if (line.rfind("saves_dir_nv=", 0) == 0) {
			_savesDir[4] = line.substr(13);
		} else if (line.rfind("last_dir_nv=", 0) == 0) {
			_lastDir[4] = line.substr(12);
		} else if (line.rfind("game_sf=", 0) == 0) {
			sf.gamePath = line.substr(8);
		} else if (line.rfind("sources_sf=", 0) == 0) {
			sf.sourcesPath = line.substr(11);
		} else if (line.rfind("profile_sf=", 0) == 0) {
			sf.profile = line.substr(11);
		} else if (line.rfind("mo2_ini_sf=", 0) == 0) {
			sf.mo2Ini = line.substr(11);
		} else if (line.rfind("saves_dir_sf=", 0) == 0) {
			_savesDir[3] = line.substr(13);
		} else if (line.rfind("last_dir_sf=", 0) == 0) {
			_lastDir[3] = line.substr(12);
		} else if (line.rfind("saves_dir_f4=", 0) == 0) {
			_savesDir[2] = line.substr(13);
		} else if (line.rfind("last_dir_f4=", 0) == 0) {
			_lastDir[2] = line.substr(12);
		} else if (line.rfind("sort=", 0) == 0) {
			_sortMode = std::clamp(std::atoi(line.c_str() + 5), 0, 3);
		} else if (line.rfind("compression=", 0) == 0) {
			_saveCompression = std::clamp(std::atoi(line.c_str() + 12), -1, 2);
		} else if (line.rfind("merge_off=", 0) == 0) {
			for (auto& off : _mergeOff) off = false;
			std::stringstream ss(line.substr(10));
			for (std::string n; std::getline(ss, n, ',');) {
				const int i = std::atoi(n.c_str());
				if (!n.empty() && i >= 0 && i < static_cast<int>(merge::Category::kCount)) _mergeOff[i] = true;
			}
		} else if (line.rfind("names=", 0) == 0) {
			_autoNames = line.substr(6) != "0";
		} else if (line.rfind("window=", 0) == 0) {
			float x = 0, y = 0, w = 0, h = 0;
			int   used = 0;
			if (std::sscanf(line.c_str() + 7, "%f|%f|%f|%f|%n", &x, &y, &w, &h, &used) == 4 && used > 0 && w > 0 && h > 0) {
				_windowRects[line.substr(7 + used)] = { ImVec2(x, y), ImVec2(w, h) };
			}
		} else if (line.rfind("watch=", 0) == 0 && line.substr(6) == "1") {
			_watch = true;
		} else if (line.rfind("start_game=", 0) == 0) {
			_startGame = std::clamp(std::atoi(line.c_str() + 11), -1, 4);
		} else if (line.rfind("open_newest=", 0) == 0) {
			_openNewest = line.substr(12) == "1";
		} else if (line.rfind("gallery_list=", 0) == 0) {
			_galleryList = line.substr(13) == "1";
		} else if (line.rfind("ai_", 0) == 0) {
			loadAiSetting(line);
		} else if (line.rfind("live=", 0) == 0) {
			_liveEnabled = line.substr(5) != "0";
		} else if (line.rfind("compile_logs_keep=", 0) == 0) {
			_compileLogsKeep = std::clamp(std::atoi(line.c_str() + 18), 0, 1000);
		} else if (line.rfind("live_notify=", 0) == 0) {
			_liveNotify = std::clamp(std::atoi(line.substr(12).c_str()), 0, 2);
		} else if (line.rfind("language=", 0) == 0) {
			i18n::SetLanguage(line.substr(9));
		} else if (line.rfind("font_size=", 0) == 0 || line.rfind("font_file=", 0) == 0 || line.rfind("font_index=", 0) == 0) {
			// (131) read by loadFontSettings (before the first frame)
		} else if (line.rfind("theme=", 0) == 0) {
			const int k = std::clamp(std::atoi(line.c_str() + 6), 0, 2);
			theme::Apply(static_cast<theme::Kind>(k));
			_editorLight = theme::IsLight();
		} else if (line.rfind("risk_colors=", 0) == 0) {
			int          on = 0, preset = 0;
			unsigned int g = 0, c = 0, b = 0;
			if (std::sscanf(line.c_str() + 12, "%d,%x,%x,%x,%d", &on, &g, &c, &b, &preset) >= 4) {
				theme::CustomRisk() = { on != 0, g, c, b, preset != 0 };
			}
		} else if (line.rfind("codepage=", 0) == 0) {
			text::SetCodePage(static_cast<unsigned>(std::strtoul(line.c_str() + 9, nullptr, 10)));
		} else if (line.rfind("game=", 0) == 0) {
			se.gamePath = line.substr(5);
		} else if (line.rfind("tips=", 0) == 0) {
			tips::g_enabled = line.substr(5) != "0";
		} else if (line.rfind("check_on_open=", 0) == 0) {
			_checkOnOpen = line.substr(14) != "0";
		} else if (line.rfind("saves_dir=", 0) == 0) {
			_savesDir[0] = line.substr(10);
		} else if (line.rfind("saves_dir_vr=", 0) == 0) {
			_savesDir[1] = line.substr(13);
		} else if (line.rfind("last_dir=", 0) == 0) {
			_lastDir[0] = line.substr(9);
		} else if (line.rfind("last_dir_vr=", 0) == 0) {
			_lastDir[1] = line.substr(12);
		} else if (line.rfind("decompile_always=", 0) == 0) {
			_decompileAlways = line.substr(17) == "1";
		} else if (line.rfind("editor_light=", 0) == 0) {
			// (older versions: the script editor now follows the theme)
		} else if (line.rfind("compiler=", 0) == 0) {
			_compilerSetting = line.substr(9);
		} else if (line.rfind("compile_out_mode=", 0) == 0) {
			_compileOutMode = std::clamp(std::atoi(line.c_str() + 17), 0, 2);
		} else if (line.rfind("compile_out_dir=", 0) == 0) {
			_compileOutDir = line.substr(16);
		} else if (line.rfind("compile_flags=", 0) == 0) {
			_compileFlags = line.substr(14);
		} else if (line.rfind("compile_imports=", 0) == 0) {
			_compileImports = line.substr(16);  // ';'-separated
		} else if (line.rfind("compile_optimize=", 0) == 0) {
			_compileOptimize = line.substr(17) == "1";
		} else if (line.rfind("compile_anonymize=", 0) == 0) {
			_compileAnonymize = line.substr(18) == "1";
		} else if (line.rfind("compile_backup=", 0) == 0) {
			_compileBackup = line.substr(15) == "1";
		} else if (line.rfind("compile_key=", 0) == 0) {
			std::string k = line.substr(12);
			const bool  ctrl = k.rfind("Ctrl+", 0) == 0;
			if (ctrl) {
				k = k.substr(5);
			}
			if (k.size() >= 2 && (k[0] == 'F' || k[0] == 'f')) {
				const int n = std::atoi(k.c_str() + 1);
				if (n >= 1 && n <= 12) {
					_compileKey = n;
					_compileKeyCtrl = ctrl;
				}
			}
		}
	}
	// the active game's setup, the others kept aside
	// (130) Options > Start with: a chosen game wins over the one used last. A brand-new install starts on Skyrim.
	if (_startGame >= 0) {
		active = _startGame;
	}
	_game = active >= 0 ? active : _vr ? 1 : 0;
	_vr = _game == 1;
	_setups[0] = se;
	_setups[1] = vr;
	_setups[2] = f4;
	_setups[3] = sf;
	_setups[4] = nv;
	const auto& act = _setups[_game];
	_sourcesPath = act.sourcesPath;
	_profile = act.profile;
	_gamePath = act.gamePath;
	_mo2Ini = act.mo2Ini;
	if (const char* t = tr(_status.c_str()); t != _status.c_str()) {
		_status = t;  // the first status line, in the chosen language
	}
	autoDetectPaths(false);  // first start: find Mod Organizer / the game by themselves
	if (_watch) {
		setWatching(true);
	}
}

void App::loadFontSettings()
{
	std::ifstream f(platform::SettingsFile());
	float         size = fonts::kDefaultSize;
	std::string   file;
	int           no = 0;
	for (std::string line; std::getline(f, line);) {
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}
		if (line.rfind("font_size=", 0) == 0) {
			size = static_cast<float>(std::atoi(line.c_str() + 10));
			if (size <= 0) {
				size = fonts::kDefaultSize;
			}
		} else if (line.rfind("font_file=", 0) == 0) {
			file = line.substr(10);
		} else if (line.rfind("font_index=", 0) == 0) {
			no = std::atoi(line.c_str() + 11);
		}
	}
	fonts::Configure(size, file, no);
}

void App::saveSettings()
{
	std::ofstream f(platform::SettingsFile(), std::ios::trunc);
	GameSetup all[5] = { _setups[0], _setups[1], _setups[2], _setups[3], _setups[4] };
	all[_game] = GameSetup{ _sourcesPath, _gamePath, _profile, _mo2Ini };
	const auto& se = all[0];
	const auto& vr = all[1];
	const auto& f4 = all[2];
	f << "vr=" << (_vr ? 1 : 0) << "\n";
	f << "active_game=" << _game << "\n";
	f << "hide_game_scripts=" << (_hideGameScripts ? 1 : 0) << "\n";
	f << "sources_f4=" << f4.sourcesPath << "\n";
	f << "profile_f4=" << f4.profile << "\n";
	f << "game_f4=" << f4.gamePath << "\n";
	f << "mo2_ini_f4=" << f4.mo2Ini << "\n";
	f << "saves_dir_f4=" << _savesDir[2] << "\n";
	f << "game_sf=" << all[3].gamePath << "\n";
	f << "sources_sf=" << all[3].sourcesPath << "\n";  // (Starfield's Mod Organizer / Vortex setup, kept like the other games')
	f << "profile_sf=" << all[3].profile << "\n";
	f << "mo2_ini_sf=" << all[3].mo2Ini << "\n";
	f << "saves_dir_sf=" << _savesDir[3] << "\n";
	f << "last_dir_sf=" << _lastDir[3] << "\n";
	f << "game_nv=" << all[4].gamePath << "\n";
	f << "sources_nv=" << all[4].sourcesPath << "\n";
	f << "profile_nv=" << all[4].profile << "\n";
	f << "mo2_ini_nv=" << all[4].mo2Ini << "\n";
	f << "saves_dir_nv=" << _savesDir[4] << "\n";
	f << "last_dir_nv=" << _lastDir[4] << "\n";
	f << "last_dir_f4=" << _lastDir[2] << "\n";
	f << "sources=" << se.sourcesPath << "\n";
	f << "profile=" << se.profile << "\n";
	f << "mo2_ini=" << se.mo2Ini << "\n";
	f << "mo2_ini_vr=" << vr.mo2Ini << "\n";
	f << "sources_vr=" << vr.sourcesPath << "\n";
	f << "profile_vr=" << vr.profile << "\n";
	f << "game_vr=" << vr.gamePath << "\n";
	f << "names=" << (_autoNames ? 1 : 0) << "\n";
	f << "sort=" << _sortMode << "\n";
	f << "compression=" << _saveCompression << "\n";
	f << "watch=" << (_watch ? 1 : 0) << "\n";
	for (const auto& [id, r] : _windowRects) {  // v111: window positions and sizes
		f << "window=" << r.first.x << "|" << r.first.y << "|" << r.second.x << "|" << r.second.y << "|" << id << "\n";
	}
	{
		std::string off;
		for (int i = 0; i < static_cast<int>(merge::Category::kCount); ++i) {
			if (_mergeOff[i]) off += (off.empty() ? "" : ",") + std::to_string(i);
		}
		f << "merge_off=" << off << "\n";
	}
	f << "open_newest=" << (_openNewest ? 1 : 0) << "\n";
	f << "start_game=" << _startGame << "\n";
	f << "game=" << se.gamePath << "\n";
	f << "check_on_open=" << (_checkOnOpen ? 1 : 0) << "\n";
	f << "tips=" << (tips::g_enabled ? 1 : 0) << "\n";
	f << "saves_dir=" << _savesDir[0] << "\n";
	f << "saves_dir_vr=" << _savesDir[1] << "\n";
	f << "last_dir=" << _lastDir[0] << "\n";
	f << "last_dir_vr=" << _lastDir[1] << "\n";
	f << "codepage=" << text::CodePage() << "\n";
	f << "theme=" << static_cast<int>(theme::Current()) << "\n";
	f << "font_size=" << static_cast<int>(fonts::Size()) << "\n";  // (131) Options > Text size and font
	f << "font_file=" << fonts::FaceFile() << "\n";
	f << "font_index=" << fonts::FaceNo() << "\n";
	{
		const auto& rc = theme::CustomRisk();
		f << Fmt("risk_colors=%d,%08X,%08X,%08X,%d\n", rc.on ? 1 : 0, rc.good, rc.caution, rc.bad, rc.preset ? 1 : 0);
	}
	f << "language=" << i18n::Current() << "\n";
	f << "live=" << (_liveEnabled ? 1 : 0) << "\n";
	f << "live_notify=" << _liveNotify << "\n";
	f << "compile_logs_keep=" << _compileLogsKeep << "\n";
	saveAiSettings(f);
	f << "gallery_list=" << (_galleryList ? 1 : 0) << "\n";
	f << "decompile_always=" << (_decompileAlways ? 1 : 0) << "\n";
	f << "compiler=" << _compilerSetting << "\n";
	f << "compile_out_mode=" << _compileOutMode << "\n";
	f << "compile_out_dir=" << _compileOutDir << "\n";
	f << "compile_flags=" << _compileFlags << "\n";
	std::string imports = _compileImports;
	for (auto& c : imports) {
		if (c == '\n') {
			c = ';';
		}
	}
	imports.erase(std::remove(imports.begin(), imports.end(), '\r'), imports.end());
	f << "compile_imports=" << imports << "\n";
	f << "compile_optimize=" << (_compileOptimize ? 1 : 0) << "\n";
	f << "compile_anonymize=" << (_compileAnonymize ? 1 : 0) << "\n";
	f << "compile_backup=" << (_compileBackup ? 1 : 0) << "\n";
	f << "compile_key=" << compileKeyName() << "\n";
}

std::vector<std::filesystem::path> App::mo2Inis() const
{
	std::vector<std::filesystem::path> v;
	if (!_mo2Ini.empty()) {
		v.push_back(platform::FromUtf8(_mo2Ini));
	}
	// v96: a portable Mod Organizer with its own copy of the game ("Stock Game", Wabbajack lists) and a mods folder kept
	// somewhere else: its ModOrganizer.ini sits next to the game copy (the game folder's parent, or one or two above),
	// not next to the mods folder nor in %LOCALAPPDATA%\ModOrganizer. The instance whose mod_directory is the chosen
	// mods folder is the one used (FindMo2Instance compares them).
	auto up = [&](std::filesystem::path d) {
		for (int i = 0; i < 4 && !d.empty(); ++i) {
			v.push_back(d / "ModOrganizer.ini");
			if (d.parent_path() == d) {
				break;
			}
			d = d.parent_path();
		}
	};
	if (!_gamePath.empty()) {
		up(platform::FromUtf8(_gamePath));
	}
	up(platform::ExeFolder());
	return v;
}

void App::useMo2Ini(const std::filesystem::path& a_ini, const Mo2Instance& a_mo2)
{
	// kept, so this instance is found for its mods folder from now on, wherever its ModOrganizer.ini is (portable
	// setups such as Nolvus keep it away from the mods folder and outside %LOCALAPPDATA%\ModOrganizer)
	_mo2Ini = platform::ToUtf8(a_ini);
	if (std::find(a_mo2.profiles.begin(), a_mo2.profiles.end(), _profile) == a_mo2.profiles.end()) {
		_profile = a_mo2.selectedProfile;
	}
	if (!a_mo2.gamePath.empty()) {
		_gamePath = platform::ToUtf8(a_mo2.gamePath);
	}
	_detectNote = tr("Using Mod Organizer ") + _mo2Ini + tr(", profile \"") + _profile + "\"";
	scanSources(a_mo2.modsDir);
}

void App::scanSources(const std::filesystem::path& a_root)
{
	// Mod Organizer: use the profile's mod order so a script is credited to the mod whose copy
	// the game really loads (and disabled mods are ignored).
	std::vector<std::string> order;
	std::filesystem::path    overwrite, gameData;
	{
		watchdog::Step st("FindMo2Instance");
		_mo2 = FindMo2Instance(a_root, mo2Inis());
		if (!_mo2 && _mo2FromSave && _mo2FromSave->modsDir == a_root) {
			_mo2 = _mo2FromSave;  // v100: found from the save's folder, with no ModOrganizer.ini beside it
		}
	}
	_vortex.reset();
	if (!_mo2) {
		// Vortex: the staging folder, the game folder or its Data folder all lead to the deployment manifest
		watchdog::Step st("FindVortexDeployment");
		_vortex = FindVortexDeployment(a_root);
		if (_vortex && _gamePath.empty()) {
			_gamePath = platform::ToUtf8(_vortex->dataPath.parent_path());
		}
	}
	if (_mo2) {
		if (_profile.empty() || std::find(_mo2->profiles.begin(), _mo2->profiles.end(), _profile) == _mo2->profiles.end()) {
			_profile = _mo2->selectedProfile;
		}
		order = LoadModList(_mo2->profilesDir / platform::FromUtf8(_profile));
		overwrite = _mo2->overwriteDir;
		if (!_mo2->gamePath.empty()) {
			gameData = _mo2->gamePath / "Data";
		}
	} else if (!_vortex) {
		// v114: a mods folder picked by hand (no ModOrganizer.ini found for it, e.g. a portable Mod Organizer):
		// the game's own Data folder was never read, so Skyrim.esm, Update.esm, the DLCs and the Creation Club
		// files were reported "not found" in the load order check. Read the game folder's Data folder too.
		if (const auto gf = gameFolder(); !gf.empty()) {
			std::error_code ec;
			const auto      data = gf / "Data";
			if (std::filesystem::is_directory(data, ec) && !std::filesystem::equivalent(data, a_root, ec)) {
				gameData = data;
			}
		}
	}
	// scan on a worker thread: reading hundreds of mod folders and their BSAs takes a while (much longer
	// inside Mod Organizer's virtual file system), and the window must keep responding meanwhile
	if (_scanThread.joinable()) {
		watchdog::Step st("waiting for the previous mods scan to stop");
		_scanProgress->cancel = true;
		_scanThread.join();
	}
	// with Vortex the mods folder is its staging folder, whichever folder led to it
	_scanRoot = _vortex ? _vortex->stagingPath : a_root;
	_scanDone = false;
	_scanResult = std::make_unique<ScriptSources>();
	_scanResult->gameDataVanillaOnly = platform::RunningUnderMO2();
	_scanProgress = std::make_unique<ScanProgress>();
	auto* res = _scanResult.get();
	auto* prog = _scanProgress.get();
	std::optional<VortexDeployment> vortex = _vortex;
	_scanThread = std::thread([this, res, prog, a_root, order, overwrite, gameData, vortex] {
		if (const char* d = std::getenv("RESAVERPP_TEST_SLOWSCAN")) {
			prog->testDelayMs = std::atoi(d);  // (test: a scan that takes long)
		}
		if (vortex) {
			res->scanVortex(*vortex, prog);
		} else {
			res->scan(a_root, order.empty() ? nullptr : &order, overwrite, gameData, prog);
		}
		_scanDone = true;
	});
	_status = tr("Scanning your mods for scripts...");
}

void App::pollScan()
{
	// v98: a scan step that stays on the same item for 20 seconds is written to ReSaverPP-startup.log (once per item),
	// so a report of "the scan is stuck" names the folder or archive it was reading
	if (_scanThread.joinable() && !_scanDone && _scanProgress) {
		static std::string seen, logged;
		static auto        since = std::chrono::steady_clock::now();
		const auto         now = std::chrono::steady_clock::now();
		const auto         cur = std::to_string(_scanProgress->done.load()) + "/" + std::to_string(_scanProgress->total.load()) + " " + _scanProgress->current();
		if (cur != seen) {
			seen = cur;
			since = now;
		} else if (cur != logged && now - since > std::chrono::seconds(20)) {
			logged = cur;
			watchdog::Log("mods scan: still on " + cur + " after 20 s");
		}
	}
	if (!_scanThread.joinable() || !_scanDone) {
		return;
	}
	watchdog::Step pollStep("the mods scan is done");
	_scanThread.join();
	if (_scanProgress->cancel) {
		return;
	}
	const auto a_root = _scanRoot;
	if (_scanResult->modsScanned == 0 && !_scanResult->errors.empty()) {
		_error = tr("Could not scan ") + platform::ToUtf8(a_root) + ":\n\n" + _scanResult->errors.front();
		return;
	}
	_sources = std::move(_scanResult);
	_scanResult.reset();
	_sourcesPath = platform::ToUtf8(a_root);
	{
		watchdog::Step st("saveSettings");
		saveSettings();
	}
	_modsDirty = true;
	_rowsDirty = true;  // (the game's own scripts are marked * now)
	if (_save && _autoNames) {
		watchdog::Step st("startNames");
		startNames(true);
	}
	_status = Fmt(tr("Scanned %zu mods%s: %zu scripts found (%zu BSAs read%s)"), _sources->modsScanned,
		_sources->vortex ? tr(" deployed by Vortex") : _sources->ranked ? (tr(" in MO2 profile '") + _profile + tr("' order")).c_str() : "", _sources->pexFound, _sources->bsasRead,
		_sources->errors.empty() ? "" : Fmt(tr(", %zu unreadable"), _sources->errors.size()).c_str());
	{
		// the load order and the installed mods are known now: the Mods table and the missing mods again, worked out on a
		// worker from the file (the window does it itself when the save was edited)
		watchdog::Step st("checkMissingPlugins");
		startAnalysis(kAnMods | kAnMissing);
		checkMissingPlugins();  // (returns at once when the analysis works it out)
	}
	if (_pendingView) {
		const auto v = *_pendingView;
		_pendingView.reset();
		viewScript(v.script, v.function, v.state, v.instruction);
	}
}

// ==========================================================================================
// mods view
// ==========================================================================================

void App::ensureMods()
{
	if (!_save) {
		return;
	}
	if (_mods && _modsDirty && analysisWillProvide(kAnMods)) {
		return;  // worked out in the background (the table shown until then is the one made without the scan)
	}
	if (_modsDirty || !_mods) {
		watchdog::Step st("the Mods table (mods::Build)");
		setMods(std::make_unique<mods::Table>(mods::Build(*_save, _sources->empty() ? nullptr : _sources.get())));
	}
}

namespace
{
	const char* KindLabel(mods::Kind k)
	{
		switch (k) {
		case mods::Kind::kPlugin: return tr("plugin");
		case mods::Kind::kLight: return tr("light plugin (ESL)");
		case mods::Kind::kMedium: return tr("medium plugin");
		case mods::Kind::kCreated: return tr("objects spawned during play (FF......)");
		case mods::Kind::kUnattached: return tr("instances attached to nothing");
		case mods::Kind::kGlobal: return tr("threads with no object and no known mod");
		case mods::Kind::kFolder: return tr("mod folder without a plugin (scripts only)");
		}
		return "";
	}
}

void App::drawModsList()
{
	ensureMods();
	auto& rows = _mods->rows;

	if (scanning() || _analysisJob || _openJob) {
		drawBackgroundProgress(0);  // the lists fill in when the scan (and the work after it) is done
	}
	ImGui::SetNextItemWidth(ui::S(-260));
	bool changed = ImGui::InputTextWithHint("##modfilter", tr("filter mods"), _filter, sizeof(_filter));
	tips::Tip(tr("Show only mods whose name contains this text."));
	ImGui::SameLine();
	changed |= ImGui::Checkbox(tr("only mods with scripts or enchanted items"), &_modsOnlyScripts);
	tips::Tip(tr("Hide plugins that have no scripts (none in this save, and once your mods are scanned none shipped)\nand no enchanted or charged items in any inventory. Untick to list every plugin in the save."));
	if (ImGui::Checkbox(tr("hide the game's own plugins (base game, DLC, Creation Club)"), &_hideGameScripts)) {
		changed = true;
		_rowsDirty = true;
		saveSettings();
	}
	tips::Tip(tr("Hide the base game's, the official DLC's and the Creation Club's plugins, so only your mods are listed. In the script "
			  "lists the game's own scripts are marked * and hidden the same way."));

	if (sf()) {
		// Starfield: no mods folder to scan; scripts go to the plugin of the object they are on
		ImGui::TextDisabled("%s", tr("Starfield: scripts are credited to the plugin whose object runs them (mods folders are not scanned)."));
		if (!_missing.empty()) {
			ImGui::PushStyleColor(ImGuiCol_Text, theme::Warn());
			ImGui::TextWrapped(tr("%zu plugin(s) of this save are not loaded by your game."), _missing.size());
			ImGui::PopStyleColor();
			ImGui::SameLine();
			if (ImGui::SmallButton(tr("Mods no longer installed..."))) {
				openMissingSF();
			}
		}
	} else if (ImGui::Button(_sources->empty() ? tr("Find script sources (.pex)...") : tr("Rescan script sources..."))) {
		if (platform::HasNativeDialogs()) {
			if (auto p = platform::PickFolderDialog(tr("Pick your Mod Organizer \"mods\" folder (or the game's Data folder)"))) {
				scanSources(*p);
			}
		} else {
			std::snprintf(_scanPathBuf, sizeof(_scanPathBuf), "%s", _sourcesPath.c_str());
			_scanPathPopup = true;
		}
	}
	if (!sf()) {
	tips::Tip(tr("Point ReSaver++ at your mods (Mod Organizer 'mods' folder or Data) so each script is credited to the mod that ships it, and missing mods are spotted. Nothing is changed."));
	ImGui::SameLine();
	}
	if (sf()) {
	} else if (_sources->empty()) {
		ImGui::TextDisabled("%s", tr("not scanned: scripts are credited to the mod whose object runs them"));
	} else {
		ImGui::TextDisabled(tr("%s  (%zu mods, %zu scripts)"), _sourcesPath.c_str(), _sources->modsScanned, _sources->pexFound);
		if (_mo2 && !_mo2->profiles.empty()) {
			ImGui::TextDisabled("%s", tr("MO2 profile:"));
			ImGui::SameLine();
			ImGui::SetNextItemWidth(ui::S(260));
			const bool profOpen = ImGui::BeginCombo("##profile", _profile.c_str());
			tips::Tip(tr("The Mod Organizer profile whose mod order decides which mod gets credit for a script several mods ship."));
			if (profOpen) {
				for (const auto& pr : _mo2->profiles) {
					const std::string label = pr + (pr == _mo2->selectedProfile ? tr("  (active in MO2)") : "");
					if (ImGui::Selectable(label.c_str(), pr == _profile) && pr != _profile) {
						_profile = pr;
						scanSources(platform::FromUtf8(_sourcesPath));
					}
				}
				ImGui::EndCombo();
			}
		} else if (!_sources->ranked) {
			if (_sources->vortex && _vortex) {
				ImGui::TextDisabled(tr("Vortex: %zu deployed mods; each script is credited to the mod Vortex deployed it from"), _vortex->mods.size());
			} else {
				ImGui::TextDisabled("%s", tr("no MO2 mod order found: when several mods ship the same script, the credit may go to the wrong one"));
			}
		}
	}
	ImGui::Separator();

	if (changed || _modOrder.empty()) {
		_modOrder.clear();
		const auto needle = Lower(_filter);
		// plugins with enchanted / charged items in some inventory are listed too (their items show in the detail)
		std::set<std::string> withCharged;
		if (_save && _modsOnlyScripts && !sf()) {  // (Starfield: inventories are not read)
			for (const auto& c : chargedItems()) {
				withCharged.insert(Lower(_save->pluginOf(c.inv.item)));
				if (c.inv.ench) {
					withCharged.insert(Lower(_save->pluginOf(c.inv.ench)));
				}
			}
		}
		for (std::size_t i = 0; i < rows.size(); ++i) {
			const auto& r = rows[i];
			if (_modsOnlyScripts && r.scriptCount == 0 && r.threadCount == 0 && r.provided.empty() && r.shipped.empty() &&
				!withCharged.contains(Lower(r.name))) {
				continue;
			}
			if (!needle.empty() && Lower(r.name).find(needle) == std::string::npos) {
				continue;
			}
			if (_hideGameScripts && (r.kind == mods::Kind::kPlugin || r.kind == mods::Kind::kLight || r.kind == mods::Kind::kMedium) &&
				(sf() ? IsStarfieldBaseFile(Lower(r.name))
					  : (modremove::IsBaseGamePluginName(Lower(r.name)) || modremove::IsCreationClubPlugin(Lower(r.name)) || Lower(r.name) == "_resourcepack.esl"))) {
				continue;  // the game's own plugins
			}
			_modOrder.push_back(i);
		}
		if (_focusFirstRow && !_modOrder.empty()) {
			_focus = _modOrder.front();
			_focusFirstRow = false;
		}
	}

	const int cols = _mods->hasSources ? 6 : 5;
	if (!ImGui::BeginTable("mods", cols,
			ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
				ImGuiTableFlags_SizingFixedFit)) {
		return;
	}
	ImGui::TableSetupScrollFreeze(0, 1);
	ImGui::TableSetupColumn(tr("Load"), ImGuiTableColumnFlags_DefaultSort, ui::S(60));
	ImGui::TableSetupColumn(tr("Mod"), ImGuiTableColumnFlags_WidthStretch);
	ImGui::TableSetupColumn(tr("Scripts"), ImGuiTableColumnFlags_PreferSortDescending, ui::S(70));
	ImGui::TableSetupColumn(tr("Instances"), ImGuiTableColumnFlags_PreferSortDescending, ui::S(80));
	ImGui::TableSetupColumn(tr("Running"), ImGuiTableColumnFlags_PreferSortDescending, ui::S(70));
	if (_mods->hasSources) {
		ImGui::TableSetupColumn(tr("Provides"), ImGuiTableColumnFlags_PreferSortDescending, ui::S(75));
	}
	ImGui::TableHeadersRow();

	if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs(); specs && (specs->SpecsDirty || changed)) {
		if (specs->SpecsCount > 0) {
			const auto& sp = specs->Specs[0];
			const bool  asc = sp.SortDirection == ImGuiSortDirection_Ascending;
			auto        key = [&](const mods::ModRow& r) -> long long {
                switch (sp.ColumnIndex) {
                case 0: return r.kind == mods::Kind::kPlugin ? r.index : r.kind == mods::Kind::kMedium ? 500 + r.index : r.kind == mods::Kind::kLight ? 1000 + r.index : 100000 + static_cast<int>(r.kind);
                case 2: return static_cast<long long>(r.scriptCount);
                case 3: return static_cast<long long>(r.instanceCount);
                case 4: return static_cast<long long>(r.threadCount);
                case 5: return static_cast<long long>(r.providedInSave);
                default: return 0;
                }
			};
			std::stable_sort(_modOrder.begin(), _modOrder.end(), [&](std::size_t a, std::size_t b) {
				if (sp.ColumnIndex == 1) {
					const auto x = Lower(rows[a].name), y = Lower(rows[b].name);
					return asc ? x < y : x > y;
				}
				const auto x = key(rows[a]), y = key(rows[b]);
				return asc ? x < y : x > y;
			});
		}
		specs->SpecsDirty = false;
	}

	ImGuiListClipper clip;
	clip.Begin(static_cast<int>(_modOrder.size()));
	while (clip.Step()) {
		for (int n = clip.DisplayStart; n < clip.DisplayEnd; ++n) {
			const auto  idx = _modOrder[n];
			const auto& r = rows[idx];
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::PushID(static_cast<int>(idx));
			std::string load = r.kind == mods::Kind::kPlugin ? Fmt("%02X", r.index) : r.kind == mods::Kind::kLight ? Fmt("FE:%03X", r.index)
							 : r.kind == mods::Kind::kMedium ? Fmt("FD:%02X", r.index) : "";
			const bool  sel = _focus && *_focus == idx;
			if (ImGui::Selectable(load.empty() ? "--" : load.c_str(), sel, ImGuiSelectableFlags_SpanAllColumns)) {
				_focus = idx;
			}
			tips::Tip(tr("Click to see this mod's scripts and what they are doing."));
			ImGui::TableSetColumnIndex(1);
			const bool notLoaded = sf() && std::any_of(_missing.begin(), _missing.end(), [&](const MissingMod& m) { return m.plugin == r.name; });
			if (r.kind != mods::Kind::kPlugin && r.kind != mods::Kind::kLight && r.kind != mods::Kind::kMedium) {
				TextColored(theme::Dim(), r.name);
			} else if (notLoaded) {
				TextColored(theme::Warn(), r.name + tr("  (not loaded)"));
			} else {
				ImGui::TextUnformatted(r.name.c_str());
			}
			ImGui::TableSetColumnIndex(2);
			ImGui::Text(tr("%zu"), r.scriptCount);
			ImGui::TableSetColumnIndex(3);
			ImGui::Text(tr("%zu"), r.instanceCount);
			ImGui::TableSetColumnIndex(4);
			if (r.threadCount >= 20) {
				TextColored(theme::Warn(), std::to_string(r.threadCount));
			} else {
				ImGui::Text(tr("%zu"), r.threadCount);
			}
			if (_mods->hasSources) {
				ImGui::TableSetColumnIndex(5);
				if (r.shipped.size() > r.providedInSave) {
					ImGui::Text(tr("%zu"), r.providedInSave);
					ImGui::SameLine(0, ui::S(2));
					ImGui::TextDisabled(tr("of %zu"), r.shipped.size());
					tips::Tipf(tr("%zu of the %zu scripts this mod ships are in this save."), r.providedInSave, r.shipped.size());
				} else {
					ImGui::Text(tr("%zu"), r.providedInSave);
				}
			}
			ImGui::PopID();
		}
	}
	ImGui::EndTable();
}

void App::killThreads(const std::set<ThreadID>& a_threads, const std::set<EID>& a_instances, const std::string& a_what, bool a_terminateOnly)
{
	if (a_terminateOnly) {
		confirm(tr("Terminate ") + a_what,
			Fmt(tr("Terminate %zu running thread(s) of %s?\n\nTheir code is replaced with no-ops, so each one ends the moment the game resumes it. "
				"The scripts stay attached and can start again on their next event."),
				a_threads.size(), a_what.c_str()),
			[this, a_threads, a_what] { markChanged(Fmt(tr("Terminated %zu threads of %s"), ops::TerminateThreads(*_save->papyrus(), a_threads), a_what.c_str())); });
		return;
	}
	if (a_instances.empty()) {
		confirm(tr("Stop ") + a_what,
			Fmt(tr("Stop %s?\n\n- delete %zu running thread(s) with their suspended stacks and queued calls\n\n"
				"The script instances and their data (settings, properties other scripts point at) are kept, so this is the safe "
				"choice for a mod you keep installed, e.g. a stuck MCM registration. The script can run again on its next event.\n"
				"Write the result with File > Save As."),
				a_what.c_str(), a_threads.size()),
			[this, a_threads, a_what] {
				const auto t = ops::DeleteThreadsFully(*_save->papyrus(), a_threads);
				markChanged(Fmt(tr("Stopped %s: %zu threads deleted"), a_what.c_str(), t));
				_report = std::make_unique<ops::Report>(ops::Analyze(*_save, _report ? &_report->damaged : nullptr));
			});
		return;
	}
	// spawned objects: their instances are deleted together with the object itself
	std::set<std::uint32_t> forms;
	for (auto id : a_instances) {
		if (sf()) {
			break;  // (Starfield: created objects are not deleted, what that does to its created-ID section is not known)
		}
		if (const auto* i = _save->papyrus()->findInstance(id); i && i->refID.type() == RefID::Type::kCreated) {
			forms.insert(i->refID.data);
		}
	}
	confirm(tr("Kill ") + a_what,
		Fmt(tr("Kill %s?\n\n- delete %zu running thread(s) with their suspended stacks and queued calls\n- delete %zu script instance(s)%s\n\n"
			"Objects that come from a plugin get a fresh copy of their script (default property values) the next time the game loads "
			"the save. Write the result with File > Save As."),
			a_what.c_str(), a_threads.size(), a_instances.size(),
			forms.empty() ? "" : Fmt(tr("\n- delete %zu spawned object(s) they sit on"), forms.size()).c_str()),
		[this, a_threads, a_instances, forms, a_what] {
			auto&      p = *_save->papyrus();
			const auto t = ops::DeleteThreadsFully(p, a_threads);
			const auto i = ops::DeleteInstances(p, a_instances);
			const auto f = ops::DeleteChangeForms(*_save, forms);
			markChanged(Fmt(tr("Killed %s: %zu threads, %zu instances, %zu spawned objects"), a_what.c_str(), t, i, f));
			_report = std::make_unique<ops::Report>(ops::Analyze(*_save, _report ? &_report->damaged : nullptr));
		});
}

void App::detailMod(std::uint64_t k)
{
	ensureMods();
	if (k >= _mods->rows.size()) {
		return;
	}
	const auto& r = _mods->rows[k];
	ImGui::TextUnformatted(r.name.c_str());
	ImGui::TextDisabled("%s%s", KindLabel(r.kind),
		r.kind == mods::Kind::kPlugin  ? Fmt(tr(", load index %02X"), r.index).c_str()
		: r.kind == mods::Kind::kLight ? Fmt(tr(", FE:%03X"), r.index).c_str()
		: r.kind == mods::Kind::kMedium ? Fmt(tr(", FD:%02X"), r.index).c_str()
										: "");
	if (!_sources->empty() && (r.kind == mods::Kind::kPlugin || r.kind == mods::Kind::kLight)) {
		auto it = _sources->pluginFolder.find(Lower(r.name));
		if (it != _sources->pluginFolder.end()) {
			ImGui::TextDisabled(tr("installed in mod folder: %s"), it->second.c_str());
		}
	}
	ImGui::Text(tr("%zu scripts on its objects  |  %zu instances  |  %zu running threads"), r.scriptCount, r.instanceCount, r.threadCount);

	std::set<ThreadID> allThreads;
	std::set<EID>      allInst, everyInst;
	for (const auto& [key, s] : r.scripts) {
		allThreads.insert(s.threads.begin(), s.threads.end());
		everyInst.insert(s.instances.begin(), s.instances.end());
		if (!s.engineType) {
			allInst.insert(s.instances.begin(), s.instances.end());
		}
	}
	ImGui::BeginDisabled(allThreads.empty());
	if (ImGui::Button(Fmt(tr("Terminate all its running scripts (%zu)"), allThreads.size()).c_str())) {
		killThreads(allThreads, {}, tr("all scripts of ") + r.name, true);
	}
	ImGui::EndDisabled();
	tips::Tip(tr("End every running script of this mod. They stop the moment the game resumes them; scripts and data stay."));
	ImGui::SameLine();
	ImGui::BeginDisabled(allThreads.empty());
	if (ImGui::Button(Fmt(tr("Stop all (%zu)"), allThreads.size()).c_str())) {
		killThreads(allThreads, {}, tr("all running scripts of ") + r.name, false);
	}
	ImGui::EndDisabled();
	tips::Tip(tr("Delete this mod's running threads and their queued calls, keeping its scripts and data. Safe for a mod you keep."));
	ImGui::SameLine();
	ImGui::BeginDisabled(allThreads.empty() && allInst.empty());
	if (ImGui::Button(Fmt(tr("Kill all its scripts (%zu)"), allInst.size()).c_str())) {
		killThreads(allThreads, allInst, tr("all scripts of ") + r.name, false);
	}
	ImGui::EndDisabled();
	tips::Tip(tr("Deletes its running threads and the instances of its own scripts.\nThe game's engine bindings (Form, Quest, ReferenceAlias, ...) are left alone."));
	ImGui::BeginDisabled(allThreads.empty() && everyInst.empty());
	if (ImGui::Button(Fmt(tr("Kill all instances (%zu)"), everyInst.size()).c_str())) {
		killThreads(allThreads, everyInst, tr("every script instance on ") + r.name + tr("'s objects (engine bindings included)"), false);
	}
	ImGui::EndDisabled();
	tips::Tip(tr("Deletes its running threads and EVERY script instance on its objects, including the game's\n"
						  "engine bindings (Form, Quest, ReferenceAlias, ...). The game recreates the bindings of plugin\n"
						  "objects on the next load with default values; spawned objects they sit on are deleted."));
	ImGui::SameLine();
	if (ImGui::Button(tr("Report..."))) {
		_reportOpen = true;
	}
	tips::Tip(tr("Write a report: every mod with its scripts and instances, and the anomalies found (text or PDF)."));
	if (r.kind == mods::Kind::kPlugin || r.kind == mods::Kind::kLight || r.kind == mods::Kind::kMedium || r.kind == mods::Kind::kFolder) {
		ImGui::SameLine();
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.18f, 0.18f, 1.0f));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.70f, 0.24f, 0.24f, 1.0f));
		if (ImGui::Button(tr("Remove mod from save..."))) {
			_removeMod = r.name;
			_removeOpen = true;
			_removePlan = std::make_unique<modremove::Plan>(modremove::MakePlan(*_save, _removeMod, _sources->empty() ? nullptr : _sources.get(), removeOptions()));
		}
		ImGui::PopStyleColor(2);
		tips::Tip(tr("Safety check first, then removes its scripts, threads, queued calls and the saved state of its forms,\n"
							  "and writes the result to a NEW save file. Your current save is not overwritten."));
	}
	if (r.kind == mods::Kind::kPlugin || r.kind == mods::Kind::kLight || r.kind == mods::Kind::kMedium) {
		// any mod of the save, installed or not (one that is gone also has the button in Mods no longer installed)
		const bool game = placeholder::IsGameFile(*_save, r.name);
		const bool already = placeholder::IsPlaceholder(r.name);
		const bool gone = std::any_of(_missing.begin(), _missing.end(), [&](const MissingMod& m) { return m.plugin == r.name && !m.installed; });
		ImGui::BeginDisabled(game || already);
		if (ImGui::Button(tr("Replace with a placeholder..."))) {
			replaceWithPlaceholder(r.name, !gone);
		}
		ImGui::EndDisabled();
		tips::Tip(game    ? tr("One of the game's own files: the game always loads it.") :
				  already ? tr("This is already an empty placeholder.") :
							tr("The save lists an empty plugin in this mod's place. A mod that is still installed then starts from the beginning, as if "
							   "newly added, without hiding its file first. Everything the save holds from it is lost."));
	}

	ImGui::SeparatorText(tr("Scripts running on this mod's objects"));
	if (r.scripts.empty()) {
		ImGui::TextDisabled("%s", tr("(none)"));
	} else if (ImGui::BeginTable("modscripts", _mods->hasSources ? 5 : 4,
				   ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
					   ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingFixedFit)) {
		// click a header to sort; click again to reverse
		ImGui::TableSetupColumn(tr("Script"), ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_PreferSortAscending, 1.0f, 0);
		ImGui::TableSetupColumn(tr("Instances"), ImGuiTableColumnFlags_PreferSortDescending, ui::S(75), 1);
		ImGui::TableSetupColumn(tr("Running"), ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending, ui::S(65), 2);
		if (_mods->hasSources) {
			ImGui::TableSetupColumn(tr(".pex from"), ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_PreferSortAscending, 0.6f, 3);
		}
		// the four buttons of a row fit whatever language they are in
		float actW = ImGui::GetStyle().ItemSpacing.x * 3 + ui::S(8);
		for (const char* l : { trc("row", "Terminate"), trc("row", "Stop"), trc("row", "Kill"), trc("row", "Show") }) {
			actW += ImGui::CalcTextSize(l).x + ImGui::GetStyle().FramePadding.x * 2;
		}
		ImGui::TableSetupColumn("", ImGuiTableColumnFlags_NoSort, std::max(ui::S(280), actW), 4);
		ImGui::TableHeadersRow();

		std::vector<const mods::ScriptRow*> list;
		for (const auto& [key, s] : r.scripts) {
			list.push_back(&s);
		}
		int  sortCol = -1;
		bool ascending = false;
		if (const ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs(); specs && specs->SpecsCount > 0) {
			sortCol = static_cast<int>(specs->Specs[0].ColumnUserID);
			ascending = specs->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
		}
		auto lessNoCase = [](const std::string& a, const std::string& b) {
			return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
				return std::tolower(static_cast<unsigned char>(x)) < std::tolower(static_cast<unsigned char>(y));
			});
		};
		// returns <0, 0, >0 for the chosen column
		auto cmp = [&](const mods::ScriptRow* a, const mods::ScriptRow* b) -> int {
			switch (sortCol) {
			case 0:
				return lessNoCase(a->script, b->script) ? -1 : (lessNoCase(b->script, a->script) ? 1 : 0);
			case 1:
				return a->instances.size() < b->instances.size() ? -1 : (a->instances.size() > b->instances.size() ? 1 : 0);
			case 2:
				return a->threads.size() < b->threads.size() ? -1 : (a->threads.size() > b->threads.size() ? 1 : 0);
			case 3:
				return lessNoCase(a->provider, b->provider) ? -1 : (lessNoCase(b->provider, a->provider) ? 1 : 0);
			default:
				return 0;
			}
		};
		std::stable_sort(list.begin(), list.end(), [&](const mods::ScriptRow* a, const mods::ScriptRow* b) {
			if (a->engineType != b->engineType) {
				return b->engineType;  // engine-type bindings always last
			}
			if (const int c = cmp(a, b); c != 0) {
				return ascending ? c < 0 : c > 0;
			}
			// unsorted / ties: busiest first, then by name
			if (a->threads.size() != b->threads.size()) {
				return a->threads.size() > b->threads.size();
			}
			if (a->instances.size() != b->instances.size()) {
				return a->instances.size() > b->instances.size();
			}
			return lessNoCase(a->script, b->script);
		});
		for (const auto* s : list) {
			ImGui::TableNextRow();
			ImGui::PushID(s);
			ImGui::TableSetColumnIndex(0);
			if (s->engineType) {
				TextColored(theme::Dim(), s->script + tr("  (engine type)"));
				tips::Tipf(tr("Not a mod script: this is the game's own link between a %s and Papyrus.\nIt is left alone by Kill."), s->script.c_str());
			} else {
				ImGui::TextUnformatted((_sources->isGameScript(s->script) ? "* " + s->script : s->script).c_str());  // (* the game's own)
				scriptItem(s->script);
			}
			ImGui::TableSetColumnIndex(1);
			ImGui::Text(tr("%zu"), s->instances.size());
			ImGui::TableSetColumnIndex(2);
			if (s->threads.size() >= 20) {
				TextColored(theme::Warn(), std::to_string(s->threads.size()));
			} else {
				ImGui::Text(tr("%zu"), s->threads.size());
			}
			int col = 3;
			if (_mods->hasSources) {
				ImGui::TableSetColumnIndex(col++);
				ImGui::TextUnformatted(s->provider.empty() ? "?" : s->provider.c_str());
			}
			ImGui::TableSetColumnIndex(col);
			ImGui::BeginDisabled(s->threads.empty());
			if (ImGui::SmallButton(trc("row", "Terminate"))) {
				killThreads(s->threads, {}, s->script + tr(" on ") + r.name, true);
			}
			ImGui::EndDisabled();
			tips::Tip(tr("Terminate: its running threads end the moment the game resumes them."));
			ImGui::SameLine();
			ImGui::BeginDisabled(s->threads.empty());
			if (ImGui::SmallButton(trc("row", "Stop"))) {
				killThreads(s->threads, {}, s->script + tr(" on ") + r.name, false);
			}
			ImGui::EndDisabled();
			tips::Tip(tr("Stop: delete its running threads and their queued calls; keep the script and its data.\nSafe for a mod you keep (e.g. a stuck MCM)."));
			ImGui::SameLine();
			ImGui::BeginDisabled(s->engineType && s->threads.empty());
			if (ImGui::SmallButton(trc("row", "Kill"))) {
				killThreads(s->threads, s->engineType ? std::set<EID>{} : s->instances, s->script + tr(" on ") + r.name, false);
			}
			ImGui::EndDisabled();
			tips::Tip(tr("Delete its running threads and its instances (for engine types, only the threads). For a mod you are removing."));
			ImGui::SameLine();
			if (ImGui::SmallButton(trc("row", "Show"))) {
				_cat = s->threads.empty() ? Cat::kInstances : Cat::kThreads;
				std::snprintf(_filter, sizeof(_filter), "%s", s->script.c_str());
				_rowsDirty = true;
				_selected.clear();
				_focus.reset();
				ImGui::PopID();
				ImGui::EndTable();
				return;
			}
			tips::Tip(tr("List its threads (or instances) in the main list."));
			ImGui::PopID();
		}
		ImGui::EndTable();
	}

	if (_mods->hasSources) {
		ImGui::SeparatorText(Fmt(tr("Scripts this mod provides (.pex) that are in the save (%zu)"), r.provided.size()).c_str());
		if (r.provided.empty()) {
			ImGui::TextDisabled("%s", tr("(none)"));
		} else if (ImGui::BeginTable("provided", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit)) {
			ImGui::TableSetupColumn(tr("Script"), ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn(tr("Instances (all mods)"), 0, ui::S(140));
			ImGui::TableSetupColumn(tr("Running (all mods)"), 0, ui::S(130));
			ImGui::TableSetupColumn("", 0, ui::S(140));
			ImGui::TableHeadersRow();
			for (const auto& name : r.provided) {
				const auto it = _scriptTotals.find(Lower(name));
				const auto inst = it == _scriptTotals.end() ? 0 : it->second.first;
				const auto thr = it == _scriptTotals.end() ? 0 : it->second.second;
				ImGui::TableNextRow();
				ImGui::PushID(name.c_str());
				ImGui::TableSetColumnIndex(0);
				ImGui::TextUnformatted(name.c_str());
				scriptItem(name);
				if (const auto* prov = _sources->providers(name); prov && prov->size() > 1) {
					ImGui::SameLine();
					std::string others;
					for (const auto& x : *prov) {
						others += (others.empty() ? "" : ", ") + x.mod;
					}
					TextColored(theme::Dim(), tr("(also in: ") + others + ")");
				}
				ImGui::TableSetColumnIndex(1);
				ImGui::Text(tr("%zu"), inst);
				ImGui::TableSetColumnIndex(2);
				ImGui::Text(tr("%zu"), thr);
				ImGui::TableSetColumnIndex(3);
				ImGui::BeginDisabled(inst == 0 && thr == 0);
				if (ImGui::SmallButton(tr("Kill everywhere"))) {
					const std::string n = name;
					confirm(tr("Kill ") + n + tr(" everywhere"),
						tr("Remove every thread, suspended stack, queued call and instance of '") + n + tr("' in the whole save, plus the spawned objects they sit on?"),
						[this, n] {
							auto x = ops::PurgeScript(*_save, n, true);
							markChanged(Fmt(tr("Killed %s everywhere: %zu threads, %zu instances, %zu spawned objects"), n.c_str(), x.threads, x.instances, x.forms) +
										keptNote(x.kept));
							_report = std::make_unique<ops::Report>(ops::Analyze(*_save, _report ? &_report->damaged : nullptr));
						});
				}
				ImGui::EndDisabled();
				tips::Tip(tr("Remove every thread, queued call and instance of this script in the whole save, plus the spawned objects they sit on."));
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		// scripts it ships that the save does not mention at all
		std::vector<std::string> idle;
		for (const auto& n : r.shipped) {
			if (!r.provided.contains(n) && !r.scripts.contains(Lower(n))) {
				bool inSave = false;
				for (const auto& pv : r.provided) {
					inSave = inSave || Lower(pv) == Lower(n);
				}
				if (!inSave) {
					idle.push_back(n);
				}
			}
		}
		ImGui::SeparatorText(Fmt(tr("Other scripts this mod ships, not in this save (%zu)"), idle.size()).c_str());
		if (idle.empty()) {
			ImGui::TextDisabled("%s", tr("(none)"));
		} else {
			ImGui::TextDisabled("%s", tr("Not running and with no saved data, e.g. magic effect scripts that only exist while the effect is active.\n"
								"Double-click one to view it."));
			for (const auto& n : idle) {
				ImGui::BulletText("%s", n.c_str());
				scriptItem(n);
			}
		}
	}
	if ((r.kind == mods::Kind::kPlugin || r.kind == mods::Kind::kLight) && !sf()) {
		drawModCharged(r.name);
	}
}

// ==========================================================================================
// remove mod from save
// ==========================================================================================

void App::drawRemoveModModal()
{
	if (_removeOpen) {
		ImGui::OpenPopup(trId("Remove mod from save"));
		_removeOpen = false;
	}
	ImGui::SetNextWindowSize(ImVec2(ui::S(820), ui::S(620)), ImGuiCond_Appearing);
	if (!ImGui::BeginPopupModal(trId("Remove mod from save"))) {
		return;
	}
	if (!_removePlan || !_save) {
		ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
		return;
	}
	const auto& plan = *_removePlan;
	bool        replan = false;
	if (!sf()) {  // (Starfield: no mods scan, and created objects are never deleted)
		replan |= ImGui::Checkbox(tr("Also remove its scripts from other mods' objects (scripts only this mod provides)"), &_removeOpt.otherObjects);
		tips::Tip(tr("Also remove this mod's scripts where they are attached to objects of other mods (only scripts nothing else provides)."));
		replan |= ImGui::Checkbox(tr("Delete spawned objects that only carried its scripts"), &_removeOpt.spawnedObjects);
		tips::Tip(tr("Delete in-game-created objects whose only purpose was to carry this mod's scripts."));
	}
	if (replan) {
		_removePlan = std::make_unique<modremove::Plan>(modremove::MakePlan(*_save, _removeMod, _sources->empty() ? nullptr : _sources.get(), removeOptions()));
		ImGui::EndPopup();
		return;
	}
	if (_sources->empty() && !sf()) {
		TextColored(theme::Warn(), tr("Tip: use \"Find script sources (.pex)...\" first, so masters, DLLs and its scripts on other objects are checked."));
	}
	ImGui::Separator();
	ImGui::BeginChild("plan", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() * 2.2f), ImGuiChildFlags_None);
	if (!plan.blockers.empty()) {
		for (const auto& b : plan.blockers) {
			ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::Bad()));
			ImGui::TextWrapped(tr("CANNOT REMOVE: %s"), b.c_str());
			ImGui::PopStyleColor();
		}
		ImGui::Spacing();
	}
	ImGui::TextWrapped("%s", plan.summary().c_str());
	ImGui::EndChild();
	ImGui::Separator();

	auto target = _path;
	{
		auto modStem = std::filesystem::path(platform::FromUtf8(_removeMod)).stem().u8string();
		for (auto& ch : modStem) {
			if (ch == u8'[' || ch == u8']' || ch == u8' ') {
				ch = u8'_';
			}
		}
		target = EditedSaveName(_path, "without" + std::string(modStem.begin(), modStem.end()));
	}
	ImGui::TextDisabled(tr("New file: %s"), platform::ToUtf8(target.filename()).c_str());
	ImGui::BeginDisabled(!plan.canApply());
	if (ImGui::Button(tr("Remove and write new save"), ImVec2(ui::S(240), 0))) {
		const auto res = modremove::Apply(*_save, plan);
		const auto what = _removeMod;
		_removePlan.reset();
		ImGui::CloseCurrentPopup();
		markEdited(tr("Removed ") + what);
		_modsDirty = true;
		doSave(target);
		_report = std::make_unique<ops::Report>(ops::Analyze(*_save, _report ? &_report->damaged : nullptr));
		if (_error.empty()) {
			_status = tr("Removed ") + what + " (" + res.text() + tr(") and wrote ") + platform::ToUtf8(target.filename());
		}
	}
	ImGui::EndDisabled();
	tips::Tip(tr("Apply the plan and write a NEW save file (named below). Your current save is not overwritten."));
	ImGui::SameLine();
	if (ImGui::Button(tr("Cancel"), ImVec2(ui::S(120), 0))) {
		_removePlan.reset();
		ImGui::CloseCurrentPopup();
	}
	tips::Tip(tr("Close this without changing anything."));
	ImGui::EndPopup();
}

void App::fixMcmJam()
{
	if (!_save) {
		return;
	}
	const auto dry = ops::FixMcmJam(*_save->papyrus(), true);
	if (!dry.threads && !dry.stacks && !dry.messages && !dry.stateReset) {
		_status = tr("No SkyUI MCM registration work is in progress in this save; nothing to fix.");
		return;
	}
	confirm(tr("Fix SkyUI MCM registration jam"),
		Fmt(tr("The save was made while SkyUI was registering MCM menus. This removes the stuck registration work:\n\n"
			"- %zu thread(s) registering a menu or running inside SKI_ConfigManager\n"
			"- %zu suspended RegisterMod call(s) and %zu queued call(s)\n"
			"%s"
			"\nThe %zu menus that are already registered stay registered. Every MCM keeps its settings. On the next load SkyUI "
			"announces itself again and the remaining menus register normally (give it a minute in game, unpaused, before "
			"opening the MCM or saving).\n\nWrite the result with File > Save As."),
			dry.threads, dry.stacks, dry.messages,
			dry.stateReset ? tr("- SKI_ConfigManager was saved in its BUSY state; it is set back to normal\n") : "", dry.registered),
		[this] {
			const auto r = ops::FixMcmJam(*_save->papyrus());
			markEdited(tr("Fixed MCM jam: ") + r.text());
		});
}

bool App::drawBackgroundProgress(float a_width)
{
	// what the lists and checks wait for: opening, the mods scan, the analysis after it, the plugin names (each its own bar)
	bool any = false;
	for (const auto& j : runningJobs()) {
		if (j.name.rfind(tr("Opening "), 0) == 0 || j.name == tr("Scanning your mods") || j.name == tr("Working out the results for your mods") ||
			j.name == tr("Reading plugin names")) {
			drawJobProgress(j, a_width, true);
			any = true;
		}
	}
	return any;
}

// The start page logo: RESAVER ++ in red, under a scanner light that sweeps back and forth along a red
// line, leaving a fading trail (the light bar of an old TV robot car).
void App::drawLogo()
{
	const char* text = "RESAVER ++";
	ImFont*     font = titleFont ? titleFont : ImGui::GetFont();
	const float size = titleFont ? titleFont->FontSize : ImGui::GetFontSize() * 4.0f;
	const auto  ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
	const float avail = ImGui::GetContentRegionAvail().x;
	const auto  origin = ImGui::GetCursorScreenPos();
	const float top = origin.y + std::max(ui::S(40), ImGui::GetContentRegionAvail().y * 0.12f);
	const float x0 = origin.x + (avail - ts.x) * 0.5f;
	auto*       dl = ImGui::GetWindowDrawList();

	// the scanner: a red line a little wider than the logo, a light going back and forth on it
	const float lineY = top;
	const float lx0 = x0 - ts.x * 0.05f, lx1 = x0 + ts.x * 1.05f;
	dl->AddLine(ImVec2(lx0, lineY), ImVec2(lx1, lineY), IM_COL32(90, 0, 0, 255), ui::S(6));
	dl->AddLine(ImVec2(lx0, lineY), ImVec2(lx1, lineY), IM_COL32(150, 10, 10, 255), ui::S(2));
	const double t = ImGui::GetTime();
	auto         at = [&](double a_t) {
        // smooth back and forth, a little slower at the ends like the real thing
        const double p = 0.5 - 0.5 * std::cos(a_t * 2.4);
        return lx0 + static_cast<float>(p) * (lx1 - lx0);
	};
	const float r = ui::S(7);
	constexpr int kTrail = 60;  // the trail: earlier positions, fading, close enough together to read as a streak
	for (int k = kTrail; k >= 1; --k) {
		const float x = at(t - k * 0.006);
		const float f = 1.0f - static_cast<float>(k) / (kTrail + 1);
		dl->AddCircleFilled(ImVec2(x, lineY), r * (0.45f + 0.5f * f), IM_COL32(230, 0, 0, static_cast<int>(70.0f * f * f)));
	}
	const float x = at(t);
	dl->AddCircleFilled(ImVec2(x, lineY), r * 3.2f, IM_COL32(255, 0, 0, 35));
	dl->AddCircleFilled(ImVec2(x, lineY), r * 2.0f, IM_COL32(255, 20, 20, 80));
	dl->AddCircleFilled(ImVec2(x, lineY), r, IM_COL32(255, 40, 30, 255));
	dl->AddCircleFilled(ImVec2(x, lineY), r * 0.45f, IM_COL32(255, 200, 180, 255));

	// the words, with a soft red glow behind them
	const float ty = lineY + ui::S(16);
	for (int g = 3; g >= 1; --g) {
		const float o = g * 2.0f;
		const auto  col = IM_COL32(255, 0, 0, 22);
		for (const auto& d : { ImVec2(-o, 0), ImVec2(o, 0), ImVec2(0, -o), ImVec2(0, o) }) {
			dl->AddText(font, size, ImVec2(x0 + d.x, ty + d.y), col, text);
		}
	}
	dl->AddText(font, size, ImVec2(x0, ty), IM_COL32(215, 18, 18, 255), text);

	ImGui::SetCursorScreenPos(ImVec2(origin.x, ty + ts.y + ui::S(18)));
	ImGui::Dummy(ImVec2(0, 0));
}
