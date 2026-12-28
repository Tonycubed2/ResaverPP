// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// (132) The smart filter of the save gallery (File > Open), asked for by PJMail on Nexus and widened by Tony: a boolean
// expression over the saves' details and their plugins, typed in the find box.
//
//   mod:"Lordbound.esp" AND NOT mod:"SexLab.esm" AND date:2026-12-01..2026-12-28
//   about:combat AND NOT about:lighting           (what kind of mods the save uses: ModTopics.h)
//   level>30 OR (missing>0 AND name:Tony)
//
// Fields (any case): mod / plugin (a part of a plugin's name, or a whole file name: Lordbound.esp, light plugins too),
// name (character), place, file, level (= < > <= >= or a..b), date (the save file's time: a day, a..b, < before,
// > after), missing (how many of the save's plugins the current load order lacks), game, about (a topic). AND, OR, NOT
// (also && || !) and parentheses; two terms side by side are joined by AND; "quotes" keep spaces in a value.
//
// Plain English is read into the same tree: "include mods about combat not lighting", "castle mods", "between Dec 1 and
// Dec 28", "missing mods", "level over 30", "saved today", "last 7 days".
//
// Text with none of that (no field, no operator, no keyword) is searched as before: the whole text, as typed, in the
// character's name, the place and the file name.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ess::sfilter
{
	enum class Field
	{
		kText,  // name, place and file name together (a bare word)
		kMod,
		kName,
		kPlace,
		kFile,
		kLevel,
		kDate,
		kMissing,
		kGame,
		kAbout
	};
	const char* FieldName(Field a_f);  // "mod", "name", ... ("" for kText)

	enum class Op
	{
		kContains,  // ':' on text fields (mod: a whole plugin file name is matched exactly)
		kEq,        // '=' (text: the whole value; numbers and days: equal / within the day or month)
		kLt,
		kGt,
		kLe,
		kGe,
		kRange      // a..b (numbers or days, both ends included; an open end is min / max)
	};

	struct Node
	{
		enum class Kind
		{
			kAnd,
			kOr,
			kNot,
			kTerm
		} kind = Kind::kTerm;
		std::vector<Node> kids;
		Field             field = Field::kText;
		Op                op = Op::kContains;
		std::string       text;          // text fields: the value as typed; about: the topic id
		double            a = 0, b = 0;  // level / missing
		std::int64_t      dayA = 0, dayB = 0;  // date: the first and last day (DayNumber) the value covers
	};

	enum class Error
	{
		kNone,
		kUnbalanced,    // ( without ), or ) without (
		kMissingValue,  // "mod:" with nothing after it; NOT / AND / OR with nothing after it
		kUnknownField,  // detail: the word before ':'
		kUnknownTopic,  // detail: the word
		kBadNumber,     // detail: the value
		kBadDate,       // detail: the value
		kBadOperator,   // detail: the field (e.g. name>3)
		kDangling       // AND / OR with nothing before it
	};

	struct Parsed
	{
		bool        empty = true;      // nothing typed: everything is shown
		bool        ok = true;         // false: error (the filter then hides nothing)
		bool        plainText = false; // the old search: root is one kText term with the whole text
		Error       error = Error::kNone;
		std::string detail;
		Node        root;
		bool        usesPlugins = false, usesMissing = false, usesTopics = false;
		std::string canonical;  // the tree written back in field syntax ("understood as")
	};

	// a_today: today's DayNumber (for "today", "yesterday", "last 7 days" and dates without a year)
	Parsed Parse(const std::string& a_text, std::int64_t a_today);

	struct Facts
	{
		std::string                     name, place, file, game;  // game: "Skyrim Special Edition", "Fallout 4", ...
		std::uint32_t                   level = 0;
		std::int64_t                    day = 0;              // the save file's local day (DayNumber)
		const std::vector<std::string>* plugins = nullptr;    // lowercase, every list (full, light, medium); null: not read yet
		int                             missing = -1;         // -1: not known (no load order, or plugins not read yet)
		std::function<bool(const std::string& a_pluginLower, const std::string& a_topic)> hasTopic;
	};
	// A term whose facts are not known yet (plugins not read, missing unknown) is false, so NOT of it is true.
	bool Eval(const Node& a_node, const Facts& a_facts);

	std::string ToText(const Node& a_node);  // field syntax, AND binding tighter than OR

	// days since 1970-01-01 of a civil date, and back
	std::int64_t DayNumber(int a_y, unsigned a_m, unsigned a_d);
	void         CivilDate(std::int64_t a_day, int& a_y, unsigned& a_m, unsigned& a_d);
	std::int64_t LocalDay(std::int64_t a_unix);  // the local day of a Unix time
	std::string  DayText(std::int64_t a_day);    // "2026-12-28"
	// a date as the filter reads it ("2026-12-01", "2026-12", "2026", "Dec 1", "1 December 2026", "today"): the days it
	// covers. False if it is not a date.
	bool ParseDate(const std::string& a_text, std::int64_t a_today, std::int64_t& a_from, std::int64_t& a_to);
}
