// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "Shutdown.h"

#include "Watchdog.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <thread>

#ifdef _WIN32
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>
#else
#	include <unistd.h>
#endif

namespace closing
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		std::atomic<bool>        g_closing{ false };
		std::atomic<const char*> g_part{ "the window" };
		// never destroyed: worker threads may still use them while the program ends
		std::mutex&  g_m = *new std::mutex;
		int          g_writes = 0, g_limited = 0;  // writes running, and those closing waits a limited time for (guarded by g_m)
		int          g_maxSeconds = 0;
		const char*  g_what = "";
		thread_local int  t_writes = 0;  // this thread's own
		thread_local bool t_ending = false;  // this thread is ending the process (a crash in there must not wait for anything)
		Clock::time_point g_since{};  // when closing began (set before g_closing is seen)

		// The end of the process, past every hook and DLL. ExitProcess is not used: inside Mod Organizer usvfs_x64.dll hooks it
		// (and TerminateProcess) and frees its hooks and its data first, while our worker threads may still be inside them
		// (usvfs: hook_ExitProcess, hook_NtTerminateProcess -> usvfsDisconnectVFS); then every DLL is told, graphics driver
		// included. Ending a job that holds only this process goes to Windows directly.
		[[noreturn]] void HardEnd()
		{
#ifdef _WIN32
			if (!t_ending) {
				t_ending = true;
				const HANDLE job = CreateJobObjectW(nullptr, nullptr);
				if (job && AssignProcessToJobObject(job, GetCurrentProcess())) {
					TerminateJobObject(job, 0);
				}
				TerminateProcess(GetCurrentProcess(), 0);  // (Windows 7 inside another job)
			}
			__fastfail(FAST_FAIL_FATAL_APP_EXIT);  // (that crashed in a hook)
#else
			::_exit(0);
#endif
		}

		// a log line that cannot hold the end up (another thread may be stuck while writing to the log)
		void LogBriefly(const std::string& a_line)
		{
			auto done = std::make_shared<std::atomic<bool>>(false);
			std::thread([done, a_line] {
				watchdog::Log(a_line);
				*done = true;
			}).detach();
			for (int i = 0; i < 100 && !*done; ++i) {
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
			}
		}

		// waits while a file is being written; a write with a limit only until that many seconds after closing began.
		// Returns with the lock held: no new write can start any more.
		std::unique_lock<std::mutex> WaitForWrites()
		{
			bool logged = false;
			for (;;) {
				std::unique_lock l(g_m);
				const bool       late = g_writes == g_limited && Clock::now() - g_since > std::chrono::seconds(g_maxSeconds);
				if (g_writes == 0 || late) {
					return l;
				}
				const std::string what = g_what;
				l.unlock();
				if (!logged) {
					logged = true;
					LogBriefly("closing: waiting until this is written: " + what);
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(20));
			}
		}
	}

	void Begin()
	{
		if (!g_closing) {
			g_since = Clock::now();
		}
		if (g_closing.exchange(true)) {
			return;
		}
		std::thread([] {
			auto idle = Clock::now();  // since when nothing is being written
			while (Clock::now() - idle < std::chrono::seconds(kLimit)) {
				std::this_thread::sleep_for(std::chrono::milliseconds(50));
				if (Writing()) {
					const auto l = WaitForWrites();
					if (g_writes == 0) {
						idle = Clock::now();
					}
				}
			}
			End("closing took more than " + std::to_string(kLimit) + " s");
		}).detach();
	}

	bool Started() { return g_closing; }

	void Part(const char* a_name) { g_part = a_name; }

	bool Writing()
	{
		std::lock_guard l(g_m);
		return g_writes > 0;
	}

	void End(const std::string& a_why)
	{
		if (t_ending) {
			HardEnd();
		}
		std::unique_lock<std::mutex> l;
		if (t_writes == 0) {  // (else this is the writing thread itself, crashed: its write cannot be finished)
			l = WaitForWrites();
		}
		LogBriefly("closing: " + a_why + ", stuck in: " + g_part.load() + "; ended without it");
		HardEnd();
	}

	void Done()
	{
#ifdef _WIN32
		auto l = WaitForWrites();
		HardEnd();
#endif
	}

	WriteGuard::WriteGuard(const char* a_what, int a_maxSeconds) :
		_what(a_what),
		_max(a_maxSeconds)
	{
		std::lock_guard l(g_m);
		++g_writes;
		++t_writes;
		if (_max) {
			++g_limited;
			g_maxSeconds = _max;
		}
		g_what = _what;
	}

	WriteGuard::~WriteGuard()
	{
		std::lock_guard l(g_m);
		--g_writes;
		--t_writes;
		if (_max) {
			--g_limited;
		}
	}
}
