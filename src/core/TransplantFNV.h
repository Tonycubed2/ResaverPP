// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Transplant for Fallout New Vegas: the same model as Fallout 4's (TransplantFO4.h, its Snapshot / Change types),
// read from New Vegas saves with the decoded change forms (FNVTools.h). Both saves are read OFFLINE.
//  - into the good save's file (kFile): level, experience (actor value 24), S.P.E.C.I.A.L. and caps, with the
//    FNVTools setters (each checks that the changed record still decodes, else nothing changes);
//  - into the running game (kGame), through ReSaverHelper for New Vegas (an NVSE plugin, helper-nv): perks (the
//    console's AddPerk, once per rank), items (AddItem: plain items, as the game makes them; weapon mods and
//    condition are not copied), quest stages (SetStage, CompleteQuest) and objectives (SetObjectiveDisplayed,
//    SetObjectiveCompleted; New Vegas has no failed objectives). The records are Fallout 4's (fo4::GameRecords).
// What is not brought over: skills (a New Vegas save does not keep the player's skill values in the records
// read here), karma, reputation and challenges.
#pragma once

#include "TransplantFO4.h"

namespace ess::transplant::fnv
{
	fo4::Snapshot FromSave(const SaveFile& a_save, const std::string& a_name);
	std::vector<fo4::Change> Diff(const fo4::Snapshot& a_good, const fo4::Snapshot& a_bad, const SaveFile& a_goodSave);
	std::string ApplyToFile(SaveFile& a_save, const fo4::Change& a_change);
	inline constexpr int kExperienceAV = 24;
}
