// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "Placeholder.h"

#include "ModRemove.h"
#include "Ops.h"
#include "PluginDB.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace ess::placeholder
{
	namespace
	{
		std::string Low(std::string a)
		{
			std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return a;
		}

		void Put16(std::vector<std::uint8_t>& o, std::uint16_t v)
		{
			o.push_back(static_cast<std::uint8_t>(v));
			o.push_back(static_cast<std::uint8_t>(v >> 8));
		}

		void Put32(std::vector<std::uint8_t>& o, std::uint32_t v)
		{
			for (int i = 0; i < 4; ++i) {
				o.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
			}
		}

		void Sub(std::vector<std::uint8_t>& o, const char* a_sig, const std::vector<std::uint8_t>& a_data)
		{
			o.insert(o.end(), a_sig, a_sig + 4);
			Put16(o, static_cast<std::uint16_t>(a_data.size()));
			o.insert(o.end(), a_data.begin(), a_data.end());
		}

		std::vector<std::uint8_t> Z(const std::string& a)
		{
			std::vector<std::uint8_t> d(a.begin(), a.end());
			d.push_back(0);
			return d;
		}

		// a plugin with a header and no records, as the game's own tools write it for each game
		std::vector<std::uint8_t> File(const SaveFile& s, int a_kind, const std::string& a_name, const std::string& a_for)
		{
			const auto ext = Low(a_name.substr(a_name.rfind('.')));
			float         hedr;
			std::uint16_t recordVersion;
			std::uint32_t flags = ext == ".esm" ? 0x1u : 0u;
			const char*   master;
			if (s.isSF()) {
				// Starfield: 0x100 light (small), 0x400 medium; its plugins are masters
				hedr = 0.96f;
				recordVersion = 552;  // as Constellation.esm, one of the game's own files (later ones: 576..582)
				flags |= 0x1u | (a_kind == 1 ? 0x100u : a_kind == 2 ? 0x400u : 0u);
				master = "Starfield.esm";
			} else {
				// Skyrim, Fallout 4: 0x200 light (ESL); a .esl is a light master by its extension
				if (ext == ".esl") {
					flags |= 0x1u | 0x200u;
				} else if (a_kind == 1) {
					flags |= 0x200u;
				}
				if (s.isFNV()) {
					// Fallout New Vegas: FalloutNV.esm's header version; no light plugins in this game
					flags &= 0x1u;
					hedr = 1.34f;
					recordVersion = 15;
					master = "FalloutNV.esm";
				} else if (s.isFO4()) {
					hedr = 1.0f;
					recordVersion = 131;
					master = "Fallout4.esm";
				} else if (s.isLE()) {
					hedr = 0.94f;
					recordVersion = 43;
					master = "Skyrim.esm";
				} else {
					hedr = 1.7f;
					recordVersion = 44;
					master = "Skyrim.esm";
				}
			}
			std::vector<std::uint8_t> subs;
			{
				std::vector<std::uint8_t> d;
				std::uint32_t             hb;
				std::memcpy(&hb, &hedr, 4);
				Put32(d, hb);
				Put32(d, 0);                                    // records
				Put32(d, s.isSF() ? 0xFF001000u : 0x800u);      // next object id
				Sub(subs, "HEDR", d);
			}
			Sub(subs, "CNAM", Z("ReSaver Plus"));
			Sub(subs, "SNAM", Z("Empty placeholder for " + a_for + ", a mod removed from a save. It has no records: it only lets the save load "
			                    "without asking for " + a_for + ". Keep it installed for that save."));
			Sub(subs, "MAST", Z(master));
			if (!s.isSF()) {
				Sub(subs, "DATA", std::vector<std::uint8_t>(8, 0));
			}
			if (!s.isSF() && !s.isFNV()) {
				std::vector<std::uint8_t> one;
				Put32(one, 1);
				Sub(subs, "INTV", one);
			}
			if (s.isSF() || s.isFO4()) {
				Sub(subs, "INCC", std::vector<std::uint8_t>(4, 0));  // interior cells: none
			}
			std::vector<std::uint8_t> out;
			const char*               sig = "TES4";
			out.insert(out.end(), sig, sig + 4);
			Put32(out, static_cast<std::uint32_t>(subs.size()));
			Put32(out, flags);
			Put32(out, 0);  // form id
			Put32(out, 0);  // version control
			Put16(out, recordVersion);
			Put16(out, 0);
			out.insert(out.end(), subs.begin(), subs.end());
			return out;
		}
	}

	std::string NameFor(const std::string& a_plugin, int a_number)
	{
		const auto dot = a_plugin.rfind('.');
		const auto stem = dot == std::string::npos ? a_plugin : a_plugin.substr(0, dot);
		const auto ext = dot == std::string::npos ? std::string(".esp") : a_plugin.substr(dot);
		return stem + (a_number > 1 ? " (placeholder " + std::to_string(a_number) + ")" : " (placeholder)") + ext;
	}

	bool IsPlaceholder(const std::string& a_plugin)
	{
		auto low = Low(a_plugin);
		if (!low.ends_with(".esm") && !low.ends_with(".esp") && !low.ends_with(".esl")) {
			return false;
		}
		low.resize(low.size() - 4);
		if (low.ends_with(" (placeholder)")) {
			return true;
		}
		const std::string mark = " (placeholder ";
		const auto        at = low.rfind(mark);
		if (at == std::string::npos || !low.ends_with(")")) {
			return false;
		}
		const auto number = low.substr(at + mark.size(), low.size() - at - mark.size() - 1);
		return !number.empty() && std::all_of(number.begin(), number.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
	}

	bool IsGameFile(const SaveFile& s, const std::string& a_plugin)
	{
		const auto low = Low(a_plugin);
		return s.isSF() ? IsStarfieldBaseFile(low) : modremove::IsBaseGamePluginName(low);
	}

	Made Make(SaveFile& s, const std::string& a_plugin, bool a_apply)
	{
		Made m;
		const auto low = Low(a_plugin);
		int        kind = -1;
		std::size_t index = 0;
		const std::vector<std::string>* lists[3] = { &s.plugins.full, &s.plugins.lite, &s.plugins.medium };
		for (int k = 0; k < 3 && kind < 0; ++k) {
			for (std::size_t i = 0; i < lists[k]->size(); ++i) {
				if (Low((*lists[k])[i]) == low) {
					kind = k;
					index = i;
					break;
				}
			}
		}
		if (kind < 0) {
			m.error = "the save has no plugin named " + a_plugin;
			return m;
		}
		if (IsGameFile(s, a_plugin)) {
			m.error = a_plugin + " is one of the game's own files: the game always loads it";
			return m;
		}
		if (IsPlaceholder(a_plugin)) {
			m.error = a_plugin + " is already a placeholder";
			return m;
		}
		// the same mod can be replaced again later (it was loaded anew after the last time): the next free number
		auto listed = [&](const std::string& a_name) {
			for (const auto* list : lists) {
				for (const auto& p : *list) {
					if (Low(p) == Low(a_name)) {
						return true;
					}
				}
			}
			return false;
		};
		int number = 1;
		while (listed(NameFor(a_plugin, number))) {
			++number;
		}
		m.name = NameFor(a_plugin, number);
		m.kind = kind == 0 ? "full" : kind == 1 ? "light" : "medium";
		if (!a_apply) {
			m.file = File(s, kind, m.name, a_plugin);
			return m;
		}
		if (auto why = ops::RenamePlugin(s, a_plugin, m.name); !why.empty()) {
			m.error = why;
			m.name.clear();
			return m;
		}
		// Starfield: the entry's Creations details. A placeholder is a plain file, not a Creation: the flag byte says so
		// (save version 140+); from 120 to 139 the game decides by the name (every file that is not one of its own carries
		// details), so it gets its own name as the title and no Creation id
		if (s.isSF() && s.plugins.sfExtras) {
			auto& extras = kind == 0 ? s.plugins.sfFull : kind == 1 ? s.plugins.sfLite : s.plugins.sfMedium;
			if (index < extras.size()) {
				auto& e = extras[index];
				if (s.plugins.sfExtraMode == 2) {
					e.isCreation = 0;
					e.title.clear();
					e.id.clear();
					e.version.clear();
					e.achievementFriendly = 0;
				} else if (s.plugins.sfExtraMode == 1) {
					e.isCreation = 1;
					e.title = m.name;
					e.id.clear();
					e.version.clear();
				}
			}
		}
		m.file = File(s, kind, m.name, a_plugin);
		return m;
	}
}
