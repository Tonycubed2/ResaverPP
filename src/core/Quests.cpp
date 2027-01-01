// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "Quests.h"
#include "FNVTools.h"

#include "ByteIO.h"
#include "ChangeFormData.h"
#include "ChangeFormFO4.h"
#include "ConditionFunctionNames.h"
#include "ConditionFunctions.h"
#include "ConditionFunctionsFO4.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <cctype>
#include <stdexcept>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ess::quests
{
	bool Stage::completes() const
	{
		return std::any_of(logs.begin(), logs.end(), [](const LogEntry& l) { return l.completes(); });
	}
	bool Stage::fails() const
	{
		return std::any_of(logs.begin(), logs.end(), [](const LogEntry& l) { return l.fails(); });
	}

	const Stage* QuestDef::stage(std::uint16_t a_index) const
	{
		for (const auto& s : stages) {
			if (s.index == a_index) {
				return &s;
			}
		}
		return nullptr;
	}

	const Fragment* QuestDef::fragmentFor(std::uint16_t a_stage) const
	{
		for (const auto& f : fragments) {
			if (f.stage == a_stage) {
				return &f;
			}
		}
		return nullptr;
	}

	std::vector<std::uint16_t> QuestDef::completionStages() const
	{
		std::vector<std::uint16_t> out;
		for (const auto& s : stages) {
			if (s.completes()) {
				out.push_back(s.index);
			}
		}
		std::sort(out.begin(), out.end());
		return out;
	}

	const AliasDef* QuestDef::alias(std::int32_t a_id) const
	{
		for (const auto& a : aliasDefs) {
			if (static_cast<std::int32_t>(a.id) == a_id) {
				return &a;
			}
		}
		return nullptr;
	}

	std::string AliasDef::fillType() const
	{
		// the Creation Kit's fill types, from which fields the alias has (xEdit wbDefinitionsTES5 QUST aliases)
		if (forcedRef) {
			return "forced reference";
		}
		if (uniqueActor) {
			return "unique actor";
		}
		if (createObject) {
			return "created reference";
		}
		if (extQuest) {
			return "external alias";
		}
		if (specificLocation) {
			return "specific location";
		}
		if (locationAlias >= 0) {
			return kind == 'L' ? "location of a reference alias" : "location alias reference";
		}
		if (!fromEvent.empty()) {
			return "find matching (from event " + fromEvent + ")";
		}
		if (nearAlias >= 0) {
			return "find matching (near alias)";
		}
		if (flags & 0x800) {
			return "no fill type (filled by script)";
		}
		if (!conditions.empty()) {
			return "find matching (conditions)";
		}
		return "filled by script or not filled";
	}

	const char* ConditionFunctionName(std::uint16_t a_index, bool a_fo4)
	{
		if (a_fo4) {
			for (const auto& f : merge::kConditionFunctionNamesFO4) {
				if (f.index == a_index) {
					return f.name;
				}
			}
			return "";
		}
		for (const auto& f : merge::kConditionFunctionNames) {
			if (f.index == a_index) {
				return f.name;
			}
		}
		return "";
	}

	Condition ReadCondition(const std::uint8_t* a_data, std::size_t a_size, const ToRuntime& a_rt, bool a_fo4)
	{
		// CTDA (xEdit wbCTDA, TES5 and FO4): type u8, 3 unused, comparison value (f32, or a GLOB form id when type & 4),
		// function u16, 2 unused, parameter 1 u32, parameter 2 u32, run on u32, reference u32, parameter 3 s32
		Condition c;
		if (a_size < 24) {
			return c;
		}
		auto u32 = [&](std::size_t o) {
			std::uint32_t v;
			std::memcpy(&v, a_data + o, 4);
			return v;
		};
		c.type = a_data[0];
		if (c.type & 4) {
			if (a_rt) {
				a_rt(u32(4), c.valueGlobal);
			}
		} else {
			std::memcpy(&c.value, a_data + 4, 4);
		}
		std::memcpy(&c.function, a_data + 8, 2);
		c.param1 = u32(12);
		c.param2 = u32(16);
		c.runOn = u32(20);
		if (a_size >= 28 && c.runOn == 2 && a_rt) {
			a_rt(u32(24), c.reference);
		}
		if (a_size >= 32) {
			std::memcpy(&c.param3, a_data + 28, 4);
		}
		// which parameters are forms: ConditionFunctions(FO4).h (1 a form; FO4 2: a reference unless the flags say
		// alias 0x02 / package data 0x08)
		auto kinds = [&](std::uint8_t& p1, std::uint8_t& p2) {
			p1 = p2 = 0;
			if (a_fo4) {
				for (const auto& f : merge::kConditionFunctionsFO4) {
					if (f.index == c.function) {
						p1 = f.p1;
						p2 = f.p2;
					}
				}
				const bool special = (c.type & 0x0A) != 0;
				p1 = p1 == 2 ? (special ? 0 : 1) : p1;
				p2 = p2 == 2 ? (special ? 0 : 1) : p2;
				return;
			}
			for (const auto& f : merge::kConditionFunctions) {
				if (f.index == c.function) {
					p1 = f.p1;
					p2 = f.p2;
				}
			}
		};
		std::uint8_t k1, k2;
		kinds(k1, k2);
		if (k1 == 1 && c.param1 && a_rt) {
			std::uint32_t r = 0;
			if (a_rt(c.param1, r)) {
				c.param1 = r;
				c.paramForm1 = true;
			}
		}
		if (k2 == 1 && c.param2 && a_rt) {
			std::uint32_t r = 0;
			if (a_rt(c.param2, r)) {
				c.param2 = r;
				c.paramForm2 = true;
			}
		}
		return c;
	}

	namespace
	{
		std::string WString(Reader& r)
		{
			const auto n = r.u16();
			r.need(n);
			std::string s(reinterpret_cast<const char*>(r.here()), n);
			r.seek(r.pos() + n);
			return s;
		}

		bool EqualsNoCase(const std::string& a, const std::string& b)
		{
			return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
				return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
			});
		}

		std::string FloatText(float f)
		{
			char b[48];
			std::snprintf(b, sizeof(b), "%g", f);
			return b;
		}

		// one object value: 8 bytes, field order depends on the object format
		void ReadObject(Reader& r, std::int16_t a_objFormat, const ToRuntime& a_rt, std::uint32_t& a_form, std::int16_t& a_alias)
		{
			std::uint32_t raw = 0;
			if (a_objFormat == 1) {
				raw = r.u32();
				a_alias = r.i16();
				r.u16();
			} else {
				r.u16();
				a_alias = r.i16();
				raw = r.u32();
			}
			a_form = 0;
			if (raw && a_rt) {
				a_rt(raw, a_form);
			}
		}

		void SkipStructFO4(Reader& r, std::int16_t a_objFormat);

		Property ReadProperty(Reader& r, std::int16_t a_version, std::int16_t a_objFormat, const ToRuntime& a_rt, bool a_fo4 = false)
		{
			Property p;
			p.name = WString(r);
			p.type = r.u8();
			if (a_version >= 4) {
				r.u8();  // status
			}
			switch (p.type) {
			case 1:
				ReadObject(r, a_objFormat, a_rt, p.form, p.alias);
				break;
			case 2:
				p.text = WString(r);
				break;
			case 3:
				p.text = std::to_string(r.i32());
				break;
			case 4:
				p.text = FloatText(r.f32());
				break;
			case 5:
				p.text = r.u8() ? "true" : "false";
				break;
			case 11:
				{
					const auto n = r.u32();
					for (std::uint32_t i = 0; i < n; ++i) {
						std::uint32_t f = 0;
						std::int16_t  a = -1;
						ReadObject(r, a_objFormat, a_rt, f, a);
						p.forms.push_back(f);
					}
					p.text = std::to_string(n) + " object(s)";
					break;
				}
			case 12:
				{
					const auto n = r.u32();
					for (std::uint32_t i = 0; i < n; ++i) {
						p.text += (i ? ", " : "") + WString(r);
					}
					break;
				}
			case 13:
				{
					const auto n = r.u32();
					for (std::uint32_t i = 0; i < n; ++i) {
						p.text += (i ? ", " : "") + std::to_string(r.i32());
					}
					break;
				}
			case 14:
				{
					const auto n = r.u32();
					for (std::uint32_t i = 0; i < n; ++i) {
						p.text += (i ? ", " : "") + FloatText(r.f32());
					}
					break;
				}
			case 15:
				{
					const auto n = r.u32();
					for (std::uint32_t i = 0; i < n; ++i) {
						p.text += std::string(i ? ", " : "") + (r.u8() ? "true" : "false");
					}
					break;
				}
			case 6:
				if (!a_fo4) {
					throw std::runtime_error("unknown VMAD property type 6");
				}
				p.text = "(variable)";  // Fallout 4: a Var with no value stored
				break;
			case 7:
				if (!a_fo4) {
					throw std::runtime_error("unknown VMAD property type 7");
				}
				SkipStructFO4(r, a_objFormat);  // Fallout 4: a struct (xEdit wbScriptPropertyStruct)
				p.text = "(struct)";
				break;
			case 16:
				if (!a_fo4) {
					throw std::runtime_error("unknown VMAD property type 16");
				}
				p.text = std::to_string(r.u32()) + " variable(s)";  // Fallout 4: Var[] (only its count is stored)
				break;
			case 17:
				{
					if (!a_fo4) {
						throw std::runtime_error("unknown VMAD property type 17");
					}
					const auto n = r.u32();  // Fallout 4: Struct[]
					for (std::uint32_t i = 0; i < n; ++i) {
						SkipStructFO4(r, a_objFormat);
					}
					p.text = std::to_string(n) + " struct(s)";
					break;
				}
			default:
				throw std::runtime_error("unknown VMAD property type " + std::to_string(p.type));
			}
			return p;
		}

		// a Fallout 4 struct value: a u32 member count, each member a property (name, type, flags, value)
		void SkipStructFO4(Reader& r, std::int16_t a_objFormat)
		{
			const auto n = r.u32();
			for (std::uint32_t i = 0; i < n; ++i) {
				ReadProperty(r, 6, a_objFormat, {}, true);
			}
		}

		struct Script
		{
			std::string           name;
			std::vector<Property> props;
		};

		std::vector<Script> ReadScripts(Reader& r, std::int16_t a_version, std::int16_t a_objFormat, const ToRuntime& a_rt, bool a_fo4 = false)
		{
			std::vector<Script> out;
			const auto          n = r.u16();
			for (std::uint16_t i = 0; i < n; ++i) {
				Script s;
				s.name = WString(r);
				if (a_version >= 4) {
					r.u8();  // status
				}
				const auto pc = r.u16();
				for (std::uint16_t k = 0; k < pc; ++k) {
					s.props.push_back(ReadProperty(r, a_version, a_objFormat, a_rt, a_fo4));
				}
				out.push_back(std::move(s));
			}
			return out;
		}
	}

	namespace
	{
		// the VMAD's alias section after the fragments (xEdit wbVMADFragmentedQUST "Aliases"): a u16 count; each: the alias
		// as a script object (8 bytes, its alias id in the object's alias field), version s16, object format s16, scripts.
		// Kept in pending form until the QUST's alias records are read (PluginDB attaches them by alias id).
		void ReadAliasScripts(Reader& r, std::int16_t a_objFormat, const ToRuntime& a_rt, QuestDef& a_out, bool a_fo4)
		{
			if (r.remaining() < 2) {
				return;
			}
			try {
				const auto n = r.u16();
				for (std::uint16_t i = 0; i < n; ++i) {
					std::uint32_t form = 0;
					std::int16_t  alias = -1;
					ReadObject(r, a_objFormat, a_rt, form, alias);
					const auto version = r.i16();
					const auto objFormat = r.i16();
					const auto scripts = ReadScripts(r, version, objFormat, a_rt, a_fo4);
					AliasDef a;
					a.id = static_cast<std::uint32_t>(static_cast<std::uint16_t>(alias));
					for (const auto& s : scripts) {
						a.scripts.push_back(s.name);
						a.scriptProps.insert(a.scriptProps.end(), s.props.begin(), s.props.end());
					}
					a_out.vmadAliases.push_back(std::move(a));
				}
			} catch (const std::exception&) {
				// whatever was read is kept
			}
		}
	}

	bool ParseQuestVMAD(const std::uint8_t* a_data, std::size_t a_size, const ToRuntime& a_rt, QuestDef& a_out)
	{
		try {
			Reader     r(a_data, a_size);
			const auto version = r.i16();
			const auto objFormat = r.i16();
			const auto scripts = ReadScripts(r, version, objFormat, a_rt);
			for (const auto& s : scripts) {
				a_out.scripts.push_back(s.name);
			}
			if (r.remaining() == 0) {
				return true;  // no fragments
			}
			r.u8();  // extra bind data version
			const auto fragCount = r.u16();
			a_out.fragmentScript = WString(r);
			for (std::uint16_t i = 0; i < fragCount; ++i) {
				Fragment f;
				f.stage = r.u16();
				r.i16();
				f.logEntry = r.i32();
				r.u8();
				f.script = WString(r);
				f.function = WString(r);
				a_out.fragments.push_back(std::move(f));
			}
			// the properties the fragments use are those of the fragment script
			for (const auto& s : scripts) {
				if (EqualsNoCase(s.name, a_out.fragmentScript)) {
					a_out.properties = s.props;
				}
			}
			ReadAliasScripts(r, objFormat, a_rt, a_out, false);
			return true;
		} catch (const std::exception&) {
			return false;
		}
	}

	bool ParseSceneVMAD(const std::uint8_t* a_data, std::size_t a_size, const ToRuntime& a_rt, std::vector<SceneFragment>& a_out, std::vector<Property>& a_properties)
	{
		try {
			Reader     r(a_data, a_size);
			const auto version = r.i16();
			const auto objFormat = r.i16();
			const auto scripts = ReadScripts(r, version, objFormat, a_rt);
			for (const auto& s : scripts) {
				a_properties.insert(a_properties.end(), s.props.begin(), s.props.end());
			}
			if (r.remaining() == 0) {
				return true;
			}
			r.u8();  // extra bind data version
			const auto flags = r.u8();
			WString(r);  // the file's name
			for (const int bit : { 1, 2 }) {
				if (flags & bit) {
					SceneFragment f;
					f.when = bit == 1 ? SceneFragment::When::kSceneBegins : SceneFragment::When::kSceneEnds;
					r.u8();
					f.script = WString(r);
					f.function = WString(r);
					a_out.push_back(std::move(f));
				}
			}
			const auto n = r.u16();
			for (std::uint16_t i = 0; i < n; ++i) {
				SceneFragment f;
				f.when = (r.u8() & 1) ? SceneFragment::When::kPhaseBegins : SceneFragment::When::kPhaseEnds;
				f.phase = r.u8();
				r.i16();
				r.u8();
				r.u8();
				f.script = WString(r);
				f.function = WString(r);
				a_out.push_back(std::move(f));
			}
			return true;
		} catch (const std::exception&) {
			return false;
		}
	}

	bool ParseQuestVMADFO4(const std::uint8_t* a_data, std::size_t a_size, const ToRuntime& a_rt, QuestDef& a_out)
	{
		// xEdit wbVMADFragmentedQUST (Fallout 4): version, object format, scripts; then the fragments: extra bind
		// data version (s8), fragment count (u16), the fragment script's name, and when it has one its flags and
		// properties; each fragment: stage (u32), stage index (u32), a byte, script name, fragment name
		try {
			Reader     r(a_data, a_size);
			const auto version = r.i16();
			const auto objFormat = r.i16();
			const auto scripts = ReadScripts(r, version, objFormat, a_rt, true);
			for (const auto& s : scripts) {
				a_out.scripts.push_back(s.name);
			}
			if (r.remaining() == 0) {
				return true;
			}
			r.u8();
			const auto fragCount = r.u16();
			a_out.fragmentScript = WString(r);
			if (!a_out.fragmentScript.empty()) {
				r.u8();  // flags
				const auto pc = r.u16();
				for (std::uint16_t k = 0; k < pc; ++k) {
					a_out.properties.push_back(ReadProperty(r, version, objFormat, a_rt, true));
				}
			}
			for (std::uint16_t i = 0; i < fragCount; ++i) {
				Fragment f;
				f.stage = static_cast<std::uint16_t>(r.u32());
				f.logEntry = static_cast<std::int32_t>(r.u32());  // (the stage index)
				r.u8();
				f.script = WString(r);
				f.function = WString(r);
				a_out.fragments.push_back(std::move(f));
			}
			if (a_out.properties.empty()) {
				for (const auto& s : scripts) {
					if (EqualsNoCase(s.name, a_out.fragmentScript)) {
						a_out.properties = s.props;
					}
				}
			}
			ReadAliasScripts(r, objFormat, a_rt, a_out, true);
			return true;
		} catch (const std::exception&) {
			return false;
		}
	}

	// ---- stage scripts -------------------------------------------------------------------------------

	namespace
	{
		std::string Trim(const std::string& a)
		{
			std::size_t b = 0, e = a.size();
			while (b < e && std::isspace(static_cast<unsigned char>(a[b]))) {
				++b;
			}
			while (e > b && std::isspace(static_cast<unsigned char>(a[e - 1]))) {
				--e;
			}
			return a.substr(b, e - b);
		}

		std::string LowerStr(std::string a)
		{
			for (auto& c : a) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return a;
		}
	}

	std::vector<std::string> FunctionBody(const std::vector<std::string>& a_source, const std::string& a_function)
	{
		std::vector<std::string> out;
		const auto               head = "function " + LowerStr(a_function) + "(";
		bool                     in = false;
		for (const auto& raw : a_source) {
			const auto t = LowerStr(Trim(raw));
			if (!in) {
				in = t.rfind(head, 0) == 0;
				continue;
			}
			if (t.rfind("endfunction", 0) == 0) {
				break;
			}
			if (!Trim(raw).empty() && t.rfind(";", 0) != 0) {
				out.push_back(Trim(raw));
			}
		}
		return out;
	}

	std::vector<Effect> ScanEffects(const std::vector<std::string>& a_body)
	{
		static const char* rewards[] = { ".additem(", ".addperk(", ".addspell(", ".addshout(", ".teachword(", ".unlockword(", ".modactorvalue(",
			".modav(", ".setactorvalue(", ".setav(", ".addtofaction(", ".setrelationshiprank(", ".modvalue(", ".setvalue(", ".removeitem(",
			"advanceskill(", "incrementskill(", ".modfavorpoints(", ".setplayerresistingarrest", ".modreputation(" };
		static const char* questCalls[] = { ".start()", ".stop()", ".setstage(", "completequest(", ".completeallobjectives(", ".reset()",
			".setobjectivecompleted(", ".setobjectivedisplayed(", ".failallobjectives(" };
		std::vector<Effect> out;
		for (const auto& line : a_body) {
			const auto l = LowerStr(line);
			Effect     e;
			e.line = line;
			bool hit = false;
			for (const char* r : rewards) {
				if (l.find(r) != std::string::npos) {
					e.kind = Effect::Kind::kReward;
					hit = true;
					break;
				}
			}
			if (!hit) {
				for (const char* q : questCalls) {
					if (l.find(q) != std::string::npos) {
						e.kind = Effect::Kind::kQuest;
						hit = true;
						break;
					}
				}
			}
			// a call into another script (often where the reward is handed out: "(GetOwningQuest() as X).Reward()")
			if (!hit && l.find(" as ") != std::string::npos && l.find(").") != std::string::npos) {
				e.kind = Effect::Kind::kOther;
				hit = true;
			}
			if (hit) {
				out.push_back(std::move(e));
			}
		}
		return out;
	}

	std::vector<std::uint32_t> LeadsInto(std::uint32_t a_target, const std::unordered_map<std::uint32_t, QuestDef>& a_defs, const StageBodies& a_bodies)
	{
		std::vector<std::uint32_t> pre;
		for (const auto& [id, d] : a_defs) {
			if (id == a_target || d.completionStages().empty()) {
				continue;
			}
			bool leads = false;
			for (const auto& st : d.stages) {
				for (const auto& l : st.logs) {
					leads |= l.nextQuest == a_target;
				}
			}
			if (!leads && a_bodies) {
				std::vector<std::string> props;
				for (const auto& p : d.properties) {
					if (p.type == 1 && p.form == a_target && p.alias < 0) {
						props.push_back(LowerStr(p.name));
					}
				}
				if (!props.empty()) {
					for (const auto& [stage, body] : a_bodies(id)) {
						for (const auto& line : body) {
							const auto l = LowerStr(line);
							for (const auto& p : props) {
								if (l.find(p + ".setstage(") != std::string::npos || l.find(p + ".start()") != std::string::npos ||
									l.find(p + ".setcurrentstageid(") != std::string::npos) {
									leads = true;
								}
							}
						}
					}
				}
			}
			if (leads) {
				pre.push_back(id);
			}
		}
		std::sort(pre.begin(), pre.end());
		return pre;
	}

	// ---- save ----------------------------------------------------------------------------------------

	std::int32_t QuestState::highestDoneStage() const
	{
		std::int32_t best = -1;
		for (const auto& [s, done] : stages) {
			if (done && s > best) {
				best = s;
			}
		}
		return best;
	}

	bool QuestState::inJournal() const
	{
		for (const auto& o : journal) {
			if (o.state == 1 || o.state == 3 || o.state == 5) {
				return true;
			}
		}
		return false;
	}

	std::size_t QuestState::shownObjectives() const
	{
		std::size_t n = 0;
		for (const auto& o : journalKnown ? journal : objectives) {
			n += (o.state == 1 || o.state == 3 || o.state == 5) ? 1 : 0;
		}
		return n;
	}

	std::string QuestDef::eventText() const
	{
		std::string t;
		for (int i = 0; i < 4 && event; ++i) {
			const char c = static_cast<char>((event >> (8 * i)) & 0xFF);
			t += (c >= 32 && c < 127) ? c : '?';
		}
		return t;
	}

	std::size_t QuestState::leftoverObjectives(int a_type) const
	{
		if (!hasFlags || running() || completed() || !journalKnown) {
			return 0;
		}
		std::size_t n = 0;
		for (const auto& o : journal) {
			const bool shown = a_type == 6 ? o.state == 1 : (o.state == 1 || o.state == 3 || o.state == 5);
			n += shown && o.instance == currentInstance ? 1 : 0;
		}
		return n;
	}

	bool QuestState::earlierRunsOnly() const
	{
		bool any = false;
		for (const auto& o : journal) {
			if (o.state == 1 || o.state == 3 || o.state == 5) {
				if (o.instance == currentInstance) {
					return false;
				}
				any = true;
			}
		}
		return any;
	}

	const char* QuestState::statusText() const
	{
		if (!hasFlags) {
			return "not started / unknown";
		}
		if (failed()) {
			return "failed";
		}
		if (completed()) {
			return running() ? "completed (still running)" : "completed";
		}
		return running() ? "running" : "stopped";
	}

	const char* ObjectiveStateText(std::int32_t a_state)
	{
		switch (a_state) {
		case 0: return "not shown";
		case 1: return "shown";
		case 2: return "completed";
		case 3: return "completed, shown";
		case 4: return "failed";
		case 5: return "failed, shown";
		default: return "?";
		}
	}

	namespace
	{
		void Walk(const cf::Node& n, QuestState& q)
		{
			if (n.label == "QUEST_FLAGS") {
				q.hasFlags = true;
				q.flags = static_cast<std::uint16_t>(std::strtoul(n.value.c_str(), nullptr, 16));
				return;
			}
			if (n.label.rfind("QUEST_INSTANCES", 0) == 0) {
				// its first field is the quest's current instance id (TESQuest::SaveGame writes TESQuest+0x50 first)
				for (const auto& f : n.kids) {
					if (f.label == "UNK") {
						q.currentInstance = static_cast<std::uint32_t>(std::strtoul(f.value.c_str(), nullptr, 10));
						break;
					}
				}
				return;
			}
			if (n.label.rfind("QUEST_STAGES", 0) == 0) {
				for (const auto& e : n.kids) {
					std::int16_t s = 0;
					bool         done = false;
					for (const auto& f : e.kids) {
						if (f.label == "STAGE") {
							s = static_cast<std::int16_t>(std::atoi(f.value.c_str()));
						} else if (f.label == "STATUS") {
							done = std::strtoul(f.value.c_str(), nullptr, 16) & 1;
						}
					}
					q.stages.push_back({ s, done });
				}
				return;
			}
			if (n.label.rfind("QUEST_OBJECTIVES", 0) == 0) {
				for (const auto& e : n.kids) {
					ObjectiveState o;
					for (const auto& f : e.kids) {
						if (f.label == "UNK1") {
							o.index = std::atoi(f.value.c_str());
						} else if (f.label == "UNK2") {
							o.state = std::atoi(f.value.c_str());
						}
					}
					q.objectives.push_back(o);
				}
				return;
			}
			for (const auto& k : n.kids) {
				Walk(k, q);
			}
		}
	}

	namespace
	{
		// Fallout 4: where the player's quest log and objective list are in its ACHR body. The two lists are written
		// one after the other (PlayerCharacter::LoadGame). When the player's body reads completely (fo4cf::DecodeActor)
		// they are taken from there; else they are found as the pair of lists, each a vsval count, whose entries all
		// name quests with saved state (QUST change forms) and valid objective states. The longest pair is the one
		// (checked on 15 saves: it is unique; on 18 saves it is where DecodeActor reads the lists).
		struct PipBoyLists
		{
			std::vector<std::uint8_t> body;
			std::size_t               logAt = 0, logN = 0, objAt = 0, objN = 0;
			bool                      found = false;
		};
		PipBoyLists FindPipBoyLists(const SaveFile& a_save)
		{
			PipBoyLists out;
			const ChangeForm*                   player = nullptr;
			std::unordered_set<std::uint32_t> quests;
			for (const auto& c : a_save.changeForms) {
				const auto t = static_cast<ChangeFormType>(c.typeCode());
				if (t == ChangeFormType::ACHR && a_save.formIDOf(c.refID) == 0x14) {
					player = &c;
				} else if (t == ChangeFormType::QUST) {
					quests.insert(c.refID.data);
				}
			}
			if (!player) {
				return out;
			}
			try {
				out.body = cf::Body(*player);
			} catch (const std::exception&) {
				return out;
			}
			// the player's body read field by field (PlayerCharacter::LoadGame): the lists where the game reads them
			if (const auto a = fo4cf::DecodeActor(a_save, *player); a.complete) {
				out.logN = a.questLog.size();
				out.objN = a.objectives.size();
				out.logAt = out.logN ? a.questLog.front().range.begin : a.questLogRange.end;
				out.objAt = out.objN ? a.objectives.front().range.begin : a.objectivesRange.end;
				out.found = true;
				return out;
			}
			// else found by shape
			const auto& d = out.body;
			auto        u32 = [&](std::size_t p) {
                return static_cast<std::uint32_t>(d[p]) | (d[p + 1] << 8) | (d[p + 2] << 16) | (static_cast<std::uint32_t>(d[p + 3]) << 24);
			};
			auto vsval = [&](std::size_t p, std::size_t& a_len) -> std::uint32_t {
				const auto sz = d[p] & 3;
				if (sz == 0) {
					a_len = 1;
					return d[p] >> 2;
				}
				if (sz == 1 && p + 1 < d.size()) {
					a_len = 2;
					return (d[p] | (d[p + 1] << 8)) >> 2;
				}
				if (sz == 2 && p + 3 < d.size()) {
					a_len = 4;
					return u32(p) >> 2;
				}
				a_len = 0;
				return 0;
			};
			auto ref = [&](std::size_t r) { return (static_cast<std::uint32_t>(d[r]) << 16) | (d[r + 1] << 8) | d[r + 2]; };
			std::size_t best = 0;
			for (std::size_t p = 0; p + 2 < d.size(); ++p) {
				std::size_t l1 = 0;
				const auto  n = vsval(p, l1);
				if (l1 == 0 || n > 100000) {
					continue;
				}
				const std::size_t q = p + l1 + 6 * static_cast<std::size_t>(n);
				if (q + 1 > d.size()) {
					continue;
				}
				bool ok = true;
				for (std::size_t k = 0; k < n && ok; ++k) {
					ok = quests.contains(ref(p + l1 + 6 * k));
				}
				if (!ok) {
					continue;
				}
				std::size_t l2 = 0;
				const auto  m = vsval(q, l2);
				if (l2 == 0 || m > 100000 || q + l2 + 15 * static_cast<std::size_t>(m) > d.size() || n + m <= best) {
					continue;
				}
				for (std::size_t k = 0; k < m && ok; ++k) {
					const auto r = q + l2 + 15 * k;
					ok = quests.contains(ref(r)) && u32(r + 11) <= 5;
				}
				if (ok) {
					best = n + m;
					out.logAt = p + l1;
					out.logN = n;
					out.objAt = q + l2;
					out.objN = m;
					out.found = true;
				}
			}
			return out;
		}
	}

	namespace
	{
		// Skyrim: where the player's journal list is in the player's record (ACHR 00000014), found by its shape
		struct JournalSpan
		{
			const ChangeForm*         player = nullptr;
			std::vector<std::uint8_t> body;  // the player's record, unpacked
			std::size_t               countAt = 0, countLen = 0, at = 0, n = 0;  // the vsval count, then n entries of 15 bytes
			bool                      found = false;
		};

		JournalSpan FindJournalSkyrim(const SaveFile& a_save)
		{
			JournalSpan out;
			const ChangeForm* player = nullptr;
			for (const auto& c : a_save.changeForms) {
				if (static_cast<ChangeFormType>(c.typeCode()) == ChangeFormType::ACHR && a_save.formIDOf(c.refID) == 0x14) {
					player = &c;
					break;
				}
			}
			if (!player) {
				return out;
			}
			out.player = player;
			auto& d = out.body;
			if (!cf::TryBody(*player, d)) {
				return out;  // the player's data cannot be read (zlib data damaged): the journal is not known
			}
			auto       u32 = [&](std::size_t p) { return static_cast<std::uint32_t>(d[p]) | (d[p + 1] << 8) | (d[p + 2] << 16) | (static_cast<std::uint32_t>(d[p + 3]) << 24); };
			// a vsval count: the low 2 bits say 1, 2 or 4 bytes
			auto vsval = [&](std::size_t p, std::size_t& a_len) -> std::uint32_t {
				const auto sz = d[p] & 3;
				if (sz == 0) {
					a_len = 1;
					return d[p] >> 2;
				}
				if (sz == 1 && p + 1 < d.size()) {
					a_len = 2;
					return (d[p] | (d[p + 1] << 8)) >> 2;
				}
				if (sz == 2 && p + 3 < d.size()) {
					a_len = 4;
					return u32(p) >> 2;
				}
				a_len = 0;
				return 0;
			};
			auto entryOk = [&](std::size_t r) {
				const std::uint32_t ref = (d[r] << 16) | (d[r + 1] << 8) | d[r + 2];
				// objective indices are 16-bit (mods use 1000, 2000, 4101...); instances are small; states 0 to 5
				return ref != 0 && (ref >> 22) != 3 && u32(r + 3) <= 0xFFFF && u32(r + 7) <= 0xFFFF && u32(r + 11) <= 5;
			};
			// the longest run of well-formed entries preceded by its own count
			std::size_t bestAt = 0, bestN = 0;
			for (std::size_t p = 0; p + 4 < d.size(); ++p) {
				std::size_t len = 0;
				const auto  n = vsval(p, len);
				if (n == 0 || n > 1000000 || n <= bestN || p + len + 15 * static_cast<std::size_t>(n) > d.size()) {
					continue;
				}
				bool good = true;
				for (std::uint32_t k = 0; k < n && good; ++k) {
					good = entryOk(p + len + 15 * k);
				}
				if (good) {
					bestAt = p + len;
					bestN = n;
					out.countAt = p;
					out.countLen = len;
				}
			}
			out.at = bestAt;
			out.n = bestN;
			out.found = bestN > 0;
			return out;
		}
	}

	std::vector<LogShown> ReadQuestLog(const SaveFile& a_save, bool* a_found)
	{
		if (a_found) {
			*a_found = false;
		}
		std::vector<LogShown> out;
		if (!a_save.isFO4()) {
			return out;
		}
		const auto l = FindPipBoyLists(a_save);
		if (!l.found) {
			return out;
		}
		for (std::size_t k = 0; k < l.logN; ++k) {
			const auto r = l.logAt + 6 * k;
			RefID      id;
			id.data = (static_cast<std::uint32_t>(l.body[r]) << 16) | (l.body[r + 1] << 8) | l.body[r + 2];
			out.push_back({ a_save.formIDOf(id), static_cast<std::uint16_t>(l.body[r + 3] | (l.body[r + 4] << 8)), l.body[r + 5] });
		}
		if (a_found) {
			*a_found = true;
		}
		return out;
	}

	std::vector<JournalEntry> ReadJournal(const SaveFile& a_save, bool* a_found)
	{
		if (a_found) {
			*a_found = false;
		}
		if (a_save.isFO4()) {
			const auto l = FindPipBoyLists(a_save);
			std::vector<JournalEntry> out;
			if (!l.found) {
				return out;
			}
			const auto& d = l.body;
			auto        u32 = [&](std::size_t p) {
                return static_cast<std::uint32_t>(d[p]) | (d[p + 1] << 8) | (d[p + 2] << 16) | (static_cast<std::uint32_t>(d[p + 3]) << 24);
			};
			for (std::size_t k = 0; k < l.objN; ++k) {
				const auto r = l.objAt + 15 * k;
				RefID      id;
				id.data = (static_cast<std::uint32_t>(d[r]) << 16) | (d[r + 1] << 8) | d[r + 2];
				out.push_back({ a_save.formIDOf(id), u32(r + 3), u32(r + 7), u32(r + 11) });
			}
			if (a_found) {
				*a_found = true;
			}
			return out;
		}
		const auto  sp = FindJournalSkyrim(a_save);
		const auto& d = sp.body;
		auto        u32 = [&](std::size_t p) { return static_cast<std::uint32_t>(d[p]) | (d[p + 1] << 8) | (d[p + 2] << 16) | (static_cast<std::uint32_t>(d[p + 3]) << 24); };
		const auto  bestAt = sp.at;
		const auto  bestN = sp.n;
		std::vector<JournalEntry> out;
		for (std::size_t k = 0; k < bestN; ++k) {
			const auto r = bestAt + 15 * k;
			RefID      id;
			id.data = (d[r] << 16) | (d[r + 1] << 8) | d[r + 2];
			out.push_back({ a_save.formIDOf(id), u32(r + 3), u32(r + 7), u32(r + 11) });
		}
		if (a_found) {
			*a_found = bestN > 0;
		}
		return out;
	}

	bool QuestRepeats(const QuestState* a_q, const QuestDef* a_def, std::string* a_why)
	{
		std::string why;
		if (a_def && a_def->storyManager()) {
			why = "started by the Story Manager (" + a_def->eventText() + ")";
		} else if (a_def && a_def->repeatedStages()) {
			why = "allows repeated stages";
		} else if (a_q && a_q->journalKnown) {
			for (const auto& o : a_q->journal) {
				if (o.instance != a_q->currentInstance) {
					why = "the journal lists an earlier run of it";
					break;
				}
			}
		}
		if (a_why) {
			*a_why = why;
		}
		return !why.empty();
	}

	std::vector<JournalLeftover> JournalLeftovers(const std::vector<QuestState>& a_states, const DefOf& a_defOf)
	{
		std::vector<JournalLeftover> out;
		for (const auto& q : a_states) {
			const auto* def = a_defOf ? a_defOf(q.formID) : nullptr;
			const auto  n = q.leftoverObjectives(def ? def->type : -1);
			if (!n) {
				continue;
			}
			JournalLeftover l;
			l.quest = q.formID;
			l.objectives = n;
			l.repeats = QuestRepeats(&q, def, &l.why);
			out.push_back(std::move(l));
		}
		return out;
	}

	std::vector<QuestState> ReadStates(const SaveFile& a_save)
	{
		std::vector<QuestState> out;
		if (a_save.isFNV()) {
			return fnv::QuestStates(a_save);  // Fallout New Vegas: its own QUST layout (ChangeFormFNV.h)
		}
		// (Fallout 4's QUST change forms have Skyrim's layout: checked against TESQuest::LoadGame in Fallout4.exe)
		for (const auto& c : a_save.changeForms) {
			if (static_cast<ChangeFormType>(c.typeCode()) != ChangeFormType::QUST) {
				continue;
			}
			QuestState q;
			q.formID = a_save.formIDOf(c.refID);
			const auto d = cf::Decode(a_save, c);
			q.decoded = d.complete;
			Walk(d.root, q);
			out.push_back(std::move(q));
		}
		bool       found = false;
		const auto journal = ReadJournal(a_save, &found);
		if (found) {
			std::unordered_map<std::uint32_t, std::size_t> at;
			for (std::size_t i = 0; i < out.size(); ++i) {
				out[i].journalKnown = true;
				at[out[i].formID] = i;
			}
			for (const auto& e : journal) {
				auto it = at.find(e.quest);
				if (it == at.end()) {
					QuestState q;
					q.formID = e.quest;
					q.journalKnown = true;
					it = at.emplace(e.quest, out.size()).first;
					out.push_back(std::move(q));
				}
				out[it->second].journal.push_back({ static_cast<std::int32_t>(e.index), static_cast<std::int32_t>(e.state), e.instance });
			}
		}
		if (a_save.isFO4()) {
			std::unordered_map<std::uint32_t, std::size_t> at;
			for (std::size_t i = 0; i < out.size(); ++i) {
				at[out[i].formID] = i;
			}
			for (const auto& e : ReadQuestLog(a_save)) {
				if (auto it = at.find(e.quest); it != at.end()) {
					out[it->second].logShown.push_back({ e.stage, e.log });
				}
			}
		}
		return out;
	}

	// ---- the journal list's lost quests ---------------------------------------------------------------

	std::vector<JournalEntry> LostJournalEntries(const SaveFile& a_save, const std::vector<QuestState>& a_states)
	{
		// The list gets an entry for each objective whose state the game sets (shown, completed, failed: 40510 finds or adds
		// it) and keeps it, whatever happens to the quest later (only an unknown quest or objective is dropped on load). So
		// an objective whose saved state is not dormant but has no entry for the quest's current run was dropped from it.
		std::vector<JournalEntry> out;
		if (a_save.isFO4()) {
			return out;
		}
		for (const auto& q : a_states) {
			if (!q.journalKnown || !q.decoded) {
				continue;  // the journal / the quest's data is not known
			}
			for (const auto& o : q.objectives) {
				if (o.state == 0) {
					continue;
				}
				bool listed = false;
				for (const auto& j : q.journal) {
					listed = listed || (j.index == o.index && j.instance == q.currentInstance);
				}
				if (!listed) {
					out.push_back({ q.formID, static_cast<std::uint32_t>(o.index), q.currentInstance, static_cast<std::uint32_t>(o.state) });
				}
			}
		}
		return out;
	}

	std::size_t RestoreLostJournal(SaveFile& a_save)
	{
		const auto states = ReadStates(a_save);
		const auto lost = LostJournalEntries(a_save, states);
		if (lost.empty()) {
			return 0;
		}
		auto sp = FindJournalSkyrim(a_save);
		if (!sp.found) {
			return 0;
		}
		// the quests' RefIDs as the save writes them (each has its own change form)
		std::unordered_map<std::uint32_t, RefID> refOf;
		for (const auto& c : a_save.changeForms) {
			if (static_cast<ChangeFormType>(c.typeCode()) == ChangeFormType::QUST) {
				refOf.emplace(a_save.formIDOf(c.refID), c.refID);
			}
		}
		std::vector<std::uint8_t> entries;
		std::size_t               added = 0;
		for (const auto& e : lost) {
			const auto it = refOf.find(e.quest);
			if (it == refOf.end()) {
				continue;
			}
			const auto r = it->second.data;
			entries.push_back(static_cast<std::uint8_t>(r >> 16));
			entries.push_back(static_cast<std::uint8_t>(r >> 8));
			entries.push_back(static_cast<std::uint8_t>(r));
			for (const std::uint32_t v : { e.index, e.instance, e.state }) {
				for (int b = 0; b < 4; ++b) {
					entries.push_back(static_cast<std::uint8_t>(v >> (8 * b)));
				}
			}
			++added;
		}
		if (!added) {
			return 0;
		}
		// the new count (vsval: 1, 2 or 4 bytes), the restored entries first (the game keeps the oldest at the front and,
		// past iMaxQuestObjectives, drops the front quest: SkyrimSE.exe 1.6.1170 40510 0x737cd0), then the list as it was
		const std::uint32_t       n = static_cast<std::uint32_t>(sp.n + added);
		std::vector<std::uint8_t> cnt;
		if (n < 0x40) {
			cnt = { static_cast<std::uint8_t>(n << 2) };
		} else if (n < 0x4000) {
			const std::uint32_t v = (n << 2) | 1;
			cnt = { static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8) };
		} else {
			const std::uint32_t v = (n << 2) | 2;
			cnt = { static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 24) };
		}
		const auto&               d = sp.body;
		std::vector<std::uint8_t> nb(d.begin(), d.begin() + sp.countAt);
		nb.insert(nb.end(), cnt.begin(), cnt.end());
		nb.insert(nb.end(), entries.begin(), entries.end());
		nb.insert(nb.end(), d.begin() + sp.at, d.end());
		cf::SetBody(const_cast<ChangeForm&>(*sp.player), nb);
		return added;
	}

	std::size_t DropJournalFrontQuest(SaveFile& a_save)
	{
		auto sp = FindJournalSkyrim(a_save);
		if (!sp.found || a_save.isFO4()) {
			return 0;
		}
		const auto& d = sp.body;
		auto        ref = [&](std::size_t k) { const auto r = sp.at + 15 * k; return (d[r] << 16) | (d[r + 1] << 8) | d[r + 2]; };
		std::size_t m = 1;
		while (m < sp.n && ref(m) == ref(0)) {
			++m;  // the game drops the front quest's run of entries (40510 0x737e18)
		}
		const std::uint32_t       n = static_cast<std::uint32_t>(sp.n - m);
		std::vector<std::uint8_t> cnt;
		if (n < 0x40) {
			cnt = { static_cast<std::uint8_t>(n << 2) };
		} else if (n < 0x4000) {
			const std::uint32_t v = (n << 2) | 1;
			cnt = { static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8) };
		} else {
			const std::uint32_t v = (n << 2) | 2;
			cnt = { static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 24) };
		}
		std::vector<std::uint8_t> nb(d.begin(), d.begin() + sp.countAt);
		nb.insert(nb.end(), cnt.begin(), cnt.end());
		nb.insert(nb.end(), d.begin() + sp.at + 15 * m, d.end());
		cf::SetBody(const_cast<ChangeForm&>(*sp.player), nb);
		return m;
	}
}
