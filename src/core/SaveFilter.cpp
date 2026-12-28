// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// (132) The save gallery's smart filter: SaveFilter.h.
#include "SaveFilter.h"

#include "ModTopics.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <set>

namespace ess::sfilter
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

		bool EndsWith(const std::string& a_s, const char* a_end)
		{
			const std::string e(a_end);
			return a_s.size() >= e.size() && a_s.compare(a_s.size() - e.size(), e.size(), e) == 0;
		}

		bool IsPluginName(const std::string& a_lower) { return EndsWith(a_lower, ".esp") || EndsWith(a_lower, ".esm") || EndsWith(a_lower, ".esl"); }

		bool AllDigits(const std::string& s)
		{
			return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; });
		}

		bool AllLetters(const std::string& s)
		{
			return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_'; });
		}

		bool Number(const std::string& a_s, double& a_out)
		{
			if (a_s.empty()) {
				return false;
			}
			char*        end = nullptr;
			const double v = std::strtod(a_s.c_str(), &end);
			if (!end || *end != '\0' || v < 0) {
				return false;
			}
			a_out = v;
			return true;
		}

		// ---- tokens ----

		struct Tok
		{
			enum class K
			{
				kWord,
				kOp,  // : = < > <= >=
				kLParen,
				kRParen,
				kAnd,
				kOr,
				kNot,
				kTerm  // made by the English reading
			} k = K::kWord;
			std::string s;  // the word as typed (kWord), the operator (kOp)
			bool        quoted = false;
			Node        term;
			std::string low() const { return quoted ? std::string() : Lower(s); }  // "" for quoted words: never keywords
		};

		std::vector<Tok> Lex(const std::string& a_text)
		{
			std::vector<Tok> out;
			std::size_t      i = 0;
			const auto       n = a_text.size();
			auto             special = [](char c) { return c == '(' || c == ')' || c == '"' || c == '<' || c == '>' || c == '=' || c == ':'; };
			while (i < n) {
				const char c = a_text[i];
				if (std::isspace(static_cast<unsigned char>(c))) {
					++i;
					continue;
				}
				Tok t;
				if (c == '(' || c == ')') {
					t.k = c == '(' ? Tok::K::kLParen : Tok::K::kRParen;
					++i;
				} else if (c == '"') {
					const auto e = a_text.find('"', i + 1);
					t.s = a_text.substr(i + 1, e == std::string::npos ? std::string::npos : e - i - 1);
					t.quoted = true;
					i = e == std::string::npos ? n : e + 1;
				} else if (c == '&' && i + 1 < n && a_text[i + 1] == '&') {
					t.k = Tok::K::kAnd;
					i += 2;
				} else if (c == '|' && i + 1 < n && a_text[i + 1] == '|') {
					t.k = Tok::K::kOr;
					i += 2;
				} else if (c == '!' && (i + 1 >= n || a_text[i + 1] != '=')) {
					t.k = Tok::K::kNot;
					++i;
				} else if (c == '<' || c == '>') {
					t.k = Tok::K::kOp;
					t.s = c;
					++i;
					if (i < n && a_text[i] == '=') {
						t.s += '=';
						++i;
					}
				} else if (c == '=' || c == ':') {
					t.k = Tok::K::kOp;
					t.s = c;
					++i;
				} else {
					const auto b = i;
					while (i < n && !std::isspace(static_cast<unsigned char>(a_text[i])) && !special(a_text[i])) {
						++i;
					}
					t.s = a_text.substr(b, i - b);
					while (!t.s.empty() && t.s.back() == ',') {
						t.s.pop_back();
					}
					if (t.s.empty()) {
						continue;
					}
					const auto l = Lower(t.s);
					if (l == "and" || l == "&") {
						t.k = Tok::K::kAnd;
					} else if (l == "or" || l == "|") {
						t.k = Tok::K::kOr;
					} else if (l == "not") {
						t.k = Tok::K::kNot;
					}
				}
				out.push_back(std::move(t));
			}
			return out;
		}

		struct Fail
		{
			Error       e;
			std::string detail;
		};

		bool FieldOf(const std::string& a_low, Field& a_f)
		{
			static const std::pair<const char*, Field> names[] = { { "mod", Field::kMod }, { "mods", Field::kMod }, { "plugin", Field::kMod },
				{ "plugins", Field::kMod }, { "esp", Field::kMod }, { "name", Field::kName }, { "character", Field::kName }, { "char", Field::kName },
				{ "player", Field::kName }, { "place", Field::kPlace }, { "location", Field::kPlace }, { "loc", Field::kPlace },
				{ "file", Field::kFile }, { "filename", Field::kFile }, { "level", Field::kLevel }, { "lvl", Field::kLevel }, { "lv", Field::kLevel },
				{ "date", Field::kDate }, { "day", Field::kDate }, { "saved", Field::kDate }, { "time", Field::kDate }, { "when", Field::kDate },
				{ "missing", Field::kMissing }, { "game", Field::kGame }, { "about", Field::kAbout }, { "topic", Field::kAbout },
				{ "topics", Field::kAbout }, { "kind", Field::kAbout }, { "category", Field::kAbout }, { "cat", Field::kAbout } };
			for (const auto& [n, f] : names) {
				if (a_low == n) {
					a_f = f;
					return true;
				}
			}
			return false;
		}

		std::string GameValue(const std::string& a_low)
		{
			if (a_low == "se" || a_low == "sse" || a_low == "ae" || a_low == "skyrimse" || a_low == "skyrim se") {
				return "special edition";
			}
			if (a_low == "le" || a_low == "oldrim" || a_low == "skyrimle" || a_low == "skyrim le") {
				return "legendary";
			}
			if (a_low == "fo4" || a_low == "fallout4" || a_low == "fallout 4") {
				return "fallout 4";
			}
			if (a_low == "fnv" || a_low == "nv" || a_low == "newvegas" || a_low == "new vegas" || a_low == "falloutnv" || a_low == "fallout nv") {
				return "new vegas";
			}
			if (a_low == "sf" || a_low == "starfield") {
				return "starfield";
			}
			return a_low;
		}

		Node TermNode(Field a_f, Op a_op)
		{
			Node n;
			n.kind = Node::Kind::kTerm;
			n.field = a_f;
			n.op = a_op;
			return n;
		}

		// a field, an operator (':' alone, or ':' / nothing before < > <= >= =) and a value
		bool MakeTerm(Field a_f, const std::string& a_op, const std::string& a_value, std::int64_t a_today, Node& a_out, Fail& a_fail)
		{
			Op op = Op::kContains;
			if (a_op == "=") {
				op = Op::kEq;
			} else if (a_op == "<") {
				op = Op::kLt;
			} else if (a_op == ">") {
				op = Op::kGt;
			} else if (a_op == "<=") {
				op = Op::kLe;
			} else if (a_op == ">=") {
				op = Op::kGe;
			}
			const bool compare = op == Op::kLt || op == Op::kGt || op == Op::kLe || op == Op::kGe;
			a_out = TermNode(a_f, op);
			switch (a_f) {
			case Field::kText:
			case Field::kMod:
			case Field::kName:
			case Field::kPlace:
			case Field::kFile:
			case Field::kGame:
			case Field::kAbout:
				if (compare) {
					a_fail = { Error::kBadOperator, FieldName(a_f) };
					return false;
				}
				if (a_f == Field::kAbout) {
					const auto t = topics::Canonical(a_value);
					if (!t) {
						a_fail = { Error::kUnknownTopic, a_value };
						return false;
					}
					a_out.text = *t;
					a_out.op = Op::kEq;
					return true;
				}
				a_out.text = a_f == Field::kGame ? GameValue(Lower(a_value)) : a_value;
				if (a_f == Field::kMod && IsPluginName(Lower(a_value))) {
					a_out.op = Op::kEq;  // a whole file name: that plugin, not every name containing it
				}
				return true;
			case Field::kLevel:
			case Field::kMissing:
			{
				const auto dots = a_value.find("..");
				if (dots != std::string::npos && op == Op::kContains) {
					const auto lo = a_value.substr(0, dots), hi = a_value.substr(dots + 2);
					double     x = 0, y = 1e18;
					if ((!lo.empty() && !Number(lo, x)) || (!hi.empty() && !Number(hi, y)) || (lo.empty() && hi.empty())) {
						a_fail = { Error::kBadNumber, a_value };
						return false;
					}
					a_out.op = Op::kRange;
					a_out.a = x;
					a_out.b = y;
					return true;
				}
				if (!Number(a_value, a_out.a)) {
					a_fail = { Error::kBadNumber, a_value };
					return false;
				}
				if (op == Op::kContains) {
					a_out.op = Op::kEq;
				}
				return true;
			}
			case Field::kDate:
			{
				const auto dots = a_value.find("..");
				if (dots != std::string::npos && op == Op::kContains) {
					const auto   lo = a_value.substr(0, dots), hi = a_value.substr(dots + 2);
					std::int64_t f1 = LLONG_MIN / 4, t1 = 0, f2 = 0, t2 = LLONG_MAX / 4;
					if ((!lo.empty() && !ParseDate(lo, a_today, f1, t1)) || (!hi.empty() && !ParseDate(hi, a_today, f2, t2)) || (lo.empty() && hi.empty())) {
						a_fail = { Error::kBadDate, a_value };
						return false;
					}
					a_out.op = Op::kRange;
					a_out.dayA = f1;
					a_out.dayB = t2;
					return true;
				}
				if (!ParseDate(a_value, a_today, a_out.dayA, a_out.dayB)) {
					a_fail = { Error::kBadDate, a_value };
					return false;
				}
				if (op == Op::kContains) {
					a_out.op = Op::kEq;
				}
				return true;
			}
			}
			return false;
		}

		Node DateRange(std::int64_t a_from, std::int64_t a_to)
		{
			Node n = TermNode(Field::kDate, Op::kRange);
			n.dayA = a_from;
			n.dayB = a_to;
			return n;
		}

		Tok TermTok(Node a_n)
		{
			Tok t;
			t.k = Tok::K::kTerm;
			t.term = std::move(a_n);
			return t;
		}

		// ---- the English reading ----

		std::size_t TryDate(const std::vector<Tok>& a_t, std::size_t a_i, std::int64_t a_today, std::int64_t& a_from, std::int64_t& a_to);

		bool Strong(const std::vector<Tok>& a_t, std::int64_t a_today)
		{
			static const std::set<std::string> words = { "about", "mods", "plugins", "include", "includes", "including", "exclude", "excludes",
				"excluding", "without", "except", "between", "before", "after", "since", "missing", "today", "yesterday" };
			for (std::size_t i = 0; i < a_t.size(); ++i) {
				const auto& t = a_t[i];
				if (t.k != Tok::K::kWord) {
					return true;
				}
				const auto l = t.low();
				if (l.empty()) {
					continue;
				}
				const Tok* next = i + 1 < a_t.size() ? &a_t[i + 1] : nullptr;
				if (words.contains(l) || IsPluginName(l)) {
					return true;
				}
				if ((l == "mod" || l == "plugin") && next && next->k == Tok::K::kWord && (next->quoted || IsPluginName(next->low()))) {
					return true;
				}
				if (l == "from" || l == "on" || l == "until") {
					std::int64_t f = 0, t2 = 0;
					if (TryDate(a_t, i + 1, a_today, f, t2)) {
						return true;
					}
				}
				if (l == "level" && next && next->k == Tok::K::kWord) {
					auto nl = next->low();
					if (nl.size() > 1 && nl.back() == '+') {
						nl.pop_back();
					}
					double     d = 0;
					if (Number(nl, d) || nl == "over" || nl == "above" || nl == "under" || nl == "below" || nl == "between" || nl == "at" ||
						nl == "more" || nl == "less" || nl == "greater" || nl == "higher" || nl == "lower" || nl == "from") {
						return true;
					}
				}
				if ((l == "last" || l == "past" || l == "this") && next && next->k == Tok::K::kWord) {
					const auto nl = next->low();
					double     d = 0;
					if (Number(nl, d) || nl == "week" || nl == "month" || nl == "year" || nl == "day") {
						return true;
					}
				}
			}
			return false;
		}

		// a date from tokens at a_i (up to 3 plain words, or one quoted word): how many tokens it took (0: none)
		std::size_t TryDate(const std::vector<Tok>& a_t, std::size_t a_i, std::int64_t a_today, std::int64_t& a_from, std::int64_t& a_to)
		{
			if (a_i >= a_t.size() || a_t[a_i].k != Tok::K::kWord) {
				return 0;
			}
			if (a_t[a_i].quoted) {
				return ParseDate(a_t[a_i].s, a_today, a_from, a_to) ? 1 : 0;
			}
			for (std::size_t len = 3; len >= 1; --len) {
				if (a_i + len > a_t.size()) {
					continue;
				}
				std::string s;
				bool        words = true;
				for (std::size_t k = 0; k < len; ++k) {
					if (a_t[a_i + k].k != Tok::K::kWord || a_t[a_i + k].quoted) {
						words = false;
						break;
					}
					s += (k ? " " : "") + a_t[a_i + k].s;
				}
				if (words && ParseDate(s, a_today, a_from, a_to)) {
					return len;
				}
			}
			return 0;
		}

		// a comparison in words at a_i ("over 30", "at least 5", "between 20 and 40", "20 to 40", "30", "30+", "30 or more"):
		// tokens taken (0: none)
		std::size_t TryCompare(const std::vector<Tok>& a_t, std::size_t a_i, Field a_f, Node& a_out)
		{
			auto word = [&](std::size_t k) -> std::string { return k < a_t.size() && a_t[k].k == Tok::K::kWord ? a_t[k].low() : std::string(); };
			auto num = [&](std::size_t k, double& v) { return Number(word(k), v); };
			std::size_t i = a_i;
			Op          op = Op::kEq;
			const auto  w = word(i);
			if (i < a_t.size() && a_t[i].k == Tok::K::kOp && a_t[i].s != ":") {
				const auto& s = a_t[i].s;
				op = s == "<" ? Op::kLt : s == ">" ? Op::kGt : s == "<=" ? Op::kLe : s == ">=" ? Op::kGe : Op::kEq;
				++i;
			} else if (w == "over" || w == "above") {
				op = Op::kGt;
				++i;
			} else if (w == "under" || w == "below") {
				op = Op::kLt;
				++i;
			} else if ((w == "more" || w == "greater" || w == "higher") && word(i + 1) == "than") {
				op = Op::kGt;
				i += 2;
			} else if ((w == "less" || w == "lower" || w == "fewer") && word(i + 1) == "than") {
				op = Op::kLt;
				i += 2;
			} else if (w == "at" && word(i + 1) == "least") {
				op = Op::kGe;
				i += 2;
			} else if (w == "at" && word(i + 1) == "most") {
				op = Op::kLe;
				i += 2;
			} else if (w == "between" || w == "from") {
				double x = 0, y = 0;
				const auto sep = i + 2;
				const bool sepOk = sep < a_t.size() && (a_t[sep].k == Tok::K::kAnd || word(sep) == "to" || word(sep) == "-");
				if (num(i + 1, x) && sepOk && num(sep + 1, y)) {
					a_out = TermNode(a_f, Op::kRange);
					a_out.a = std::min(x, y);
					a_out.b = std::max(x, y);
					return sep + 2 - a_i;
				}
				return 0;
			}
			std::string v = word(i);
			double      x = 0;
			// "20-40"
			if (const auto dash = v.find('-'); dash != std::string::npos && dash > 0) {
				double y = 0;
				if (Number(v.substr(0, dash), x) && Number(v.substr(dash + 1), y) && op == Op::kEq) {
					a_out = TermNode(a_f, Op::kRange);
					a_out.a = std::min(x, y);
					a_out.b = std::max(x, y);
					return i + 1 - a_i;
				}
				return 0;
			}
			bool plus = false;
			if (!v.empty() && v.back() == '+') {
				v.pop_back();
				plus = true;
			}
			if (!Number(v, x)) {
				return 0;
			}
			++i;
			if (plus && op == Op::kEq) {
				op = Op::kGe;
			}
			if (op == Op::kEq) {
				double y = 0;
				if (word(i) == "to" && num(i + 1, y)) {
					a_out = TermNode(a_f, Op::kRange);
					a_out.a = std::min(x, y);
					a_out.b = std::max(x, y);
					return i + 2 - a_i;
				}
				if (i < a_t.size() && a_t[i].k == Tok::K::kOr) {
					const auto w2 = word(i + 1);
					if (w2 == "more" || w2 == "higher" || w2 == "above" || w2 == "over") {
						op = Op::kGe;
						i += 2;
					} else if (w2 == "less" || w2 == "lower" || w2 == "below" || w2 == "under" || w2 == "fewer") {
						op = Op::kLe;
						i += 2;
					}
				}
			}
			a_out = TermNode(a_f, op);
			a_out.a = x;
			return i - a_i;
		}

		bool Rewrite(const std::vector<Tok>& a_in, std::int64_t a_today, std::vector<Tok>& a_out, Fail& a_fail)
		{
			static const std::set<std::string> fillers = { "include", "includes", "including", "included", "with", "has", "have", "having",
				"using", "use", "uses", "used", "that", "which", "who", "saves", "save", "games", "where", "but", "also", "plus", "the", "a",
				"an", "all", "any", "me", "show", "find", "list", "only", "are", "is", "were", "was", "made", "my", "of", "on", "from", "in",
				"for", "some", "and/or", "saved" };
			static const std::set<std::string> nots = { "exclude", "excludes", "excluding", "excluded", "without", "no", "except", "minus" };
			static const std::set<std::string> modWords = { "mod", "mods", "plugin", "plugins" };
			bool topicMode = false;
			for (std::size_t i = 0; i < a_in.size(); ++i) {
				const auto l = a_in[i].low();
				const bool fieldNext = i + 1 < a_in.size() && a_in[i + 1].k == Tok::K::kOp;
				if (!fieldNext && (l == "about" || modWords.contains(l))) {
					topicMode = true;
				}
			}
			auto word = [&](std::size_t k) -> std::string { return k < a_in.size() && a_in[k].k == Tok::K::kWord ? a_in[k].low() : std::string(); };
			for (std::size_t i = 0; i < a_in.size();) {
				const auto& t = a_in[i];
				if (t.k != Tok::K::kWord) {
					a_out.push_back(t);
					++i;
					continue;
				}
				const auto l = t.low();
				// a field term (word followed by an operator, and the value after it): the parser reads it
				if ((i + 1 < a_in.size() && a_in[i + 1].k == Tok::K::kOp) || (i > 0 && a_in[i - 1].k == Tok::K::kOp)) {
					a_out.push_back(t);
					++i;
					continue;
				}
				if (t.quoted) {
					a_out.push_back(t);
					++i;
					continue;
				}
				std::int64_t f = 0, to = 0;
				if (l == "between" || l == "from") {
					const auto n1 = TryDate(a_in, i + 1, a_today, f, to);
					if (n1) {
						const auto sep = i + 1 + n1;
						std::int64_t f2 = 0, t2 = 0;
						const bool   sepOk = sep < a_in.size() && (a_in[sep].k == Tok::K::kAnd || word(sep) == "to" || word(sep) == "-" ||
                                                                 word(sep) == "through" || word(sep) == "until" || word(sep) == "till");
						const auto n2 = sepOk ? TryDate(a_in, sep + 1, a_today, f2, t2) : 0;
						if (n2) {
							a_out.push_back(TermTok(DateRange(std::min(f, f2), std::max(to, t2))));
							i = sep + 1 + n2;
							continue;
						}
						if (l == "between") {
							a_fail = { Error::kBadDate, word(sep + 1).empty() ? std::string("between") : word(sep + 1) };
							return false;
						}
					} else if (l == "between") {
						a_fail = { Error::kBadDate, word(i + 1).empty() ? std::string("between") : a_in[i + 1].s };
						return false;
					}
				}
				if (l == "before" || l == "after" || l == "since" || l == "until" || l == "on") {
					if (const auto n = TryDate(a_in, i + 1, a_today, f, to)) {
						Node d = TermNode(Field::kDate, l == "before" ? Op::kLt : l == "after" ? Op::kGt : l == "since" ? Op::kGe : l == "until" ? Op::kLe : Op::kEq);
						d.dayA = f;
						d.dayB = to;
						a_out.push_back(TermTok(d));
						i += 1 + n;
						continue;
					}
					if (l != "on") {
						a_fail = { Error::kBadDate, i + 1 < a_in.size() ? a_in[i + 1].s : l };
						return false;
					}
				}
				if (l == "today" || l == "yesterday") {
					const auto d = l == "today" ? a_today : a_today - 1;
					a_out.push_back(TermTok(DateRange(d, d)));
					++i;
					continue;
				}
				if (l == "last" || l == "past" || l == "this") {
					double     n = 1;
					std::size_t k = i + 1;
					if (l != "this" && Number(word(k), n)) {
						++k;
					}
					auto unit = word(k);
					if (!unit.empty() && unit.back() == 's') {
						unit.pop_back();
					}
					if (unit == "day" || unit == "week" || unit == "month" || unit == "year") {
						const std::int64_t count = static_cast<std::int64_t>(n);
						std::int64_t       from = a_today;
						if (l == "this") {
							int      y = 0;
							unsigned m = 0, dd = 0;
							CivilDate(a_today, y, m, dd);
							from = unit == "day" ? a_today : unit == "week" ? a_today - ((a_today + 3) % 7) : unit == "month" ? DayNumber(y, m, 1) : DayNumber(y, 1, 1);
						} else {
							const std::int64_t len = unit == "day" ? 1 : unit == "week" ? 7 : unit == "month" ? 30 : 365;
							from = a_today - count * len + 1;
						}
						a_out.push_back(TermTok(DateRange(from, a_today)));
						i = k + 1;
						continue;
					}
				}
				if (l == "level" || l == "lvl") {
					Node n;
					if (const auto used = TryCompare(a_in, i + 1, Field::kLevel, n)) {
						a_out.push_back(TermTok(n));
						i += 1 + used;
						continue;
					}
					a_fail = { Error::kMissingValue, "level" };
					return false;
				}
				if (l == "missing") {
					std::size_t k = i + 1;
					if (modWords.contains(word(k))) {
						++k;
					}
					Node n;
					if (const auto used = TryCompare(a_in, k, Field::kMissing, n)) {
						a_out.push_back(TermTok(n));
						i = k + used;
						continue;
					}
					n = TermNode(Field::kMissing, Op::kGt);
					n.a = 0;
					a_out.push_back(TermTok(n));
					i = k;
					continue;
				}
				if (l == "about") {
					if (i + 1 >= a_in.size() || a_in[i + 1].k != Tok::K::kWord) {
						a_fail = { Error::kMissingValue, "about" };
						return false;
					}
					const auto tp = topics::Canonical(a_in[i + 1].s);
					if (!tp) {
						a_fail = { Error::kUnknownTopic, a_in[i + 1].s };
						return false;
					}
					Node n = TermNode(Field::kAbout, Op::kEq);
					n.text = *tp;
					a_out.push_back(TermTok(n));
					i += 2;
					if (modWords.contains(word(i))) {
						++i;  // "about castles mods"
					}
					continue;
				}
				if (modWords.contains(l)) {
					// "mod Lordbound.esp", "mod "Lordbound""
					if (i + 1 < a_in.size() && a_in[i + 1].k == Tok::K::kWord && (a_in[i + 1].quoted || IsPluginName(a_in[i + 1].low()))) {
						Node n = TermNode(Field::kMod, IsPluginName(Lower(a_in[i + 1].s)) ? Op::kEq : Op::kContains);
						n.text = a_in[i + 1].s;
						a_out.push_back(TermTok(n));
						i += 2;
						continue;
					}
					++i;  // "mods about", "castle mods": the word itself says nothing
					continue;
				}
				if (IsPluginName(l)) {
					Node n = TermNode(Field::kMod, Op::kEq);
					n.text = t.s;
					a_out.push_back(TermTok(n));
					++i;
					continue;
				}
				if (const auto tp = topics::Canonical(l); tp && (topicMode || modWords.contains(word(i + 1)))) {
					Node n = TermNode(Field::kAbout, Op::kEq);
					n.text = *tp;
					a_out.push_back(TermTok(n));
					++i;
					continue;
				}
				if (nots.contains(l)) {
					Tok n;
					n.k = Tok::K::kNot;
					a_out.push_back(n);
					++i;
					continue;
				}
				if (fillers.contains(l)) {
					++i;
					continue;
				}
				a_out.push_back(t);
				++i;
			}
			return true;
		}

		// ---- the boolean parser ----

		struct Parser
		{
			const std::vector<Tok>& t;
			std::int64_t            today;
			std::size_t             i = 0;
			Fail                    fail{ Error::kNone, {} };

			bool end() const { return i >= t.size(); }
			Tok::K k() const { return t[i].k; }

			static Node Join(Node::Kind a_kind, Node a_l, Node a_r)
			{
				Node n;
				n.kind = a_kind;
				for (auto* x : { &a_l, &a_r }) {
					if (x->kind == a_kind) {
						for (auto& c : x->kids) {
							n.kids.push_back(std::move(c));
						}
					} else {
						n.kids.push_back(std::move(*x));
					}
				}
				return n;
			}

			bool orExpr(Node& a_out)
			{
				if (!andExpr(a_out)) {
					return false;
				}
				while (!end() && k() == Tok::K::kOr) {
					++i;
					if (end() || k() == Tok::K::kRParen) {
						fail = { Error::kMissingValue, "OR" };
						return false;
					}
					Node r;
					if (!andExpr(r)) {
						return false;
					}
					a_out = Join(Node::Kind::kOr, std::move(a_out), std::move(r));
				}
				return true;
			}

			bool andExpr(Node& a_out)
			{
				if (!unary(a_out)) {
					return false;
				}
				while (!end() && k() != Tok::K::kOr && k() != Tok::K::kRParen) {
					if (k() == Tok::K::kAnd) {
						++i;
						if (end() || k() == Tok::K::kOr || k() == Tok::K::kRParen) {
							fail = { Error::kMissingValue, "AND" };
							return false;
						}
						if (k() == Tok::K::kAnd) {
							continue;  // "and and"
						}
					}
					Node r;
					if (!unary(r)) {
						return false;
					}
					a_out = Join(Node::Kind::kAnd, std::move(a_out), std::move(r));
				}
				return true;
			}

			bool unary(Node& a_out)
			{
				if (end()) {
					fail = { Error::kMissingValue, "" };
					return false;
				}
				switch (k()) {
				case Tok::K::kNot:
				{
					++i;
					if (end() || k() == Tok::K::kRParen || k() == Tok::K::kOr || k() == Tok::K::kAnd) {
						fail = { Error::kMissingValue, "NOT" };
						return false;
					}
					Node c;
					if (!unary(c)) {
						return false;
					}
					if (c.kind == Node::Kind::kNot) {
						a_out = std::move(c.kids[0]);  // NOT NOT x
						return true;
					}
					a_out = Node{};
					a_out.kind = Node::Kind::kNot;
					a_out.kids.push_back(std::move(c));
					return true;
				}
				case Tok::K::kLParen:
				{
					++i;
					if (end() || k() == Tok::K::kRParen) {
						fail = { end() ? Error::kUnbalanced : Error::kMissingValue, "()" };
						return false;
					}
					if (!orExpr(a_out)) {
						return false;
					}
					if (end() || k() != Tok::K::kRParen) {
						fail = { Error::kUnbalanced, "(" };
						return false;
					}
					++i;
					return true;
				}
				case Tok::K::kRParen:
					fail = { Error::kUnbalanced, ")" };
					return false;
				case Tok::K::kAnd:
				case Tok::K::kOr:
					fail = { Error::kDangling, k() == Tok::K::kAnd ? "AND" : "OR" };
					return false;
				case Tok::K::kOp:
					fail = { Error::kBadOperator, t[i].s };
					return false;
				case Tok::K::kTerm:
					a_out = t[i++].term;
					return true;
				case Tok::K::kWord:
					break;
				}
				const auto& w = t[i];
				if (!w.quoted && i + 1 < t.size() && t[i + 1].k == Tok::K::kOp) {
					const auto low = Lower(w.s);
					Field      f = Field::kText;
					if (!FieldOf(low, f)) {
						if (AllLetters(low)) {
							fail = { Error::kUnknownField, w.s };
							return false;
						}
					} else {
						i += 2;
						std::string op = t[i - 1].s;
						if (op == ":" && !end() && k() == Tok::K::kOp && t[i].s != ":") {
							op = t[i].s;  // date:<2026-12-01
							++i;
						}
						if (end() || k() != Tok::K::kWord) {
							fail = { Error::kMissingValue, FieldName(f) };
							return false;
						}
						return MakeTerm(f, op, t[i++].s, today, a_out, fail);
					}
				}
				// a word: searched in the name, the place and the file name (a plugin's file name: that plugin)
				a_out = TermNode(Field::kText, Op::kContains);
				a_out.text = w.s;
				if (!w.quoted && IsPluginName(Lower(w.s))) {
					a_out.field = Field::kMod;
					a_out.op = Op::kEq;
				}
				++i;
				return true;
			}
		};

		void Uses(const Node& n, Parsed& p)
		{
			if (n.kind != Node::Kind::kTerm) {
				for (const auto& c : n.kids) {
					Uses(c, p);
				}
				return;
			}
			if (n.field == Field::kMod) {
				p.usesPlugins = true;
			} else if (n.field == Field::kMissing) {
				p.usesPlugins = p.usesMissing = true;
			} else if (n.field == Field::kAbout) {
				p.usesPlugins = p.usesTopics = true;
			}
		}

		std::string Quote(const std::string& s)
		{
			bool plain = !s.empty();
			for (char c : s) {
				if (std::isspace(static_cast<unsigned char>(c)) || c == '(' || c == ')' || c == '"' || c == '<' || c == '>' || c == '=' || c == ':') {
					plain = false;
				}
			}
			const auto l = Lower(s);
			if (l == "and" || l == "or" || l == "not") {
				plain = false;
			}
			return plain ? s : "\"" + s + "\"";
		}

		std::string Num(double v)
		{
			char b[32];
			std::snprintf(b, sizeof(b), "%g", v);
			return b;
		}

		bool Cmp(double v, const Node& n)
		{
			switch (n.op) {
			case Op::kLt: return v < n.a;
			case Op::kGt: return v > n.a;
			case Op::kLe: return v <= n.a;
			case Op::kGe: return v >= n.a;
			case Op::kRange: return v >= n.a && v <= n.b;
			default: return v == n.a;
			}
		}

		bool Has(const std::string& a_hay, const std::string& a_needleLower, bool a_exact)
		{
			const auto h = Lower(a_hay);
			return a_exact ? h == a_needleLower : h.find(a_needleLower) != std::string::npos;
		}
	}

	const char* FieldName(Field a_f)
	{
		switch (a_f) {
		case Field::kMod: return "mod";
		case Field::kName: return "name";
		case Field::kPlace: return "place";
		case Field::kFile: return "file";
		case Field::kLevel: return "level";
		case Field::kDate: return "date";
		case Field::kMissing: return "missing";
		case Field::kGame: return "game";
		case Field::kAbout: return "about";
		default: return "";
		}
	}

	Parsed Parse(const std::string& a_text, std::int64_t a_today)
	{
		Parsed p;
		auto   b = a_text.find_first_not_of(" \t\r\n");
		if (b == std::string::npos) {
			return p;
		}
		p.empty = false;
		const auto e = a_text.find_last_not_of(" \t\r\n");
		const auto text = a_text.substr(b, e - b + 1);
		const auto toks = Lex(text);
		if (toks.empty()) {
			p.empty = true;
			return p;
		}
		if (!Strong(toks, a_today)) {
			// no field, operator or keyword: the old search, the whole text as typed
			p.plainText = true;
			p.root = TermNode(Field::kText, Op::kContains);
			p.root.text = text;
			return p;
		}
		std::vector<Tok> rw;
		Fail             f{ Error::kNone, {} };
		if (!Rewrite(toks, a_today, rw, f)) {
			p.ok = false;
			p.error = f.e;
			p.detail = f.detail;
			return p;
		}
		if (rw.empty()) {
			p.empty = true;  // only filler words ("show all saves")
			return p;
		}
		Parser ps{ rw, a_today };
		Node   root;
		if (!ps.orExpr(root) || (!ps.end() && (ps.fail = { Error::kUnbalanced, ")" }, true))) {
			p.ok = false;
			p.error = ps.fail.e;
			p.detail = ps.fail.detail;
			return p;
		}
		p.root = std::move(root);
		Uses(p.root, p);
		p.canonical = ToText(p.root);
		return p;
	}

	bool Eval(const Node& a_node, const Facts& a_f)
	{
		switch (a_node.kind) {
		case Node::Kind::kAnd:
			for (const auto& c : a_node.kids) {
				if (!Eval(c, a_f)) {
					return false;
				}
			}
			return true;
		case Node::Kind::kOr:
			for (const auto& c : a_node.kids) {
				if (Eval(c, a_f)) {
					return true;
				}
			}
			return false;
		case Node::Kind::kNot:
			return !Eval(a_node.kids[0], a_f);
		case Node::Kind::kTerm:
			break;
		}
		const bool exact = a_node.op == Op::kEq;
		const auto v = Lower(a_node.text);
		switch (a_node.field) {
		case Field::kText:
			return Lower(a_f.name + " " + a_f.place + " " + a_f.file).find(v) != std::string::npos;
		case Field::kMod:
			if (!a_f.plugins) {
				return false;
			}
			for (const auto& p : *a_f.plugins) {
				if (exact ? p == v : p.find(v) != std::string::npos) {
					return true;
				}
			}
			return false;
		case Field::kName: return Has(a_f.name, v, exact);
		case Field::kPlace: return Has(a_f.place, v, exact);
		case Field::kFile: return Has(a_f.file, v, exact);
		case Field::kGame: return Has(a_f.game, v, false);
		case Field::kLevel: return Cmp(a_f.level, a_node);
		case Field::kMissing: return a_f.missing >= 0 && Cmp(a_f.missing, a_node);
		case Field::kDate:
			switch (a_node.op) {
			case Op::kLt: return a_f.day < a_node.dayA;
			case Op::kGt: return a_f.day > a_node.dayB;
			case Op::kLe: return a_f.day <= a_node.dayB;
			case Op::kGe: return a_f.day >= a_node.dayA;
			default: return a_f.day >= a_node.dayA && a_f.day <= a_node.dayB;
			}
		case Field::kAbout:
			if (!a_f.plugins || !a_f.hasTopic) {
				return false;
			}
			for (const auto& p : *a_f.plugins) {
				if (a_f.hasTopic(p, a_node.text)) {
					return true;
				}
			}
			return false;
		}
		return false;
	}

	std::string ToText(const Node& a_n)
	{
		switch (a_n.kind) {
		case Node::Kind::kAnd:
		case Node::Kind::kOr:
		{
			std::string s;
			for (const auto& c : a_n.kids) {
				auto part = ToText(c);
				if (a_n.kind == Node::Kind::kAnd && c.kind == Node::Kind::kOr) {
					part = "(" + part + ")";
				}
				s += (s.empty() ? "" : a_n.kind == Node::Kind::kAnd ? " AND " : " OR ") + part;
			}
			return s;
		}
		case Node::Kind::kNot:
		{
			const auto& c = a_n.kids[0];
			return "NOT " + (c.kind == Node::Kind::kTerm ? ToText(c) : "(" + ToText(c) + ")");
		}
		case Node::Kind::kTerm:
			break;
		}
		const std::string f = FieldName(a_n.field);
		switch (a_n.field) {
		case Field::kText: return Quote(a_n.text);
		case Field::kLevel:
		case Field::kMissing:
			switch (a_n.op) {
			case Op::kLt: return f + "<" + Num(a_n.a);
			case Op::kGt: return f + ">" + Num(a_n.a);
			case Op::kLe: return f + "<=" + Num(a_n.a);
			case Op::kGe: return f + ">=" + Num(a_n.a);
			case Op::kRange: return f + ":" + Num(a_n.a) + ".." + (a_n.b >= 1e17 ? std::string() : Num(a_n.b));
			default: return f + "=" + Num(a_n.a);
			}
		case Field::kDate:
		{
			const bool openA = a_n.dayA <= LLONG_MIN / 8, openB = a_n.dayB >= LLONG_MAX / 8;
			const auto A = openA ? std::string() : DayText(a_n.dayA), B = openB ? std::string() : DayText(a_n.dayB);
			switch (a_n.op) {
			case Op::kLt: return f + ":<" + A;
			case Op::kGt: return f + ":>" + B;
			case Op::kLe: return f + ":<=" + B;
			case Op::kGe: return f + ":>=" + A;
			default: return a_n.dayA == a_n.dayB ? f + ":" + A : f + ":" + A + ".." + B;
			}
		}
		default: return f + (a_n.op == Op::kEq && a_n.field != Field::kMod && a_n.field != Field::kAbout ? "=" : ":") + Quote(a_n.text);
		}
	}

	// ---- dates (H. Hinnant's civil calendar algorithms) ----

	std::int64_t DayNumber(int a_y, unsigned a_m, unsigned a_d)
	{
		const int      y = a_y - (a_m <= 2 ? 1 : 0);
		const int      era = (y >= 0 ? y : y - 399) / 400;
		const unsigned yoe = static_cast<unsigned>(y - era * 400);
		const unsigned doy = (153 * (a_m + (a_m > 2 ? -3 : 9)) + 2) / 5 + a_d - 1;
		const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
		return static_cast<std::int64_t>(era) * 146097 + static_cast<std::int64_t>(doe) - 719468;
	}

	void CivilDate(std::int64_t a_day, int& a_y, unsigned& a_m, unsigned& a_d)
	{
		const std::int64_t z = a_day + 719468;
		const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
		const unsigned     doe = static_cast<unsigned>(z - era * 146097);
		const unsigned     yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
		const unsigned     doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
		const unsigned     mp = (5 * doy + 2) / 153;
		a_d = doy - (153 * mp + 2) / 5 + 1;
		a_m = mp < 10 ? mp + 3 : mp - 9;
		a_y = static_cast<int>(yoe) + static_cast<int>(era) * 400 + (a_m <= 2 ? 1 : 0);
	}

	std::int64_t LocalDay(std::int64_t a_unix)
	{
		const std::time_t t = static_cast<std::time_t>(a_unix);
		std::tm           tm{};
#ifdef _WIN32
		localtime_s(&tm, &t);
#else
		localtime_r(&t, &tm);
#endif
		return DayNumber(tm.tm_year + 1900, static_cast<unsigned>(tm.tm_mon + 1), static_cast<unsigned>(tm.tm_mday));
	}

	std::string DayText(std::int64_t a_day)
	{
		int      y = 0;
		unsigned m = 0, d = 0;
		CivilDate(a_day, y, m, d);
		char b[16];
		std::snprintf(b, sizeof(b), "%04d-%02u-%02u", y, m, d);
		return b;
	}

	bool ParseDate(const std::string& a_text, std::int64_t a_today, std::int64_t& a_from, std::int64_t& a_to)
	{
		std::string s = Lower(a_text);
		for (auto& c : s) {
			if (c == ',') {
				c = ' ';
			}
		}
		std::vector<std::string> w;
		for (std::size_t i = 0; i < s.size();) {
			while (i < s.size() && s[i] == ' ') {
				++i;
			}
			const auto b = i;
			while (i < s.size() && s[i] != ' ') {
				++i;
			}
			if (i > b) {
				w.push_back(s.substr(b, i - b));
			}
		}
		if (w.empty()) {
			return false;
		}
		int      ty = 0;
		unsigned tm = 0, td = 0;
		CivilDate(a_today, ty, tm, td);
		auto daysIn = [](int y, unsigned m) { return static_cast<unsigned>(DayNumber(m == 12 ? y + 1 : y, m == 12 ? 1 : m + 1, 1) - DayNumber(y, m, 1)); };
		if (w.size() == 1 && (w[0] == "today" || w[0] == "yesterday")) {
			a_from = a_to = w[0] == "today" ? a_today : a_today - 1;
			return true;
		}
		// 2026-12-01, 2026/12/01, 2026-12, 2026
		if (w.size() == 1 && !w[0].empty() && std::isdigit(static_cast<unsigned char>(w[0][0]))) {
			std::vector<std::string> parts;
			std::string              cur;
			for (char c : w[0]) {
				if (c == '-' || c == '/' || c == '.') {
					parts.push_back(cur);
					cur.clear();
				} else {
					cur += c;
				}
			}
			parts.push_back(cur);
			for (const auto& p : parts) {
				if (!AllDigits(p)) {
					return false;
				}
			}
			if (parts[0].size() != 4 || parts.size() > 3) {
				return false;
			}
			const int y = std::atoi(parts[0].c_str());
			if (y < 1990 || y > 2200) {
				return false;
			}
			if (parts.size() == 1) {
				a_from = DayNumber(y, 1, 1);
				a_to = DayNumber(y, 12, 31);
				return true;
			}
			const auto m = static_cast<unsigned>(std::atoi(parts[1].c_str()));
			if (m < 1 || m > 12 || parts[1].size() > 2) {
				return false;
			}
			if (parts.size() == 2) {
				a_from = DayNumber(y, m, 1);
				a_to = a_from + daysIn(y, m) - 1;
				return true;
			}
			const auto d = static_cast<unsigned>(std::atoi(parts[2].c_str()));
			if (d < 1 || d > daysIn(y, m) || parts[2].size() > 2) {
				return false;
			}
			a_from = a_to = DayNumber(y, m, d);
			return true;
		}
		// month names: "dec 1", "1 december", "december 1st 2026", "dec 2026", "december"
		static const char* months[] = { "january", "february", "march", "april", "may", "june", "july", "august", "september", "october",
			"november", "december" };
		unsigned month = 0, day = 0;
		int      year = 0;
		for (const auto& x : w) {
			bool isMonth = false;
			if (AllLetters(x) && x.size() >= 3) {
				for (unsigned k = 0; k < 12; ++k) {
					const std::string full = months[k];
					if (full.compare(0, x.size(), x) == 0 || (x == "sept" && k == 8)) {
						if (month) {
							return false;
						}
						month = k + 1;
						isMonth = true;
						break;
					}
				}
				if (!isMonth) {
					return false;
				}
				continue;
			}
			std::string n = x;
			for (const char* suf : { "st", "nd", "rd", "th" }) {
				if (EndsWith(n, suf) && n.size() > 2) {
					n = n.substr(0, n.size() - 2);
					break;
				}
			}
			if (!AllDigits(n)) {
				return false;
			}
			if (n.size() == 4) {
				if (year) {
					return false;
				}
				year = std::atoi(n.c_str());
				if (year < 1990 || year > 2200) {
					return false;
				}
			} else if (n.size() <= 2) {
				if (day) {
					return false;
				}
				day = static_cast<unsigned>(std::atoi(n.c_str()));
			} else {
				return false;
			}
		}
		if (!month) {
			return false;
		}
		if (!year) {
			year = ty;
		}
		if (!day) {
			a_from = DayNumber(year, month, 1);
			a_to = a_from + daysIn(year, month) - 1;
			return true;
		}
		if (day < 1 || day > daysIn(year, month)) {
			return false;
		}
		a_from = a_to = DayNumber(year, month, day);
		return true;
	}
}
