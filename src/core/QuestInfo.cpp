// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "QuestInfo.h"

#include "ChangeFormData.h"
#include "Pex.h"
#include "Save.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

namespace ess::questinfo
{
	namespace
	{
		std::string Lower(std::string s)
		{
			for (auto& c : s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return s;
		}

		std::string Hex8(std::uint32_t a)
		{
			char b[16];
			std::snprintf(b, sizeof(b), "%08X", a);
			return b;
		}

		std::string Trim(std::string s)
		{
			while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
				s.pop_back();
			}
			std::size_t b = 0;
			while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) {
				++b;
			}
			return s.substr(b);
		}

		// journal text on one line
		std::string OneLine(std::string s)
		{
			for (auto& c : s) {
				if (c == '\r' || c == '\n' || c == '\t') {
					c = ' ';
				}
			}
			std::string o;
			for (char c : s) {
				if (!(c == ' ' && !o.empty() && o.back() == ' ')) {
					o += c;
				}
			}
			return Trim(o);
		}

		// Skyrim's quest types (xEdit wbDefinitionsTES5 wbQuestTypeEnum; checked on Skyrim.esm: MS13 8, misc quests 6)
		const char* TypeName(std::uint8_t a_type)
		{
			static const char* k[] = { "none", "main quest", "College of Winterhold", "Thieves Guild", "Dark Brotherhood", "Companions",
				"miscellaneous", "Daedric", "side quest", "Civil War", "Dawnguard", "Dragonborn" };
			return a_type < 12 ? k[a_type] : "other";
		}

		const char* CompareText(std::uint8_t a_type)
		{
			switch (a_type >> 5) {
			case 0: return "==";
			case 1: return "!=";
			case 2: return ">";
			case 3: return ">=";
			case 4: return "<";
			case 5: return "<=";
			default: return "?";
			}
		}

		struct Ctx
		{
			const PluginDB&         db;
			const quests::QuestDef& def;
			bool                    fo4;
			const std::function<std::string(std::uint32_t)>* formName = nullptr;
			std::string form(std::uint32_t a_id) const
			{
				if (!a_id) {
					return "none";
				}
				auto d = db.describe(a_id);
				if (d.empty() && formName && *formName) {
					d = (*formName)(a_id);
				}
				return Hex8(a_id) + (d.empty() ? " (not in the plugins read)" : " " + d);
			}
			std::string aliasName(std::int32_t a_id) const
			{
				if (a_id < 0) {
					return "none";
				}
				const auto it = def.aliases.find(static_cast<std::uint32_t>(a_id));
				return "alias " + std::to_string(a_id) + (it != def.aliases.end() ? " " + it->second : std::string());
			}
			std::string condition(const quests::Condition& c) const
			{
				std::string fn = quests::ConditionFunctionName(c.function, fo4);
				if (fn.empty()) {
					fn = "function " + std::to_string(c.function);
				}
				std::string args;
				if (c.paramForm1) {
					args = form(c.param1);
				} else if (c.param1) {
					args = std::to_string(static_cast<std::int32_t>(c.param1));
				}
				if (c.paramForm2) {
					args += ", " + form(c.param2);
				}
				std::string on;
				switch (c.runOn) {
				case 1: on = "target."; break;
				case 2: on = (c.reference == 0x14 ? std::string("player") : form(c.reference)) + "."; break;
				case 3: on = "combat target."; break;
				case 4: on = "linked ref."; break;
				case 5: on = aliasName(c.param3) + "."; break;
				case 6: on = "package data."; break;
				case 7: on = "event data."; break;
				default: break;
				}
				char v[32];
				std::snprintf(v, sizeof(v), "%g", c.value);
				return on + fn + "(" + args + ") " + CompareText(c.type) + " " + (c.type & 4 ? form(c.valueGlobal) : std::string(v)) +
				       (c.type & 1 ? " OR" : "");
			}
		};

		bool IsItem(const PluginDB& a_db, std::uint32_t a_id)
		{
			const auto* f = a_db.find(a_id);
			return f && IsItemType(a_db.type(*f));
		}

		// what a stage script does, in short: the lines that change the quest, the player or the world
		std::vector<std::string> Summary(const std::vector<std::string>& a_body)
		{
			static const char* keys[] = { "setstage(", "setobjectivedisplayed(", "setobjectivecompleted(", "setobjectivefailed(", "completequest(",
				"completeallobjectives(", "failallobjectives(", ".stop()", ".start()", ".reset()", "additem(", "removeitem(", "forcerefto(",
				"forcelocationto(", ".clear()", "moveto(", ".enable(", ".disable(", "addspell(", "addperk(", "addshout(", "teachword(",
				"setactorvalue(", "modactorvalue(", "setav(", "modav(", "addtofaction(", "removefromfaction(", "setrelationshiprank(", "kill(",
				"placeatme(", "setvalue(", "modvalue(", "startcombat(", "evaluatepackage(", "setplayerteammate(", "unlockword(", "showmessage(",
				".show(", "setessential(", "addform(", "setcurrentstageid(", "start(", "stop(" };
			std::vector<std::string> out;
			for (const auto& l : a_body) {
				const auto low = Lower(l);
				for (const auto* k : keys) {
					if (low.find(k) != std::string::npos) {
						out.push_back(Trim(l));
						break;
					}
				}
			}
			return out;
		}

		// the objective numbers in "SetObjectiveDisplayed(10)" / "SetObjectiveCompleted(10, 1)" lines of this quest (called
		// on the quest itself: no object before it, self. or kmyQuest., its own quest script); a second argument false / 0
		// (hide, not completed) is not counted
		std::vector<int> ObjectiveCalls(const std::vector<std::string>& a_body, const char* a_call)
		{
			std::vector<int> out;
			for (const auto& l : a_body) {
				const auto low = Lower(Trim(l));
				const auto at = low.find(a_call);
				if (at == std::string::npos) {
					continue;
				}
				const auto before = low.substr(0, at);
				if (!(before.empty() || before == "self." || before == "kmyquest.")) {
					continue;
				}
				const auto open = at + std::strlen(a_call);
				const auto close = low.find(')', open);
				if (close == std::string::npos) {
					continue;
				}
				std::vector<std::string> args;
				{
					std::string cur;
					for (auto i = open; i < close; ++i) {
						if (low[i] == ',') {
							args.push_back(Trim(cur));
							cur.clear();
						} else {
							cur += low[i];
						}
					}
					args.push_back(Trim(cur));
				}
				if (args.empty() || args[0].empty() || !std::isdigit(static_cast<unsigned char>(args[0][0]))) {
					continue;
				}
				if (args.size() >= 2 && (args[1] == "false" || args[1] == "0")) {
					continue;
				}
				out.push_back(std::atoi(args[0].c_str()));
			}
			std::sort(out.begin(), out.end());
			out.erase(std::unique(out.begin(), out.end()), out.end());
			return out;
		}

		std::string Join(const std::vector<int>& a)
		{
			std::string o;
			for (auto n : a) {
				o += (o.empty() ? "" : ", ") + std::to_string(n);
			}
			return o;
		}

		std::string AliasFlags(std::uint32_t f)
		{
			static const std::pair<std::uint32_t, const char*> k[] = { { 1, "reserves" }, { 2, "optional" }, { 4, "quest object" },
				{ 8, "allow reuse" }, { 0x10, "allow dead" }, { 0x20, "in loaded area" }, { 0x40, "essential" }, { 0x80, "allow disabled" },
				{ 0x100, "stores text" }, { 0x200, "allow reserved" }, { 0x400, "protected" }, { 0x800, "no fill type" },
				{ 0x1000, "allow destroyed" }, { 0x2000, "closest" }, { 0x4000, "uses stored text" }, { 0x8000, "initially disabled" },
				{ 0x10000, "allow cleared" }, { 0x20000, "clear names when removed" } };
			std::string o;
			for (const auto& [b, n] : k) {
				if (f & b) {
					o += (o.empty() ? "" : ", ") + std::string(n);
				}
			}
			return o;
		}
	}

	bool IsItemType(const std::string& a_type)
	{
		static const std::set<std::string> k = { "MISC", "WEAP", "ARMO", "BOOK", "KEYM", "ALCH", "INGR", "SLGM", "AMMO", "SCRL", "LVLI" };
		return k.contains(a_type);
	}

	std::vector<std::uint32_t> Find(const PluginDB& a_db, const std::string& a_text, std::size_t a_max)
	{
		std::vector<std::uint32_t> out;
		auto                       text = Trim(a_text);
		if (text.empty()) {
			return out;
		}
		// a hex form id
		{
			auto h = text;
			if (h.rfind("0x", 0) == 0 || h.rfind("0X", 0) == 0) {
				h = h.substr(2);
			}
			if (!h.empty() && h.size() <= 8 && std::all_of(h.begin(), h.end(), [](unsigned char c) { return std::isxdigit(c) != 0; })) {
				const auto id = static_cast<std::uint32_t>(std::strtoul(h.c_str(), nullptr, 16));
				if (a_db.quest(id)) {
					out.push_back(id);
					return out;
				}
			}
		}
		const auto low = Lower(text);
		// words of the text (quotes and "the" kept: names are matched as a whole first)
		std::vector<std::string> words;
		{
			std::istringstream ss(low);
			for (std::string w; ss >> w;) {
				words.push_back(w);
			}
		}
		struct Hit
		{
			int           rank;
			std::string   key;
			std::uint32_t id;
		};
		std::vector<Hit> hits;
		for (const auto& [id, d] : a_db.questDefs()) {
			const auto e = Lower(d.edid), n = Lower(d.name);
			int        rank = -1;
			if (e == low) {
				rank = 0;
			} else if (n == low) {
				rank = 1;
			} else if (e.find(low) != std::string::npos || n.find(low) != std::string::npos) {
				rank = 2 + (e.rfind(low, 0) == 0 || n.rfind(low, 0) == 0 ? 0 : 1);
			} else if (words.size() > 1 && std::all_of(words.begin(), words.end(), [&](const std::string& w) {
						   return n.find(w) != std::string::npos || e.find(w) != std::string::npos;
					   })) {
				rank = 4;
			}
			if (rank >= 0) {
				hits.push_back({ rank, e, id });
			}
		}
		std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.rank != b.rank ? a.rank < b.rank : a.key < b.key; });
		for (const auto& h : hits) {
			if (out.size() >= a_max) {
				break;
			}
			out.push_back(h.id);
		}
		return out;
	}

	std::vector<std::pair<std::int32_t, std::uint32_t>> AliasFills(const SaveFile& a_save, std::uint32_t a_quest, bool* a_found)
	{
		// the same QUEST_RUN_DATA FollowersSky reads for DialogueFollower: { alias id, flag 0, reference } per filled alias
		std::vector<std::pair<std::int32_t, std::uint32_t>> out;
		if (a_found) {
			*a_found = false;
		}
		if (a_save.isFO4() || a_save.isSF()) {
			return out;
		}
		auto kid = [](const cf::Node& n, const char* a_prefix) -> const cf::Node* {
			for (const auto& k : n.kids) {
				if (k.label.rfind(a_prefix, 0) == 0) {
					return &k;
				}
			}
			return nullptr;
		};
		auto toInt = [](const std::string& s) {
			try {
				return std::stoi(s, nullptr, 0);
			} catch (...) {
				return 0;
			}
		};
		for (const auto& c : a_save.changeForms) {
			if (static_cast<ChangeFormType>(c.typeCode()) != ChangeFormType::QUST || a_save.formIDOf(c.refID) != a_quest) {
				continue;
			}
			try {
				const auto d = cf::Decode(a_save, c);
				if (const auto* run = kid(d.root, "QUEST_RUN_DATA")) {
					if (a_found) {
						*a_found = true;
					}
					if (const auto* items = kid(*run, "ITEMS1 (")) {
						for (const auto& e : items->kids) {
							const auto* al = kid(e, "UNK");
							const auto* fl = kid(e, "FLAG");
							const auto* ref = kid(e, "REF0");
							if (al && fl && ref && toInt(fl->value) == 0) {
								out.push_back({ toInt(al->value), ref->formID });
							}
						}
					}
				}
			} catch (...) {
			}
		}
		return out;
	}

	std::string Describe(const PluginDB& a_db, std::uint32_t a_quest, const Options& a_opt)
	{
		const auto* defp = a_db.quest(a_quest);
		if (!defp) {
			return {};
		}
		const auto& def = *defp;
		// a compiled script's source, by name; each is read once
		std::map<std::string, std::vector<std::string>> sceneCode;
		auto codeOf = [&](const std::string& a_script) -> const std::vector<std::string>& {
			const auto [it, fresh] = sceneCode.try_emplace(Lower(a_script));
			if (fresh) {
				try {
					std::vector<std::uint8_t> bytes;
					if (a_opt.readPex) {
						bytes = a_opt.readPex(a_script);
					} else if (a_opt.sources) {
						if (const auto px = a_opt.sources->findPex(a_script)) {
							bytes = ScriptSources::readPex(*px);
						}
					}
					if (!bytes.empty()) {
						it->second = pex::Decompile(pex::Read(bytes));
					}
				} catch (const std::exception&) {
				}
			}
			return it->second;
		};
		Ctx         cx{ a_db, def, a_opt.fo4, &a_opt.formName };
		std::string o;
		auto        line = [&](const std::string& s) { o += s + "\n"; };

		// ---- the record
		line("QUEST " + Hex8(a_quest) + " " + def.edid + (def.name.empty() ? std::string(" (no name: not shown in the journal by name)") : " '" + def.name + "'"));
		{
			std::string pl = def.plugin < a_db.plugins().size() ? a_db.plugins()[def.plugin] : "?";
			std::string all;
			for (auto i : def.definedIn) {
				all += (all.empty() ? "" : ", ") + (i < a_db.plugins().size() ? a_db.plugins()[i] : std::string("?"));
			}
			line("plugin: " + pl + (def.definedIn.size() > 1 ? " (wins; every plugin with this quest, in load order: " + all + ")" : ""));
		}
		{
			char b[160];
			std::string fl;
			if (def.flags & 0x1) fl += ", start game enabled";
			if (def.flags & 0x8) fl += ", allow repeated stages";
			if (def.flags & 0x100) fl += ", run once";
			std::snprintf(b, sizeof(b), "type: %s; priority %u; flags 0x%04X%s", a_opt.fo4 ? std::to_string(def.type).c_str() : TypeName(def.type),
				def.priority, def.flags, fl.c_str());
			line(b);
		}
		if (!a_opt.fo4) {
			line(def.event ? "started by the Story Manager on event " + def.eventText() +
			                     " (a radiant / event quest: the game fills its aliases when it starts it; it stops and starts again)"
			               : "not a Story Manager (radiant) quest");
		}
		if (!def.description.empty()) {
			line("description: " + OneLine(def.description));
		}
		if (!def.scripts.empty()) {
			std::string s;
			for (const auto& x : def.scripts) {
				s += (s.empty() ? "" : ", ") + x;
			}
			line("scripts on the quest: " + s);
		}
		if (!def.fragmentScript.empty()) {
			line("stage script: " + def.fragmentScript);
		}

		// ---- the stage script's source
		std::vector<std::string> code;
		std::string              codeNote;
		if (!def.fragmentScript.empty()) {
			if (a_opt.readPex) {
				try {
					if (const auto bytes = a_opt.readPex(def.fragmentScript); !bytes.empty()) {
						code = pex::Decompile(pex::Read(bytes));
					} else {
						codeNote = "(stage script " + def.fragmentScript + ".pex not found in the game's files)";
					}
				} catch (const std::exception& e) {
					codeNote = std::string("(stage script could not be read: ") + e.what() + ")";
				}
			} else if (!a_opt.sources) {
				codeNote = "(stage scripts not read: no mods / Data folder)";
			} else {
				try {
					if (const auto px = a_opt.sources->findPex(def.fragmentScript)) {
						code = pex::Decompile(pex::Read(ScriptSources::readPex(*px)));
					} else {
						codeNote = "(stage script " + def.fragmentScript + ".pex not found in the mods / Data folder)";
					}
				} catch (const std::exception& e) {
					codeNote = std::string("(stage script could not be read: ") + e.what() + ")";
				}
			}
		}
		if (!codeNote.empty()) {
			line(codeNote);
		}

		// ---- the save
		const quests::QuestState* state = nullptr;
		std::vector<quests::QuestState> states;
		std::vector<std::pair<std::int32_t, std::uint32_t>> fills;
		bool                            fillsFound = false;
		if (a_opt.save) {
			states = quests::ReadStates(*a_opt.save);
			for (const auto& s : states) {
				if (s.formID == a_quest) {
					state = &s;
				}
			}
			fills = AliasFills(*a_opt.save, a_quest, &fillsFound);
		}

		// ---- stages
		line("");
		line("STAGES (" + std::to_string(def.stages.size()) + ")" + (a_opt.stage >= 0 ? ", only stage " + std::to_string(a_opt.stage) + " shown" : "") + ":");
		std::map<std::uint32_t, std::vector<std::string>> itemWhere;  // item -> where the quest uses it
		std::set<std::uint32_t>                            itemOrder;
		auto addItem = [&](std::uint32_t a_id, const std::string& a_where) {
			if (a_id && IsItem(a_db, a_id)) {
				auto& w = itemWhere[a_id];
				if (std::find(w.begin(), w.end(), a_where) == w.end()) {
					w.push_back(a_where);
				}
			}
		};
		for (const auto& st : def.stages) {
			if (a_opt.stage >= 0 && st.index != a_opt.stage) {
				continue;
			}
			std::string flags;
			if (st.flags & 2) flags += ", start-up";
			if (st.flags & 4) flags += ", shut-down";
			if (st.flags & 8) flags += ", keep instance data";
			if (st.completes()) flags += ", COMPLETES the quest";
			if (st.fails()) flags += ", FAILS the quest";
			std::string done;
			if (state) {
				for (const auto& [s, d] : state->stages) {
					if (s == static_cast<std::int16_t>(st.index) && d) {
						done = "  [done in this save]";
					}
				}
			}
			line("- stage " + std::to_string(st.index) + (flags.empty() ? "" : " (" + flags.substr(2) + ")") + done);
			for (std::size_t i = 0; i < st.logs.size(); ++i) {
				const auto& lg = st.logs[i];
				std::string t = OneLine(lg.text);
				std::string extra;
				if (lg.completes()) extra += " [completes quest]";
				if (lg.fails()) extra += " [fails quest]";
				if (lg.nextQuest) extra += " [next quest: " + cx.form(lg.nextQuest) + "]";
				if (!t.empty() || !extra.empty()) {
					line("    journal" + (st.logs.size() > 1 ? " " + std::to_string(i) : std::string()) + ": " + (t.empty() ? "(no text)" : "\"" + t + "\"") + extra);
				}
			}
			if (const auto* fr = def.fragmentFor(st.index)) {
				if (!code.empty()) {
					const auto body = quests::FunctionBody(code, fr->function);
					const auto shows = ObjectiveCalls(body, "setobjectivedisplayed(");
					const auto completes = ObjectiveCalls(body, "setobjectivecompleted(");
					const auto failsO = ObjectiveCalls(body, "setobjectivefailed(");
					if (!shows.empty()) line("    shows objective(s): " + Join(shows));
					if (!completes.empty()) line("    completes objective(s): " + Join(completes));
					if (!failsO.empty()) line("    fails objective(s): " + Join(failsO));
					const bool        full = a_opt.fullScripts || a_opt.stage >= 0;
					const std::size_t cap = a_opt.detail ? 12 : 5;
					const auto lines = full ? body : Summary(body);
					if (!lines.empty()) {
						line(std::string("    script (") + fr->function + (full ? ")" : ", what it does)") + ":");
						for (std::size_t k = 0; k < lines.size() && (full || k < cap); ++k) {
							line("      " + lines[k]);
						}
						if (!full && lines.size() > cap) {
							line("      ... " + std::to_string(lines.size() - cap) + " more (ask for this stage alone to see all)");
						}
					} else if (body.empty()) {
						line("    script: " + fr->function + " (empty or not found in the script)");
					} else {
						line("    script: " + fr->function + " (" + std::to_string(body.size()) + " lines, nothing that changes the quest)");
					}
				} else {
					line("    script: " + fr->function);
				}
			}
		}

		// ---- objectives
		line("");
		line("OBJECTIVES (" + std::to_string(def.objectives.size()) + "):");
		for (const auto& ob : def.objectives) {
			std::string targets;
			for (auto t : ob.targets) {
				targets += (targets.empty() ? "" : ", ") + cx.aliasName(t);
			}
			std::string now;
			if (state) {
				const auto& list = state->journalKnown ? state->journal : state->objectives;
				for (const auto& os : list) {
					if (os.index == ob.index) {
						now = std::string("  [in this save: ") + quests::ObjectiveStateText(os.state) + "]";
					}
				}
			}
			line("- " + std::to_string(ob.index) + " \"" + OneLine(ob.text) + "\"" + (targets.empty() ? "" : " -> marker on " + targets) + now);
		}

		// ---- aliases
		line("");
		line("ALIASES (" + std::to_string(def.aliasDefs.size()) + "):");
		for (const auto& a : def.aliasDefs) {
			const std::string kind = a.kind == 'L' ? "location" : a.kind == 'C' ? "reference collection" : "reference";
			const auto        fl = AliasFlags(a.flags);
			line("- " + std::to_string(a.id) + " " + a.name + " (" + kind + (fl.empty() ? "" : "; " + fl) + "): " + a.fillType());
			const std::string where = "alias " + std::to_string(a.id) + " " + a.name;
			if (a.forcedRef) {
				line("    forced reference: " + cx.form(a.forcedRef));
				if (const auto* rf = a_db.find(a.forcedRef); rf && rf->base) {
					addItem(rf->base, where + " (a placed one: reference " + Hex8(a.forcedRef) + ")");
				}
			}
			if (a.uniqueActor) line("    unique actor: " + cx.form(a.uniqueActor));
			if (a.specificLocation) line("    location: " + cx.form(a.specificLocation));
			if (a.createObject) {
				std::string lvl;
				static const char* lv[] = { "easy", "medium", "hard", "very hard", "none" };
				if (a.createLevel >= 0 && a.createLevel < 5) lvl = ", level " + std::string(lv[a.createLevel]);
				line("    creates: " + cx.form(a.createObject) + (a.createIn ? " IN the inventory of " : " AT ") + cx.aliasName(a.createAlias) + lvl);
				addItem(a.createObject, where + " (created " + (a.createIn ? "in the inventory of " : "at ") + cx.aliasName(a.createAlias) + ")");
			}
			if (a.locationAlias >= 0) {
				line("    from " + cx.aliasName(a.locationAlias) + (a.locKeyword ? ", keyword " + cx.form(a.locKeyword) : "") +
					 (a.locRefType ? ", location ref type " + cx.form(a.locRefType) : ""));
			}
			if (a.extQuest) line("    external alias: " + cx.form(a.extQuest) + " alias " + std::to_string(a.extAlias));
			if (a.nearAlias >= 0) line("    near " + cx.aliasName(a.nearAlias) + (a.nearType ? " (its linked ref)" : " (linked from it)"));
			if (a.forceInto >= 0) line("    when filled also forced into " + cx.aliasName(a.forceInto));
			if (!a.conditions.empty() && !a_opt.detail) {
				line("    " + std::to_string(a.conditions.size()) + " condition(s) (detail shows them)");
				for (const auto& c : a.conditions) {
					if (c.paramForm1) addItem(c.param1, where + " (condition)");
				}
			} else if (!a.conditions.empty()) {
				std::string c;
				for (std::size_t i = 0; i < a.conditions.size() && i < 8; ++i) {
					c += (i ? "; " : "") + cx.condition(a.conditions[i]);
					if (a.conditions[i].paramForm1) addItem(a.conditions[i].param1, where + " (condition)");
				}
				line("    conditions: " + c + (a.conditions.size() > 8 ? "; ... " + std::to_string(a.conditions.size() - 8) + " more" : ""));
			}
			for (const auto& [it, n] : a.items) {
				line("    inventory: " + std::to_string(n) + " x " + cx.form(it));
				addItem(it, where + " (alias inventory, " + std::to_string(n) + ")");
			}
			auto list = [&](const char* a_what, const std::vector<std::uint32_t>& a_v) {
				if (a_v.empty() || !a_opt.detail) return;
				std::string s;
				for (std::size_t i = 0; i < a_v.size() && i < 6; ++i) {
					s += (i ? ", " : "") + cx.form(a_v[i]);
				}
				line(std::string("    ") + a_what + ": " + s + (a_v.size() > 6 ? ", ... " + std::to_string(a_v.size() - 6) + " more" : ""));
			};
			list("spells", a.spells);
			list("factions", a.factions);
			list("packages", a.packages);
			list("keywords", a.keywords);
			if (a.displayName && a_opt.detail) line("    display name: " + cx.form(a.displayName));
			if (!a.scripts.empty()) {
				std::string s;
				for (const auto& x : a.scripts) s += (s.empty() ? "" : ", ") + x;
				if (a_opt.detail) line("    scripts: " + s);
				for (const auto& p : a.scriptProps) {
					if (p.type == 1 && p.form && IsItem(a_db, p.form)) {
						line("    property " + p.name + " = " + cx.form(p.form));
						addItem(p.form, where + " (script property " + p.name + ")");
					}
					for (auto f : p.forms) addItem(f, where + " (script property " + p.name + ")");
				}
			}
			if (fillsFound) {
				std::string f;
				for (const auto& [al, ref] : fills) {
					if (al == static_cast<std::int32_t>(a.id)) f += (f.empty() ? "" : ", ") + cx.form(ref);
				}
				line("    in this save: " + (f.empty() ? std::string("empty") : "holds " + f));
			}
		}

		// ---- scenes (what its people say and do by themselves)
		if (const auto scenes = a_db.scenesOf(a_quest); !scenes.empty()) {
			line("");
			line("SCENES (" + std::to_string(scenes.size()) + "; in the running game: game_command SCENE <form id> [restart|start|stop|force]):");
			const std::size_t most = a_opt.detail ? 60 : 25;
			auto conds = [&](const std::vector<quests::Condition>& a_c) {
				std::string c;
				for (std::size_t i = 0; i < a_c.size() && i < 4; ++i) c += (i ? "; " : "") + cx.condition(a_c[i]);
				return c + (a_c.size() > 4 ? "; ..." : "");
			};
			for (std::size_t i = 0; i < scenes.size() && i < most; ++i) {
				const auto& sc = *scenes[i];
				std::string who;
				for (const auto al : sc.actors) who += (who.empty() ? "" : ", ") + cx.aliasName(static_cast<std::int32_t>(al));
				line("- " + Hex8(sc.id) + " " + sc.edid + ": " + std::to_string(sc.phases.size()) + " phases" + ((sc.flags & 1) ? ", starts with the quest" : "") +
					 (who.empty() ? "" : "; actors: " + who));
				// what the scene's own script does (this is where a scene moves its quest on)
				auto script = [&](quests::SceneFragment::When a_when, std::uint32_t a_phase, const char* a_what) {
					for (const auto& f : sc.fragments) {
						if (f.when != a_when || (a_when >= quests::SceneFragment::When::kPhaseBegins && f.phase != a_phase)) continue;
						const auto& src = codeOf(f.script);
						if (src.empty()) {
							line(std::string("    ") + a_what + ": " + f.script + "." + f.function + (a_opt.readPex || a_opt.sources ? " (script not found)" : " (scripts not read)"));
							continue;
						}
						const auto body = quests::FunctionBody(src, f.function);
						const auto sum = a_opt.detail || a_opt.fullScripts ? body : Summary(body);
						std::string o2;
						for (std::size_t z = 0; z < sum.size() && z < 8; ++z) o2 += (z ? "; " : "") + sum[z];
						line(std::string("    ") + a_what + ": " + (o2.empty() ? std::string("nothing that changes the quest") : o2) + (sum.size() > 8 ? "; ..." : ""));
					}
				};
				using When = quests::SceneFragment::When;
				script(When::kSceneBegins, 0, "WHEN THE SCENE BEGINS");
				for (std::size_t k = 0; k < sc.phases.size() && k < (a_opt.detail ? 60u : 12u); ++k) {
					const auto& ph = sc.phases[k];
					std::string acts;
					for (const auto& a : sc.actions) {
						if (k >= a.start && k <= a.end && acts.size() < 300 && (a.type != 0 || a.topic)) {  // (no topic: only looks at somebody)
							acts += (acts.empty() ? "" : ", ") + cx.aliasName(a.actor) + (a.type == 0 ? " speaks" : a.type == 1 ? " follows a package" : " waits (timer)");
						}
					}
					const bool hasScript = std::any_of(sc.fragments.begin(), sc.fragments.end(), [&](const auto& f) { return f.when >= When::kPhaseBegins && f.phase == k; });
					if (acts.empty() && ph.name.empty() && ph.start.empty() && ph.done.empty() && !hasScript) continue;
					line("    phase " + std::to_string(k + 1) + (ph.name.empty() ? "" : " \"" + ph.name + "\"") + (acts.empty() ? "" : ": " + acts) +
						 (ph.start.empty() ? "" : "; only if " + conds(ph.start)) + (ph.done.empty() ? "" : "; waits until " + conds(ph.done)));
					for (const auto& a : sc.actions) {
						const auto* tp = a.type == 0 && a.topic && a.start == k ? a_db.topic(a.topic) : nullptr;
						std::size_t shown = 0;
						for (std::size_t z = 0; tp && z < tp->infos.size() && shown < 3; ++z) {
							std::string t;
							for (const auto& x : tp->infos[z].second) t += (t.empty() ? "" : " ") + x;
							if (!t.empty()) {
								++shown;
								line("      " + cx.aliasName(a.actor) + " says: \"" + OneLine(t.size() > 160 ? t.substr(0, 160) + "..." : t) + "\"" + (tp->infos.size() > 1 ? " (or another line)" : ""));
								if (!a_opt.detail) break;
							}
						}
					}
					script(When::kPhaseBegins, static_cast<std::uint32_t>(k), "  when it begins");
					script(When::kPhaseEnds, static_cast<std::uint32_t>(k), "  WHEN IT ENDS");
				}
				script(When::kSceneEnds, 0, "WHEN THE SCENE ENDS");
			}
			if (scenes.size() > most) line("  ... " + std::to_string(scenes.size() - most) + " more");
		}

		// ---- fragment script properties
		if (!def.properties.empty()) {
			line("");
			line("STAGE SCRIPT PROPERTIES:");
			std::size_t aliasProps = 0;
			for (const auto& p : def.properties) {
				std::string v;
				if (p.type == 1 && p.alias >= 0) {
					++aliasProps;  // Alias_X: the script's handle on an alias (listed above)
					continue;
				}
				if (p.type == 1) {
					v = cx.form(p.form);
					addItem(p.form, "stage script property " + p.name);
				} else if (p.type == 11) {
					for (std::size_t i = 0; i < p.forms.size() && i < 6; ++i) v += (i ? ", " : "") + cx.form(p.forms[i]);
					for (auto f : p.forms) addItem(f, "stage script property " + p.name);
				} else {
					v = p.text;
				}
				line("- " + p.name + " = " + v);
			}
			if (aliasProps) {
				line("(and " + std::to_string(aliasProps) + " Alias_ properties: the script's handles on the aliases above)");
			}
		}

		// ---- items
		line("");
		line("ITEMS INVOLVED (" + std::to_string(itemWhere.size()) + "):");
		for (const auto& [id, w] : itemWhere) {
			std::string s;
			for (const auto& x : w) s += (s.empty() ? "" : "; ") + x;
			line("- " + cx.form(id) + ": " + s);
		}
		if (itemWhere.empty()) {
			line("(no item forms in its aliases or script properties; a stage script may still give items through other scripts)");
		}

		// ---- the save
		line("");
		if (a_opt.now) {
			line(a_opt.now(a_quest));
		} else if (!a_opt.save) {
			line("IN THE SAVE: no save given");
		} else if (!state || !state->hasFlags) {
			line("IN THE SAVE: never started (the save has no state for it)");
		} else {
			std::string done;
			for (const auto& [s, d] : state->stages) {
				if (d) done += (done.empty() ? "" : ", ") + std::to_string(s);
			}
			line(std::string("IN THE SAVE: ") + state->statusText() + "; highest stage done " + std::to_string(state->highestDoneStage()) +
				 "; stages done: " + (done.empty() ? "none" : done) + (fillsFound ? "" : "; alias fills not saved"));
		}
		return o;
	}

	std::string FindLine(const PluginDB& a_db, const std::string& a_text, std::size_t a_max)
	{
		if (!a_db.linesLoaded()) {
			return "the dialogue lines are not read yet";
		}
		// words only, lower case
		auto words = [](const std::string& a_s) {
			std::vector<std::string> out;
			std::string              cur;
			for (const unsigned char c : a_s) {
				if (std::isalnum(c) || c >= 0x80) {
					cur += static_cast<char>(std::tolower(c));
				} else if (c != '\'' && !cur.empty()) {
					out.push_back(std::move(cur));
					cur.clear();
				}
			}
			if (!cur.empty()) {
				out.push_back(std::move(cur));
			}
			return out;
		};
		const auto want = words(a_text);
		if (want.empty()) {
			return "no text given";
		}
		std::string joined;
		for (const auto& w : want) {
			joined += " " + w;
		}
		joined += " ";
		const std::set<std::string> wantSet(want.begin(), want.end());
		struct Hit
		{
			double        score;
			std::uint32_t topic;
			std::string   text;
		};
		std::vector<Hit> hits;
		for (const auto& [id, tp] : a_db.topics()) {
			for (const auto& [info, texts] : tp.infos) {
				for (const auto& t : texts) {
					const auto  w = words(t);
					std::string j;
					std::size_t same = 0;
					for (const auto& x : w) {
						j += " " + x;
					}
					j += " ";
					const std::set<std::string> ws(w.begin(), w.end());
					for (const auto& x : wantSet) {
						same += ws.contains(x);
					}
					double score = static_cast<double>(same) / static_cast<double>(wantSet.size());
					if (j.find(joined) != std::string::npos) {
						score += 1.0;
					}
					if (score < 0.6) {
						continue;
					}
					score += 0.3 * static_cast<double>(same) / static_cast<double>(std::max<std::size_t>(1, ws.size()));  // rather the line that is only this
					hits.push_back({ score, id, t });
				}
			}
		}
		if (hits.empty()) {
			return "no dialogue line like \"" + a_text + "\" in the plugins (a line made up by an AI mod is in none)";
		}
		std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.score != b.score ? a.score > b.score : a.topic < b.topic; });
		std::erase_if(hits, [best = hits.front().score](const Hit& h) { return h.score < best * 0.7; });
		std::string o;
		for (std::size_t i = 0; i < hits.size() && i < a_max; ++i) {
			const auto& h = hits[i];
			const auto* tp = a_db.topic(h.topic);
			const auto* q = a_db.quest(tp->quest);
			o += "\"" + OneLine(h.text) + "\"\n  quest " + Hex8(tp->quest) + (q ? " " + q->edid + (q->name.empty() ? "" : " '" + q->name + "'") : "") + "\n";
			for (const auto& [sid, sc] : a_db.scenes()) {
				for (const auto& a : sc.actions) {
					if (a.type == 0 && a.topic == h.topic) {
						const auto* sq = a_db.quest(sc.quest);
						std::string who = "alias " + std::to_string(a.actor);
						if (sq) {
							if (const auto it = sq->aliases.find(static_cast<std::uint32_t>(a.actor)); it != sq->aliases.end()) {
								who = it->second;
							}
						}
						o += "  scene " + Hex8(sid) + " " + sc.edid + ", phase " + std::to_string(a.start + 1) + " of " + std::to_string(sc.phases.size()) + ", said by " + who + "\n";
					}
				}
			}
		}
		if (hits.size() > a_max) {
			o += "(" + std::to_string(hits.size() - a_max) + " more lines match less well)\n";
		}
		return o;
	}

	std::string Answer(const PluginDB& a_db, const std::string& a_text, const Options& a_opt)
	{
		const auto hits = Find(a_db, a_text, 25);
		if (hits.empty()) {
			return "no quest matches \"" + a_text + "\" in the " + std::to_string(a_db.plugins().size()) + " plugins read (" +
			       std::to_string(a_db.questDefs().size()) + " quests). Try its editor ID, a word of its name, or its form ID.";
		}
		const auto low = Lower(Trim(a_text));
		bool       exact = hits.size() == 1;
		if (!exact) {
			const auto* d = a_db.quest(hits.front());
			exact = d && (Lower(d->edid) == low || Lower(d->name) == low);
			// several quests with the same name (a quest and its radiant copies): the list is clearer
			if (exact && hits.size() > 1) {
				const auto* d2 = a_db.quest(hits[1]);
				exact = !(d2 && (Lower(d2->edid) == low || Lower(d2->name) == low));
			}
		}
		if (exact) {
			return Describe(a_db, hits.front(), a_opt);
		}
		std::string o = std::to_string(hits.size()) + (hits.size() >= 25 ? "+" : "") + " quests match \"" + a_text +
		                "\"; ask again with the editor ID or form ID of the one meant:\n";
		for (auto id : hits) {
			const auto* d = a_db.quest(id);
			o += Hex8(id) + "  " + d->edid + (d->name.empty() ? "" : " '" + d->name + "'") + "  (" +
			     (d->plugin < a_db.plugins().size() ? a_db.plugins()[d->plugin] : std::string("?")) + ")\n";
		}
		return o;
	}
}
