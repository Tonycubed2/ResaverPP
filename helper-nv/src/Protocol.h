#pragma once
// ReSaverHelper <-> ReSaver++ protocol, over the local named pipe \\.\pipe\ReSaverHelper (owner-only access).
// New Vegas helper (helper-nv, an xNVSE plugin, its own versions from 1): the same pipe and line format as the
// Skyrim and Fallout 4 helpers. HELLO's game field is NV. It answers only:
//
//   HELLO                      -> OK  ReSaverHelper  <helper version>  <game version>  NV  <in game 0|1>
//   GETOPTION <name>           -> OK  <value>
//   SETOPTION <name> <value>   -> OK                       (saved to ReSaverHelper.ini)
//   NOTIFY <notify> <message>  -> OK
//   APPLY <record fields...>   -> OK 1 <the console command(s) run> | OK 0 <why not> | OK ? (still waiting for the game)
//                                 the Transplant records (Transplant.h): additem, addperk, setstage, completequest,
//                                 objective. 1 means the game ran the command, not that it did something.
//   QUEST, SETSTAGE, COMPLETE, STOP, RESET, START (version 2): Quests.h
//   SAVEGAME <notify>          -> OK  <save name>          (a new save ReSaverPP_Rescue_<date>)
//   CONTROLS <notify>          -> OK                       (EnablePlayerControls)
//   RESCUE <notify>            -> OK  <one line: what was done>   (SAVEGAME and CONTROLS; the same as holding Ctrl)
// Everything else answers ERR.
// One request per line, one reply line per request. Fields are separated by tabs; tab, newline and backslash
// inside a field are written as \t, \n and \\.
//   request: <id>\t<COMMAND>\t<arg>...          reply: <id>\tOK\t<field>...   or   <id>\tERR\t<message>
// <notify>: hud (top-left notification), box (message box), none, or ini (the helper's own setting).
#include <string>
#include <vector>

namespace proto
{
	inline constexpr const wchar_t* kPipeName = L"\\\\.\\pipe\\ReSaverHelper";
	inline constexpr int            kHelperVersion = 2;

	inline std::string Escape(const std::string& a_in)
	{
		std::string o;
		for (char c : a_in) {
			switch (c) {
			case '\\': o += "\\\\"; break;
			case '\t': o += "\\t"; break;
			case '\n': o += "\\n"; break;
			case '\r': break;
			default: o += c;
			}
		}
		return o;
	}

	inline std::vector<std::string> Split(const std::string& a_line)
	{
		std::vector<std::string> out(1);
		for (std::size_t i = 0; i < a_line.size(); ++i) {
			const char c = a_line[i];
			if (c == '\t') {
				out.emplace_back();
			} else if (c == '\\' && i + 1 < a_line.size()) {
				const char n = a_line[++i];
				out.back() += n == 't' ? '\t' : n == 'n' ? '\n' : n;
			} else if (c != '\r') {
				out.back() += c;
			}
		}
		return out;
	}

	inline std::string Join(const std::vector<std::string>& a_fields)
	{
		std::string o;
		for (std::size_t i = 0; i < a_fields.size(); ++i) {
			o += (i ? "\t" : "") + Escape(a_fields[i]);
		}
		return o;
	}
}
