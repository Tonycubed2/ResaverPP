#pragma once

// Version 33: one scene of the running game in words: its phase, what it waits for (each condition, whether it is true now and
// the value it has now), what holds it up, its actors and what is wrong with them; and a way past a phase that hangs.
// Shared with the Snapshot mod (the same two files): it uses CommonLib and the two condition tables only.
//
// How the game runs a scene (SkyrimSE.exe 1.6.1170, BGSScene update 24125 / 24126, phase begin 24304, phase end 24305):
//   scene +0xB0 playing, +0xB2 held up, +0xB6 by combat, +0xB7 by dialogue, +0xB8 by somebody watching a fight, +0xBC the phase
//   (-1: waiting for its actors before the first phase). A phase begins when its start conditions are true (else it is left
//   out); it ends when its completion conditions are true or, without any, when its actions are done. Then the phase's script
//   fragment runs, and when that is done the next phase comes. Conditions are tested on the player, with the scene's quest.
//   phase +0x10 begun, +0x11 its fragment was sent to the script machine, +0x12 the fragment is done (24306 sets it).
namespace SceneLive
{
	using Fills = std::vector<std::pair<std::uint32_t, RE::NiPointer<RE::TESObjectREFR>>>;  // alias id -> who fills it
	Fills                            FillsOf(const RE::TESQuest* a_quest);
	RE::NiPointer<RE::TESObjectREFR> FillOf(const Fills& a_fills, std::uint32_t a_id);

	std::string EditorID(const RE::TESForm* a_form);  // the game's, else powerofthree's Tweaks'
	std::string Label(const RE::TESForm* a_form);     // 0001A66B EditorID "Name"
	std::string AliasName(const RE::TESQuest* a_quest, std::uint32_t a_id);
	float       Distance(RE::TESObjectREFR* a_ref);  // to the player; kFar: another interior or worldspace
	std::string DistText(RE::TESObjectREFR* a_ref);
	std::string RefName(RE::TESObjectREFR* a_ref);
	std::string Trouble(RE::TESObjectREFR* a_ref);  // dead, disabled, not loaded, in combat...: "" when nothing
	inline constexpr float kFar = 1.0e9f;

	// one line per condition: what it tests, true or NOT TRUE now, and the value it has now
	std::string Conditions(const RE::TESCondition& a_list, RE::TESQuest* a_quest, const std::string& a_pad);

	// a_full: every phase's actions; else only those of the phase it is in. Main thread; only reads.
	std::string Text(const RE::BGSScene* a_scene, const Fills& a_fills, const std::string& a_pad, bool a_full);
}
