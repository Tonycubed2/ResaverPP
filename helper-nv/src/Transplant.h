#pragma once

// Transplant for Fallout New Vegas: ReSaver Plus reads the old save and the good one from their files, writes what a
// save can hold into the good save itself (level, experience, S.P.E.C.I.A.L., caps), and sends the rest here as APPLY
// records once the good save is loaded in the game. Each record kind maps to fixed console commands; the arguments
// are checked (form ids are 8 hex digits, numbers are plain decimal in range), so nothing else can be run through
// the pipe. ReSaver Plus works out the form ids from the game's load order (a save the game has just made).
// The script functions, as FalloutNV.exe 1.4.0.525's command table names them (opcode):
//
//   additem <formid> <count>     player.additem <formid> <count>     (AddItem 0x1002)
//   addperk <formid> <ranks>     player.addperk <formid>, <ranks> times (AddPerk 0x1176: each call raises the rank by one)
//   setstage <quest> <stage>     setstage <quest> <stage>            (SetStage 0x1039; New Vegas stages are 0..255)
//   completequest <quest>        completequest <quest>               (CompleteQuest 0x1071)
//   objective <quest> <index> <state 1..3>
//                                setobjectivedisplayed <quest> <index> 1  for 1 and 3 (SetObjectiveDisplayed 0x11a3), then
//                                setobjectivecompleted <quest> <index> 1  for 2 and 3 (SetObjectiveCompleted 0x11a2)
//                                (New Vegas has no SetObjectiveFailed: states 4 and 5 are refused)
//   objectiveset <quest> <index> <shown 0|1> <completed 0|1>   (2, the Quests page)
//                                setobjectivedisplayed <quest> <index> <shown>, setobjectivecompleted <quest> <index> <completed>
namespace Transplant
{
	// one APPLY record (the fields after APPLY) -> the console command(s); false and a_why if it is not valid
	bool Commands(const std::vector<std::string>& a_record, std::vector<std::string>& a_out, std::string& a_why);
}
