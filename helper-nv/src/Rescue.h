#pragma once

// Rescue tools for a running game that is stuck, done with the game's own console commands:
//   SaveGame:        save ReSaverPP_Rescue_<date>_<time>   (SaveGame, short name "save": a new save, nothing overwritten)
//   RestoreControls: EnablePlayerControls                   (turns every player control back on)
// Holding Ctrl in the game for iRescueHoldSeconds (8) does both.
namespace Rescue
{
	std::string SaveGame();        // main thread; returns the save's name
	void        RestoreControls();  // main thread

	// both, NOT on the main thread: it waits for it. Returns one line saying what was done.
	std::string RunAll();

	// starts the thread that watches for Ctrl held down
	void StartHotkey();
}
