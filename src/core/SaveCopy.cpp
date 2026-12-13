// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "SaveCopy.h"

#include "ByteIO.h"
#include "ChangeFormData.h"
#include "Ops.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <set>

namespace ess::savecopy
{
	namespace
	{
		template <class... A>
		std::string Fmt(const char* f, A... a)
		{
			char buf[512];
			std::snprintf(buf, sizeof(buf), f, a...);
			return buf;
		}

		bool Skyrim(const SaveFile& s) { return !s.isFO4() && !s.isSF(); }

		const GlobalData* Block(const SaveFile& s, std::uint32_t a_type)
		{
			for (const auto& g : s.table1) {
				if (g.type == a_type) {
					return &g;
				}
			}
			return nullptr;
		}
		GlobalData* Block(SaveFile& s, std::uint32_t a_type) { return const_cast<GlobalData*>(Block(static_cast<const SaveFile&>(s), a_type)); }

		std::uint32_t ReadVS(Reader& r)
		{
			const std::uint8_t b0 = r.u8();
			std::uint32_t      v = b0;
			switch (b0 & 3) {
			case 0: break;
			case 1: v |= std::uint32_t(r.u8()) << 8; break;
			case 2:
				v |= std::uint32_t(r.u8()) << 8;
				v |= std::uint32_t(r.u8()) << 16;
				v |= std::uint32_t(r.u8()) << 24;
				break;
			default: throw FormatError("invalid vsval", r.pos());
			}
			return v >> 2;
		}
		void WriteVS(Writer& w, std::uint32_t v)
		{
			if (v <= 0x3F) {
				w.u8(static_cast<std::uint8_t>(v << 2));
			} else if (v <= 0x3FFF) {
				w.u16(static_cast<std::uint16_t>((v << 2) | 1));
			} else {
				w.u32((v << 2) | 2);
			}
		}

		// a form ID's RefID in this save: found in its form ID table or added to it
		RefID RefFor(SaveFile& s, std::uint32_t a_formID)
		{
			RefID r;
			if (a_formID == 0) {
				return r;
			}
			if ((a_formID >> 24) == 0xFF) {
				r.data = (2u << 22) | (a_formID & 0x3FFFFF);  // created form
				return r;
			}
			if ((a_formID >> 24) == 0 && a_formID <= 0x3FFFFF) {
				r.data = (1u << 22) | a_formID;  // Skyrim.esm: by number, as the game writes it
				return r;
			}
			for (std::size_t i = 0; i < s.formIDs.size(); ++i) {
				if (s.formIDs[i] == a_formID) {
					r.data = static_cast<std::uint32_t>(i + 1);
					return r;
				}
			}
			if (s.formIDs.size() + 1 >= 0x3FFFFF) {
				throw std::runtime_error("the save's form ID table is full");
			}
			s.formIDs.push_back(a_formID);
			r.data = static_cast<std::uint32_t>(s.formIDs.size());
			return r;
		}

		std::uint64_t Key(std::uint32_t a_formID, std::uint8_t a_type) { return (std::uint64_t(a_formID) << 8) | a_type; }

		std::size_t Stored(const ChangeForm& c) { return c.length2 ? c.length2 : c.data.size(); }

		const ChangeForm* FindCF(const SaveFile& s, std::uint32_t a_formID, std::uint8_t a_type, std::size_t* a_index = nullptr)
		{
			for (std::size_t i = 0; i < s.changeForms.size(); ++i) {
				const auto& c = s.changeForms[i];
				if (c.typeCode() == a_type && s.formIDOf(c.refID) == a_formID) {
					if (a_index) {
						*a_index = i;
					}
					return &c;
				}
			}
			return nullptr;
		}

		void Refs(const cf::Node& n, std::vector<const cf::Node*>& out)
		{
			if (n.isRef && n.at != UINT32_MAX) {
				out.push_back(&n);
			}
			for (const auto& k : n.kids) {
				Refs(k, out);
			}
		}

		std::string Plugin(const SaveFile& s, std::uint32_t a_formID) { return s.pluginOf(a_formID); }
	}

	// ---------------------------------------------------------------------------------------------
	// Misc Stats
	// ---------------------------------------------------------------------------------------------

	bool HasMiscStats(const SaveFile& a_save) { return Skyrim(a_save) && Block(a_save, 0) != nullptr; }

	std::vector<MiscStat> ReadMiscStats(const SaveFile& a_save)
	{
		std::vector<MiscStat> out;
		const auto*           b = Skyrim(a_save) ? Block(a_save, 0) : nullptr;
		if (!b) {
			return out;
		}
		Reader r(b->raw.data(), b->raw.size());
		const auto n = r.u32();
		if (n > 100000) {
			throw FormatError("implausible Misc Stats count " + std::to_string(n), 0);
		}
		out.reserve(n);
		for (std::uint32_t i = 0; i < n; ++i) {
			MiscStat m;
			m.name = r.wstring();
			m.category = r.u8();
			m.value = static_cast<std::int32_t>(r.u32());
			out.push_back(std::move(m));
		}
		if (r.remaining()) {
			throw FormatError("Misc Stats: " + std::to_string(r.remaining()) + " bytes left over", r.pos());
		}
		return out;
	}

	void WriteMiscStats(SaveFile& a_save, const std::vector<MiscStat>& a_stats)
	{
		auto* b = Skyrim(a_save) ? Block(a_save, 0) : nullptr;
		if (!b) {
			throw std::runtime_error("this save has no Misc Stats");
		}
		Writer w;
		w.u32(static_cast<std::uint32_t>(a_stats.size()));
		for (const auto& m : a_stats) {
			w.u16(static_cast<std::uint16_t>(m.name.size()));
			w.raw(m.name.data(), m.name.size());
			w.u8(m.category);
			w.i32(m.value);
		}
		b->raw = std::move(w.buf);
	}

	const char* MiscCategoryName(std::uint8_t a_category)
	{
		switch (a_category) {
		case 0: return "General";
		case 1: return "Quest";
		case 2: return "Combat";
		case 3: return "Magic";
		case 4: return "Crafting";
		case 5: return "Crime";
		case 6: return "DLC";
		default: return "Other";
		}
	}

	// ---------------------------------------------------------------------------------------------
	// global variables
	// ---------------------------------------------------------------------------------------------

	bool HasGlobals(const SaveFile& a_save) { return Skyrim(a_save) && Block(a_save, 3) != nullptr; }

	std::vector<Global> ReadGlobals(const SaveFile& a_save)
	{
		std::vector<Global> out;
		const auto*         b = Skyrim(a_save) ? Block(a_save, 3) : nullptr;
		if (!b) {
			return out;
		}
		Reader     r(b->raw.data(), b->raw.size());
		const auto n = ReadVS(r);
		if (n > 1000000) {
			throw FormatError("implausible global variable count " + std::to_string(n), 0);
		}
		out.reserve(n);
		for (std::uint32_t i = 0; i < n; ++i) {
			const auto id = RefID::read(r);
			Global     g;
			g.formID = a_save.formIDOf(id);
			g.value = r.f32();
			out.push_back(g);
		}
		if (r.remaining()) {
			throw FormatError("Global variables: " + std::to_string(r.remaining()) + " bytes left over", r.pos());
		}
		return out;
	}

	void WriteGlobals(SaveFile& a_save, const std::vector<Global>& a_globals)
	{
		auto* b = Skyrim(a_save) ? Block(a_save, 3) : nullptr;
		if (!b) {
			throw std::runtime_error("this save has no global variables block");
		}
		Writer w;
		WriteVS(w, static_cast<std::uint32_t>(a_globals.size()));
		for (const auto& g : a_globals) {
			RefFor(a_save, g.formID).write(w);
			w.f32(g.value);
		}
		b->raw = std::move(w.buf);
	}

	// ---------------------------------------------------------------------------------------------
	// load orders
	// ---------------------------------------------------------------------------------------------

	std::uint32_t Translate(const SaveFile& a_from, const SaveFile& a_to, std::uint32_t a_formID)
	{
		const std::uint32_t top = a_formID >> 24;
		if (a_formID == 0 || top == 0xFF) {
			return a_formID;
		}
		auto find = [](const std::vector<std::string>& v, const std::string& n) -> std::int64_t {
			for (std::size_t i = 0; i < v.size(); ++i) {
				if (v[i].size() == n.size() && std::equal(v[i].begin(), v[i].end(), n.begin(), [](char x, char y) {
						return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
					})) {
					return static_cast<std::int64_t>(i);
				}
			}
			return -1;
		};
		if (top == 0xFE && a_from.plugins.hasLite) {
			const auto idx = (a_formID >> 12) & 0xFFF;
			if (idx >= a_from.plugins.lite.size()) {
				return 0;
			}
			const auto j = find(a_to.plugins.lite, a_from.plugins.lite[idx]);
			return j < 0 ? 0 : 0xFE000000u | (static_cast<std::uint32_t>(j) << 12) | (a_formID & 0xFFF);
		}
		if (top >= a_from.plugins.full.size()) {
			return 0;
		}
		const auto j = find(a_to.plugins.full, a_from.plugins.full[top]);
		return j < 0 || j >= 0xFE ? 0 : (static_cast<std::uint32_t>(j) << 24) | (a_formID & 0xFFFFFF);
	}

	// ---------------------------------------------------------------------------------------------
	// change forms
	// ---------------------------------------------------------------------------------------------

	bool IsPlayerForm(std::uint32_t a_formID) { return a_formID == 0x14 || a_formID == 0x7; }

	std::vector<FormDiff> DiffChangeForms(const SaveFile& a_this, const SaveFile& a_other)
	{
		std::unordered_map<std::uint64_t, std::size_t> mine;
		mine.reserve(a_this.changeForms.size());
		for (std::size_t i = 0; i < a_this.changeForms.size(); ++i) {
			const auto& c = a_this.changeForms[i];
			mine[Key(a_this.formIDOf(c.refID), c.typeCode())] = i;
		}
		std::vector<FormDiff>   out;
		std::set<std::size_t>   matched;
		for (const auto& c : a_other.changeForms) {
			const auto otherID = a_other.formIDOf(c.refID);
			if (!otherID) {
				continue;
			}
			FormDiff d;
			d.otherFormID = otherID;
			d.formID = Translate(a_other, a_this, otherID);
			d.type = c.typeCode();
			d.typeName = a_other.cfTypeName(c);
			d.inOther = true;
			d.sizeOther = Stored(c);
			if (d.formID) {
				if (const auto it = mine.find(Key(d.formID, d.type)); it != mine.end()) {
					matched.insert(it->second);
					const auto& m = a_this.changeForms[it->second];
					d.inThis = true;
					d.sizeThis = Stored(m);
					// same data and the same links: nothing to copy. The bytes of a form that links to other forms can differ
					// only because the two saves number their form ID tables differently; those still count as different.
					if (m.changeFlags == c.changeFlags && m.version == c.version && m.length2 == c.length2 && m.data == c.data) {
						continue;
					}
				}
			}
			out.push_back(std::move(d));
		}
		for (std::size_t i = 0; i < a_this.changeForms.size(); ++i) {
			if (matched.contains(i)) {
				continue;
			}
			const auto& c = a_this.changeForms[i];
			FormDiff    d;
			d.formID = a_this.formIDOf(c.refID);
			if (!d.formID) {
				continue;
			}
			d.otherFormID = Translate(a_this, a_other, d.formID);
			d.type = c.typeCode();
			d.typeName = a_this.cfTypeName(c);
			d.inThis = true;
			d.sizeThis = Stored(c);
			out.push_back(std::move(d));
		}
		std::sort(out.begin(), out.end(), [](const FormDiff& x, const FormDiff& y) {
			return x.typeName != y.typeName ? x.typeName < y.typeName : x.formID != y.formID ? x.formID < y.formID : x.otherFormID < y.otherFormID;
		});
		return out;
	}

	namespace
	{
		// lookups for one copy job (built once: a save has tens of thousands of change forms)
		struct Job
		{
			const SaveFile&                                 other;
			SaveFile&                                       mine;
			std::unordered_map<std::uint64_t, std::size_t>  otherByKey;   // (form ID, type) -> index in other
			std::unordered_map<std::uint32_t, std::size_t>  mineByForm;   // form ID -> index in mine
			std::unordered_map<std::uint32_t, std::uint32_t> table;       // form ID -> index + 1 in mine's form ID table
			std::set<std::uint32_t>                         busy;         // created forms being copied (a loop of links)

			Job(const SaveFile& a_other, SaveFile& a_mine) :
				other(a_other), mine(a_mine)
			{
				otherByKey.reserve(other.changeForms.size());
				for (std::size_t i = 0; i < other.changeForms.size(); ++i) {
					const auto& c = other.changeForms[i];
					otherByKey.emplace(Key(other.formIDOf(c.refID), c.typeCode()), i);
				}
				reindexMine();
				for (std::size_t i = 0; i < mine.formIDs.size(); ++i) {
					table.emplace(mine.formIDs[i], static_cast<std::uint32_t>(i + 1));
				}
			}
			void reindexMine()
			{
				mineByForm.clear();
				mineByForm.reserve(mine.changeForms.size());
				for (std::size_t i = 0; i < mine.changeForms.size(); ++i) {
					mineByForm.emplace(mine.formIDOf(mine.changeForms[i].refID), i);
				}
			}

			// the RefID the game would write for a form: Skyrim.esm forms by number, made-in-game forms by number,
			// everything else through the form ID table (added to it when missing)
			RefID refFor(std::uint32_t a_formID)
			{
				RefID r;
				if (a_formID == 0) {
					return r;
				}
				const auto top = a_formID >> 24;
				if (top == 0xFF) {
					r.data = (2u << 22) | (a_formID & 0x3FFFFF);
					return r;
				}
				if (top == 0 && a_formID <= 0x3FFFFF) {
					r.data = (1u << 22) | a_formID;
					return r;
				}
				if (const auto it = table.find(a_formID); it != table.end()) {
					r.data = it->second;
					return r;
				}
				if (mine.formIDs.size() + 1 >= 0x3FFFFF) {
					throw std::runtime_error("the save's form ID table is full");
				}
				mine.formIDs.push_back(a_formID);
				r.data = static_cast<std::uint32_t>(mine.formIDs.size());
				table.emplace(a_formID, r.data);
				return r;
			}

			const ChangeForm* otherCF(std::uint32_t a_formID, std::uint8_t a_type) const
			{
				const auto it = otherByKey.find(Key(a_formID, a_type));
				return it == otherByKey.end() ? nullptr : &other.changeForms[it->second];
			}
			const ChangeForm* otherCreated(std::uint32_t a_formID) const  // any type
			{
				const std::uint32_t want = (2u << 22) | (a_formID & 0x3FFFFF);
				for (const auto& c : other.changeForms) {
					if (c.refID.data == want) {
						return &c;
					}
				}
				return nullptr;
			}
			bool mineHas(std::uint32_t a_formID) const { return mineByForm.contains(a_formID); }

			// a made-in-game form this save lacks: brought over too, when the other save has it
			std::string needCreated(std::uint32_t a_formID, std::vector<std::uint32_t>& a_also)
			{
				if (mineHas(a_formID) || busy.contains(a_formID)) {
					return {};
				}
				const auto* c = otherCreated(a_formID);
				if (!c) {
					return {};  // the other save has no record of it either: the link is copied as that save has it
				}
				const auto why = copy(a_formID, c->typeCode(), a_also);
				if (!why.empty()) {
					return Fmt("it needs the made-in-game form %08X, which could not be brought over: ", a_formID) + why;
				}
				a_also.push_back(a_formID);
				return {};
			}

			std::string copy(std::uint32_t a_otherFormID, std::uint8_t a_type, std::vector<std::uint32_t>& a_also)
			{
				if (IsPlayerForm(a_otherFormID)) {
					return "the player's own record is not copied here (use Transplant for the character)";
				}
				const auto* src = otherCF(a_otherFormID, a_type);
				if (!src) {
					return "the other save has no such change form";
				}
				const auto myID = Translate(other, mine, a_otherFormID);
				if (!myID) {
					return "its plugin (" + Plugin(other, a_otherFormID) + ") is not in this save";
				}
				if (const auto it = mineByForm.find(myID); it != mineByForm.end() && mine.changeForms[it->second].typeCode() != a_type) {
					return Fmt("this save keeps that form as a different kind of change form (%s)", mine.cfTypeName(mine.changeForms[it->second]));
				}
				std::vector<std::uint8_t> body;
				std::string               why;
				if (!cf::TryBody(*src, body, &why)) {
					return "its data in the other save is damaged (" + why + ")";
				}
				const auto d = cf::Decode(other, *src);
				if (!d.supported) {
					return Fmt("ReSaver Plus cannot read %s change forms yet, so it cannot fix the links inside it", other.cfTypeName(*src));
				}
				if (!d.complete) {
					return "ReSaver Plus could not read all of it (" + (d.error.empty() ? std::string("unknown data") : d.error) +
					       "), so not every link in it can be fixed";
				}
				if ((myID >> 24) == 0xFF) {
					busy.insert(myID);
				}
				struct Busy
				{
					std::set<std::uint32_t>& s;
					std::uint32_t            id;
					~Busy() { s.erase(id); }
				} guard{ busy, myID };

				// every link: where it is and the form it names in this save; made-in-game forms it needs come too
				std::vector<const cf::Node*> refs;
				Refs(d.root, refs);
				std::vector<std::pair<std::uint32_t, std::uint32_t>> rewrite;  // offset, form ID in this save
				for (const auto* n : refs) {
					const RefID r{ n->refRaw };
					if (n->at + 3 > body.size()) {
						return "a link lies outside its data";
					}
					if (r.type() == RefID::Type::kFormIdx) {
						if (r.value() == 0) {
							continue;
						}
						const auto fid = other.formIDOf(r);
						if (!fid) {
							return Fmt("a link in it (%s) points at nothing in the other save", n->label.c_str());
						}
						const auto to = Translate(other, mine, fid);
						if (!to) {
							return Fmt("it links to %08X of %s, which is not in this save", fid, Plugin(other, fid).c_str());
						}
						if ((to >> 24) == 0xFF) {
							if (auto w = needCreated(to, a_also); !w.empty()) {
								return w;
							}
						}
						rewrite.push_back({ n->at, to });
					} else if (r.type() == RefID::Type::kCreated) {
						if (auto w = needCreated(0xFF000000u | r.value(), a_also); !w.empty()) {
							return w;
						}
					}
					// default (Skyrim.esm, the same in every save) and none stay as they are
				}

				for (const auto& [at, fid] : rewrite) {
					const auto id = refFor(fid);
					body[at] = static_cast<std::uint8_t>(id.data >> 16);
					body[at + 1] = static_cast<std::uint8_t>(id.data >> 8);
					body[at + 2] = static_cast<std::uint8_t>(id.data);
				}
				ChangeForm out = *src;
				out.refID = refFor(myID);
				cf::SetBody(out, body);
				if (const auto it = mineByForm.find(myID); it != mineByForm.end()) {
					mine.changeForms[it->second] = std::move(out);
				} else {
					mine.changeForms.push_back(std::move(out));
					mineByForm.emplace(myID, mine.changeForms.size() - 1);
				}
				return {};
			}
		};
	}

	std::vector<CopyResult> CopyChangeForms(const SaveFile& a_other, SaveFile& a_this, const std::vector<std::pair<std::uint32_t, std::uint8_t>>& a_items)
	{
		std::vector<CopyResult> out;
		if (!Skyrim(a_other) || !Skyrim(a_this)) {
			for (const auto& [f, t] : a_items) {
				out.push_back({ f, t, "only Skyrim saves", {} });
			}
			return out;
		}
		Job job(a_other, a_this);
		for (const auto& [f, t] : a_items) {
			CopyResult r{ f, t, {}, {} };
			r.why = job.copy(f, t, r.alsoCopied);
			out.push_back(std::move(r));
		}
		a_this.reindexChangeForms();
		return out;
	}

	std::string CopyChangeForm(const SaveFile& a_other, SaveFile& a_this, std::uint32_t a_otherFormID, std::uint8_t a_type)
	{
		return CopyChangeForms(a_other, a_this, { { a_otherFormID, a_type } }).front().why;
	}

	std::string ResetChangeForm(SaveFile& a_this, std::uint32_t a_formID, std::uint8_t a_type)
	{
		if (IsPlayerForm(a_formID)) {
			return "the player's own record cannot go back to a new game's";
		}
		const auto* c = FindCF(a_this, a_formID, a_type);
		if (!c) {
			return {};  // already as in a new game
		}
		ops::DeleteChangeForms(a_this, { c->refID.data });
		return {};
	}
}
