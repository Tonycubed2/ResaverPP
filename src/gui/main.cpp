// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#ifdef _WIN32
#	include <windows.h>
#	include <shellapi.h>
#	include <objbase.h>
#	include <timeapi.h>
#endif

#include "TextCopy.h"
#include "Ui.h"
#include "App.h"
#include "Fonts.h"
#include "Watchdog.h"
#include "Shutdown.h"
#include "core/Lang.h"
#include "core/Text.h"

#include <thread>

#include <chrono>

#include <atomic>
#include <mutex>
#include "Platform.h"
#include "Theme.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include <GLFW/glfw3.h>
#ifdef _WIN32
#	define GLFW_EXPOSE_NATIVE_WIN32
#	include <GLFW/glfw3native.h>
#endif

#include <algorithm>
#include <cmath>
#include <iterator>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifdef _WIN32
static FILE* _wfopen_compat(const std::filesystem::path& p, const char*) { return _wfopen(p.c_str(), L"ab"); }
#else
static FILE* _wfopen_compat(const std::filesystem::path& p, const char* m) { return std::fopen(p.c_str(), m); }
#endif

namespace
{
#ifdef _WIN32
	// The window's title bar follows the theme: dark mode for the grey and dark themes, and on Windows 11 the
	// title bar takes the colour of the menu bar below it, so the window looks like one piece.
	void MatchTitleBar(GLFWwindow* a_window)
	{
		using SetAttr = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
		static const auto set = []() -> SetAttr {
			HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
			return dwm ? reinterpret_cast<SetAttr>(reinterpret_cast<void*>(GetProcAddress(dwm, "DwmSetWindowAttribute"))) : nullptr;
		}();
		HWND hwnd = glfwGetWin32Window(a_window);
		if (!set || !hwnd) {
			return;
		}
		const BOOL dark = theme::IsLight() ? FALSE : TRUE;
		// 20: DWMWA_USE_IMMERSIVE_DARK_MODE (Windows 10 20H1 and later); 19 on earlier Windows 10 builds
		if (FAILED(set(hwnd, 20, &dark, sizeof(dark)))) {
			set(hwnd, 19, &dark, sizeof(dark));
		}
		auto ref = [](const ImVec4& c) {
			auto b = [](float v) { return static_cast<DWORD>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
			return static_cast<COLORREF>(b(c.x) | (b(c.y) << 8) | (b(c.z) << 16));
		};
		const auto& col = ImGui::GetStyle().Colors;
		const COLORREF caption = ref(col[ImGuiCol_MenuBarBg]), text = ref(col[ImGuiCol_Text]), border = ref(col[ImGuiCol_Border]);
		set(hwnd, 35, &caption, sizeof(caption));  // DWMWA_CAPTION_COLOR (Windows 11; ignored before)
		set(hwnd, 36, &text, sizeof(text));        // DWMWA_TEXT_COLOR
		set(hwnd, 34, &border, sizeof(border));    // DWMWA_BORDER_COLOR
	}
#endif

	// ---- start-up log: ReSaverPP-startup.log next to the exe (else in %TEMP%) -------------------------
	// A window that opens and closes at once says nothing: this file says how far the start got, what
	// OpenGL the PC has, and where it crashed. Overwritten at every start.
	std::filesystem::path g_logPath;
	std::string           g_step = "starting";
	std::mutex            g_logMutex;  // (background work writes to the log too)

	void Log(const std::string& a_line)
	{
		if (g_logPath.empty()) {
			return;
		}
		std::lock_guard l(g_logMutex);
		if (FILE* f = _wfopen_compat(g_logPath, "ab")) {
			std::fprintf(f, "%s\r\n", a_line.c_str());
			std::fclose(f);
		}
	}

	void Step(const std::string& a_step)
	{
		g_step = a_step;
		Log("step: " + a_step);
	}

	// ---- freeze detector (Watchdog.h) ------------------------------------------------------------
	std::atomic<const char*>   g_section{ "starting" };
	std::atomic<std::uint64_t> g_frames{ 0 };
	std::chrono::steady_clock::time_point g_sectionStart = std::chrono::steady_clock::now();  // UI thread only
	// the named steps inside the section (watchdog::Step), innermost last
	constexpr int              kMaxSteps = 8;
	std::atomic<const char*>   g_steps[kMaxSteps]{};
	std::atomic<int>           g_stepDepth{ 0 };
	std::atomic<const char*>   g_alive{ nullptr };
	std::thread::id            g_uiThread = std::this_thread::get_id();  // (static init runs on the main thread)  // set while the loop runs without drawing (minimized)
	const bool                 g_timing = std::getenv("RESAVERPP_TIMING") != nullptr;
	// RESAVERPP_TIMING=mark: each step also looks up a made-up file "/resaverpp-step/<begin|end>/<step>", so a system call
	// trace (strace, also under Wine) shows where each step starts and ends, and which file calls each one makes
	const bool                 g_marks = g_timing && std::string(std::getenv("RESAVERPP_TIMING")) == "mark";
	void Mark(const char* a_what, const char* a_name)
	{
		std::error_code ec;
		(void)std::filesystem::exists(std::filesystem::path(std::string("/resaverpp-step/") + a_what + "/" + a_name), ec);
	}

	// "pollScan > checkMissingPlugins > the installed plugins' files"
	std::string WherePath(int a_depth)
	{
		std::string s = g_section.load();
		for (int i = 0; i < std::min(a_depth, kMaxSteps); ++i) {
			if (const char* n = g_steps[i].load()) {
				s += std::string(" > ") + n;
			}
		}
		return s;
	}

	void StartWatchdog()
	{
		std::thread([] {
			std::uint64_t last = g_frames.load();
			auto          since = std::chrono::steady_clock::now();
			int           reported = 0;  // seconds of this stall already written
			for (;;) {
				std::this_thread::sleep_for(std::chrono::seconds(1));
				const auto now = std::chrono::steady_clock::now();
				const auto f = g_frames.load();
				if (f != last) {
					if (reported) {
						const auto secs = std::chrono::duration_cast<std::chrono::seconds>(now - since).count();
						Log("responding again after " + std::to_string(secs) + " s");
					}
					last = f;
					since = now;
					reported = 0;
					continue;
				}
				const int secs = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(now - since).count());
				const int next = reported == 0 ? 5 : reported < 15 ? 15 : reported < 30 ? 30 : reported + 60;
				if (secs < next) {
					continue;
				}
				reported = secs;
				char b[1024];
				std::snprintf(b, sizeof(b),
					"NOT RESPONDING for %d s, in: %s; mods scan %zu of %zu; plugin names %s; opening a save in the background: %s; crash-on-load check %zu of %zu (0 of 0: not running)", secs,
					WherePath(g_stepDepth.load()).c_str(), watchdog::g_scanDone.load(), watchdog::g_scanTotal.load(),
					watchdog::g_namesLoading.load() ? "being read" : "not being read", watchdog::g_opening.load() ? "yes" : "no", watchdog::g_pathDone.load(),
					watchdog::g_pathTotal.load());
				Log(b);
			}
		}).detach();
	}
}

namespace watchdog
{
	void Log(const std::string& a_line) { ::Log(a_line); }

	void Section(const char* a_name)
	{
		const auto now = std::chrono::steady_clock::now();
		const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - g_sectionStart).count();
		if (ms > 1000) {
			Log(std::string("slow: ") + g_section.load() + " took " + std::to_string(ms) + " ms");
		}
		g_sectionStart = now;
		g_section = a_name;
		g_stepDepth = 0;
	}

	void FrameDone()
	{
		Section("between frames");
		++g_frames;
		if (g_alive.exchange(nullptr)) {
			Log("window shown again");
		}
	}

	void Alive(const char* a_name)
	{
		// the window is minimized: the loop sleeps and draws nothing, which is not a freeze
		if (!g_alive.exchange(a_name)) {
			Log(std::string("window ") + a_name);
		}
		g_section = a_name;
		g_sectionStart = std::chrono::steady_clock::now();
		++g_frames;
	}

	Step::Step(const char* a_name) :
		_t0(std::chrono::steady_clock::now()),
		_depth(std::this_thread::get_id() == g_uiThread ? g_stepDepth.load() : -1)
	{
		if (_depth < 0) {
			return;  // (the same code run by a worker thread: the steps are the window's)
		}
		if (_depth < kMaxSteps) {
			g_steps[_depth] = a_name;
		}
		g_stepDepth = _depth + 1;
		if (g_marks) {
			Mark("begin", a_name);
		}
	}

	Step::~Step()
	{
		if (_depth < 0) {
			return;
		}
		const auto ms = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - _t0).count() / 1000.0;
		if (ms > 500.0 || (g_timing && ms >= 1.0)) {
			char b[64];
			std::snprintf(b, sizeof(b), " took %.0f ms", ms);
			Log("slow: " + WherePath(_depth + 1) + b);
		}
		if (g_marks && _depth < kMaxSteps) {
			Mark("end", g_steps[_depth].load());
		}
		g_stepDepth = _depth;
	}

	Timed::Timed(std::string a_name) :
		_name(std::move(a_name)),
		_t0(std::chrono::steady_clock::now())
	{}

	Timed::~Timed()
	{
		const auto ms = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - _t0).count() / 1000.0;
		if (ms > 1000.0 || (g_timing && ms >= 1.0)) {
			char b[64];
			std::snprintf(b, sizeof(b), " took %.0f ms", ms);
			Log("slow (background): " + _name + b);
		}
	}
}

namespace
{

	void OpenLog()
	{
#ifdef _WIN32
		wchar_t exe[MAX_PATH * 4] = L"";
		GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
		std::vector<std::filesystem::path> where{ std::filesystem::path(exe).parent_path() / "ReSaverPP-startup.log" };
		wchar_t tmp[MAX_PATH + 1] = L"";
		if (GetTempPathW(MAX_PATH, tmp)) {
			where.push_back(std::filesystem::path(tmp) / "ReSaverPP-startup.log");
		}
		for (const auto& w : where) {
			// the last run's log is kept as ReSaverPP-startup.previous.log: a user who restarted before sending it
			// still has it
			{
				std::error_code ec;
				if (std::filesystem::exists(w, ec)) {
					auto prev = w;
					prev.replace_filename("ReSaverPP-startup.previous.log");
					std::filesystem::copy_file(w, prev, std::filesystem::copy_options::overwrite_existing, ec);
				}
			}
			if (FILE* f = _wfopen(w.c_str(), L"wb")) {
				std::fclose(f);
				g_logPath = w;
				break;
			}
		}
		OSVERSIONINFOW vi{};  // the build number is enough to tell Windows 10 from 11
		vi.dwOSVersionInfoSize = sizeof(vi);
		using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
		if (auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"))) {
			fn(&vi);
		}
		// Windows 11 still reports 10.0: build 22000 and later is Windows 11
		const std::string ver = std::to_string(vi.dwMajorVersion) + "." + std::to_string(vi.dwMinorVersion) + " build " + std::to_string(vi.dwBuildNumber);
		const std::string winName = (vi.dwMajorVersion == 10 && vi.dwBuildNumber >= 22000) ? "Windows 11 (" + ver + ")" : "Windows " + ver;
		Log(std::string("ReSaver++ ") + RESAVERPP_VERSION + " starting; " + winName + "; exe " + platform::ToUtf8(std::filesystem::path(exe)));
#else
		// (tests on Linux: RESAVERPP_STARTUP_LOG=<file> writes the same log)
		if (const char* p = std::getenv("RESAVERPP_STARTUP_LOG")) {
			if (FILE* f = std::fopen(p, "wb")) {
				std::fclose(f);
				g_logPath = p;
			}
			Log(std::string("ReSaver++ ") + RESAVERPP_VERSION + " starting (Linux)");
		}
#endif
	}

#ifdef _WIN32
	void Fatal(const std::string& a_text)
	{
		Log("FATAL: " + a_text);
		const auto msg = a_text + "\n\nDetails are in " + (g_logPath.empty() ? std::string("(no log could be written)") : platform::ToUtf8(g_logPath)) +
						 ".\nPlease send that file with your report.";
		MessageBoxW(nullptr, std::filesystem::path(platform::FromUtf8(msg)).wstring().c_str(), L"ReSaver++ could not start", MB_OK | MB_ICONERROR);
	}

	LONG WINAPI OnCrash(EXCEPTION_POINTERS* a_ex)
	{
		const auto* rec = a_ex ? a_ex->ExceptionRecord : nullptr;
		const auto  addr = rec ? reinterpret_cast<std::uintptr_t>(rec->ExceptionAddress) : 0;
		std::string where = "?";
		HMODULE     mod = nullptr;
		if (addr && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(addr), &mod)) {
			wchar_t name[MAX_PATH] = L"";
			GetModuleFileNameW(mod, name, MAX_PATH);
			char off[32];
			std::snprintf(off, sizeof(off), "+%llX", static_cast<unsigned long long>(addr - reinterpret_cast<std::uintptr_t>(mod)));
			where = platform::ToUtf8(std::filesystem::path(name).filename()) + off;
		}
		char code[16];
		std::snprintf(code, sizeof(code), "%08lX", rec ? rec->ExceptionCode : 0ul);
		if (closing::Started()) {  // the window is gone: no message box that keeps the process (and Mod Organizer) waiting
			closing::End("crashed (exception " + std::string(code) + " in " + where + ")");
		}
		Fatal("ReSaver++ crashed while " + g_step + " (exception " + code + " in " + where + ").");
		return EXCEPTION_EXECUTE_HANDLER;
	}
#endif

	App*                     g_app = nullptr;
	std::vector<std::string> g_dropped;

	void OnDrop(GLFWwindow*, int count, const char** paths)
	{
		for (int i = 0; i < count; ++i) {
			g_dropped.emplace_back(paths[i]);
		}
	}

	// (131) the style as made for 100 % / 17 px: every size of it is scaled from this one (ScaleAllSizes rounds, so
	// scaling the scaled style again would drift)
	ImGuiStyle g_baseStyle;

	// (131) the interface scale (Windows display scaling x the chosen text size / 17), between frames only: the style's
	// sizes, ui::S for the sizes the code gives in pixels, and - when it changed while running - the open windows
	// and the tables' column widths, so they grow or shrink with the text
	void ApplyUiScale(float a_scale)
	{
		const float old = ui::g_scale;
		ui::g_scale = a_scale;
		ImGuiStyle& s = ImGui::GetStyle();
		ImGuiStyle  n = g_baseStyle;
		n.ScaleAllSizes(a_scale);
		std::copy(std::begin(s.Colors), std::end(s.Colors), std::begin(n.Colors));  // (the theme's colours stay)
		n.HoverDelayNormal = s.HoverDelayNormal;                                      // (the hover tips' delay, Tips.cpp)
		n.HoverDelayShort = s.HoverDelayShort;
		s = n;
		const float r = old > 0 ? a_scale / old : 1.0f;
		if (std::abs(r - 1.0f) < 0.001f || !GImGui) {
			return;
		}
		ImGuiContext& g = *GImGui;
		// tables take their column widths again (TableSetupColumn's widths are only read when a table starts)
		for (int i = 0; i < g.Tables.GetMapSize(); ++i) {
			if (ImGuiTable* tb = g.Tables.TryGetMapData(i)) {
				tb->IsResetAllRequest = true;
			}
		}
		// the tool windows the player can size: the same share of the text as before, kept inside the window
		const ImGuiViewport* vp = ImGui::GetMainViewport();
		for (ImGuiWindow* w : g.Windows) {
			if (w->Flags & (ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_Popup | ImGuiWindowFlags_AlwaysAutoResize |
							   ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) {
				continue;
			}
			const ImVec2 size(std::min(w->SizeFull.x * r, vp->WorkSize.x), std::min(w->SizeFull.y * r, vp->WorkSize.y));
			const ImVec2 pos(std::clamp(w->Pos.x, vp->WorkPos.x, vp->WorkPos.x + vp->WorkSize.x - size.x),
				std::clamp(w->Pos.y, vp->WorkPos.y, vp->WorkPos.y + vp->WorkSize.y - size.y));
			ImGui::SetWindowSize(w, size, ImGuiCond_Always);
			ImGui::SetWindowPos(w, pos, ImGuiCond_Always);
		}
	}

	void Style()
	{
		theme::Apply(theme::Kind::kLight);  // the default; the saved theme is applied with the settings
		ImGuiStyle& s = ImGui::GetStyle();
		s.WindowRounding = 4;
		s.FrameRounding = 3;
		s.ChildRounding = 3;
		s.GrabRounding = 3;
		s.FramePadding = ImVec2(8, 4);
		s.ItemSpacing = ImVec2(8, 5);
	}
}

int RunApp(int argc, char** argv)
{
#ifdef _WIN32
	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // for the folder picker
	// Version 12: no Windows error boxes for DLLs that only *might* be loaded. GLFW probes for gamepad DLLs at
	// start-up (xinput1_4.dll first). On Windows 7 a xinput1_4.dll copied from Windows 10 (games and controller
	// tools install one) can't load there - "GetTickCount could not be located in api-ms-win-core-sysinfo-l1-2-1.dll".
	// GLFW just falls back to xinput1_3, but Windows showed that message box first. ReSaver++ doesn't use gamepads.
	SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
	OpenLog();
	SetUnhandledExceptionFilter(OnCrash);
#else
	OpenLog();
#endif
	static std::string glfwError;
	glfwSetErrorCallback([](int a_code, const char* a_text) {
		glfwError = std::to_string(a_code) + ": " + (a_text ? a_text : "");
		Log("GLFW error " + glfwError);
	});
	Step("starting the window system");
	if (!glfwInit()) {
		std::fputs("failed to initialise GLFW\n", stderr);
#ifdef _WIN32
		Fatal("The window system could not start (GLFW " + glfwError + ").");
#endif
		return 1;
	}
	Step("creating the window (OpenGL 3.0)");
	glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
	GLFWwindow* window = glfwCreateWindow(1600, 950, "ReSaver++", nullptr, nullptr);
	if (!window) {
		std::fputs("failed to create a window (OpenGL 3.0 required)\n", stderr);
#ifdef _WIN32
		Fatal("The window could not be made: ReSaver++ needs OpenGL 3.0 from the graphics driver (" + glfwError +
			  ").\n\nUpdate the graphics driver (from NVIDIA / AMD / Intel, not Windows Update). On a laptop with two graphics "
			  "chips, set ReSaver++ to use the high-performance one. Remote Desktop and some virtual machines have no OpenGL 3.");
#endif
		glfwTerminate();
		return 1;
	}
	glfwMakeContextCurrent(window);
	{
		auto str = [](GLenum a_what) {
			const auto* t = glGetString(a_what);
			return t ? std::string(reinterpret_cast<const char*>(t)) : std::string("?");
		};
		Log("OpenGL " + str(GL_VERSION) + "; " + str(GL_RENDERER) + " (" + str(GL_VENDOR) + ")");
	}
	glfwSwapInterval(1);
#ifdef _WIN32
	timeBeginPeriod(1);  // 1 ms timer resolution, so the frame cap below waits ~16 ms, not 31
#endif
	glfwSetDropCallback(window, OnDrop);

	float xs = 1, ys = 1;
	glfwGetWindowContentScale(window, &xs, &ys);

	Step("loading fonts and drawing set-up");
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	textcopy::Install();  // right-click or Ctrl+C copies the text under the mouse
	ImGui::GetIO().IniFilename = nullptr;
	Style();
	g_baseStyle = ImGui::GetStyle();  // (131) scaled with the fonts below
	ImGui_ImplGlfw_InitForOpenGL(window, true);
	ImGui_ImplOpenGL3_Init("#version 130");

	Step("reading the settings and starting ReSaver++");
	App app;
	g_app = &app;
	// fonts after the settings: the interface language and the text code page choose the font for Chinese characters
	std::string fontLanguage = i18n::Current();
	fonts::SetPreference(fontLanguage, ess::text::EffectiveCodePage(), ess::text::GameLanguage());
	fonts::Want(i18n::AllTranslations());
	app.loadFontSettings();  // (131) the text size and font from resaverpp.ini, so the first frame has them
	{
		GLint maxTexture = 0;
		glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexture);
		fonts::Init(xs, maxTexture);
		Log("fonts: " + fonts::Status() + " (largest texture the driver takes: " + std::to_string(maxTexture) + ")");
	}
	ApplyUiScale(fonts::UiScale());
	app.monoFont = fonts::Mono();
	app.titleFont = fonts::Title();
	app.uploadTexture = [](const std::uint8_t* px, int w, int h) -> std::uint64_t {
		GLuint tex = 0;
		glGenTextures(1, &tex);
		glBindTexture(GL_TEXTURE_2D, tex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
		return tex;
	};
	app.startupLog = [](const std::string& a_line) { Log(a_line); };
	app.freeTexture = [](std::uint64_t t) {
		GLuint tex = static_cast<GLuint>(t);
		glDeleteTextures(1, &tex);
	};

	std::error_code argEc;
	if (argc > 1 && std::filesystem::is_regular_file(platform::FromUtf8(argv[1]), argEc)) {
		Step("opening " + std::string(argv[1]));
		app.openAny(platform::FromUtf8(argv[1]));
	} else if (!std::getenv("RESAVERPP_SCREENSHOT")) {
		// no file given (a launcher may pass something that is not a file, e.g. a Wine/Proton script): the newest save
		if (argc > 1) {
			Log(std::string("argument is not a file, ignored: ") + argv[1]);
		}
		Step("opening the newest save");
		app.openNewestAtStart();
	}
	Step("drawing the first frames");
	StartWatchdog();
	int drawn = 0;
	if (const char* e = std::getenv("RESAVERPP_TEST_EDITPROP")) {
		app.testEditProperty(e);
	}
	if (const char* e = std::getenv("RESAVERPP_TEST_SCRIPTPROP")) {  // "Script:Property": as clicking it in the script window's outline
		const std::string t = e;
		app.testScriptProperty(t.substr(0, t.find(':')), t.substr(t.find(':') + 1));
	}
	if (const char* e = std::getenv("RESAVERPP_TEST_SELECTPROP")) {
		app.testEditProperty(e, false);
	}
	if (std::getenv("RESAVERPP_TEST_ARCHIVE")) {
		app.testShowArchive();
	}
	if (std::getenv("RESAVERPP_TEST_SETTINGS")) {  // (131) the Settings window
		app.testOpen("settings");
	}
	if (const char* gview = std::getenv("RESAVERPP_TEST_GALLERY")) {
		app.testOpen(std::string(gview) == "list" ? "gallerylist" : "gallery");
	}
	if (std::getenv("RESAVERPP_TEST_LIVEGAME")) {
		app.testOpen("livegame");
	}
	if (std::getenv("RESAVERPP_TEST_COLLECT")) {
		app.testOpen("collect");
	}
	if (const char* b = std::getenv("RESAVERPP_TEST_BSA")) {
		app.testOpen(std::string("bsa:") + b);
	}
	if (std::getenv("RESAVERPP_TEST_LOGS")) {
		app.testOpen("skyrimlogs");
	}
	if (const char* e = std::getenv("RESAVERPP_TEST_AI")) {  // opens the AI chat and sends this text
		app.testOpen(std::string("ai:") + e);
	}
	if (const char* sc = std::getenv("RESAVERPP_TEST_SHORTCUT")) {  // a tool, by its number in App::Sc
		app.testShortcut(std::atoi(sc));
	}
	if (const char* lt = std::getenv("RESAVERPP_TEST_LOTREE")) {  // "0" / "1" (Needs / Needed by), RESAVERPP_TEST_FILTER: the search
		app.testMasterTree(std::atoi(lt), std::getenv("RESAVERPP_TEST_FILTER"));
	}
	if (const char* lf = std::getenv("RESAVERPP_TEST_LOFIX")) {  // "ask": Fix the order's confirmation; "write": and its button
		app.testFixLoadOrder(std::string(lf) == "write");
	}
	if (const char* tp = std::getenv("RESAVERPP_TEST_TPOLD")) {  // Fallout 4 Transplant: the old save to compare with the open one
		const std::string t(tp);
		app.testOpen((t.size() > 4 && t.substr(t.size() - 4) == ".sfs" ? std::string("transplantsf:") : std::string("transplantf4:")) + t);
	}
	if (const char* t = std::getenv("RESAVERPP_TEST_CAT")) {
		app.testSelect(std::atoi(t), std::getenv("RESAVERPP_TEST_FILTER"), std::getenv("RESAVERPP_TEST_ANALYSIS") != nullptr);
		if (const char* rm = std::getenv("RESAVERPP_TEST_REMOVE")) {
			app.testRemove(rm);
		}
		if (const char* w = std::getenv("RESAVERPP_TEST_OPEN")) {
			app.testOpen(w);
		}
		if (std::getenv("RESAVERPP_TEST_COMPILE")) {
			app.testOpen("compile");
		}
		if (std::getenv("RESAVERPP_TEST_ROWVIEW")) {
			app.testOpen("rowview");
		}
	}

	// from now on a save opens on a worker thread (the window keeps drawing; the test hooks above wanted it read already)
	app.setAsyncOpen(std::getenv("RESAVERPP_SYNC_OPEN") == nullptr);

	// optional: RESAVERPP_SCREENSHOT=<file.ppm> renders a few frames, saves the window and exits (used for testing)
	const char* shotPath = std::getenv("RESAVERPP_SCREENSHOT");
	int         frame = 0;
	const double shotDelay = std::getenv("RESAVERPP_SHOT_DELAY") ? std::atof(std::getenv("RESAVERPP_SHOT_DELAY")) : 0.0;

#ifdef _WIN32
	int titleTheme = -1;  // the theme the title bar was last matched to
#endif
	while (!app.wantsQuit()) {
		// (each part between two frames is named: a freeze report then says which one; moving or resizing the
		// window with the mouse keeps Windows inside "window messages" until the button is let go)
		watchdog::Section("window messages (glfwPollEvents)");
		glfwPollEvents();
#ifdef _WIN32
		if (static_cast<int>(theme::Current()) != titleTheme) {
			watchdog::Section("title bar colours (DwmSetWindowAttribute)");
			titleTheme = static_cast<int>(theme::Current());
			MatchTitleBar(window);
		}
#endif
		if (glfwWindowShouldClose(window)) {
			glfwSetWindowShouldClose(window, GLFW_FALSE);
			app.requestQuit();
		}
		if (!g_dropped.empty()) {
			watchdog::Section("opening a file dropped on the window");
			app.openAny(platform::FromUtf8(g_dropped.back()));
			g_dropped.clear();
		}
		if (glfwGetWindowAttrib(window, GLFW_ICONIFIED)) {
			watchdog::Alive("minimized (not drawing)");
			ImGui_ImplGlfw_Sleep(50);
			continue;
		}

		// characters the last frames had no glyph for (Chinese, Japanese, Korean, Thai): into the font atlas now
		watchdog::Section("fonts (characters drawn for the first time)");
		if (i18n::Current() != fontLanguage) {
			fontLanguage = i18n::Current();
			fonts::Want(i18n::AllTranslations());
		}
		fonts::SetPreference(fontLanguage, ess::text::EffectiveCodePage(), ess::text::GameLanguage());
		if (fonts::Rebuild()) {
			ImGui_ImplOpenGL3_DestroyFontsTexture();  // (made again from the new atlas by ImGui_ImplOpenGL3_NewFrame)
			app.monoFont = fonts::Mono();
			app.titleFont = fonts::Title();
			if (fonts::UiScale() != ui::g_scale) {  // (131) Options > Text size changed
				ApplyUiScale(fonts::UiScale());
			}
			static int logged = 0;
			if (++logged <= 20) {
				Log("fonts: " + fonts::Status());
			}
		}

		watchdog::Section("new frame (ImGui / GLFW)");
		ImGui_ImplOpenGL3_NewFrame();
		ImGui_ImplGlfw_NewFrame();
		ImGui::NewFrame();
		// an error while drawing (a file name the system cannot convert, a damaged file...) is reported in
		// the error box and the window keeps running, instead of closing
		{
			ImGuiErrorRecoveryState state;
			ImGui::ErrorRecoveryStoreState(&state);
			std::string failed;
			try {
				watchdog::Section("frame start");
				if (drawn == 90 && std::getenv("RESAVERPP_TEST_HANG")) {  // test: the freeze detector
					watchdog::Section("test hang");
					std::this_thread::sleep_for(std::chrono::seconds(std::atoi(std::getenv("RESAVERPP_TEST_HANG"))));
				}
				// test: open saves as a click in File > Open would, while the window runs ("a.ess;b.ess": the second one 5 s
				// after the first, as a player picking another save)
				if (const char* later = std::getenv("RESAVERPP_TEST_OPEN_LATER")) {
					static std::vector<std::string> list = [&] {
						std::vector<std::string> v;
						std::string               s = later;
						for (std::size_t a = 0, b; a <= s.size(); a = b + 1) {
							b = std::min(s.find(';', a), s.size());
							if (b > a) {
								v.push_back(s.substr(a, b - a));
							}
						}
						return v;
					}();
					static double nextAt = 3.0;
					static std::size_t nextIdx = 0;
					if (nextIdx < list.size() && glfwGetTime() >= nextAt) {
						watchdog::Section("test: opening a save");
						Log("test: opening " + list[nextIdx]);
						app.testOpenFromGallery(platform::FromUtf8(list[nextIdx++]));
						nextAt = glfwGetTime() + 5.0;
					}
				}
				// (131) test: the text size changed while running, as the Options slider does ("size" or "size;font file")
				if (const char* fl = std::getenv("RESAVERPP_TEST_FONT_LATER"); fl && drawn == 10) {
					const std::string s = fl;
					const auto        semi = s.find(';');
					fonts::Configure(static_cast<float>(std::atof(s.c_str())), semi == std::string::npos ? fonts::FaceFile() : s.substr(semi + 1), 0);
				}
				app.draw();
				watchdog::Section("drawing the frame (ImGui / OpenGL)");
			} catch (const std::exception& e) {
				failed = e.what();
			} catch (...) {
				failed = "unknown error";
			}
			if (!failed.empty()) {
				ImGui::ErrorRecoveryTryToRecoverState(&state);
				static std::string last;
				if (failed != last) {  // once per different error, not every frame
					last = failed;
					Log("ERROR while " + g_step + ": " + failed);
					app.reportError(tr("Something went wrong (ReSaver++ keeps running): ") + failed + tr("\n\nPlease report it with ReSaverPP-startup.log."));
				}
				// the app's own error box may be past the point that failed: say it here too
				const ImGuiViewport* vp = ImGui::GetMainViewport();
				ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + 60), ImGuiCond_Always, ImVec2(0.5f, 0));
				ImGui::SetNextWindowSize(ImVec2(std::min(ui::S(760), vp->WorkSize.x - 40), 0));
				ImGui::Begin(trId("ReSaver++ hit an error"), nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
				ImGui::TextWrapped(tr("While %s: %s"), g_step.c_str(), failed.c_str());
				ImGui::Spacing();
				ImGui::TextWrapped("%s", tr("Please report this on the mod page with the file ReSaverPP-startup.log (next to ReSaverPP.exe, or in %TEMP%)."));
				ImGui::End();
			}
		}
		textcopy::EndFrame();
		watchdog::Section("drawing the frame (ImGui / OpenGL)");
		ImGui::Render();

		int w, h;
		glfwGetFramebufferSize(window, &w, &h);
		glViewport(0, 0, w, h);
		const auto bg = theme::Clear();
		glClearColor(bg.x, bg.y, bg.z, 1);
		glClear(GL_COLOR_BUFFER_BIT);
		ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

		if (shotPath && ++frame >= 6 && glfwGetTime() >= shotDelay) {
			std::vector<unsigned char> px(static_cast<std::size_t>(w) * h * 3);
			glPixelStorei(GL_PACK_ALIGNMENT, 1);
			glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
			if (FILE* f = std::fopen(shotPath, "wb")) {
				std::fprintf(f, "P6\n%d %d\n255\n", w, h);
				for (int y = h - 1; y >= 0; --y) {
					std::fwrite(px.data() + static_cast<std::size_t>(y) * w * 3, 1, static_cast<std::size_t>(w) * 3, f);
				}
				std::fclose(f);
			}
			break;
		}
		watchdog::Section("showing the frame (glfwSwapBuffers)");
		glfwSwapBuffers(window);
		watchdog::FrameDone();
		if (++drawn == 60) {
			Step("running (60 frames drawn)");
		}

		// Frame cap of our own: some drivers ignore the swap interval (hybrid-GPU laptops, vsync forced off
		// in the NVIDIA / AMD control panel), and the window would then draw thousands of frames a second
		// and flood the desktop. 60 a second while the window has focus, 15 while it does not. Waiting for
		// events rather than sleeping, so input is taken in while waiting.
		{
			static double next = glfwGetTime();
			const double  fps = glfwGetWindowAttrib(window, GLFW_FOCUSED) ? 60.0 : 15.0;
			next += 1.0 / fps;
			double now = glfwGetTime();
			if (next < now - 0.25) {
				next = now;  // far behind (a long frame): do not try to catch up
			}
			watchdog::Section("waiting for the next frame (glfwWaitEventsTimeout)");
			while (now < next) {
				glfwWaitEventsTimeout(next - now);
				now = glfwGetTime();
			}
		}
	}

	if (std::getenv("RESAVERPP_TEST_DUMP_STATE")) {
		for (const auto& l : app.testDumpState()) {
			Log("state: " + l);
		}
	}
	closing::Begin();  // from here on the process ends, whatever is still running
#ifdef _WIN32
	timeEndPeriod(1);
#endif
	ImGui_ImplOpenGL3_Shutdown();
	ImGui_ImplGlfw_Shutdown();
	ImGui::DestroyContext();
	glfwDestroyWindow(window);
	glfwTerminate();
	Log("last status: " + app.statusLine());
	Step("closed normally");
	return 0;
}

#ifdef _WIN32
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
	int    argc = 0;
	LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
	std::vector<std::string> args;
	std::vector<char*>       argv;
	for (int i = 0; i < argc; ++i) {
		args.push_back(platform::ToUtf8(std::filesystem::path(wargv[i])));
	}
	LocalFree(wargv);
	for (auto& a : args) {
		argv.push_back(a.data());
	}
	try {
		const int r = RunApp(static_cast<int>(argv.size()), argv.data());
		if (closing::Started()) {
			closing::Done();
		}
		return r;
	} catch (const std::exception& e) {
		Fatal("ReSaver++ stopped while " + g_step + ": " + e.what());
	} catch (...) {
		Fatal("ReSaver++ stopped while " + g_step + " (unknown error).");
	}
	return 1;
}
#else
int main(int argc, char** argv)
{
	return RunApp(argc, argv);
}
#endif
