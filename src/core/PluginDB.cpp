// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "PluginDB.h"
#include "Text.h"

#include "Bsa.h"
#include "ByteIO.h"
#include "Save.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace ess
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

		std::string U8(const std::filesystem::path& p)
		{
			const auto s = p.u8string();
			return std::string(s.begin(), s.end());
		}

		bool ReadFile(const std::filesystem::path& p, std::vector<std::uint8_t>& out)
		{
			std::ifstream f(p, std::ios::binary | std::ios::ate);
			if (!f) {
				return false;
			}
			const auto size = static_cast<std::size_t>(f.tellg());
			out.resize(size);
			f.seekg(0);
			return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size)));
		}

		bool Is(const std::uint8_t* t, const char* s) { return std::memcmp(t, s, 4) == 0; }

		// Only the groups of record types quests are about, one after the other behind the plugin's header: the same layout
		// as a whole plugin, without the 95% that is cells, landscape and dialogue
		bool ReadGroups(const std::filesystem::path& p, std::vector<std::uint8_t>& out, const std::vector<const char*>& wanted);
		bool ReadQuestGroups(const std::filesystem::path& p, std::vector<std::uint8_t>& out)
		{
			static const std::vector<const char*> wanted = { "QUST", "SCEN", "NPC_", "MISC", "WEAP", "ARMO", "AMMO", "BOOK", "KEYM", "ALCH", "INGR", "SCRL", "SLGM", "LVLI", "LVLN",
				"LCTN", "LCRT", "KYWD", "FACT", "PACK", "GLOB", "SPEL", "SHOU", "WOOP", "PERK", "ENCH", "FLST", "ACTI", "CONT", "DOOR", "FURN", "RACE", "OTFT", "FLOR", "LIGH", "TACT" };
			return ReadGroups(p, out, wanted);
		}
		bool ReadGroups(const std::filesystem::path& p, std::vector<std::uint8_t>& out, const std::vector<const char*>& wanted)
		{
			std::ifstream f(p, std::ios::binary);
			out.resize(24);
			if (!f || !f.read(reinterpret_cast<char*>(out.data()), 24) || !Is(out.data(), "TES4")) {
				return false;
			}
			auto size = [&](const std::uint8_t* h) {
				std::uint32_t v;
				std::memcpy(&v, h + 4, 4);
				return v;
			};
			const auto head = size(out.data());
			if (head > (1u << 26)) {
				return false;
			}
			out.resize(24 + std::size_t(head));
			if (head && !f.read(reinterpret_cast<char*>(out.data()) + 24, head)) {
				return false;
			}
			std::uint8_t g[24];
			while (f.read(reinterpret_cast<char*>(g), 24)) {
				const auto n = size(g);
				if (!Is(g, "GRUP") || n < 24) {
					break;
				}
				if (std::any_of(std::begin(wanted), std::end(wanted), [&](const char* w) { return Is(g + 8, w); })) {
					const auto at = out.size();
					out.resize(at + n);
					std::memcpy(out.data() + at, g, 24);
					if (n > 24 && !f.read(reinterpret_cast<char*>(out.data()) + at + 24, n - 24)) {
						return false;
					}
				} else {
					f.seekg(static_cast<std::streamoff>(n) - 24, std::ios::cur);
				}
			}
			return true;
		}

		bool IsPlacedRef(const std::uint8_t* t)
		{
			static const char* refs[] = { "REFR", "ACHR", "PGRE", "PMIS", "PHZD", "PARW", "PBAR", "PBEA", "PCON", "PFLA" };
			for (const char* r : refs) {
				if (Is(t, r)) {
					return true;
				}
			}
			return false;
		}

		bool Skip(const std::uint8_t* t) { return Is(t, "LAND") || Is(t, "NAVM") || Is(t, "NAVI"); }

		std::uint32_t U32(const std::uint8_t* p)
		{
			std::uint32_t v;
			std::memcpy(&v, p, 4);
			return v;
		}

		// a .strings table: id -> text
		std::unordered_map<std::uint32_t, std::string> ReadStrings(const std::vector<std::uint8_t>& d)
		{
			std::unordered_map<std::uint32_t, std::string> out;
			if (d.size() < 8) {
				return out;
			}
			const auto count = U32(d.data()), size = U32(d.data() + 4);
			const std::size_t dataStart = 8 + std::size_t(count) * 8;
			if (dataStart > d.size()) {
				return out;
			}
			out.reserve(count);
			for (std::uint32_t i = 0; i < count; ++i) {
				const auto id = U32(d.data() + 8 + i * 8), off = U32(d.data() + 12 + i * 8);
				std::size_t p = dataStart + off;
				if (off >= size || p >= d.size()) {
					continue;
				}
				const auto* s = reinterpret_cast<const char*>(d.data() + p);
				const auto  n = strnlen(s, d.size() - p);
				out.emplace(id, std::string(s, n));
			}
			return out;
		}
	}

	namespace
	{
		// a .dlstrings / .ilstrings table: id -> text, each entry stored as u32 length + text
		std::unordered_map<std::uint32_t, std::string> ReadLengthStrings(const std::vector<std::uint8_t>& d)
		{
			std::unordered_map<std::uint32_t, std::string> out;
			if (d.size() < 8) {
				return out;
			}
			const auto        count = U32(d.data()), size = U32(d.data() + 4);
			const std::size_t dataStart = 8 + std::size_t(count) * 8;
			if (dataStart > d.size()) {
				return out;
			}
			out.reserve(count);
			for (std::uint32_t i = 0; i < count; ++i) {
				const auto  id = U32(d.data() + 8 + i * 8), off = U32(d.data() + 12 + i * 8);
				std::size_t p = dataStart + off;
				if (off >= size || p + 4 > d.size()) {
					continue;
				}
				const auto len = U32(d.data() + p);
				p += 4;
				if (p + len > d.size()) {
					continue;
				}
				const auto* s = reinterpret_cast<const char*>(d.data() + p);
				out.emplace(id, std::string(s, strnlen(s, len)));
			}
			return out;
		}
	}

	std::string GameTextToUtf8(const std::string& a_text) { return text::ToUtf8(a_text); }

	std::unordered_map<std::uint32_t, std::string> ReadStringsTable(const std::vector<std::uint8_t>& a_data) { return ReadStrings(a_data); }


	void PrepareInput(const SaveFile& a_save, PluginDB::Input& a_in)
	{
		a_in.full = a_save.plugins.full;
		a_in.lite = a_save.plugins.lite;
		a_in.wantedRefs.clear();
		for (auto id : a_save.formIDs) {
			a_in.wantedRefs.insert(id);
		}
		for (const auto& cf : a_save.changeForms) {
			if (const auto id = a_save.formIDOf(cf.refID)) {
				a_in.wantedRefs.insert(id);
			}
		}
		if (const auto* p = a_save.papyrus()) {
			for (const auto& i : p->instances) {
				if (const auto id = a_save.formIDOf(i.refID)) {
					a_in.wantedRefs.insert(id);
				}
			}
		}
	}

	std::uint32_t PluginDB::addString(const std::string& s)
	{
		const auto off = static_cast<std::uint32_t>(_pool.size());
		_pool.insert(_pool.end(), s.begin(), s.end());
		_pool.push_back('\0');
		return off;
	}

	namespace
	{
		std::uint64_t GridKey(std::uint32_t a_ws, std::int32_t a_x, std::int32_t a_y)
		{
			return (static_cast<std::uint64_t>(a_ws) << 32) ^ (static_cast<std::uint64_t>(static_cast<std::uint16_t>(a_x)) << 16) ^
			       static_cast<std::uint16_t>(a_y);
		}
	}

	void PluginDB::load(const Input& a_in, Progress& a_progress)
	{
		if (a_in.sf) {
			loadStarfield(a_in, a_progress);
			return;
		}
		_sf = false;
		_forms.clear();
		_cells.clear();
		_cellAt.clear();
		_quests.clear();
		_questRefs.clear();
		_globals.clear();
		_pool.clear();
		_plugins.clear();
		_readOk.clear();
		missing.clear();
		errors.clear();
		pluginsRead = recordsRead = 0;

		// runtime base of every plugin: full -> index << 24, light -> 0xFE000000 | index << 12
		struct Slot
		{
			bool          light;
			std::uint32_t index;
		};
		std::unordered_map<std::string, Slot> slots;
		std::vector<std::pair<std::string, Slot>> order;
		for (std::size_t i = 0; i < a_in.full.size(); ++i) {
			order.push_back({ a_in.full[i], { false, static_cast<std::uint32_t>(i) } });
		}
		for (std::size_t i = 0; i < a_in.lite.size(); ++i) {
			order.push_back({ a_in.lite[i], { true, static_cast<std::uint32_t>(i) } });
		}
		for (const auto& [n, s] : order) {
			slots.emplace(Lower(n), s);
		}
		auto runtime = [](const Slot& s, std::uint32_t low) -> std::uint32_t {
			return s.light ? (0xFE000000u | (s.index << 12) | (low & 0xFFF)) : ((s.index << 24) | (low & 0xFFFFFF));
		};

		a_progress.total = order.size();
		_plugins.reserve(order.size());
		std::vector<std::uint8_t> file, inflated;
		for (std::size_t pi = 0; pi < order.size(); ++pi) {
			if (a_progress.cancel) {
				break;
			}
			const auto& [pluginName, self] = order[pi];
			_plugins.push_back(pluginName);
			{
				std::lock_guard l(a_progress.m);
				a_progress.current = pluginName;
			}
			const auto path = a_in.findPlugin ? a_in.findPlugin(pluginName) : a_in.src().pluginPath(pluginName);
			if (!path || !(a_in.questsOnly ? ReadQuestGroups(*path, file) : ReadFile(*path, file)) || file.size() < 24 || !Is(file.data(), "TES4")) {
				missing.push_back(pluginName);
				++a_progress.done;
				continue;
			}
			try {
				// ---- TES4 header: flags and masters
				const auto hdrFlags = U32(file.data() + 8);
				const bool localized = hdrFlags & 0x80;
				const auto tes4Size = U32(file.data() + 4);
				std::vector<const Slot*> masters;
				{
					Reader r(file.data() + 24, std::min<std::size_t>(tes4Size, file.size() - 24));
					std::uint32_t big = 0;
					while (r.remaining() >= 6) {
						auto t = r.here();
						r.seek(r.pos() + 4);
						std::uint32_t len = r.u16();
						if (big) {
							len = big;
							big = 0;
						}
						r.need(len);
						if (Is(t, "XXXX") && len == 4) {
							big = U32(r.here());
						} else if (Is(t, "MAST")) {
							std::string m(reinterpret_cast<const char*>(r.here()), len);
							while (!m.empty() && m.back() == '\0') {
								m.pop_back();
							}
							auto it = slots.find(Lower(m));
							masters.push_back(it == slots.end() ? nullptr : &it->second);
						}
						r.seek(r.pos() + len);
					}
				}
				// ---- localized names (.strings); journal text comes from .dlstrings, read only when needed
				const auto stem = Lower(U8(text::PathFrom(pluginName).stem()));
				auto loadStrings = [&](const char* a_ext) {
					std::unordered_map<std::uint32_t, std::string> table;
					// the game's language, then English, then any language the plugin has (an install in one language
					// only, with no sLanguage line in the INI: Steam chose the language)
					std::vector<std::string> langs{ Lower(a_in.language), std::string(a_in.fo4 ? "en" : "english") };
					const std::string prefix = stem + "_";
					for (const auto& [key, loc] : a_in.src().stringsFiles) {
						if (key.size() > prefix.size() + std::strlen(a_ext) && key.rfind(prefix, 0) == 0 && key.ends_with(a_ext)) {
							auto l = key.substr(prefix.size(), key.size() - prefix.size() - std::strlen(a_ext));
							if (std::find(langs.begin(), langs.end(), l) == langs.end()) {
								langs.push_back(std::move(l));
							}
						}
					}
					std::sort(langs.begin() + 2, langs.end());  // (the same choice every time)
					for (const auto& lang : langs) {
						if (a_in.readAsset) {
							if (const auto data = a_in.readAsset("strings\\" + prefix + lang + a_ext); !data.empty()) {
								table = std::strcmp(a_ext, ".strings") != 0 ? ReadLengthStrings(data) : ReadStrings(data);
							}
							if (!table.empty()) {
								const unsigned cp = text::LanguageCodePage(lang);
								for (auto& [id, t] : table) {
									t = text::ToUtf8(t, cp);
								}
								break;
							}
							continue;
						}
						auto it = a_in.src().stringsFiles.find(prefix + lang + a_ext);
						if (it == a_in.src().stringsFiles.end()) {
							continue;
						}
						try {
							std::vector<std::uint8_t> data;
							if (it->second.bsaEntry.empty()) {
								ReadFile(it->second.file, data);
							} else {
								BsaArchive bsa(it->second.file);
								if (const auto* e = bsa.find(it->second.bsaEntry)) {
									data = bsa.extract(*e);
								}
							}
							// .dlstrings / .ilstrings entries carry a 4-byte length before the text
							if (std::strcmp(a_ext, ".strings") != 0) {
								table = ReadLengthStrings(data);
							} else {
								table = ReadStrings(data);
							}
						} catch (const std::exception& e) {
							errors.push_back(pluginName + " " + a_ext + ": " + e.what());
						}
						if (!table.empty()) {
							// to UTF-8 here: text that is not UTF-8 is in the code page of the file's language (English
							// strings files are Windows-1252, e.g. Fallout4_en.STRINGS' 0xA4 / 0xE9), whatever Windows uses
							const unsigned cp = text::LanguageCodePage(lang);
							for (auto& [id, t] : table) {
								t = text::ToUtf8(t, cp);
							}
							break;
						}
					}
					return table;
				};
				std::unordered_map<std::uint32_t, std::string> strings;
				if (localized) {
					strings = loadStrings(".strings");
				}
				// quests of this plugin whose journal text is a .dlstrings id: (quest, stage index, log index, id)
				struct PendingText
				{
					std::uint32_t quest;
					std::size_t   stage, log;
					std::uint32_t id;
				};
				std::vector<PendingText> pendingLogs;
				struct PendingObj
				{
					std::uint32_t quest;
					std::size_t   obj;
					std::uint32_t id;
				};
				std::vector<PendingObj> pendingObjs;
				std::vector<PendingObj> pendingDesc;  // quest descriptions (obj unused)

				auto toRuntime = [&](std::uint32_t raw, std::uint32_t& out) {
					const auto m = raw >> 24;
					const Slot* s = m < masters.size() ? masters[m] : &self;
					if (!s) {
						return false;
					}
					out = runtime(*s, raw);
					return true;
				};

				// ---- the references quest aliases are forced to (ALFR): collected first, as the QUST group comes after the
				// cells in a plugin (Skyrim.esm: CELL at 16 MB, WRLD at 52 MB, QUST at 237 MB), so those references are read
				// although the save does not name them (quest_info names them)
				{
					std::size_t gp = 24 + tes4Size;
					while (gp + 24 <= file.size()) {
						const auto* g = file.data() + gp;
						const auto  gsize = U32(g + 4);
						if (!Is(g, "GRUP") || gsize < 24) {
							break;
						}
						if (Is(g + 8, "QUST")) {
							const std::size_t gend = std::min<std::size_t>(gp + gsize, file.size());
							for (std::size_t rp = gp + 24; rp + 24 <= gend;) {
								const auto* h = file.data() + rp;
								if (Is(h, "GRUP")) {
									rp += 24;
									continue;
								}
								const auto rsize = U32(h + 4), rflags = U32(h + 8);
								const std::size_t rnext = rp + 24 + rsize;
								if (rnext > gend) {
									break;
								}
								if (Is(h, "QUST") && !(rflags & 0x20)) {
									const std::uint8_t* d = h + 24;
									std::size_t         n = rsize;
									std::vector<std::uint8_t> tmp;
									bool ok = true;
									if (rflags & 0x40000) {
										ok = false;
										if (n >= 4) {
											try {
												tmp = DecompressZlib(d + 4, n - 4, U32(d));
												d = tmp.data();
												n = tmp.size();
												ok = true;
											} catch (const std::exception&) {
											}
										}
									}
									std::uint32_t big = 0;
									for (std::size_t p = 0; ok && p + 6 <= n;) {
										std::uint16_t l16;
										std::memcpy(&l16, d + p + 4, 2);
										const std::uint32_t len = big ? big : l16;
										big = 0;
										if (p + 6 + len > n) {
											break;
										}
										if (Is(d + p, "XXXX") && len == 4) {
											big = U32(d + p + 6);
										} else if (Is(d + p, "ALFR") && len == 4) {
											std::uint32_t ref = 0;
											if (toRuntime(U32(d + p + 6), ref) && ref) {
												_questRefs.insert(ref);
											}
										}
										p += 6 + len;
									}
								}
								rp = rnext;
							}
							break;
						}
						gp += gsize;
					}
				}

				// ---- records
				std::size_t pos = 24 + tes4Size;
				const auto  plugIdx = static_cast<std::uint16_t>(_plugins.size() - 1);
				// the groups the reader is in (end offset, group type, label): a CELL's worldspace is the label of the
				// World Children group (type 1) around it
				struct Group
				{
					std::size_t   end;
					std::int32_t  type;
					std::uint32_t label;
				};
				std::vector<Group> groups;
				while (pos + 24 <= file.size()) {
					while (!groups.empty() && pos >= groups.back().end) {
						groups.pop_back();
					}
					const auto* h = file.data() + pos;
					if (Is(h, "GRUP")) {
						std::int32_t gtype;
						std::memcpy(&gtype, h + 12, 4);
						groups.push_back({ pos + U32(h + 4), gtype, U32(h + 8) });
						pos += 24;  // descend into the group
						continue;
					}
					const auto dataSize = U32(h + 4), flags = U32(h + 8), rawID = U32(h + 12);
					const auto next = pos + 24 + dataSize;
					if (next > file.size()) {
						break;
					}
					pos = next;
					const bool isCell = Is(h, "CELL");
					if (isCell && (flags & 0x20)) {  // a deleted override: the cell is gone
						std::uint32_t gone;
						if (toRuntime(rawID, gone)) {
							_cells.erase(gone);
						}
					}
					if (Skip(h) || (flags & 0x20)) {  // skipped type or deleted
						continue;
					}
					std::uint32_t id;
					if (!toRuntime(rawID, id)) {
						continue;
					}
					const bool placed = IsPlacedRef(h);
					// also the references quest aliases are forced to (ALFR), so quest_info can name them (read when the
					// QUST record comes first: the same plugin, whose QUST group is before its cells, or an earlier one)
					if (placed && !a_in.wanted().contains(id) && !_questRefs.contains(id)) {
						continue;
					}
					const std::uint8_t* d = h + 24;
					std::size_t         n = dataSize;
					if (flags & 0x40000) {  // compressed
						if (n < 4) {
							continue;
						}
						const auto orig = U32(d);
						try {
							inflated = DecompressZlib(d + 4, n - 4, orig);
						} catch (const std::exception&) {
							continue;
						}
						d = inflated.data();
						n = inflated.size();
					}
					std::string   edid, full;
					std::uint32_t base = 0;
					std::uint32_t big = 0;
					const bool     isQuest = Is(h, "QUST");  // (Fallout 4's layout too: xEdit wbDefinitionsFO4, checked on Fallout4.esm)
					bool           pastObjectives = false;  // Fallout 4: after ANAM (the aliases, then NNAM is the description)
					std::int64_t   aliasID = -1;  // the alias being read (ALST / ALLS / ALCS id), for its ALID name
					bool           inAlias = false;  // between an alias's ALST / ALLS / ALCS and its ALED
					// MGEF DATA, EFID/EFIT and SPIT have the same places in Fallout 4 (checked on Fallout4.esm: FortifyStrength
					// archetype 34 / AVIF 0x2C2, AbFortify* spells type 4 constant effect); its ENCH and ALCH keep their
					// enchant / cast type and flags in ENIT (Fallout4.exe 1.11.240: EnchantmentItem +0xd0, AlchemyItem +0x1a8)
					const bool     isSpell = Is(h, "SPEL");
					const bool     isMgef = Is(h, "MGEF");
					const bool     isScene = !a_in.fo4 && Is(h, "SCEN");
					SceneDef       scene;
					int            scenePart = 0;       // in a phase: 1 its start conditions, 2 its completion conditions
					bool           inAction = false;    // between an action's ANAM (2 bytes: its type) and its empty ANAM
					// Skyrim's SPIT / ENIT have the type fields at the same places (UESP, xEdit tes5: SPIT type +8, cast type +0x10;
					// ENIT cast type +8, enchant type +0x14), checked on Skyrim.esm (EnchArmorFortifyHealth01: constant effect 0,
					// enchantment 6; AbVampireFloatBodies: ability 4)
					const bool     isEnch = Is(h, "ENCH");
					const bool     isAlch = a_in.fo4 && Is(h, "ALCH");
					const bool     hasEffects = isSpell || Is(h, "ENCH") || Is(h, "ALCH") || Is(h, "INGR") || Is(h, "SCRL");
					std::uint8_t   spellType = isAlch ? 7 : 0xFF;
					std::uint8_t   castType = isAlch ? 1 : 0xFF;
					bool           poison = false;
					const bool     isGlob = Is(h, "GLOB");  // FLTV: the value a new game starts with (UESP GLOB; f32 for every kind)
					float          globValue = 0.0f;
					bool           gotGlob = false;
					const bool     isArmo = Is(h, "ARMO");
					const bool     isWeap = Is(h, "WEAP");
					std::uint32_t  biped = 0, eitm = 0;
					bool           gotBiped = false;
					MagicEffectDef mg;
					bool           gotMgef = false;
					std::vector<EffectItem> effs;
					quests::QuestDef qd;
					CellDef          cellDef;
					for (std::size_t p = 0; p + 6 <= n;) {
						const auto* st = d + p;
						std::uint32_t len;
						std::uint16_t l16;
						std::memcpy(&l16, st + 4, 2);
						len = big ? big : l16;
						big = 0;
						p += 6;
						if (p + len > n) {
							break;
						}
						if (Is(st, "XXXX") && len == 4) {
							big = U32(d + p);
						} else if (Is(st, "EDID")) {
							edid.assign(reinterpret_cast<const char*>(d + p), strnlen(reinterpret_cast<const char*>(d + p), len));
						} else if (Is(st, "FULL") && full.empty()) {
							if (localized && len == 4) {
								if (auto it = strings.find(U32(d + p)); it != strings.end()) {
									full = it->second;
								}
							} else {
								full.assign(reinterpret_cast<const char*>(d + p), strnlen(reinterpret_cast<const char*>(d + p), len));
							}
						} else if (isSpell && Is(st, "SPIT") && len >= 12) {
							spellType = static_cast<std::uint8_t>(U32(d + p + 8));
							if (len >= 0x14) {
								castType = static_cast<std::uint8_t>(U32(d + p + 0x10));
							}
						} else if (isGlob && Is(st, "FLTV") && len == 4) {
							std::memcpy(&globValue, d + p, 4);
							gotGlob = true;
						} else if (isArmo && (Is(st, "BOD2") || Is(st, "BODT")) && len >= 4) {
							biped = U32(d + p);
							gotBiped = true;
						} else if ((isArmo || isWeap) && Is(st, "EITM") && len == 4) {
							toRuntime(U32(d + p), eitm);
						} else if (isEnch && Is(st, "ENIT") && len >= 0x18) {
							castType = static_cast<std::uint8_t>(U32(d + p + 8));
							spellType = static_cast<std::uint8_t>(U32(d + p + 0x14));
						} else if (isAlch && Is(st, "ENIT") && len >= 8) {
							poison = (U32(d + p + 4) & 0x20000u) != 0;
						} else if (isMgef && Is(st, "DATA") && len >= 0x48) {
							// MGEF DATA: flags at 0, archetype at 0x40, primary actor value at 0x44 (checked against
							// Skyrim.esm: EnchFortifyCarryConstantSelf 34 / CarryWeight, AlchRestoreHealth 0 / Health)
							mg.flags = U32(d + p);
							mg.archetype = U32(d + p + 0x40);
							mg.actorValue = static_cast<std::int32_t>(U32(d + p + 0x44));
							gotMgef = true;
						} else if (hasEffects && Is(st, "EFID") && len == 4) {
							EffectItem e;
							toRuntime(U32(d + p), e.effect);
							effs.push_back(e);
						} else if (hasEffects && Is(st, "EFIT") && len >= 12 && !effs.empty()) {
							std::memcpy(&effs.back().magnitude, d + p, 4);
							effs.back().area = U32(d + p + 4);
							effs.back().duration = U32(d + p + 8);
						} else if (isCell && Is(st, "DATA") && len >= 1) {
							cellDef.hasData = true;
							cellDef.flags = static_cast<std::uint16_t>(d[p] | (len >= 2 ? d[p + 1] << 8 : 0));
						} else if (isCell && Is(st, "XCLC") && len >= 8) {
							cellDef.hasGrid = true;
							std::memcpy(&cellDef.x, d + p, 4);
							std::memcpy(&cellDef.y, d + p + 4, 4);
						} else if (placed && Is(st, "NAME") && len == 4) {
							std::uint32_t b;
							if (toRuntime(U32(d + p), b)) {
								base = b;
							}
						} else if (isScene) {
							if (Is(st, "FNAM") && len == 4 && !inAction) {
								scene.flags = U32(d + p);
							} else if (Is(st, "NAM0") && !inAction) {
								scene.phases.push_back({ GameTextToUtf8(std::string(reinterpret_cast<const char*>(d + p), strnlen(reinterpret_cast<const char*>(d + p), len))), {}, {} });
								scenePart = 1;
							} else if (Is(st, "NEXT") && scenePart) {
								++scenePart;
							} else if (Is(st, "HNAM")) {
								scenePart = 0;
							} else if (Is(st, "CTDA") && (scenePart == 1 || scenePart == 2) && !scene.phases.empty()) {
								(scenePart == 1 ? scene.phases.back().start : scene.phases.back().done).push_back(quests::ReadCondition(d + p, len, toRuntime, false));
							} else if (Is(st, "VMAD")) {
								quests::ParseSceneVMAD(d + p, len, toRuntime, scene.fragments, scene.properties);
							} else if (Is(st, "ANAM")) {
								inAction = len >= 2;
								if (inAction) {
									SceneAction a;
									std::memcpy(&a.type, d + p, 2);
									scene.actions.push_back(std::move(a));
								}
							} else if (Is(st, "ALID") && len == 4) {
								if (inAction) {
									scene.actions.back().actor = static_cast<std::int32_t>(U32(d + p));
								} else {
									scene.actors.push_back(U32(d + p));
								}
							} else if (Is(st, "SNAM") && len == 4 && inAction) {
								// the start phase comes first; a timer's seconds are a second SNAM
								if (scene.actions.back().type == 2 && scene.actions.back().gotStart) {
									std::memcpy(&scene.actions.back().seconds, d + p, 4);
								} else {
									scene.actions.back().start = U32(d + p);
									scene.actions.back().gotStart = true;
								}
							} else if (Is(st, "ENAM") && len == 4 && inAction) {
								scene.actions.back().end = U32(d + p);
							} else if (Is(st, "DATA") && len == 4 && inAction) {
								toRuntime(U32(d + p), scene.actions.back().topic);
							} else if (Is(st, "PNAM") && len == 4) {
								std::uint32_t x = 0;
								if (toRuntime(U32(d + p), x)) {
									if (inAction) {
										scene.actions.back().packages.push_back(x);
									} else {
										scene.quest = x;
									}
								}
							}
						} else if (isQuest) {
							auto text = [&](std::uint32_t& a_id) {
								if (localized && len == 4) {
									a_id = U32(d + p);
									return std::string();
								}
								a_id = 0;
								return GameTextToUtf8(std::string(reinterpret_cast<const char*>(d + p), strnlen(reinterpret_cast<const char*>(d + p), len)));
							};
							if (Is(st, "DNAM") && a_in.fo4) {
								// Fallout 4 DNAM: flags u16, priority u8, unused u8, delay f32, type u8, 3 unused
								if (len >= 9) {
									std::memcpy(&qd.flags, d + p, 2);
									qd.priority = d[p + 2];
									qd.type = d[p + 8];
								}
							} else if (Is(st, "ANAM")) {
								// Skyrim too: "Next Alias ID" after the objectives (checked on Skyrim.esm MS13)
								pastObjectives = true;
							} else if (Is(st, "DNAM") && len >= 8) {
								// Skyrim DNAM (xEdit wbDefinitionsTES5): flags u16, priority u8, form version u8, 4 unknown, type
								// u32 at +8 (checked on Skyrim.esm: MS13 "The Golden Claw" 8 side quest; 282 quests 6 misc)
								std::memcpy(&qd.flags, d + p, 2);
								qd.priority = d[p + 2];
								qd.type = len >= 12 ? d[p + 8] : d[p + 7];
							} else if (Is(st, "ENAM") && len >= 4 && !a_in.fo4) {
								qd.event = U32(d + p);  // Story Manager event (radiant quest)
							} else if (Is(st, "INDX") && len >= 3) {
								quests::Stage sg;
								std::memcpy(&sg.index, d + p, 2);
								sg.flags = d[p + 2];
								qd.stages.push_back(std::move(sg));
							} else if (Is(st, "QSDT") && len >= 1 && !qd.stages.empty()) {
								quests::LogEntry le;
								le.flags = d[p];
								qd.stages.back().logs.push_back(std::move(le));
							} else if (Is(st, "CNAM") && !qd.stages.empty() && !qd.stages.back().logs.empty()) {
								std::uint32_t tid = 0;
								qd.stages.back().logs.back().text = text(tid);
								if (tid) {
									pendingLogs.push_back({ 0, qd.stages.size() - 1, qd.stages.back().logs.size() - 1, tid });
								}
							} else if (Is(st, "NAM0") && len == 4 && !qd.stages.empty() && !qd.stages.back().logs.empty()) {
								std::uint32_t nq = 0;
								if (toRuntime(U32(d + p), nq)) {
									qd.stages.back().logs.back().nextQuest = nq;
								}
							} else if (Is(st, "QOBJ") && len >= 2) {
								quests::Objective o;
								std::memcpy(&o.index, d + p, 2);
								qd.objectives.push_back(std::move(o));
							} else if (Is(st, "NNAM") && !qd.objectives.empty() && !pastObjectives) {
								std::uint32_t tid = 0;
								qd.objectives.back().text = text(tid);
								if (tid) {
									if (auto it = strings.find(tid); it != strings.end()) {
										qd.objectives.back().text = GameTextToUtf8(it->second);
									} else {
										pendingObjs.push_back({ 0, qd.objectives.size() - 1, tid });
									}
								}
							} else if ((Is(st, "ALST") || Is(st, "ALLS") || Is(st, "ALCS")) && len >= 4) {
								aliasID = U32(d + p);
								pastObjectives = true;
								inAlias = true;
								quests::AliasDef ad;
								ad.id = U32(d + p);
								ad.kind = Is(st, "ALLS") ? 'L' : Is(st, "ALCS") ? 'C' : 'R';
								qd.aliasDefs.push_back(std::move(ad));
							} else if (Is(st, "ALID") && aliasID >= 0) {
								qd.aliases[static_cast<std::uint32_t>(aliasID)] =
									GameTextToUtf8(std::string(reinterpret_cast<const char*>(d + p), strnlen(reinterpret_cast<const char*>(d + p), len)));
								if (inAlias && !qd.aliasDefs.empty()) {
									qd.aliasDefs.back().name = qd.aliases[static_cast<std::uint32_t>(aliasID)];
								}
								aliasID = -1;
							} else if (inAlias && !qd.aliasDefs.empty()) {
								// the alias's fields (xEdit wbDefinitionsTES5 / FO4 QUST aliases), up to ALED
								auto& ad = qd.aliasDefs.back();
								auto  form = [&]() {
                                    std::uint32_t f = 0;
                                    if (len >= 4) {
                                        toRuntime(U32(d + p), f);
                                    }
                                    return f;
								};
								auto s32 = [&]() { return len >= 4 ? static_cast<std::int32_t>(U32(d + p)) : -1; };
								if (Is(st, "ALED")) {
									inAlias = false;
								} else if (Is(st, "FNAM") && len >= 4) {
									ad.flags = U32(d + p);
								} else if (Is(st, "ALFI")) {
									ad.forceInto = s32();
								} else if (Is(st, "ALFL")) {
									ad.specificLocation = form();
								} else if (Is(st, "ALFR")) {
									ad.forcedRef = form();
									if (ad.forcedRef) {
										_questRefs.insert(ad.forcedRef);
									}
								} else if (Is(st, "ALUA")) {
									ad.uniqueActor = form();
								} else if (Is(st, "ALFA")) {
									ad.locationAlias = s32();
								} else if (Is(st, "KNAM")) {
									ad.locKeyword = form();
								} else if (Is(st, "ALRT")) {
									ad.locRefType = form();
								} else if (Is(st, "ALEQ")) {
									ad.extQuest = form();
								} else if (Is(st, "ALEA")) {
									ad.extAlias = s32();
								} else if (Is(st, "ALCO")) {
									ad.createObject = form();
								} else if (Is(st, "ALCA") && len >= 4) {
									std::int16_t  ca;
									std::uint16_t cr;
									std::memcpy(&ca, d + p, 2);
									std::memcpy(&cr, d + p + 2, 2);
									ad.createAlias = ca;
									ad.createIn = (cr & 0x8000) != 0;
								} else if (Is(st, "ALCL")) {
									ad.createLevel = s32();
								} else if (Is(st, "ALNA")) {
									ad.nearAlias = s32();
								} else if (Is(st, "ALNT") && len >= 4) {
									ad.nearType = U32(d + p);
								} else if (Is(st, "ALFE") && len >= 4) {
									ad.fromEvent.assign(reinterpret_cast<const char*>(d + p), 4);
								} else if (Is(st, "ALDN")) {
									ad.displayName = form();
								} else if (Is(st, "ALMI") && len >= 4) {
									ad.maxInitialFill = U32(d + p);
								} else if (Is(st, "CTDA")) {
									ad.conditions.push_back(quests::ReadCondition(d + p, len, toRuntime, a_in.fo4));
								} else if (Is(st, "CNTO") && len >= 8) {
									std::uint32_t it = 0;
									if (toRuntime(U32(d + p), it)) {
										ad.items.push_back({ it, static_cast<std::int32_t>(U32(d + p + 4)) });
									}
								} else if (Is(st, "KWDA")) {
									for (std::size_t k = 0; k + 4 <= len; k += 4) {
										std::uint32_t kw = 0;
										if (toRuntime(U32(d + p + k), kw)) {
											ad.keywords.push_back(kw);
										}
									}
								} else if (Is(st, "ALSP")) {
									ad.spells.push_back(form());
								} else if (Is(st, "ALFC")) {
									ad.factions.push_back(form());
								} else if (Is(st, "ALPC")) {
									ad.packages.push_back(form());
								}
							} else if (Is(st, "NNAM") && pastObjectives && !a_in.fo4) {
								std::uint32_t tid = 0;
								qd.description = text(tid);
								if (tid) {
									if (auto it = strings.find(tid); it != strings.end()) {
										qd.description = GameTextToUtf8(it->second);
									} else {
										pendingDesc.push_back({ 0, 0, tid });
									}
								}
							} else if (Is(st, "QSTA") && len >= 4 && !qd.objectives.empty() && !pastObjectives) {
								qd.objectives.back().targets.push_back(static_cast<std::int32_t>(U32(d + p)));
							} else if (Is(st, "VMAD")) {
								if (a_in.fo4) {
									quests::ParseQuestVMADFO4(d + p, len, toRuntime, qd);
								} else {
									quests::ParseQuestVMAD(d + p, len, toRuntime, qd);
								}
							}
						}
						p += len;
					}
					if (isCell) {
						// an override without DATA keeps the earlier flags
						if (const auto it = _cells.find(id); it != _cells.end() && !cellDef.hasData) {
							cellDef.hasData = it->second.hasData;
							cellDef.flags = it->second.flags;
						}
						for (auto g = groups.rbegin(); g != groups.rend(); ++g) {
							std::uint32_t ws;
							if (g->type == 1 && toRuntime(g->label, ws)) {
								cellDef.worldspace = ws;
								break;
							}
						}
						cellDef.persistent = cellDef.worldspace && (flags & 0x400);
						cellDef.plugin = plugIdx;
						_cells[id] = cellDef;
					}
					auto& f = _forms[id];
					std::memcpy(f.type, h, 4);
					f.plugin = plugIdx;
					if (!edid.empty()) {
						f.edid = addString(GameTextToUtf8(edid));
					}
					if (!full.empty()) {
						f.name = addString(GameTextToUtf8(full));
					}
					if (base) {
						f.base = base;
					}
					if (isSpell || isEnch || isAlch) {
						f.spellType = spellType;
						f.castType = castType;
						f.poison = poison;
					}
					if (gotMgef) {
						_mgef[id] = mg;
					}
					if (gotGlob) {
						_globals[id] = globValue;
					}
					if (isArmo || isWeap) {
						f.bipedSlots = biped;
						f.hasBiped = gotBiped;
						f.enchantment = eitm;
					}
					if (hasEffects) {
						_effects[id] = std::move(effs);
					}
					if (isScene) {
						scene.id = id;
						scene.edid = GameTextToUtf8(edid);
						_scenes[id] = std::move(scene);
					}
					if (isQuest) {
						qd.edid = GameTextToUtf8(edid);
						qd.name = GameTextToUtf8(full);
						qd.plugin = plugIdx;
						for (auto it = pendingLogs.rbegin(); it != pendingLogs.rend() && it->quest == 0; ++it) {
							it->quest = id;
						}
						for (auto it = pendingObjs.rbegin(); it != pendingObjs.rend() && it->quest == 0; ++it) {
							it->quest = id;
						}
						for (auto it = pendingDesc.rbegin(); it != pendingDesc.rend() && it->quest == 0; ++it) {
							it->quest = id;
						}
						// the alias scripts of the VMAD go with their aliases
						for (auto& va : qd.vmadAliases) {
							for (auto& ad : qd.aliasDefs) {
								if (ad.id == va.id) {
									ad.scripts.insert(ad.scripts.end(), va.scripts.begin(), va.scripts.end());
									ad.scriptProps.insert(ad.scriptProps.end(), va.scriptProps.begin(), va.scriptProps.end());
									break;
								}
							}
						}
						qd.vmadAliases.clear();
						if (const auto prev = _quests.find(id); prev != _quests.end()) {
							qd.definedIn = std::move(prev->second.definedIn);
						}
						qd.definedIn.push_back(plugIdx);
						_quests[id] = std::move(qd);
					}
					++recordsRead;
				}
				// journal entries (and objective texts not in .strings) of localized plugins
				if (!pendingLogs.empty() || !pendingObjs.empty() || !pendingDesc.empty()) {
					const auto dl = loadStrings(".dlstrings");
					auto       lookup = [&](std::uint32_t a_id) -> std::string {
                        if (auto it = dl.find(a_id); it != dl.end()) {
                            return GameTextToUtf8(it->second);
                        }
                        if (auto it = strings.find(a_id); it != strings.end()) {
                            return GameTextToUtf8(it->second);
                        }
                        return {};
					};
					for (const auto& pl : pendingLogs) {
						auto q = _quests.find(pl.quest);
						if (q != _quests.end() && pl.stage < q->second.stages.size() && pl.log < q->second.stages[pl.stage].logs.size()) {
							q->second.stages[pl.stage].logs[pl.log].text = lookup(pl.id);
						}
					}
					for (const auto& po : pendingObjs) {
						auto q = _quests.find(po.quest);
						if (q != _quests.end() && po.obj < q->second.objectives.size()) {
							q->second.objectives[po.obj].text = lookup(po.id);
						}
					}
					for (const auto& pd : pendingDesc) {
						if (auto q = _quests.find(pd.quest); q != _quests.end()) {
							q->second.description = lookup(pd.id);
						}
					}
				}
				++pluginsRead;
				{
					std::string l = pluginName;
					for (auto& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
					_readOk.insert(l);
				}
			} catch (const std::exception& e) {
				errors.push_back(pluginName + ": " + e.what());
			}
			++a_progress.done;
		}
		for (const auto& [id, c] : _cells) {
			if (c.worldspace && c.hasGrid && !c.persistent && !c.interior()) {
				_cellAt[GridKey(c.worldspace, c.x, c.y)] = id;
			}
		}
	}

	void PluginDB::loadLines(const Input& a_in, Progress& a_progress)
	{
		_topics.clear();
		_linesLoaded = false;
		if (a_in.fo4 || a_in.sf) {
			return;
		}
		struct Slot
		{
			bool          light;
			std::uint32_t index;
		};
		std::unordered_map<std::string, Slot>     slots;
		std::vector<std::pair<std::string, Slot>> order;
		for (std::size_t i = 0; i < a_in.full.size(); ++i) {
			order.push_back({ a_in.full[i], { false, static_cast<std::uint32_t>(i) } });
		}
		for (std::size_t i = 0; i < a_in.lite.size(); ++i) {
			order.push_back({ a_in.lite[i], { true, static_cast<std::uint32_t>(i) } });
		}
		for (const auto& [n, s] : order) {
			slots.emplace(Lower(n), s);
		}
		a_progress.done = 0;
		a_progress.total = order.size();
		// INFO id -> its topic and place there: an override replaces the earlier texts
		std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::size_t>> where;
		std::vector<std::uint8_t>                                                file, inflated;
		for (const auto& [name, self] : order) {
			if (a_progress.cancel) {
				return;
			}
			++a_progress.done;
			const auto path = a_in.findPlugin ? a_in.findPlugin(name) : a_in.src().pluginPath(name);
			if (!path || !ReadGroups(*path, file, { "DIAL" })) {
				continue;
			}
			const auto head = 24 + std::size_t(U32(file.data() + 4));
			if (file.size() <= head) {
				continue;  // no dialogue
			}
			const bool               localized = U32(file.data() + 8) & 0x80;
			std::vector<const Slot*> masters;
			for (std::size_t p = 24; p + 6 <= head;) {
				const std::size_t len = file[p + 4] | (file[p + 5] << 8);
				if (p + 6 + len > head) {
					break;
				}
				if (Is(file.data() + p, "MAST")) {
					const std::string m(reinterpret_cast<const char*>(file.data() + p + 6), strnlen(reinterpret_cast<const char*>(file.data() + p + 6), len));
					const auto        it = slots.find(Lower(m));
					masters.push_back(it == slots.end() ? nullptr : &it->second);
				}
				p += 6 + len;
			}
			auto toRuntime = [&](std::uint32_t a_raw) -> std::uint32_t {
				const auto  m = a_raw >> 24;
				const Slot* s = m < masters.size() ? masters[m] : &self;
				return !s ? 0 : s->light ? (0xFE000000u | (s->index << 12) | (a_raw & 0xFFF)) : ((s->index << 24) | (a_raw & 0xFFFFFF));
			};
			std::unordered_map<std::uint32_t, std::string> strings;
			if (localized) {
				const auto stem = Lower(U8(text::PathFrom(name).stem()));
				for (const auto& lang : { Lower(a_in.language), std::string("english") }) {
					std::vector<std::uint8_t> data;
					const auto                key = stem + "_" + lang + ".ilstrings";
					try {
						if (a_in.readAsset) {
							data = a_in.readAsset("strings\\" + key);
						} else if (const auto it = a_in.src().stringsFiles.find(key); it != a_in.src().stringsFiles.end()) {
							if (it->second.bsaEntry.empty()) {
								ReadFile(it->second.file, data);
							} else {
								BsaArchive bsa(it->second.file);
								if (const auto* e = bsa.find(it->second.bsaEntry)) {
									data = bsa.extract(*e);
								}
							}
						}
						if (!data.empty()) {
							strings = ReadLengthStrings(data);
						}
					} catch (const std::exception&) {
					}
					if (!strings.empty()) {
						const unsigned cp = text::LanguageCodePage(lang);
						for (auto& [id, t] : strings) {
							t = text::ToUtf8(t, cp);
						}
						break;
					}
				}
			}
			std::uint32_t topicId = 0;
			for (std::size_t pos = head; pos + 24 <= file.size();) {
				const auto* h = file.data() + pos;
				if (Is(h, "GRUP")) {
					std::int32_t type;
					std::memcpy(&type, h + 12, 4);
					if (type == 7) {
						topicId = toRuntime(U32(h + 8));
					}
					pos += 24;
					continue;
				}
				const auto size = U32(h + 4), flags = U32(h + 8);
				if (pos + 24 + size > file.size()) {
					break;
				}
				pos += 24 + std::size_t(size);
				const bool dial = Is(h, "DIAL");
				if (!dial && !Is(h, "INFO")) {
					continue;
				}
				const auto          id = toRuntime(U32(h + 12));
				const std::uint8_t* d = h + 24;
				std::size_t         n = size;
				if (flags & 0x40000) {
					if (n < 4) {
						continue;
					}
					try {
						inflated = DecompressZlib(d + 4, n - 4, U32(d));
					} catch (const std::exception&) {
						continue;
					}
					d = inflated.data();
					n = inflated.size();
				}
				std::vector<std::string> texts;
				std::uint32_t            big = 0;
				for (std::size_t p = 0; p + 6 <= n;) {
					const auto*         st = d + p;
					const std::uint32_t len = big ? big : st[4] | (st[5] << 8);
					big = 0;
					p += 6;
					if (p + len > n) {
						break;
					}
					if (Is(st, "XXXX") && len == 4) {
						big = U32(d + p);
					} else if (dial && Is(st, "QNAM") && len == 4) {
						_topics[id].quest = toRuntime(U32(d + p));
					} else if (dial && Is(st, "EDID")) {
						_topics[id].edid.assign(reinterpret_cast<const char*>(d + p), strnlen(reinterpret_cast<const char*>(d + p), len));
					} else if (!dial && Is(st, "NAM1")) {
						std::string t;
						if (localized && len == 4) {
							if (const auto it = strings.find(U32(d + p)); it != strings.end()) {
								t = it->second;
							}
						} else {
							t = GameTextToUtf8(std::string(reinterpret_cast<const char*>(d + p), strnlen(reinterpret_cast<const char*>(d + p), len)));
						}
						if (!t.empty() && t != " ") {
							texts.push_back(std::move(t));
						}
					}
					p += len;
				}
				if (dial || !topicId) {
					continue;
				}
				if (const auto it = where.find(id); it != where.end()) {
					_topics[it->second.first].infos[it->second.second].second = (flags & 0x20) ? std::vector<std::string>{} : std::move(texts);
				} else if (!(flags & 0x20)) {
					auto& tp = _topics[topicId];
					where[id] = { topicId, tp.infos.size() };
					tp.infos.push_back({ id, std::move(texts) });
				}
			}
		}
		_linesLoaded = true;
	}

	std::vector<const PluginDB::SceneDef*> PluginDB::scenesOf(std::uint32_t a_quest) const
	{
		std::vector<const SceneDef*> out;
		for (const auto& [id, s] : _scenes) {
			if (s.quest == a_quest) {
				out.push_back(&s);
			}
		}
		std::sort(out.begin(), out.end(), [](const SceneDef* a, const SceneDef* b) { return a->id < b->id; });
		return out;
	}

	std::uint32_t PluginDB::cellAt(std::uint32_t a_worldspace, std::int32_t a_x, std::int32_t a_y) const
	{
		const auto it = _cellAt.find(GridKey(a_worldspace, a_x, a_y));
		if (it == _cellAt.end()) {
			return 0;
		}
		const auto* c = cell(it->second);  // (the key packs x / y in 16 bits: check them)
		return c && c->x == a_x && c->y == a_y ? it->second : 0;
	}

	const PluginDB::Form* PluginDB::find(std::uint32_t a_formID) const
	{
		auto it = _forms.find(a_formID);
		return it == _forms.end() ? nullptr : &it->second;
	}

	std::string PluginDB::describe(std::uint32_t a_formID) const
	{
		const auto* f = find(a_formID);
		if (!f) {
			return {};
		}
		std::string s = edid(*f);
		const auto  n = name(*f);
		if (!n.empty()) {
			s += (s.empty() ? "'" : " '") + n + "'";
		}
		if (f->base) {
			if (const auto* b = find(f->base)) {
				auto bn = name(*b);
				if (bn.empty()) {
					bn = edid(*b);
				}
				if (!bn.empty()) {
					s += (s.empty() ? "" : " ") + std::string("-> ") + bn;
				}
			}
		}
		s += (s.empty() ? "[" : " [") + type(*f) + "]";
		return s;
	}

	std::vector<std::uint32_t> PluginDB::ofType(const std::string& a_type) const
	{
		std::vector<std::uint32_t> out;
		if (a_type.size() != 4) {
			return out;
		}
		for (const auto& [id, f] : _forms) {
			if (std::memcmp(f.type, a_type.data(), 4) == 0) {
				out.push_back(id);
			}
		}
		return out;
	}

	std::vector<std::uint32_t> PluginDB::search(const std::string& a_text, std::size_t a_max) const
	{
		std::vector<std::uint32_t> out;
		if (a_text.empty()) {
			return out;
		}
		const auto needle = Lower(a_text);
		// a hex form id?
		char*       end = nullptr;
		const auto  hex = std::strtoul(a_text.c_str(), &end, 16);
		if (end && *end == '\0' && find(static_cast<std::uint32_t>(hex))) {
			out.push_back(static_cast<std::uint32_t>(hex));
		}
		auto contains = [&](std::uint32_t off) {
			if (off == UINT32_MAX) {
				return false;
			}
			const char* s = _pool.data() + off;
			const auto  n = std::strlen(s);
			if (n < needle.size()) {
				return false;
			}
			for (std::size_t i = 0; i + needle.size() <= n; ++i) {
				std::size_t k = 0;
				while (k < needle.size() && std::tolower(static_cast<unsigned char>(s[i + k])) == needle[k]) {
					++k;
				}
				if (k == needle.size()) {
					return true;
				}
			}
			return false;
		};
		for (const auto& [id, f] : _forms) {
			if (out.size() >= a_max) {
				break;
			}
			if (contains(f.edid) || contains(f.name)) {
				out.push_back(id);
			}
		}
		std::sort(out.begin(), out.end());
		return out;
	}
}
