// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Closing the program (gui/Shutdown.cpp): a stuck thread never keeps the process, a file being written is always finished.
// Each case is a process of its own, as it ends that process.
#include "gui/Shutdown.h"
#include "gui/Watchdog.h"

#include <cstdio>
#ifndef _WIN32
#	include <chrono>
#	include <fstream>
#	include <functional>
#	include <iterator>
#	include <string>
#	include <sys/wait.h>
#	include <thread>
#	include <unistd.h>
#	include <vector>

namespace
{
	std::string g_out;  // what the case writes, and its log

	void Append(const std::string& a_text)
	{
		std::ofstream(g_out, std::ios::app) << a_text;
	}

	struct Case
	{
		const char*           name;
		std::function<void()> run;
		double                min, max;  // seconds the process may live
		std::string           expect;    // in the file afterwards
	};

	void Sleep(double a_seconds) { std::this_thread::sleep_for(std::chrono::duration<double>(a_seconds)); }

	void Write(double a_seconds, int a_max)
	{
		std::thread([=] {
			closing::WriteGuard g("the test file", a_max);
			Sleep(a_seconds);
			Append("written\n");
		}).detach();
		Sleep(0.1);
	}
}

namespace watchdog
{
	void Log(const std::string& a_line) { Append(a_line + "\n"); }
}

int main()
{
	const double limit = closing::kLimit;
	const Case   cases[] = {
        { "a stuck thread is left behind after the limit, and named", [] { closing::Begin(); closing::Part("a stuck thread"); Sleep(60); }, limit - 0.5, limit + 2,
			  "stuck in: a stuck thread" },
        { "a write longer than the limit is finished", [&] { Write(limit + 2, 0); closing::Begin(); Sleep(60); }, limit + 2, 2 * limit + 4, "written" },
        { "End waits for a write", [] { Write(2, 0); closing::Begin(); closing::End("test"); }, 1.5, 4, "written" },
        { "a write with a maximum is waited for only that long", [] { Write(60, 2); closing::Begin(); closing::End("test"); }, 1.5, 4, "ended without it" },
        { "a crash while writing ends at once", [] { closing::WriteGuard g("the test file"); closing::Begin(); closing::End("test"); }, 0, 1.5, "ended without it" },
	};
	struct Run
	{
		pid_t       pid;
		std::string file;
		double      took = -1;
	};
	std::vector<Run> runs;
	const auto       t0 = std::chrono::steady_clock::now();
	for (const auto& c : cases) {
		const std::string file = "/tmp/rs_shutdown_" + std::to_string(getpid()) + "_" + std::to_string(runs.size());
		const pid_t       p = fork();
		if (p == 0) {
			g_out = file;
			c.run();
			_exit(3);  // (must not come here)
		}
		runs.push_back({ p, file });
	}
	int failed = 0;
	for (std::size_t left = runs.size(); left; --left) {
		int         st = 0;
		const pid_t p = wait(&st);
		const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
		for (std::size_t i = 0; i < runs.size(); ++i) {
			if (runs[i].pid != p) {
				continue;
			}
			std::ifstream     f(runs[i].file);
			const std::string text((std::istreambuf_iterator<char>(f)), {});
			const bool        ok = WIFEXITED(st) && WEXITSTATUS(st) == 0 && took >= cases[i].min && took <= cases[i].max && text.find(cases[i].expect) != std::string::npos;
			std::printf("%s: %s (%.1f s)\n", ok ? "ok" : "FAILED", cases[i].name, took);
			failed += !ok;
			unlink(runs[i].file.c_str());
		}
	}
	return failed ? 1 : 0;
}
#else
int main() { return 0; }
#endif
