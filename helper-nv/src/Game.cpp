#include "PCH.h"
#include "Game.h"
#include "Settings.h"

namespace Game
{
	namespace
	{
		std::uint32_t                    g_version = 0;
		nvse::NVSEConsoleInterface*      g_console = nullptr;
		std::atomic<bool>                g_inGame = false;
		std::mutex                       g_lock;
		std::deque<std::function<void()>> g_tasks;

		std::string Clean(std::string a_text)
		{
			// a console string cannot hold quotes or new lines; MessageEx reads % as a format code
			std::string o;
			for (auto c : a_text) {
				if (c == '"') {
					c = '\'';
				} else if (c == '\n' || c == '\r' || c == '\t') {
					c = ' ';
				} else if (c == '%') {
					continue;
				}
				o += c;
			}
			return o;
		}
	}

	bool Init(const nvse::NVSEInterface* a_nvse)
	{
		g_version = a_nvse->runtimeVersion;
		g_console = static_cast<nvse::NVSEConsoleInterface*>(a_nvse->QueryInterface(nvse::kInterface_Console));
		if (!g_console || !g_console->RunScriptLine) {
			spdlog::error("xNVSE's console interface is not available");
			return false;
		}
		spdlog::info("console interface version {}", g_console->version);
		return true;
	}

	std::string RuntimeName() { return "NV"; }

	std::string GameVersion()
	{
		return std::format("1.{}.{}.{}", (g_version >> 24) & 0xFF, (g_version >> 16) & 0xFF, (g_version >> 4) & 0xFFF);
	}

	void SetInGame(bool a_inGame) { g_inGame = a_inGame; }
	bool InGame() { return g_inGame; }

	void OnMainLoop()
	{
		std::deque<std::function<void()>> run;
		{
			std::scoped_lock lock(g_lock);
			run.swap(g_tasks);
		}
		for (auto& fn : run) {
			try {
				fn();
			} catch (...) {
				spdlog::error("a main thread task failed");
			}
		}
	}

	bool AddTask(std::function<void()> a_fn)
	{
		std::scoped_lock lock(g_lock);
		g_tasks.push_back(std::move(a_fn));
		return true;
	}

	bool RunOnMain(std::function<void()> a_fn, std::chrono::milliseconds a_timeout)
	{
		auto done = std::make_shared<std::promise<void>>();
		auto fut = done->get_future();
		AddTask([fn = std::move(a_fn), done]() {
			try {
				fn();
			} catch (...) {
				spdlog::error("main thread task failed");
			}
			try {
				done->set_value();
			} catch (...) {
			}
		});
		return fut.wait_for(a_timeout) == std::future_status::ready;
	}

	bool Console(const std::string& a_command)
	{
		if (!g_console) {
			spdlog::error("console: the helper did not start (see above); not run: {}", a_command);
			return false;
		}
		try {
			const bool ok = g_console->version >= 3 && g_console->RunScriptLine2 ? g_console->RunScriptLine2(a_command.c_str(), nullptr, false)
			                                                                     : g_console->RunScriptLine(a_command.c_str(), nullptr);
			spdlog::info("console{}: {}", ok ? "" : " (failed)", a_command);
			return ok;
		} catch (...) {
			spdlog::error("console: '{}' failed", a_command);
			return false;
		}
	}

	void Notify(const std::string& a_mode, const std::string& a_text)
	{
		const auto mode = (a_mode.empty() || a_mode == "ini") ? Settings::Get().notify : a_mode;
		if (mode == "none") {
			return;
		}
		// MessageEx / MessageBoxEx: NVSE's message functions (no message form needed)
		const auto cmd = std::format("{} \"{}\"", mode == "box" ? "MessageBoxEx" : "MessageEx", Clean(a_text));
		AddTask([cmd] { Console(cmd); });
	}
}
