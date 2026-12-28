// Fallout New Vegas saves: Edit player and the .nvse co-save (core/FNVTools.h, core/CosaveNVSE.h).
#include "App.h"
#include "Ui.h"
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
		ImGui::SameLine(ui::S(140));
		ImGui::TextUnformatted(text::ToUtf8(_save->header.playerName).c_str());
		ImGui::TextUnformatted(tr("Karma"));
		ImGui::SameLine(ui::S(140));
		ImGui::TextUnformatted(text::ToUtf8(_save->header.fnvKarma).c_str());
		ImGui::TextUnformatted(tr("Level"));
		ImGui::SameLine(ui::S(140));
		if (!P.hasLevel) {
			ImGui::TextDisabled(tr("%u (this save keeps the game's starting level: it can be changed once the character has levelled up)"),
				static_cast<unsigned>(_save->header.playerLevel));
		} else {
			ImGui::SetNextItemWidth(ui::S(150));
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
		ImGui::SameLine(ui::S(140));
		ImGui::SetNextItemWidth(ui::S(150));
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
		ImGui::SameLine(ui::S(140));
		if (!P.hasCaps) {
			ImGui::TextDisabled("%s", tr("The player carries no caps in this save, so there is no caps entry to change."));
		} else {
			ImGui::SetNextItemWidth(ui::S(150));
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
				ImGui::SetNextItemWidth(ui::S(120));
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
				ImGui::SetNextItemWidth(ui::S(120));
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

	// a form ID typed in hex, if it belongs to a plugin of the save (or the game)
	auto parseForm = [this](const char* a_text, std::uint32_t& a_out) -> bool {
		char* end = nullptr;
		const auto v = std::strtoul(a_text, &end, 16);
		if (!a_text[0] || (end && *end) || v == 0 || v > 0xFFFFFFFFul) {
			return false;
		}
		a_out = static_cast<std::uint32_t>(v);
		const auto pl = _save->pluginOf(a_out);
		return !pl.empty() && pl != "?" && (a_out >> 24) != 0xFF;
	};

	if (ImGui::CollapsingHeader(Fmt(tr("Perks (%zu)###perks"), P.perks.size()).c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
		ImGui::TextWrapped("%s", tr("Change a perk's rank, take a perk off, or add one by its form ID (FNVEdit, or the console's help "
						   "command). A perk taken off keeps any ability it gave: remove that in Active effects below."));
		if (ImGui::BeginTable("perks", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
			for (const auto& [id, rank] : P.perks) {
				ImGui::PushID(static_cast<int>(id));
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(formText(id).c_str());
				ImGui::TableNextColumn();
				auto& e = _fnvPerkEdit.try_emplace(id, rank).first->second;
				ImGui::SetNextItemWidth(ui::S(110));
				ImGui::InputInt("##rank", &e, 1, 1);
				e = std::clamp(e, 1, 255);
				ImGui::TableNextColumn();
				ImGui::BeginDisabled(e == rank);
				if (ImGui::SmallButton(tr("Set rank"))) {
					done(fnv::SetPerkRank(*_save, id, e), Fmt(tr("Perk %08X set to rank %d"), id, e));
					_fnvPerkEdit.clear();
				}
				ImGui::EndDisabled();
				ImGui::TableNextColumn();
				if (ImGui::SmallButton(tr("Remove"))) {
					done(fnv::SetPerkRank(*_save, id, 0), Fmt(tr("Perk %08X removed"), id));
					_fnvPerkEdit.clear();
				}
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		if (P.perks.empty()) {
			ImGui::TextDisabled("%s", tr("no perks yet"));
		}
		ImGui::TextUnformatted(tr("Add a perk:"));
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ui::S(120));
		ImGui::InputTextWithHint("##addperk", tr("form ID"), _fnvAddPerk, sizeof(_fnvAddPerk), ImGuiInputTextFlags_CharsHexadecimal);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ui::S(110));
		ImGui::InputInt(tr("rank##addperk"), &_fnvAddPerkRank, 1, 1);
		_fnvAddPerkRank = std::clamp(_fnvAddPerkRank, 1, 255);
		ImGui::SameLine();
		std::uint32_t newPerk = 0;
		const bool    perkOk = parseForm(_fnvAddPerk, newPerk);
		ImGui::BeginDisabled(!perkOk);
		if (ImGui::SmallButton(tr("Add##perk"))) {
			done(fnv::AddPerk(*_save, newPerk, _fnvAddPerkRank), Fmt(tr("Perk %08X added at rank %d"), newPerk, _fnvAddPerkRank));
			_fnvAddPerk[0] = 0;
			_fnvPerkEdit.clear();
		}
		ImGui::EndDisabled();
		if (_fnvAddPerk[0] && !perkOk) {
			ImGui::SameLine();
			TextColored(theme::Caution(), tr("not a form ID of a plugin in this save"));
		}
		tips::Tip(tr("The perk's form ID in your load order, 8 hex digits (the first two are the plugin's place in the load order). The save "
					 "only stores the perk; make sure it really is a perk (PERK record), or the game ignores it."));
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
		ImGui::TextWrapped("%s", tr("Each item's count is how many more (or fewer) the player has than the base record gives. Change it, "
						   "remove the item, or add a new one by its form ID (a plain item, as the game adds one)."));
		if (ImGui::BeginTable("inv", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY, ImVec2(0, ui::S(320)))) {
			for (const auto& [id, n] : P.items) {
				if (id == 0xF) {
					continue;  // caps: Character above
				}
				ImGui::PushID(static_cast<int>(id));
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(formText(id).c_str());
				ImGui::TableNextColumn();
				auto& e = _fnvItemEdit.try_emplace(id, n).first->second;
				ImGui::SetNextItemWidth(ui::S(130));
				ImGui::InputInt("##count", &e, 1, 10);
				ImGui::TableNextColumn();
				ImGui::BeginDisabled(e == n || e == 0);
				if (ImGui::SmallButton(tr("Set count"))) {
					done(fnv::SetItemCount(*_save, id, e), Fmt(tr("Item %08X count set to %d"), id, e));
					_fnvItemEdit.clear();
				}
				ImGui::EndDisabled();
				ImGui::TableNextColumn();
				if (ImGui::SmallButton(tr("Remove"))) {
					done(fnv::SetItemCount(*_save, id, 0), Fmt(tr("Item %08X removed"), id));
					_fnvItemEdit.clear();
				}
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		ImGui::TextUnformatted(tr("Add an item:"));
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ui::S(120));
		ImGui::InputTextWithHint("##additem", tr("form ID"), _fnvAddItem, sizeof(_fnvAddItem), ImGuiInputTextFlags_CharsHexadecimal);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ui::S(130));
		ImGui::InputInt(tr("count##additem"), &_fnvAddItemCount, 1, 10);
		_fnvAddItemCount = std::clamp(_fnvAddItemCount, 1, 1000000);
		ImGui::SameLine();
		std::uint32_t newItem = 0;
		const bool    itemOk = parseForm(_fnvAddItem, newItem);
		ImGui::BeginDisabled(!itemOk);
		if (ImGui::SmallButton(tr("Add##item"))) {
			done(fnv::AddItem(*_save, newItem, _fnvAddItemCount), Fmt(tr("Item %08X x%d added"), newItem, _fnvAddItemCount));
			_fnvAddItem[0] = 0;
			_fnvItemEdit.clear();
		}
		ImGui::EndDisabled();
		if (_fnvAddItem[0] && !itemOk) {
			ImGui::SameLine();
			TextColored(theme::Caution(), tr("not a form ID of a plugin in this save"));
		}
		tips::Tip(tr("The item's form ID in your load order, 8 hex digits. Use one of an item (weapon, armor, aid, ammo, misc...): the save does "
					 "not know record types, and the game drops an entry that is not an item."));
	}

	if (_fnvFocusEffects) {
		ImGui::SetNextItemOpen(true);
		ImGui::SetScrollHereY(0.0f);
	}
	if (ImGui::CollapsingHeader(Fmt(tr("Active effects (%zu)###fx"), P.effects.size()).c_str())) {
		_fnvFocusEffects = false;
		ImGui::TextWrapped("%s", tr("The effects on the player right now: abilities from perks and traits, chems, food, radiation, diseases, "
						   "addictions, effects from mods. Tick an effect that should not be there (a mod you removed, an effect stuck on you) "
						   "and remove it. The game adds a perk's or ability's effects again if the perk or ability is still there."));
		if (ImGui::BeginTable("fx", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY, ImVec2(0, ui::S(260)))) {
			ImGui::TableSetupColumn("");
			ImGui::TableSetupColumn(tr("From (magic item)"));
			ImGui::TableSetupColumn(tr("Effect"));
			ImGui::TableSetupColumn(tr("Plugin"));
			ImGui::TableHeadersRow();
			for (std::size_t i = 0; i < P.effects.size(); ++i) {
				const auto& e = P.effects[i];
				ImGui::PushID(static_cast<int>(i));
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				bool on = _fnvEffectPick.contains(i);
				if (ImGui::Checkbox("##pick", &on)) {
					if (on) {
						_fnvEffectPick.insert(i);
					} else {
						_fnvEffectPick.erase(i);
					}
				}
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(e.item ? formText(e.item).c_str() : tr("(none)"));
				ImGui::TableNextColumn();
				ImGui::Text(tr("effect %d of it"), e.index + 1);
				ImGui::TableNextColumn();
				const auto pl = e.item ? _save->pluginOf(e.item) : std::string();
				ImGui::TextUnformatted(pl.c_str());
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		ImGui::BeginDisabled(_fnvEffectPick.empty());
		if (ImGui::Button(Fmt(tr("Remove %zu ticked effect(s)"), _fnvEffectPick.size()).c_str())) {
			std::size_t n = 0;
			const auto  why = fnv::RemoveEffects(*_save, _fnvEffectPick, &n);
			done(why, Fmt(tr("%zu active effect(s) removed from the player"), n));
			_fnvEffectPick.clear();
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::SmallButton(tr("Tick the ones from removed mods"))) {
			_fnvEffectPick.clear();
			for (std::size_t i = 0; i < P.effects.size(); ++i) {
				const auto pl = P.effects[i].item ? _save->pluginOf(P.effects[i].item) : std::string();
				if (P.effects[i].item == 0 || pl.empty() || pl == "?" || missingPlugin(pl)) {
					_fnvEffectPick.insert(i);
				}
			}
		}
		tips::Tip(tr("Ticks every effect whose magic item belongs to a mod that is in the save but no longer in your load order (or to no form "
					 "at all)."));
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
		ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ui::S(30));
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
