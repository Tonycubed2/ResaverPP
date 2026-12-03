// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// --compile: headless batch Papyrus compilation (v95, asked for by tyg3rtyg3r). Runs the Creation Kit's
// PapyrusCompiler.exe (papc::Compile, the same code the Script editor uses) on every .psc given (files and/or
// folders), with the compiler, import folders, flags and options saved by the GUI's Compile settings
// (resaverpp.ini next to the program) unless the command line says otherwise. Writes the .pex files to one
// output folder and, with --json, a report of every script: ok or not, its errors and warnings with line and column.
#include "core/Json.h"
#include "core/PapyrusCompiler.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifdef _WIN32
#	define WIN32_LEAN_AND_MEAN
#	include <windows.h>
#endif

using namespace ess;
namespace fs = std::filesystem;

namespace
{
	std::string U8(const fs::path& p)
	{
		const auto s = p.u8string();
		return std::string(s.begin(), s.end());
	}

	std::string Lower(std::string s)
	{
		std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return s;
	}

	fs::path ProgramFolder(const char* a_argv0)
	{
#ifdef _WIN32
		wchar_t buf[MAX_PATH * 4]{};
		if (GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf))) > 0) {
			return fs::path(buf).parent_path();
		}
#endif
		std::error_code ec;
		auto p = fs::absolute(fs::u8path(a_argv0), ec);
		return ec ? fs::current_path() : p.parent_path();
	}

	struct Settings
	{
		std::string compiler, imports, flags = "TESV_Papyrus_Flags.flg", outDir, game;
		bool        optimize = false, anonymize = false;
	};

	Settings ReadSettings(const fs::path& a_ini)
	{
		Settings      s;
		std::ifstream f(a_ini, std::ios::binary);
		std::string   line;
		while (std::getline(f, line)) {
			if (!line.empty() && line.back() == '\r') {
				line.pop_back();
			}
			auto val = [&](const char* k) -> const char* {
				const std::size_t n = std::char_traits<char>::length(k);
				return line.compare(0, n, k) == 0 ? line.c_str() + n : nullptr;
			};
			if (auto v = val("compiler=")) {
				s.compiler = v;
			} else if (auto v2 = val("compile_imports=")) {
				// the GUI keeps the folders on one line, separated by ';'
				s.imports = v2;
			} else if (auto v3 = val("compile_flags=")) {
				if (*v3) {
					s.flags = v3;
				}
			} else if (auto v4 = val("compile_out_dir=")) {
				s.outDir = v4;
			} else if (auto v5 = val("compile_optimize=")) {
				s.optimize = std::string(v5) == "1";
			} else if (auto v6 = val("compile_anonymize=")) {
				s.anonymize = std::string(v6) == "1";
			} else if (auto v7 = val("game=")) {
				s.game = v7;
			}
		}
		return s;
	}

	std::vector<std::string> Split(const std::string& a_s)
	{
		std::vector<std::string> out;
		std::string              cur;
		for (const char c : a_s + ";") {
			if (c == ';' || c == '\n') {
				while (!cur.empty() && (cur.back() == ' ' || cur.back() == '\r')) {
					cur.pop_back();
				}
				if (!cur.empty()) {
					out.push_back(cur);
				}
				cur.clear();
			} else {
				cur += c;
			}
		}
		return out;
	}

	bool IsWarning(const papc::Message& m) { return Lower(m.text).find("warning") != std::string::npos; }
}

int CompileMain(int argc, char** argv)
{
	if (argc < 3) {
		std::fputs("usage: resaverpp-cli --compile <file.psc|folder> [more files or folders] [-o <output folder>] [--json <report.json>]\n"
				   "       [--compiler <PapyrusCompiler.exe>] [--imports <folder;folder>] [--game <game folder>] [--flags <file.flg>]\n"
				   "       [--optimize] [--no-optimize] [--anonymize] [--settings <resaverpp.ini>]\n"
				   "Compiles every .psc with the Creation Kit's Papyrus compiler. Settings not given here come from the GUI's\n"
				   "Compile settings (resaverpp.ini next to the program). Folders are searched for .psc files (not their subfolders).\n"
				   "Exit code: 0 when every script compiled, 1 when one or more failed, 2 when nothing could be compiled.\n",
			stderr);
		return 2;
	}
	std::vector<fs::path> inputs;
	fs::path              out, json, iniPath = ProgramFolder(argv[0]) / "resaverpp.ini";
	std::string           compilerArg, importsArg, gameArg, flagsArg;
	int                   optimize = -1;
	bool                  anonymize = false, anonymizeSet = false;
	for (int i = 2; i < argc; ++i) {
		const std::string a = argv[i];
		auto              next = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "%s needs a value\n", a.c_str());
                std::exit(2);
            }
            return argv[++i];
		};
		if (a == "-o" || a == "--out") {
			out = fs::u8path(next());
		} else if (a == "--json") {
			json = fs::u8path(next());
		} else if (a == "--compiler") {
			compilerArg = next();
		} else if (a == "--imports") {
			importsArg = next();
		} else if (a == "--game") {
			gameArg = next();
		} else if (a == "--flags") {
			flagsArg = next();
		} else if (a == "--optimize") {
			optimize = 1;
		} else if (a == "--no-optimize") {
			optimize = 0;
		} else if (a == "--anonymize") {
			anonymize = anonymizeSet = true;
		} else if (a == "--settings") {
			iniPath = fs::u8path(next());
		} else if (!a.empty() && a[0] == '-') {
			std::fprintf(stderr, "unknown option %s\n", a.c_str());
			return 2;
		} else {
			inputs.push_back(fs::u8path(a));
		}
	}
	const Settings s = ReadSettings(iniPath);
	std::error_code ec;
	// the compiler runs in its own folder: every path it gets must be absolute
	auto abs = [&](const fs::path& p) { return p.empty() ? p : fs::absolute(p, ec).lexically_normal(); };
	for (auto& in : inputs) {
		in = abs(in);
	}

	// the scripts
	std::vector<fs::path> scripts;
	for (const auto& in : inputs) {
		if (fs::is_directory(in, ec)) {
			for (const auto& e : fs::directory_iterator(in, fs::directory_options::skip_permission_denied, ec)) {
				if (e.is_regular_file(ec) && Lower(U8(e.path().extension())) == ".psc") {
					scripts.push_back(e.path());
				}
			}
		} else if (fs::is_regular_file(in, ec)) {
			scripts.push_back(in);
		} else {
			std::fprintf(stderr, "not found: %s\n", U8(in).c_str());
		}
	}
	std::sort(scripts.begin(), scripts.end());
	scripts.erase(std::unique(scripts.begin(), scripts.end()), scripts.end());

	// the compiler
	const fs::path game = fs::u8path(!gameArg.empty() ? gameArg : s.game);
	fs::path       compiler = fs::u8path(!compilerArg.empty() ? compilerArg : s.compiler);
	if (compiler.empty() && !game.empty()) {
		if (auto p = papc::FindCompiler(game)) {
			compiler = *p;
		}
	}
	if (out.empty() && !s.outDir.empty()) {
		out = fs::u8path(s.outDir);
	}
	out = abs(out);
	std::string problem;
	if (scripts.empty()) {
		problem = "no .psc files to compile";
	} else if (compiler.empty() || !fs::exists(compiler, ec)) {
		problem = "PapyrusCompiler.exe not found: give --compiler or --game, or set it in the GUI's Compile settings";
	} else if (out.empty()) {
		problem = "no output folder: give -o <folder> (or set a custom output folder in the GUI's Compile settings)";
	}
	if (problem.empty()) {
		fs::create_directories(out, ec);
	}

	// the import folders: the command line or the saved ones, then each script's own folder, then the game's sources
	std::vector<fs::path> baseImports;
	for (const auto& p : Split(!importsArg.empty() ? importsArg : s.imports)) {
		baseImports.push_back(abs(fs::u8path(p)));
	}
	if (!game.empty()) {
		baseImports.push_back(game / "Data" / "Source" / "Scripts");
		baseImports.push_back(game / "Data" / "Scripts" / "Source");
	}

	auto report = json::Obj();
	report.o["compiler"] = json::Str(U8(compiler));
	report.o["output"] = json::Str(U8(out));
	report.o["settings"] = json::Str(U8(iniPath));
	auto        list = json::Arr();
	std::size_t okCount = 0, failCount = 0, warnCount = 0, errCount = 0;
	if (problem.empty()) {
		for (const auto& psc : scripts) {
			papc::Request req;
			req.compiler = compiler;
			req.source = psc;
			req.output = out;
			req.flags = !flagsArg.empty() ? flagsArg : s.flags;
			req.optimize = optimize >= 0 ? optimize == 1 : s.optimize;
			req.anonymize = anonymizeSet ? anonymize : s.anonymize;
			std::vector<std::string> seen;
			auto                     add = [&](const fs::path& p) {
                const auto k = Lower(U8(p));
                if (!p.empty() && std::find(seen.begin(), seen.end(), k) == seen.end() && fs::is_directory(p, ec)) {
                    seen.push_back(k);
                    req.imports.push_back(p);
                }
			};
			add(psc.parent_path());
			for (const auto& p : baseImports) {
				add(p);
			}
			const auto r = papc::Compile(req);
			auto       item = json::Obj();
			item.o["source"] = json::Str(U8(psc));
			item.o["ok"] = json::Bool(r.ok);
			item.o["exit_code"] = json::Num(r.exitCode);
			if (r.ok) {
				item.o["pex"] = json::Str(U8(r.pex));
			}
			if (!r.error.empty()) {
				item.o["note"] = json::Str(r.error);
			}
			auto errors = json::Arr(), warnings = json::Arr();
			for (const auto& m : r.messages) {
				auto e = json::Obj();
				e.o["file"] = json::Str(m.file);
				e.o["line"] = json::Num(m.line);
				e.o["column"] = json::Num(m.column);
				e.o["text"] = json::Str(m.text);
				(IsWarning(m) ? warnings : errors).a.push_back(std::move(e));
			}
			if (!r.ok && errors.a.empty() && r.messages.empty()) {
				// no "file(line,col): message" lines: keep what the compiler printed
				auto e = json::Obj();
				std::string text = r.ran ? std::string() : r.error;
				for (const auto& l : r.output) {
					if (!l.empty()) {
						text += (text.empty() ? "" : "\n") + l;
					}
				}
				e.o["text"] = json::Str(text);
				errors.a.push_back(std::move(e));
			}
			warnCount += warnings.a.size();
			errCount += errors.a.size();
			item.o["errors"] = std::move(errors);
			item.o["warnings"] = std::move(warnings);
			(r.ok ? okCount : failCount)++;
			std::printf("%s  %s", r.ok ? "OK    " : "FAILED", U8(psc.filename()).c_str());
			for (const auto& m : r.messages) {
				std::printf("\n        %s(%d,%d): %s", U8(fs::u8path(m.file).filename()).c_str(), m.line, m.column, m.text.c_str());
			}
			if (!r.ok && r.messages.empty() && !r.error.empty()) {
				std::printf("\n        %s", r.error.c_str());
			}
			std::printf("\n");
			std::fflush(stdout);
			list.a.push_back(std::move(item));
		}
	} else {
		std::fprintf(stderr, "%s\n", problem.c_str());
		report.o["error"] = json::Str(problem);
	}
	report.o["scripts"] = std::move(list);
	auto summary = json::Obj();
	summary.o["total"] = json::Num(static_cast<double>(scripts.size()));
	summary.o["ok"] = json::Num(static_cast<double>(okCount));
	summary.o["failed"] = json::Num(static_cast<double>(failCount));
	summary.o["errors"] = json::Num(static_cast<double>(errCount));
	summary.o["warnings"] = json::Num(static_cast<double>(warnCount));
	report.o["summary"] = std::move(summary);
	if (problem.empty()) {
		std::printf("%zu compiled, %zu failed (%zu errors, %zu warnings). Output: %s\n", okCount, failCount, errCount, warnCount, U8(out).c_str());
	}
	if (!json.empty()) {
		std::ofstream f(json, std::ios::binary | std::ios::trunc);
		f << json::Write(report) << "\n";
		if (!f) {
			std::fprintf(stderr, "could not write %s\n", U8(json).c_str());
		}
	}
	return !problem.empty() ? 2 : failCount ? 1 : 0;
}
