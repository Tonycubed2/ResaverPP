#pragma once

// (2) Quest commands of the Skyrim helper's protocol, for New Vegas (FalloutNV.exe 1.4.0.525):
//   QUEST <id>                          -> OK  ""  <flags hex>  <current stage>  <running 0|1>  <completed 0|1>  ""
//   SETSTAGE <id> <stage> <notify> <m>  -> OK  <1 set | 0 not>  <running>  <completed>  <current stage>   (SetStage)
//   COMPLETE <id> <notify> <m>          -> OK  <1 completed | 0 not>          (CompleteAllObjectives, then CompleteQuest)
//   STOP <id> <notify> <m>              -> OK  <1 stopped | 0 not>  <running>  <completed>  <current stage>   (StopQuest)
//   RESET <id> <notify> <m>             -> OK  <1 | 0>  <running>  <completed>  <current stage>              (ResetQuest)
//   START <id> <notify> <m>             -> OK  <1 running | 0 not>  <running>  <completed>  <current stage>  (StartQuest)
// The quest is read from the game's form map (xNVSE GameAPI.cpp: the NiTPointerMap at 0x11C54C0, key % buckets) and its
// TESQuest fields (xNVSE GameForms.h, size 0x6C): flags +0x3C (bit 0 running: GetQuestRunning 0x455620; bit 1 completed:
// GetQuestCompleted 0x59e400), currentStage +0x60. Form type 0x47 (kFormType_TESQuest).
namespace Quests
{
	struct State
	{
		bool          found = false;
		std::uint8_t  flags = 0;
		int           stage = 0;
		bool          running = false, completed = false;
	};
	State Read(std::uint32_t a_formID);  // main thread

	// one of the commands above (a_fields: the request's fields after the id); empty when a_cmd is not one of them
	std::vector<std::string> Handle(const std::string& a_cmd, const std::vector<std::string>& a_fields);
}
