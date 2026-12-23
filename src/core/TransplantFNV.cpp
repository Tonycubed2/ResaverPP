// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "TransplantFNV.h"
#include "FNVTools.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <set>

namespace ess::transplant::fnv
{
	using fo4::Change;
	using fo4::Kind;
	using fo4::RuntimeID;
	using fo4::LocalOf;
	using fo4::Snapshot;
	using fo4::Via;

	namespace
	{
		constexpr std::uint32_t kCaps = 0xF;  // Caps001, FalloutNV.esm
		const char* const kSpecial[7] = { "Strength", "Perception", "Endurance", "Charisma", "Intelligence", "Agility", "Luck" };

		std::string Fmt(const char* f, auto... args)
		{
			char buf[512];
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

		// a form of a plugin the save lists (not one made in the game)
		bool Identified(const SaveFile& a_save, std::uint32_t a_id, std::string& a_plugin)
		{
			if (a_id == 0 || (a_id >> 24) == 0xFF) {
				return false;
			}
			a_plugin = a_save.pluginOf(a_id);
			return !a_plugin.empty() && a_plugin != "?" && a_plugin != "Created";
		}
	}

	Snapshot FromSave(const SaveFile& a_save, const std::string& a_name)
	{
		Snapshot s;
		s.source = a_name;
		s.player = a_save.header.playerName;
		if (!a_save.isFNV()) {
			s.error = a_name + " is not a Fallout New Vegas save";
			return s;
		}
		const auto p = ess::fnv::ReadPlayer(a_save);
		if (!p.error.empty()) {
			s.error = a_name + ": " + p.error;
			return s;
		}
		s.level = p.hasLevel ? p.level : static_cast<int>(a_save.header.playerLevel);
		if (!p.hasLevel) {
			s.missingParts.push_back("the level (the save keeps only the load menu's)");
		}
		s.xp = p.scriptAV[kExperienceAV];
		if (p.hasSpecial) {
			for (int i = 0; i < 7; ++i) {
				s.special[i] = static_cast<float>(p.special[i]);
			}
		} else {
			s.missingParts.push_back("S.P.E.C.I.A.L. (not set yet: the character is made at Doc Mitchell's)");
		}
		s.itemsKnown = true;
		s.perksKnown = true;
		s.caps = p.hasCaps ? p.caps : 0;
		for (const auto& [id, count] : p.items) {
			if (id == kCaps) {
				continue;
			}
			std::string plugin;
			if (!Identified(a_save, id, plugin) || count <= 0) {
				s.skippedItems += count > 0 ? 1 : 0;
				continue;
			}
			auto& x = s.items[FormKey{ Lower(plugin), LocalOf(id) }];
			x.plugin = plugin;
			x.local = LocalOf(id);
			x.formID = id;
			x.count += count;
		}
		for (const auto& [id, rank] : p.perks) {
			std::string plugin;
			if (!Identified(a_save, id, plugin)) {
				continue;
			}
			auto& x = s.perks[FormKey{ Lower(plugin), LocalOf(id) }];
			x.plugin = plugin;
			x.local = LocalOf(id);
			x.formID = id;
			x.rank = std::max(x.rank, rank);
		}
		std::size_t order = 0;
		for (const auto& q : ess::fnv::QuestStates(a_save)) {
			std::string plugin;
			if (!q.decoded || !q.hasFlags || !Identified(a_save, q.formID, plugin)) {
				continue;
			}
			auto& x = s.quests[FormKey{ Lower(plugin), LocalOf(q.formID) }];
			x.plugin = plugin;
			x.local = LocalOf(q.formID);
			x.formID = q.formID;
			// TESQuest flags (FalloutNV.exe 1.4.0.525: GetQuestRunning 0x455620 tests bit 0, GetQuestCompleted 0x59e400 bit 1)
			x.running = (q.flags & 1) != 0;
			x.completed = (q.flags & 2) != 0;
			x.stage = q.highestDoneStage();
			x.journal = !q.objectives.empty();  // the Pip-Boy lists a quest once one of its objectives was shown
			x.order = order++;
			for (const auto& o : q.objectives) {
				x.objectives.push_back({ static_cast<std::uint32_t>(o.index), static_cast<std::uint32_t>(o.state) });
			}
		}
		s.valid = true;
		return s;
	}

	std::vector<Change> Diff(const Snapshot& a_good, const Snapshot& a_bad, const SaveFile& a_goodSave)
	{
		std::vector<Change> v;
		auto add = [&](Kind k, Via via, std::string label, std::string detail, int risk, std::string why) -> Change& {
			Change c;
			c.kind = k;
			c.via = via;
			c.label = std::move(label);
			c.detail = std::move(detail);
			c.risk = risk;
			c.why = std::move(why);
			v.push_back(std::move(c));
			return v.back();
		};
		auto form = [&](Change& c, const std::string& a_plugin, std::uint32_t a_local) {
			c.plugin = a_plugin;
			c.local = a_local;
			c.goodFormID = RuntimeID(a_goodSave.plugins, a_plugin, a_local);
			if (!c.goodFormID) {
				c.available = false;
				c.tick = false;
				c.risk = 2;
				c.why = a_plugin + " is not in the good save's load order, so this cannot be brought over.";
			}
		};
		const auto goodPlayer = ess::fnv::ReadPlayer(a_goodSave);

		// the character: into the file
		if (a_bad.level > a_good.level && a_good.level >= 0) {
			auto& c = add(Kind::kLevel, Via::kFile, Fmt("Level %d (now %d)", a_bad.level, a_good.level), "", 0,
				"Sets the level in the save (and in the load menu). No perk or skill points are given: the perks come over on their own.");
			c.value = a_bad.level;
			c.now = a_good.level;
			if (!goodPlayer.hasLevel) {
				c.available = c.tick = false;
				c.risk = 2;
				c.why = "The good save keeps no level of its own yet (it is made when the character is): play on a little in the game first.";
			}
		}
		if (a_bad.xp > a_good.xp + 0.5) {
			auto& c = add(Kind::kXP, Via::kFile, Fmt("Experience %.0f (now %.0f)", a_bad.xp, std::max(0.0, a_good.xp)), "", 0,
				"Sets the experience points in the save.");
			c.value = a_bad.xp;
			c.now = a_good.xp;
		}
		for (int i = 0; i < 7; ++i) {
			if (a_bad.special[i] >= 0 && a_bad.special[i] > a_good.special[i] + 0.01f) {
				auto& c = add(Kind::kSpecial, Via::kFile, Fmt("%s %.0f (now %.0f)", kSpecial[i], a_bad.special[i], std::max(0.0f, a_good.special[i])), "", 0,
					"Sets the base value in the save (implants and perks the old save had are counted in it).");
				c.index = i;
				c.value = a_bad.special[i];
				c.now = a_good.special[i];
				if (a_good.special[i] < 0) {
					c.available = c.tick = false;
					c.risk = 2;
					c.why = "The good save has no S.P.E.C.I.A.L. yet (the character is made at Doc Mitchell's).";
				}
			}
		}
		if (a_bad.caps > a_good.caps && a_good.caps >= 0) {
			const bool file = goodPlayer.hasCaps;  // SetCaps rewrites the caps entry the good save has
			auto&      c = add(Kind::kCaps, file ? Via::kFile : Via::kGame, Fmt("%lld caps (now %lld)", static_cast<long long>(a_bad.caps), static_cast<long long>(a_good.caps)), "",
				0, file ? "Sets the caps you carry in the save." : "The good save has no caps to change: the game gives you the difference.");
			c.value = static_cast<double>(a_bad.caps);
			c.now = static_cast<double>(a_good.caps);
			c.count = a_bad.caps - a_good.caps;
			c.plugin = "FalloutNV.esm";
			c.local = kCaps;
			c.goodFormID = kCaps;
		}

		// perks: through the game (AddPerk adds one rank each time)
		for (const auto& [k, p] : a_bad.perks) {
			const auto g = a_good.perks.find(k);
			const int  now = g == a_good.perks.end() ? 0 : g->second.rank;
			if (p.rank <= now) {
				continue;
			}
			auto& c = add(Kind::kPerk, Via::kGame, now ? Fmt("%08X rank %d (now %d)", p.formID, p.rank, now) : Fmt("%08X rank %d", p.formID, p.rank), p.plugin, 0,
				"The game adds the perk (the console's AddPerk, once per rank).");
			form(c, p.plugin, p.local);
			c.value = p.rank;
			c.now = now;
			c.count = p.rank - now;
		}

		// items: through the game, plain
		for (const auto& [k, it] : a_bad.items) {
			const auto         g = a_good.items.find(k);
			const std::int64_t more = it.count - (g == a_good.items.end() ? 0 : g->second.count);
			if (more <= 0) {
				continue;
			}
			auto& c = add(Kind::kItem, Via::kGame, Fmt("%08X x%lld", it.formID, static_cast<long long>(more)), it.plugin, 0,
				"The game adds the item(s) to your inventory (the console's AddItem). Weapon mods and condition are not copied: you get the item as the game makes it.");
			form(c, it.plugin, it.local);
			c.count = more;
		}

		// quests: completed in the old save, or further along there
		for (const auto& [k, q] : a_bad.quests) {
			const auto g = a_good.quests.find(k);
			const bool goodDone = g != a_good.quests.end() && g->second.completed;
			const int  goodStage = g != a_good.quests.end() ? g->second.stage : -1;
			if (goodDone || q.stage < 0) {
				continue;
			}
			const bool complete = q.completed;
			if (!complete && !(q.running && q.stage > goodStage)) {
				continue;
			}
			auto& c = add(Kind::kQuest, Via::kGame,
				complete ? Fmt("%08X - complete it (stage %d)", q.formID, q.stage)
				: goodStage < 0 ? Fmt("%08X - stage %d (not started here)", q.formID, q.stage)
								: Fmt("%08X - stage %d (now %d)", q.formID, q.stage, goodStage),
				q.plugin, q.journal ? 1 : 2,
				q.journal ? "The game sets the quest to the stage it had (its stage script runs: rewards and follow-up quests happen normally)."
						  : "A background quest (scene, radio, mod setup): the Pip-Boy never listed it. Setting its stage can start or end things you "
							"never saw. Leave it unless you know it.");
			form(c, q.plugin, q.local);
			if (c.available && !q.journal) {
				c.risk = 2;
				c.tick = false;
			}
			c.value = q.stage;
			c.now = goodStage;
			c.complete = complete;
			c.journal = q.journal;
			c.order = q.order;
		}

		// objectives: shown / completed in the old save, not yet in the good one (running Pip-Boy quests only; the game's
		// commands never take an objective back from completed)
		std::set<FormKey> staged;
		for (const auto& c : v) {
			if (c.kind == Kind::kQuest && c.available) {
				staged.insert(FormKey{ Lower(c.plugin), c.local });
			}
		}
		for (const auto& [k, q] : a_bad.quests) {
			if (!q.journal || !q.running || q.completed) {
				continue;
			}
			const auto g = a_good.quests.find(k);
			if (g != a_good.quests.end() && g->second.completed) {
				continue;
			}
			const bool goodRuns = (g != a_good.quests.end() && g->second.running) || staged.contains(k);
			for (const auto& o : q.objectives) {
				if (o.state < 1 || o.state > 3) {
					continue;
				}
				std::uint32_t now = 0;
				if (g != a_good.quests.end()) {
					for (const auto& x : g->second.objectives) {
						if (x.index == o.index) {
							now = x.state;
						}
					}
				}
				if ((now & 2) || now == o.state || (now & o.state) == o.state) {
					continue;
				}
				static const char* kState[4] = { "dormant", "shown", "completed (not shown)", "completed" };
				auto& c = add(Kind::kObjective, Via::kGame, Fmt("%08X - objective %u: %s (now %s)", q.formID, o.index, kState[o.state], kState[now & 3]), q.plugin,
					goodRuns ? 0 : 1,
					goodRuns ? "The game sets the objective as it was in the old save (SetObjectiveDisplayed, then SetObjectiveCompleted), after the "
					           "quest's stage: the Pip-Boy and the quest markers follow."
					         : "The quest is not running in the good save and no stage is set for it here: the game only changes objectives of "
					           "running quests, so this does nothing unless the quest runs by then.");
				form(c, q.plugin, q.local);
				c.objective = o.index;
				c.state = o.state;
				c.value = o.state;
				c.now = now;
				c.journal = true;
				c.order = q.order;
			}
		}
		return v;
	}

	std::string ApplyToFile(SaveFile& a_save, const Change& a_change)
	{
		if (a_change.via != Via::kFile) {
			return "this one goes into the running game";
		}
		switch (a_change.kind) {
		case Kind::kLevel:
			return ess::fnv::SetLevel(a_save, static_cast<int>(a_change.value));
		case Kind::kXP:
			return ess::fnv::SetScriptAV(a_save, kExperienceAV, static_cast<float>(a_change.value));
		case Kind::kSpecial:
			return ess::fnv::SetSpecial(a_save, a_change.index, static_cast<int>(a_change.value));
		case Kind::kCaps:
			return ess::fnv::SetCaps(a_save, static_cast<std::int32_t>(std::min<double>(a_change.value, 2147483647.0)));
		default:
			return "this one goes into the running game";
		}
	}
}
