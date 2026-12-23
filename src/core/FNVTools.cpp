// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Fallout New Vegas tools on decoded change forms (FNVTools.h).
#include "FNVTools.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ess::fnv
{
	const char* const kActorValueNames[77] = {
		// FalloutNV actor value codes (GECK wiki, Actor Value Codes); the save's player lists are in this order
		"Aggression", "Confidence", "Energy", "Responsibility", "Mood", "Strength", "Perception", "Endurance", "Charisma",
		"Intelligence", "Agility", "Luck", "ActionPoints", "CarryWeight", "CritChance", "HealRate", "Health", "MeleeDamage",
		"DamageResist", "PoisonResist", "RadResist", "SpeedMult", "Fatigue", "Karma", "XP", "PerceptionCondition",
		"EnduranceCondition", "LeftAttackCondition", "RightAttackCondition", "LeftMobilityCondition", "RightMobilityCondition",
		"BrainCondition", "Barter", "BigGuns", "EnergyWeapons", "Explosives", "Lockpick", "Medicine", "MeleeWeapons", "Repair",
		"Science", "Guns", "Sneak", "Speech", "Survival", "Unarmed", "InventoryWeight", "Paralysis", "Invisibility", "Chameleon",
		"NightEye", "Turbo", "FireResist", "WaterBreathing", "RadiationRads", "BloodyMess", "UnarmedDamage", "Assistance",
		"ElectricResist", "FrostResist", "EnergyResist", "EmpResist", "Variable01", "Variable02", "Variable03", "Variable04",
		"Variable05", "Variable06", "Variable07", "Variable08", "Variable09", "Variable10", "IgnoreCrippledLimbs", "Dehydration",
		"Hunger", "SleepDeprivation", "DamageThreshold"
	};

	namespace
	{
		std::uint32_t FormOf(const SaveFile& a_save, std::uint32_t a_raw) { return a_raw ? a_save.formIDOf(RefID{ a_raw }) : 0; }

		bool IsRef(std::uint8_t t) { return t <= kPFLA; }

		ChangeForm* Find(SaveFile& a_save, std::uint32_t a_formID, std::uint8_t a_type)
		{
			for (auto& c : a_save.changeForms) {
				if (c.typeCode() == a_type && a_save.formIDOf(c.refID) == a_formID) {
					return &c;
				}
			}
			return nullptr;
		}

		// replaces a change form's data and checks that it still decodes exactly; restores it if not
		std::string Commit(const SaveFile& a_save, ChangeForm& a_cf, std::vector<std::uint8_t> a_data, std::uint32_t a_flags)
		{
			const auto saved = a_cf;
			a_cf.data = std::move(a_data);
			a_cf.changeFlags = a_flags;
			a_cf.length1 = static_cast<std::uint32_t>(a_cf.data.size());
			const auto d = Decode(a_save, a_cf);
			if (!d.ok) {
				a_cf = saved;
				return "the changed record did not read back (" + d.error + "): nothing changed";
			}
			return {};
		}
	}

	std::vector<quests::QuestState> QuestStates(const SaveFile& a_save)
	{
		std::vector<quests::QuestState> out;
		for (const auto& c : a_save.changeForms) {
			if (c.typeCode() != kQUST) {
				continue;
			}
			const auto d = Decode(a_save, c);
			quests::QuestState q;
			q.formID = a_save.formIDOf(c.refID);
			q.decoded = d.ok;
			if (d.ok) {
				q.hasFlags = d.hasQuestFlags;
				q.flags = d.questFlags;
				for (const auto& [s, done] : d.stages) {
					q.stages.emplace_back(static_cast<std::int16_t>(s), done);
				}
				for (const auto& [i, st] : d.objectives) {
					quests::ObjectiveState o;
					o.index = static_cast<std::int32_t>(i);
					o.state = static_cast<std::int32_t>(st);  // 1 shown, 2 completed, 3 completed and shown (as Skyrim's)
					q.objectives.push_back(o);
				}
			}
			out.push_back(std::move(q));
		}
		return out;
	}

	std::vector<cf::ActorPlace> Actors(const SaveFile& a_save)
	{
		std::vector<cf::ActorPlace> out;
		for (const auto& c : a_save.changeForms) {
			const auto t = c.typeCode();
			if (t != kACHR && t != kACRE) {
				continue;
			}
			cf::ActorPlace a;
			a.refRaw = c.refID.data;
			a.formID = a_save.formIDOf(c.refID);
			a.isPlayer = a.formID == 0x14;
			const auto d = Decode(a_save, c);
			if (d.initialKind >= 4) {
				a.hasPosition = true;
				a.cell = FormOf(a_save, d.space);
				std::memcpy(a.pos, d.pos, 12);
				std::memcpy(a.rot, d.rot, 12);
				a.baseObject = d.initialKind == 5 ? FormOf(a_save, d.createdBase) : 0;
				a.startCell = d.initialKind == 6 ? FormOf(a_save, d.editorCell) : 0;
			}
			out.push_back(a);
		}
		return out;
	}

	std::vector<cf::InventoryEntry> Inventories(const SaveFile& a_save)
	{
		std::vector<cf::InventoryEntry> out;
		for (const auto& c : a_save.changeForms) {
			const auto t = c.typeCode();
			if (t > kACRE || !(c.changeFlags & 0x08000020)) {
				continue;
			}
			const auto d = Decode(a_save, c);
			if (!d.ok) {
				continue;
			}
			for (const auto& it : d.items) {
				cf::InventoryEntry x;
				x.holderRefRaw = c.refID.data;
				x.holder = a_save.formIDOf(c.refID);
				x.holderType = t == kREFR ? 0 : 1;
				x.item = FormOf(a_save, it.itemRef);
				x.count = it.count;
				out.push_back(x);
			}
		}
		return out;
	}

	std::vector<cf::LeveledActor> LeveledActors(const SaveFile& a_save)
	{
		std::vector<cf::LeveledActor> out;
		for (const auto& c : a_save.changeForms) {
			if (c.typeCode() != kACHR && c.typeCode() != kACRE) {
				continue;
			}
			const auto d = Decode(a_save, c);
			for (const auto& e : d.extras) {
				if (e.type == 0x2E) {
					cf::LeveledActor l;
					l.refRaw = c.refID.data;
					l.formID = a_save.formIDOf(c.refID);
					l.base = FormOf(a_save, e.ref);
					l.templ = FormOf(a_save, e.ref2);
					out.push_back(l);
				}
			}
		}
		return out;
	}

	std::string RemoveItems(const SaveFile& a_save, ChangeForm& a_cf, const std::set<std::uint32_t>& a_items, std::size_t* a_removed)
	{
		if (a_removed) {
			*a_removed = 0;
		}
		const auto d = Decode(a_save, a_cf);
		if (!d.ok) {
			return "the record could not be read (" + d.error + ")";
		}
		if (!d.hasInventory) {
			return {};
		}
		std::vector<const Item*> keep;
		std::size_t              gone = 0;
		for (const auto& it : d.items) {
			if (a_items.contains(FormOf(a_save, it.itemRef))) {
				++gone;
			} else {
				keep.push_back(&it);
			}
		}
		if (!gone) {
			return {};
		}
		std::vector<std::uint8_t> nd(a_cf.data.begin(), a_cf.data.begin() + static_cast<std::ptrdiff_t>(d.inventorySpan.begin));
		const auto                cnt = VsvalBytes(static_cast<std::uint32_t>(keep.size()));
		nd.insert(nd.end(), cnt.begin(), cnt.end());
		for (const auto* it : keep) {
			nd.insert(nd.end(), a_cf.data.begin() + static_cast<std::ptrdiff_t>(it->span.begin), a_cf.data.begin() + static_cast<std::ptrdiff_t>(it->span.end));
		}
		nd.insert(nd.end(), a_cf.data.begin() + static_cast<std::ptrdiff_t>(d.inventorySpan.end), a_cf.data.end());
		if (auto why = Commit(a_save, a_cf, std::move(nd), a_cf.changeFlags); !why.empty()) {
			return why;
		}
		if (a_removed) {
			*a_removed = gone;
		}
		return {};
	}

	cf::HavokResult ResetHavok(SaveFile& a_save, bool a_dryRun)
	{
		cf::HavokResult r;
		for (auto& c : a_save.changeForms) {
			if (c.typeCode() != kREFR || !(c.changeFlags & 4)) {
				continue;
			}
			const auto d = Decode(a_save, c);
			if (!d.ok || !d.hasHavok) {
				++r.failed;
				continue;
			}
			if (a_dryRun) {
				++r.reset;
				continue;
			}
			std::vector<std::uint8_t> nd(c.data.begin(), c.data.begin() + static_cast<std::ptrdiff_t>(d.havokSpan.begin));
			nd.insert(nd.end(), c.data.begin() + static_cast<std::ptrdiff_t>(d.havokSpan.end), c.data.end());
			if (Commit(a_save, c, std::move(nd), (c.changeFlags & ~4u) | 2u).empty()) {
				++r.reset;
			} else {
				++r.failed;
			}
		}
		return r;
	}

	cf::PurifyResult PurifyFormLists(SaveFile& a_save, bool a_dryRun)
	{
		cf::PurifyResult r;
		for (auto& c : a_save.changeForms) {
			if (c.typeCode() != kFLST || !(c.changeFlags & 0x80000000)) {
				continue;
			}
			const auto d = Decode(a_save, c);
			if (!d.ok) {
				++r.failed;
				continue;
			}
			std::vector<std::uint32_t> keep;
			for (auto a : d.added) {
				if (a && FormOf(a_save, a)) {
					keep.push_back(a);
				}
			}
			const auto nulls = d.added.size() - keep.size();
			if (!nulls) {
				continue;
			}
			r.entries += nulls;
			++r.forms;
			if (a_dryRun) {
				continue;
			}
			// the additions are the last part: form flags (u32|) when flag 1, then u32 count| and the refIDs
			std::vector<std::uint8_t> nd;
			if (c.changeFlags & 1) {
				nd.assign(c.data.begin(), c.data.begin() + 5);
			}
			const auto n = static_cast<std::uint32_t>(keep.size());
			nd.insert(nd.end(), reinterpret_cast<const std::uint8_t*>(&n), reinterpret_cast<const std::uint8_t*>(&n) + 4);
			nd.push_back('|');
			for (auto a : keep) {
				nd.push_back(static_cast<std::uint8_t>(a >> 16));
				nd.push_back(static_cast<std::uint8_t>(a >> 8));
				nd.push_back(static_cast<std::uint8_t>(a));
				nd.push_back('|');
			}
			if (!Commit(a_save, c, std::move(nd), c.changeFlags).empty()) {
				++r.failed;
				--r.forms;
				r.entries -= nulls;
			}
		}
		return r;
	}

	std::string MoveActorToPlayer(SaveFile& a_save, ChangeForm& a_cf)
	{
		const auto t = a_cf.typeCode();
		if (t != kACHR && t != kACRE) {
			return "this is not an actor";
		}
		if (a_save.formIDOf(a_cf.refID) == 0x14) {
			return "this is the player";
		}
		const auto* player = Find(a_save, 0x14, kACHR);
		if (!player) {
			return "this save has no record of the player";
		}
		const auto pd = Decode(a_save, *player);
		if (!pd.ok || pd.initialKind < 4) {
			return "the save has no position for the player";
		}
		const auto d = Decode(a_save, a_cf);
		if (!d.ok) {
			return "this actor could not be read completely (" + d.error + "): nothing changed";
		}
		if (d.initialKind < 4) {
			return "the game never moved this actor, so the save has no position for it (it stands where its plugin places it). Use the "
				   "console in game instead: prid <its form id>, then moveto player";
		}
		if (d.space != pd.space && d.initialKind == 4) {
			// a change of cell needs the game's record of the cell it started in (REFR_CELL_CHANGED: its editor cell and
			// that cell's grid), which only its plugin has
			return "this actor is in another cell or worldspace, and moving it there needs where its plugin placed it, which the "
				   "save does not hold. Use the console in game instead: prid <its form id>, then moveto player";
		}
		auto nd = a_cf.data;
		const float ang = pd.rot[2];
		const float pos[3] = { pd.pos[0] + 96.0f * std::sin(ang), pd.pos[1] + 96.0f * std::cos(ang), pd.pos[2] };
		const float rot[3] = { 0.0f, 0.0f, ang + 3.14159265f };
		const auto  at = d.initialSpan.begin;
		nd[at] = static_cast<std::uint8_t>(pd.space >> 16);
		nd[at + 1] = static_cast<std::uint8_t>(pd.space >> 8);
		nd[at + 2] = static_cast<std::uint8_t>(pd.space);
		std::memcpy(&nd[at + 3], pos, 12);
		std::memcpy(&nd[at + 15], rot, 12);
		return Commit(a_save, a_cf, std::move(nd), a_cf.changeFlags);
	}

	Player ReadPlayer(const SaveFile& a_save)
	{
		Player p;
		for (const auto& c : a_save.changeForms) {
			const auto fid = a_save.formIDOf(c.refID);
			if (fid == 0x14 && c.typeCode() == kACHR) {
				p.ref = &c;
			} else if (fid == 0x7 && c.typeCode() == kNPC_) {
				p.base = &c;
			}
		}
		if (!p.ref) {
			p.error = "the player's saved data (ACHR 00000014) is not in this save";
			return p;
		}
		p.refData = Decode(a_save, *p.ref);
		if (!p.refData.ok) {
			p.error = "the player's saved data could not be read: " + p.refData.error;
			return p;
		}
		for (int l = 0; l < 3; ++l) {
			float* dst = l == 0 ? p.tempAV : l == 1 ? p.scriptAV : p.damageAV;
			for (int i = 0; i < 77; ++i) {
				std::memcpy(&dst[i], &p.ref->data[p.refData.playerAVAt + static_cast<std::size_t>(l * 77 + i) * 5], 4);
			}
		}
		for (const auto& e : p.refData.extras) {
			if (e.type == 0x1D) {  // EXTRA_FOLLOWER: the actors following the player
				for (auto r : e.refs) {
					p.teammates.push_back(FormOf(a_save, r));
				}
			}
		}
		for (const auto& [r, rank] : p.refData.perks) {
			p.perks.emplace_back(FormOf(a_save, r), rank);
		}
		for (const auto& it : p.refData.items) {
			const auto f = FormOf(a_save, it.itemRef);
			p.items.emplace_back(f, it.count);
			if (f == 0xF) {
				p.hasCaps = true;
				p.caps = it.count;
			}
		}
		if (p.base) {
			p.baseData = Decode(a_save, *p.base);
			if (p.baseData.ok && p.baseData.hasAttributes) {
				p.hasSpecial = true;
				for (int i = 0; i < 7; ++i) {
					p.special[i] = p.base->data[p.baseData.attributesAt + static_cast<std::size_t>(i)];
				}
			}
			if (p.baseData.ok && p.baseData.hasBaseData) {
				std::int16_t lv;
				std::memcpy(&lv, &p.base->data[p.baseData.baseDataAt + 8], 2);
				p.hasLevel = true;
				p.level = lv;
			}
		}
		return p;
	}

	std::string SetCaps(SaveFile& a_save, std::int32_t a_caps)
	{
		auto* c = Find(a_save, 0x14, kACHR);
		if (!c) {
			return "the player's record is not in this save";
		}
		const auto d = Decode(a_save, *c);
		if (!d.ok) {
			return "the player's record could not be read (" + d.error + ")";
		}
		for (const auto& it : d.items) {
			if (FormOf(a_save, it.itemRef) == 0xF) {
				auto nd = c->data;
				std::memcpy(&nd[it.countAt], &a_caps, 4);
				return Commit(a_save, *c, std::move(nd), c->changeFlags);
			}
		}
		return "the player carries no caps in this save yet (pick some up in the game first, then they can be changed here)";
	}

	std::string SetSpecial(SaveFile& a_save, int a_index, int a_value)
	{
		if (a_index < 0 || a_index > 6 || a_value < 1 || a_value > 10) {
			return "S.P.E.C.I.A.L. values go from 1 to 10";
		}
		auto* c = Find(a_save, 0x7, kNPC_);
		if (!c) {
			return "the player's base record (NPC_ 00000007) is not in this save";
		}
		const auto d = Decode(a_save, *c);
		if (!d.ok || !d.hasAttributes) {
			return "this save does not keep the player's S.P.E.C.I.A.L. (it is set when the character is made at Doc Mitchell's)";
		}
		auto nd = c->data;
		nd[d.attributesAt + static_cast<std::size_t>(a_index)] = static_cast<std::uint8_t>(a_value);
		return Commit(a_save, *c, std::move(nd), c->changeFlags);
	}

	std::string SetLevel(SaveFile& a_save, int a_level)
	{
		if (a_level < 1 || a_level > 32767) {
			return "the level goes from 1 to 32767";
		}
		auto* c = Find(a_save, 0x7, kNPC_);
		if (!c) {
			return "the player's base record (NPC_ 00000007) is not in this save";
		}
		const auto d = Decode(a_save, *c);
		if (!d.ok || !d.hasBaseData) {
			return "this save does not keep the player's level yet";
		}
		auto       nd = c->data;
		const auto lv = static_cast<std::int16_t>(a_level);
		std::memcpy(&nd[d.baseDataAt + 8], &lv, 2);
		if (auto why = Commit(a_save, *c, std::move(nd), c->changeFlags); !why.empty()) {
			return why;
		}
		// the load menu's level: the header's u32 after the name and the karma title
		auto&       raw = a_save.header.fnvRaw;
		std::size_t o = 4 + 1 + 64 + 1 + 15;  // version, language, width, height, save number
		for (int s = 0; s < 2 && o + 2 <= raw.size(); ++s) {
			std::uint16_t n;
			std::memcpy(&n, &raw[o], 2);
			o += 3 + n + 1;
		}
		if (o + 4 <= raw.size()) {
			const std::uint32_t v = static_cast<std::uint32_t>(a_level);
			std::memcpy(&raw[o], &v, 4);
			a_save.header.playerLevel = v;
		}
		return {};
	}

	std::string SetScriptAV(SaveFile& a_save, int a_av, float a_value)
	{
		if (a_av < 0 || a_av >= 77) {
			return "no such actor value";
		}
		auto* c = Find(a_save, 0x14, kACHR);
		if (!c) {
			return "the player's record is not in this save";
		}
		const auto d = Decode(a_save, *c);
		if (!d.ok || !d.player) {
			return "the player's record could not be read (" + d.error + ")";
		}
		auto nd = c->data;
		std::memcpy(&nd[d.playerAVAt + static_cast<std::size_t>(77 + a_av) * 5], &a_value, 4);
		return Commit(a_save, *c, std::move(nd), c->changeFlags);
	}
}
