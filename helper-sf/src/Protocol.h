#pragma once
// ReSaverHelper <-> ReSaver Plus protocol, over the local named pipe \\.\pipe\ReSaverHelper (owner-only access).
// Starfield helper (helper-sf, its own version numbers from 1): the same pipe and the same line format; HELLO's game
// field is SF. It answers HELLO, GETOPTION, SETOPTION, NOTIFY, QUEST, SETSTAGE, COMPLETE, STOP, RESET, SAVEGAME,
// CONTROLS, CONTROLSRESET and RESCUE; version 2 adds APPLY (records: additem, removeitem, addperk, setstage, completequest,
// objective, moveto - Records.h), MOVETO <ref> <notify> <message> and GATHER <notify> <refs, comma separated> (each one
// put next to the player). QUEST reads the quest from the game; the others run the game's own console commands (Game.h).
// Version 4 adds FLEET (the player's ships, as the running game has them):
//   FLEET LIST                     -> OK 1 "" <PlayerShips ids> <owned-list ids> <home ship id>   (ids 8 hex, comma separated)
//   FLEET SYNC <notify>            -> SQ_PlayerShipScript.debugUpdatePlayerShips on SQ_PlayerShip (000174A2) through cqf:
//                                     every ship of the game's owned-ship list is added to PlayerShips
//   FLEET REMOVE <ship> <notify>   -> SQ_PlayerShipScript.RemovePlayerShip <ship> (what the game runs when a ship is sold);
//                                     refused (OK 0 <why>) for the home ship and a ship not in PlayerShips
//   SYNC / REMOVE reply OK <1 done | 0 refused | ? sent, not shown yet> <text> <the lists read again afterwards, as LIST>.
//   ERR when the lists cannot be read (Game.h, ReadFleet).
// Version 5: "in game" is read from the running game (Game.h, State), not from SFSE's load messages, which SFSE 0.2.21 never
// sends: versions 1 to 4 always answered "no save loaded" and refused every command but HELLO, the options and NOTIFY.
// HELLO has one more field after <in game>: menu, loading or game.
// Version 6: the game is kept running while it answers a request, also when its window is not in front (Game.h, Awake).
// Version 7: FLEET ADD <ship> <notify> -> SQ_PlayerShipScript.AddPlayerOwnedShip <ship> (what the game runs when a quest gives a
//   ship): only for a ship that is in PlayerShips and not in the game's list; refused (OK 0 <why>) otherwise. Replies as REMOVE.
// APPLY / MOVETO / GATHER reply OK 1 <commands run> (GATHER: OK <count> <commands>), OK 0 <why not>, or OK ? when the game
// was busy. Everything else answers ERR.
// One request per line, one reply line per request. Fields are separated by tabs; tab, newline and
// backslash inside a field are written as \t, \n and \\.
//
//   request: <id>\t<COMMAND>\t<arg>...          reply: <id>\tOK\t<field>...   or   <id>\tERR\t<message>
//
//   HELLO                                 -> OK  ReSaverHelper  <helper version>  <game version>  <SE|AE|VR|LE>  <in game 0|1>
//                                            (LE: the Legendary Edition helper, helper-le, from version 11)
//   QUEST <formid hex>                    -> OK  <editor id>  <flags hex>  <current stage>  <running 0|1>  <completed 0|1>  <index:state,...>
//   SETSTAGE <formid hex> <stage> <notify> <message>   -> OK <1 set, 0 refused, ? still running>  <running 0|1>  <completed 0|1>  <current stage>
//   COMPLETE <formid hex> <notify> <message>           -> OK <1 if the quest is now completed, 0 if not, ? still running>
//                                         (CompleteAllObjectives + CompleteQuest: no stage script runs; version 3)
//   STOP <formid hex> <notify> <message>  -> OK <1 stopped, 0 not, ? still stopping>  <running 0|1>  <completed 0|1>  <current stage>
//                                         (Quest.Stop: the game cleans up after the quest; version 11)
//   RESET <formid hex> <notify> <message> -> OK <1 reset, 0 not, ? still busy>  <running 0|1>  <completed 0|1>  <current stage>
//                                         (Quest.Reset: back to how it starts, as if never done; version 11)
//   REFRESH <notify>                      -> OK  <objectives to refresh>        (runs in the background, one quest at a time;
//                                            ERR while a menu is open; pauses while one is opened - version 4)
//   PROGRESS                              -> OK  <done>  <total>  <running 0|1>
//   GETOPTION <name>                      -> OK  <value>
//   SETOPTION <name> <value>              -> OK                                 (saved to ReSaverHelper.ini)
//   NOTIFY <notify> <message>             -> OK
//   SNAPSHOT                              -> OK  <file written>  <records>      (version 5: see Transplant.h)
//   APPLY <record fields...>              -> OK  1 | OK 0 <why not> | OK ?     (one snapshot record, applied to the loaded game)
//                                            Fallout 4 (version 13): OK 1 <the console command(s) run>; 1 means the game ran
//                                            the command, not that it did something (the console tells nobody). The records:
//                                              additem <formid 8 hex> <count 1..1000000>   -> player.additem <formid> <count>
//                                              addperk <formid> <ranks 1..100>             -> player.addperk <formid>, <ranks> times
//                                              setstage <quest formid> <stage 0..65535>    -> setstage <quest> <stage>
//                                              completequest <quest formid>                -> completequest <quest>
//                                            (version 14) objective <quest formid> <index 0..65535> <state 1..5>
//                                                -> setobjectivedisplayed <quest> <index> 1 (states 1, 3, 5), then
//                                                   setobjectivecompleted <quest> <index> 1 (2, 3) or setobjectivefailed (4, 5)
//                                            (version 15) the companion fixes (Transplant.h): companion <ref> <0|1> [script],
//                                                companionfollow <ref>, affinity <ref> <n> [script], clearcompanion <ref> <0|1>
//                                                -> the follower scripts' AllowCompanion / FollowerFollow / SetAffinity /
//                                                ClearCompanion (+ <ref>.setplayerteammate 0) / ClearDogmeatCompanion
//                                                through cqf and cf
//                                            The form ids are the game's (ReSaver Plus works them out from the load order).
//   RESOLVE <plugin> <local id hex>       -> OK  <runtime form id hex>
//   FOLLOWERS                             -> OK  <count>  <one field per follower: runtime id*Plugin.esp:localid*name*why*where*skip 0|1>
//                                         (version 12.2; skip: listed in sGatherSkip, so the hold-Ctrl rescue leaves it alone)
//   GATHER <notify> [<ids, comma separated>] -> OK  <followers moved>  <their names, comma separated>    (version 12)
//                                         (every follower not in sGatherSkip - or only the ids given (12.2) - moved to its own
//                                          spot in a half circle behind the player, loaded or not)
//   CONTROLS <notify>                     -> OK                          (EnablePlayerControls; version 12)
//   SAVEGAME <notify>                     -> OK  <save name>             (a new save ReSaverPP_Rescue_<date>; version 12)
//   RESCUE <notify>                       -> OK  <one line: what was done>   (SAVEGAME, CONTROLS, GATHER; version 12;
//                                            the same as holding Ctrl in the game for iRescueHoldSeconds)
// <notify>: hud (top-left notification), box (message box), none, or ini (the helper's own setting).
#include <string>
#include <vector>

namespace proto
{
	inline constexpr const wchar_t* kPipeName = L"\\\\.\\pipe\\ReSaverHelper";
	inline constexpr int            kHelperVersion = 7;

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
