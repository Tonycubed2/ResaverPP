#pragma once

// Rescue tools for a game that is running but stuck (version 12): bring every follower to the player, switch
// the player's controls back on, save the game. ReSaver++ asks for them over the pipe (GATHER, CONTROLS,
// SAVEGAME, RESCUE); holding Ctrl in the game for iRescueHoldSeconds (8) does all three without ReSaver++.
namespace Rescue
{
	// Every current follower (held by the vanilla follower quest, CurrentFollowerFaction rank 0 or more, or a
	// player teammate: the follower frameworks and DLC followers use those), alive, enabled, not a summon, not
	// a mod's helper parked in a dummy / holding cell, not listed in sGatherSkip: moved (Papyrus MoveTo) to its
	// own spot in a half circle behind the player, loaded or not. Returns their names. Main thread.
	// a_only: just these characters (picked in ReSaver Plus); nullptr: every follower not in sGatherSkip.
	std::vector<std::string> GatherFollowers(const std::vector<RE::FormID>* a_only);

	// (helper 29) "Take me to": the player moved (Papyrus MoveTo, as the console's player.moveto) next to this
	// follower, wherever she is (another cell or worldspace: the game shows a loading screen), 120 units behind her
	// so the two are never on one spot. Returns her name, or "" + a_why when not done. Main thread.
	std::string GoToFollower(RE::FormID a_id, std::string& a_why);
	// true once the player stands near that follower (same cell, within 1500, no loading screen). Main thread.
	bool PlayerArrivedAt(RE::FormID a_id);

	// "Take me to" with the group: GoToFollower, then (on its own thread, once the player has arrived after the
	// loading screen) the others brought to the player there, with a message (a_notify: "hud", "box", "none", "ini").
	// Used by ReSaver Plus (GOTO) and the F1 page. Returns her name, or "" + a_why. Main thread.
	std::string GoToWithGroup(RE::FormID a_id, const std::vector<RE::FormID>& a_others, const std::string& a_notify, std::string& a_why);

	// every follower found, one record each: runtime id * Plugin.esp:localid * name * why * where * in sGatherSkip (0/1).
	// Main thread.
	std::vector<std::string> ListFollowers();

	// "Plugin.esp:0012C4" for a form (sGatherSkip's format)
	std::string KeyOf(const RE::TESForm* a_form);

	// Game.EnablePlayerControls (the console's EnablePlayerControls): moving, fighting, menus, activating,
	// looking around, sneaking, the journal. Main thread.
	void RestoreControls();

	// Saves the game as ReSaverPP_Rescue_<date>_<time> (a new save, nothing overwritten). Returns its name.
	// Main thread.
	// (30) asks the game to save as a new save ReSaverPP_Rescue_<date>_<time> and returns that name. The game may refuse
	// right now (then it is tried again for 60 s); a_notify ("hud", "box", "none", "ini") says how "saved" / "NOT made"
	// is shown. Main thread.
	std::string SaveGame(const std::string& a_notify = "hud");
	// SKSE reports a save written (kSaveGame): confirms a pending SaveGame.
	void OnSaved(const std::string& a_name);

	// All three: the save and the controls first, then (3 seconds later, once the save is written) the
	// followers. Returns one line saying what was done. NOT on the main thread: it waits for it.
	std::string RunAll();

	// starts the thread that watches for Ctrl held down (at kDataLoaded)
	void StartHotkey();
}
