// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Closing the program (v146). After the window closes, background work that only reads is told to stop and is not waited for
// longer than a moment; a file that is being written is always finished first. A watcher thread ends the program when
// closing takes longer than kLimit seconds and nothing is being written, and ReSaverPP-startup.log says which part was
// stuck: inside Mod Organizer, MO2 stays locked while this process (or a program it started) exists.
#pragma once

#include <string>

namespace closing
{
	constexpr int kLimit = 5;  // seconds

	void Begin();                    // the window is closing: starts the watcher
	bool Started();
	void Part(const char* a_name);   // what closing is busy with now (a string literal), for the log
	bool Writing();                  // a WriteGuard is alive
	// ends the process now (after a write that is still running), without waiting for any thread; a_why goes to the log
	[[noreturn]] void End(const std::string& a_why);
	// everything is stopped and written: the process ends (Windows: at once, see Shutdown.cpp; elsewhere it returns)
	void Done();

	// a file is being written on a background thread: closing waits for it
	class WriteGuard
	{
	public:
		// a_maxSeconds: how long closing waits for it at most (0: until it is done)
		explicit WriteGuard(const char* a_what, int a_maxSeconds = 0);
		~WriteGuard();
		WriteGuard(const WriteGuard&) = delete;
		WriteGuard& operator=(const WriteGuard&) = delete;

	private:
		const char* _what;
		int         _max;
	};
}
