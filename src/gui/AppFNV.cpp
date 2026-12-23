// Fallout New Vegas saves: Edit player and the .nvse co-save (core/FNVTools.h, core/CosaveNVSE.h).
#include "App.h"
#include "Platform.h"
#include "Theme.h"
#include "Tips.h"
#include "imgui.h"
#include "core/Text.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>

using namespace ess;

namespace
{
	const char* const kSpecial[7] = { N_("Strength"), N_("Perception"), N_("Endurance"), N_("Charisma"), N_("Intelligence"), N_("Agility"), N_("Luck") };
	// the skills (actor values 32..45; Big Guns is a Fallout 3 skill the game still keeps)
	const char* const kSkills[14] = { N_("Barter"), N_("Big Guns"), N_("Energy Weapons"), N_("Explosives"), N_("Lockpick"), N_("Medicine"),
		N_("Melee Weapons"), N_("Repair"), N_("Science"), N_("Guns"), N_("Sneak"), N_("Speech"), N_("Survival"), N_("Unarmed") };

	std::string Fmt(const char* f, auto... args)
	{
		char buf[1024];
		std::snprintf(buf, sizeof(buf), f, args...);
		return buf;
	}

	void TextColored(std::uint32_t col, const std::string& s)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, col);
		ImGui::TextWrapped("%s", s.c_str());
		ImGui::PopStyleColor();
	}
}

void App::drawPlayerFNV()
{
	prepareWindow("Edit player", ImVec2(0.6f, 0.8f));
	if (!ImGui::Begin(trId("Edit player"), &_showPlayer, ImGuiWindowFlags_NoCollapse)) {
		ImGui::End();
		return;
	}
	maximizeControl("Edit player");
	if (!_pvLoaded) {
		_pvLoaded = true;
		_fnvPlayer = fnv::ReadPlayer(*_save);
		for (int i = 0; i < 7; ++i) {
			_fnvSpecialEdit[i] = _fnvPlayer.special[i];
		}
		_fnvCapsEdit = _fnvPlayer.caps;
		_fnvLevelEdit = std::max(1, _fnvPlayer.hasLevel ? _fnvPlayer.level : static_cast<int>(_save->header.playerLevel));
		std::copy(std::begin(_fnvPlayer.scriptAV), std::end(_fnvPlayer.scriptAV), std::begin(_fnvAVEdit));
	}
	const auto& P = _fnvPlayer;
	if (!P.error.empty()) {
		TextColored(theme::Warn(), tr("Cannot edit the player: ") + P.error);
		ImGui::End();
		return;
	}
	ImGui::NewLine();
	ImGui::TextWrapped("%s", tr("Changes are made in the loaded save; nothing is written until you use File > Save or Save As. Keep the original "
					   "save and test the new one before playing on with it."));
	auto done = [this](const std::string& a_why, const std::string& a_what) {
		if (a_why.empty()) {
			markChanged(a_what);
		} else {
			_error = tr("Could not change the player: ") + a_why;
		}
		_pvLoaded = false;
	};

	if (ImGui::CollapsingHeader(trId("Character"), ImGuiTreeNodeFlags_DefaultOpen)) {
		ImGui::TextUnformatted(tr("Name"));
		ImGui::SameLine(140);
		ImGui::TextUnformatted(text::ToUtf8(_save->header.playerName).c_str());
		ImGui::TextUnformatted(tr("Karma"));
		ImGui::SameLine(140);
		ImGui::TextUnformatted(text::ToUtf8(_save->header.fnvKarma).c_str());
		ImGui::TextUnformatted(tr("Level"));
		ImGui::SameLine(140);
		if (!P.hasLevel) {
			ImGui::TextDisabled(tr("%u (this save keeps the game's starting level: it can be changed once the character has levelled up)"),
				static_cast<unsigned>(_save->header.playerLevel));
		} else {
			ImGui::SetNextItemWidth(150);
			ImGui::InputInt("##level", &_fnvLevelEdit, 1, 10);
			_fnvLevelEdit = std::clamp(_fnvLevelEdit, 1, 32767);
			tips::Tip(tr("The character level. Type a new level, then press Set. The save's header (the load menu) is changed too."));
			ImGui::SameLine();
			ImGui::BeginDisabled(_fnvLevelEdit == P.level);
			if (ImGui::SmallButton(tr("Set##level"))) {
				done(fnv::SetLevel(*_save, _fnvLevelEdit), Fmt(tr("Level set to %d"), _fnvLevelEdit));
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::TextDisabled(tr("now %d"), P.level);
		}
		ImGui::TextUnformatted(tr("Experience"));
		ImGui::SameLine(140);
		ImGui::SetNextItemWidth(150);
		ImGui::InputFloat("##xp", &_fnvAVEdit[24], 100.0f, 1000.0f, "%.0f");
		_fnvAVEdit[24] = std::max(0.0f, _fnvAVEdit[24]);
		tips::Tip(tr("The experience points earned so far. Type a new amount, then press Set."));
		ImGui::SameLine();
		ImGui::BeginDisabled(_fnvAVEdit[24] == P.scriptAV[24]);
		if (ImGui::SmallButton(tr("Set##xp"))) {
			done(fnv::SetScriptAV(*_save, 24, _fnvAVEdit[24]), Fmt(tr("Experience set to %.0f"), _fnvAVEdit[24]));
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::TextDisabled(tr("now %.0f"), P.scriptAV[24]);
		ImGui::TextUnformatted(tr("Caps"));
		ImGui::SameLine(140);
		if (!P.hasCaps) {
			ImGui::TextDisabled("%s", tr("The player carries no caps in this save, so there is no caps entry to change."));
		} else {
			ImGui::SetNextItemWidth(150);
			ImGui::InputInt("##caps", &_fnvCapsEdit, 100, 1000);
			_fnvCapsEdit = std::max(0, _fnvCapsEdit);
			tips::Tip(tr("Type a new amount, then press Set."));
			ImGui::SameLine();
			ImGui::BeginDisabled(_fnvCapsEdit == P.caps);
			if (ImGui::SmallButton(tr("Set##caps"))) {
				done(fnv::SetCaps(*_save, _fnvCapsEdit), Fmt(tr("Caps set to %d"), _fnvCapsEdit));
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::TextDisabled(tr("now %d"), P.caps);
		}
	}

	if (ImGui::CollapsingHeader("S.P.E.C.I.A.L.", ImGuiTreeNodeFlags_DefaultOpen)) {
		if (!P.hasSpecial) {
			ImGui::TextDisabled("%s", tr("This save does not keep the S.P.E.C.I.A.L. yet (it is saved once the character is made at Doc Mitchell's)."));
		} else if (ImGui::BeginTable("special", 4, ImGuiTableFlags_SizingFixedFit)) {
			for (int i = 0; i < 7; ++i) {
				ImGui::PushID(i);
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(tr(kSpecial[i]));
				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(120);
				ImGui::InputInt("##v", &_fnvSpecialEdit[i], 1, 1);
				_fnvSpecialEdit[i] = std::clamp(_fnvSpecialEdit[i], 1, 10);
				ImGui::TableNextColumn();
				ImGui::BeginDisabled(_fnvSpecialEdit[i] == P.special[i]);
				if (ImGui::SmallButton(tr("Set"))) {
					done(fnv::SetSpecial(*_save, i, _fnvSpecialEdit[i]), Fmt(tr("%s set to %d"), tr(kSpecial[i]), _fnvSpecialEdit[i]));
				}
				ImGui::EndDisabled();
				ImGui::TableNextColumn();
				ImGui::TextDisabled(tr("now %d"), P.special[i]);
				ImGui::PopID();
			}
			ImGui::EndTable();
			tips::Tip(tr("The character's base S.P.E.C.I.A.L. (1 to 10), saved with the player's base record. Gear, chems and implants add "
					  "their bonuses on top."));
		}
	}

	if (ImGui::CollapsingHeader(trId("Skill bonuses"))) {
		ImGui::TextWrapped("%s", tr("What scripts and perks have added to each skill (the player's script modifiers, kept in the save). The skill "
						   "points you spent when levelling up are part of the skill's base and are not changed here."));
		if (ImGui::BeginTable("skills", 4, ImGuiTableFlags_SizingFixedFit)) {
			for (int i = 0; i < 14; ++i) {
				const int av = 32 + i;
				ImGui::PushID(av);
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(tr(kSkills[i]));
				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(120);
				ImGui::InputFloat("##v", &_fnvAVEdit[av], 1.0f, 5.0f, "%.0f");
				_fnvAVEdit[av] = std::clamp(_fnvAVEdit[av], -100.0f, 100.0f);
				ImGui::TableNextColumn();
				ImGui::BeginDisabled(_fnvAVEdit[av] == P.scriptAV[av]);
				if (ImGui::SmallButton(tr("Set"))) {
					done(fnv::SetScriptAV(*_save, av, _fnvAVEdit[av]), Fmt(tr("%s bonus set to %.0f"), tr(kSkills[i]), _fnvAVEdit[av]));
				}
				ImGui::EndDisabled();
				ImGui::TableNextColumn();
				ImGui::TextDisabled(tr("now %+.0f"), P.scriptAV[av]);
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
	}

	if (ImGui::CollapsingHeader(Fmt(tr("Perks (%zu)###perks"), P.perks.size()).c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
		for (const auto& [id, rank] : P.perks) {
			ImGui::BulletText("%s  (rank %d)", formText(id).c_str(), rank);
		}
		if (P.perks.empty()) {
			ImGui::TextDisabled("%s", tr("no perks yet"));
		}
	}

	if (ImGui::CollapsingHeader(Fmt(tr("Followers (%zu)###fol"), P.teammates.size()).c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
		ImGui::TextWrapped("%s", tr("The companions following you, as the game keeps them on the player. Find NPCs (Tools) can put a lost one next to you."));
		for (auto id : P.teammates) {
			ImGui::BulletText("%s", formText(id).c_str());
			ImGui::SameLine();
			ImGui::PushID(static_cast<int>(id));
			if (ImGui::SmallButton(tr("go"))) {
				for (const auto& c : _save->changeForms) {
					if (_save->formIDOf(c.refID) == id && (c.typeCode() == fnv::kACHR || c.typeCode() == fnv::kACRE)) {
						select(Cat::kChangeForms, c.refID.data);
						break;
					}
				}
			}
			ImGui::PopID();
		}
		if (P.teammates.empty()) {
			ImGui::TextDisabled("%s", tr("no one is following you in this save"));
		}
	}

	if (ImGui::CollapsingHeader(Fmt(tr("Inventory (%zu)###inv"), P.items.size()).c_str())) {
		ImGui::TextWrapped("%s", tr("Each item's count is how many more (or fewer) the player has than the base record gives."));
		for (const auto& [id, n] : P.items) {
			ImGui::BulletText("%s  x%d", formText(id).c_str(), n);
		}
	}
	ImGui::End();
}

void App::drawCosaveNVSE()
{
	const auto coName = platform::ToUtf8(std::filesystem::path(_path).replace_extension(".nvse").filename());
	if (_save->cosave.empty()) {
		ImGui::TextWrapped(tr("This save has no %s file next to it (%s): nothing to show."), ".nvse", coName.c_str());
		return;
	}
	nvse::Cosave c;
	try {
		c = nvse::Read(_save->cosave);
	} catch (const std::exception& e) {
		TextColored(theme::Bad(), Fmt(tr("%s could not be read: %s"), coName.c_str(), e.what()));
		return;
	}
	if (_nvseFor != _save.get() || _nvseRemove.size() != c.plugins.size()) {
		_nvseFor = _save.get();
		_nvseRemove.assign(c.plugins.size(), 0);
	}
	ImGui::TextWrapped(tr("%s: made by NVSE %u.%u (format %u), %zu plugins keep data in it, %zu bytes."), coName.c_str(), c.nvseVersion, c.nvseMinor,
		c.formatVersion, c.plugins.size(), _save->cosave.size());
	ImGui::TextWrapped("%s", tr("NVSE names each plugin's data only by the range its script functions use (its opcode base), so the plugin is named "
					   "from the GECK wiki's list of ranges. Tick the data of plugins you removed, then press Remove: the save keeps it "
					   "until then, and the original files are only changed when you save."));
	if (ImGui::BeginTable("nvse", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchProp)) {
		ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 30);
		ImGui::TableSetupColumn(tr("Plugin"));
		ImGui::TableSetupColumn(tr("Opcode base"));
		ImGui::TableSetupColumn(tr("Records"));
		ImGui::TableSetupColumn(tr("Size"));
		ImGui::TableHeadersRow();
		for (std::size_t i = 0; i < c.plugins.size(); ++i) {
			const auto& p = c.plugins[i];
			ImGui::PushID(static_cast<int>(i));
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			bool tick = _nvseRemove[i] != 0;
			ImGui::BeginDisabled(p.opcodeBase == 0x1400);
			if (ImGui::Checkbox("##rm", &tick)) {
				_nvseRemove[i] = tick ? 1 : 0;
			}
			ImGui::EndDisabled();
			if (p.opcodeBase == 0x1400) {
				tips::Tip(tr("NVSE's own data (script arrays and strings that mods use): never removed."));
			}
			ImGui::TableNextColumn();
			const auto name = nvse::PluginName(p.opcodeBase);
			ImGui::TextUnformatted(name.empty() ? tr("(a plugin not in the GECK wiki's list)") : name.c_str());
			ImGui::TableNextColumn();
			ImGui::Text("%04X", p.opcodeBase);
			ImGui::TableNextColumn();
			std::string recs;
			for (const auto& ch : p.chunks) {
				recs += (recs.empty() ? "" : ", ") + nvse::TypeText(ch.type);
			}
			ImGui::TextWrapped("%zu: %s", p.chunks.size(), recs.c_str());
			ImGui::TableNextColumn();
			ImGui::Text(tr("%zu bytes"), p.size());
			ImGui::PopID();
		}
		ImGui::EndTable();
	}
	const auto ticked = static_cast<std::size_t>(std::count(_nvseRemove.begin(), _nvseRemove.end(), 1));
	ImGui::BeginDisabled(ticked == 0 || _readOnly);
	if (ImGui::Button(Fmt(tr("Remove the data of %zu plugin(s)"), ticked).c_str())) {
		nvse::Cosave out = c;
		out.plugins.clear();
		for (std::size_t i = 0; i < c.plugins.size(); ++i) {
			if (!_nvseRemove[i]) {
				out.plugins.push_back(c.plugins[i]);
			}
		}
		auto bytes = nvse::Write(out);
		try {
			(void)nvse::Read(bytes);  // reads back
			_save->cosave = std::move(bytes);
			_nvseRemove.assign(out.plugins.size(), 0);
			markChanged(Fmt(tr("Removed the .nvse data of %zu plugin(s)"), ticked));
		} catch (const std::exception& e) {
			_error = std::string(tr("The new .nvse file did not read back, nothing changed: ")) + e.what();
		}
	}
	ImGui::EndDisabled();
}
