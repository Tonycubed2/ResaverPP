#pragma once
#include "NVSE.h"

// The running game (Fallout New Vegas 1.4.0.525 with xNVSE). Everything the helper does in the game goes through
// console commands, run with xNVSE's console interface (RunScriptLine2) on the game's main thread: the work is
// queued and run from xNVSE's MainGameLoop message, once per frame.
namespace Game
{
	// false (logged) if xNVSE's console or messaging interface is missing
	bool        Init(const nvse::NVSEInterface* a_nvse);
	std::string RuntimeName();  // "NV"
	std::string GameVersion();  // "1.4.0.525"

	void SetInGame(bool a_inGame);
	bool InGame();

	// called from the MainGameLoop message: runs the queued work
	void OnMainLoop();

	// a_fn on the game's main thread; false if it did not run within a_timeout (it still runs later)
	bool AddTask(std::function<void()> a_fn);
	bool RunOnMain(std::function<void()> a_fn, std::chrono::milliseconds a_timeout = 30s);

	// Runs one console command, as typed in the console. Main thread only. False (logged) if it could not be run.
	bool Console(const std::string& a_command);

	// "hud", "box", "none" or "ini" (= the INI's sNotify). Safe from any thread.
	void Notify(const std::string& a_mode, const std::string& a_text);
}
