// ReSaver++ - fonts, with Chinese / Japanese / Korean / Thai characters loaded when first needed (see Fonts.h)
#include "Fonts.h"

#include "Platform.h"
#include "core/Text.h"

#include "imgui.h"

// (a private copy of stb_truetype, only to read font metrics)
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "imstb_truetype.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace fonts
{
	namespace
	{
		namespace fs = std::filesystem;

		enum Group
		{
			kNone = -1,
			kHan,     // Chinese characters, kana, bopomofo, CJK punctuation, full-width forms (and other symbols)
			kHangul,  // Korean
			kThai,
			kGroups
		};

		// a character the interface font does not have that a fallback font may have
		Group GroupOf(unsigned c)
		{
			if (c >= 0x0E00 && c <= 0x0E7F) {
				return kThai;
			}
			if ((c >= 0x1100 && c <= 0x11FF) || (c >= 0x3130 && c <= 0x318F) || (c >= 0xA960 && c <= 0xA97F) || (c >= 0xAC00 && c <= 0xD7FF)) {
				return kHangul;
			}
			if (c < 0x2000 || (c >= 0xD800 && c <= 0xF8FF) || c >= 0xFFF0) {
				return kNone;  // Latin, Greek, Cyrillic... (the interface font's own), surrogates, private use, specials
			}
			return kHan;  // CJK and the symbol blocks (arrows, box drawing, circled numbers...: CJK fonts have most)
		}

		// the letters of a script proper (not the punctuation and symbol blocks, which fonts have or lack at random): only
		// these make a second font of the chain worth loading
		bool Core(unsigned c)
		{
			return (c >= 0x0E00 && c <= 0x0E7F) || (c >= 0x1100 && c <= 0x11FF) || (c >= 0x3040 && c <= 0x30FF) || (c >= 0x3130 && c <= 0x318F) ||
				   (c >= 0x3400 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0xF900 && c <= 0xFAFF);
		}

		struct Candidate
		{
			fs::path    file;
			int         fontNo = 0;  // in a .ttc collection
			std::string name;
		};

		// the preference: 'S' Simplified Chinese (also the default), 'T' Traditional Chinese, 'J' Japanese, 'K' Korean
		char        g_pref = 'S';
		bool        g_cjk = false;       // the interface, the text code page or the game is Chinese / Japanese / Korean
		std::string g_prefKey = "\x01";  // what SetPreference was last given

		std::vector<fs::path> WindowsFontDirs()
		{
			std::vector<fs::path> v;
#ifdef _WIN32
			if (const auto w = ess::text::EnvPath("WINDIR"); !w.empty()) {
				v.push_back(w / "Fonts");
			}
			v.emplace_back("C:\\Windows\\Fonts");
#endif
			return v;
		}

		// a Linux font file: as it is, and on Windows (Wine / Proton) on Wine's Z: drive
		std::vector<fs::path> UnixPaths(const char* a_path)
		{
#ifdef _WIN32
			std::string w = std::string("Z:") + a_path;
			std::replace(w.begin(), w.end(), '/', '\\');
			return { fs::path(w) };
#else
			return { fs::path(a_path) };
#endif
		}

		std::vector<Candidate> Chain(Group g)
		{
			struct W
			{
				const char* file;
				const char* name;
			};
			std::vector<W> win;
			int            noto = 2;  // NotoSansCJK-Regular.ttc: 0 JP, 1 KR, 2 SC, 3 TC, 4 HK
			switch (g) {
			case kHan:
				switch (g_pref) {
				case 'T':
					win = { { "msjh.ttc", "Microsoft JhengHei" }, { "mingliu.ttc", "MingLiU" }, { "msyh.ttc", "Microsoft YaHei" }, { "simsun.ttc", "SimSun" },
						{ "YuGothM.ttc", "Yu Gothic" }, { "meiryo.ttc", "Meiryo" }, { "msgothic.ttc", "MS Gothic" } };
					noto = 3;
					break;
				case 'J':
					win = { { "YuGothM.ttc", "Yu Gothic" }, { "meiryo.ttc", "Meiryo" }, { "msgothic.ttc", "MS Gothic" }, { "msyh.ttc", "Microsoft YaHei" },
						{ "msjh.ttc", "Microsoft JhengHei" }, { "simsun.ttc", "SimSun" } };
					noto = 0;
					break;
				case 'K':
					win = { { "malgun.ttf", "Malgun Gothic" }, { "gulim.ttc", "Gulim" }, { "msyh.ttc", "Microsoft YaHei" }, { "simsun.ttc", "SimSun" },
						{ "YuGothM.ttc", "Yu Gothic" } };
					noto = 1;
					break;
				default:
					win = { { "msyh.ttc", "Microsoft YaHei" }, { "simsun.ttc", "SimSun" }, { "msjh.ttc", "Microsoft JhengHei" }, { "YuGothM.ttc", "Yu Gothic" },
						{ "meiryo.ttc", "Meiryo" }, { "msgothic.ttc", "MS Gothic" } };
					noto = 2;
				}
				break;
			case kHangul:
				win = { { "malgun.ttf", "Malgun Gothic" }, { "gulim.ttc", "Gulim" } };
				noto = 1;
				break;
			case kThai:
				win = { { "LeelawUI.ttf", "Leelawadee UI" }, { "leelawad.ttf", "Leelawadee" }, { "tahoma.ttf", "Tahoma" } };
				break;
			default: break;
			}
			std::vector<Candidate> v;
			for (const auto& dir : WindowsFontDirs()) {
				for (const auto& w : win) {
					v.push_back({ dir / w.file, 0, w.name });
				}
			}
			auto addUnix = [&](const char* a_path, int a_no, const char* a_name) {
				for (auto& p : UnixPaths(a_path)) {
					v.push_back({ p, a_no, a_name });
				}
			};
			if (g == kHan || g == kHangul) {
				for (const char* p : { "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
						 "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc", "/usr/share/fonts/OTF/NotoSansCJK-Regular.ttc" }) {
					addUnix(p, noto, "Noto Sans CJK");
				}
				for (const char* p : { "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc", "/usr/share/fonts/wenquanyi/wqy-microhei/wqy-microhei.ttc",
						 "/usr/share/fonts/TTF/wqy-microhei.ttc" }) {
					addUnix(p, 0, "WenQuanYi Micro Hei");
				}
				if (g == kHangul) {
					addUnix("/usr/share/fonts/truetype/nanum/NanumGothic.ttf", 0, "NanumGothic");
				}
				addUnix("/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc", 0, "WenQuanYi Zen Hei");
				addUnix("/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf", 0, "Droid Sans Fallback");
			} else if (g == kThai) {
				addUnix("/usr/share/fonts/truetype/noto/NotoSansThai-Regular.ttf", 0, "Noto Sans Thai");
				addUnix("/usr/share/fonts/opentype/tlwg/Loma.otf", 0, "Loma");
				addUnix("/usr/share/fonts/truetype/tlwg/Loma.ttf", 0, "Loma");
			}
			// only the ones that exist, each file once
			std::vector<Candidate> out;
			for (auto& c : v) {
				std::error_code ec;
				if (fs::is_regular_file(c.file, ec) &&
					std::none_of(out.begin(), out.end(), [&](const Candidate& o) { return fs::equivalent(o.file, c.file, ec); })) {
					out.push_back(std::move(c));
				}
			}
			return out;
		}

		// font files read once, kept for the whole run (the atlas uses them from memory at every build)
		std::map<std::string, std::vector<char>> g_files;

		const std::vector<char>* FileData(const fs::path& a_file)
		{
			const auto key = a_file.generic_u8string();
			auto       it = g_files.find(std::string(key.begin(), key.end()));
			if (it != g_files.end()) {
				return &it->second;
			}
			std::ifstream     f(a_file, std::ios::binary);
			std::vector<char> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
			if (data.size() < 1024) {
				return nullptr;
			}
			return &g_files.emplace(std::string(key.begin(), key.end()), std::move(data)).first->second;
		}

		// the em size (in pixels) of a font file at an ImGui size: ImGui sizes a font by ascent - descent, and CJK fonts
		// have a much taller ascent + descent than Segoe UI / DejaVu, so the same size drew their characters ~20 % smaller
		float EmPixels(const std::vector<char>& a_data, int a_fontNo, float a_size)
		{
			const auto* d = reinterpret_cast<const unsigned char*>(a_data.data());
			const int   off = stbtt_GetFontOffsetForIndex(d, a_fontNo);
			stbtt_fontinfo info;
			if (off < 0 || !stbtt_InitFont(&info, d, off)) {
				return 0;
			}
			return stbtt_ScaleForPixelHeight(&info, a_size) / stbtt_ScaleForMappingEmToPixels(&info, 1.0f);
		}

		float g_scale = 1;
		int   g_maxTexture = 16384;

		// (131) Options > Text size and font
		float       g_size = kDefaultSize;
		std::string g_faceFile;  // "" = the default interface font
		int         g_faceNo = 0;
		bool        g_faceFailed = false;
		float       g_builtScale = 1;  // g_scale * g_size / 17 of the atlas built last

		// a font file ImGui (stb_truetype) can draw text with: it reads, has a Unicode character map (symbol fonts such as
		// Wingdings have none) and has the Latin letters. Checked before it goes into the atlas: a file stb_truetype cannot
		// read would make the whole atlas build fail.
		bool Usable(const std::vector<char>& a_data, int a_fontNo)
		{
			const auto* d = reinterpret_cast<const unsigned char*>(a_data.data());
			const int   off = stbtt_GetFontOffsetForIndex(d, a_fontNo);
			if (off < 0 || static_cast<std::size_t>(off) + 12 > a_data.size()) {
				return false;
			}
			stbtt_fontinfo info;
			if (!stbtt_InitFont(&info, d, off)) {
				return false;
			}
			return stbtt_FindGlyphIndex(&info, 'A') > 0 && stbtt_FindGlyphIndex(&info, 'a') > 0 && stbtt_FindGlyphIndex(&info, '0') > 0;
		}

		ImFont* g_main = nullptr;
		ImFont* g_mono = nullptr;
		ImFont* g_title = nullptr;

		std::set<unsigned>     g_wanted[kGroups];   // characters asked for, per group
		std::set<unsigned>     g_shown[kGroups];    // of those, the ones really drawn or in the translation (not the preloaded common ones)
		std::vector<Candidate> g_loaded[kGroups];   // fonts merged for that group (the chain's first, more when it lacks some)
		std::set<std::string>  g_tried[kGroups];    // chain files already merged for that group (also the ones dropped)
		bool                   g_pending = false;
		bool                   g_commonAdded = false;
		bool                   g_monoExtras = true;  // false when the atlas got too big with them in the fixed-width font too
		std::vector<ImWchar>   g_ranges[kGroups];   // the ImGui glyph ranges of g_wanted (must live until the atlas is built)
		std::chrono::steady_clock::time_point g_lastBuild{};
		std::string g_status;

		void Ask(unsigned c)
		{
			const Group g = GroupOf(c);
			if (g == kNone) {
				return;
			}
			g_shown[g].insert(c);
			if (g_wanted[g].insert(c).second) {
				g_pending = true;
			}
			// the first Chinese character when the interface or the game is Chinese / Japanese: the common ones at once,
			// so reading a list does not build the atlas again for every new character
			if (g == kHan && !g_commonAdded && g_cjk) {
				g_commonAdded = true;
				const ImWchar* r = g_pref == 'J' ? ImGui::GetIO().Fonts->GetGlyphRangesJapanese() : g_pref == 'K' ? nullptr
																											   : ImGui::GetIO().Fonts->GetGlyphRangesChineseSimplifiedCommon();
				for (; r && r[0]; r += 2) {
					for (unsigned k = r[0]; k <= r[1]; ++k) {
						if (GroupOf(k) == kHan && k >= 0x3000) {
							g_wanted[kHan].insert(k);
						}
					}
				}
			}
		}

		void OnMissingGlyph(ImFont*, ImWchar c) { Ask(c); }

		// Latin, Greek, Cyrillic, Vietnamese... (names and places in saves from other languages): Segoe UI / Consolas have them
		const ImWchar* WideRanges()
		{
			static const ImWchar r[] = { 0x0020, 0x024F, 0x0250, 0x02FF, 0x0300, 0x036F, 0x0370, 0x03FF, 0x0400, 0x052F, 0x1E00, 0x1EFF, 0x2000, 0x206F,
				0x20A0, 0x20CF, 0x2100, 0x218F, 0x2190, 0x21FF, 0x2200, 0x22FF, 0x2500, 0x25FF, 0xFFFD, 0xFFFD, 0 };
			return r;
		}

		// the first of these font files that exists (a_data: its file data, for its em size)
		ImFont* AddFirst(const std::vector<const char*>& a_files, float a_size, const ImWchar* a_ranges, bool a_fallbackDefault,
			const std::vector<char>** a_data = nullptr)
		{
			ImGuiIO& io = ImGui::GetIO();
			for (const char* f : a_files) {
				std::error_code ec;
				if (!fs::exists(f, ec)) {
					continue;
				}
				if (const auto* data = FileData(f)) {
					ImFontConfig cfg;
					cfg.FontDataOwnedByAtlas = false;
					if (ImFont* font = io.Fonts->AddFontFromMemoryTTF(const_cast<char*>(data->data()), static_cast<int>(data->size()), a_size, &cfg, a_ranges)) {
						if (a_data) {
							*a_data = data;
						}
						return font;
					}
				}
			}
			if (a_data) {
				*a_data = nullptr;
			}
			if (!a_fallbackDefault) {
				return nullptr;
			}
			ImFontConfig cfg;
			cfg.SizePixels = a_size * 13.0f / 17.0f;
			return io.Fonts->AddFontDefault(&cfg);
		}

		// the wanted characters merged into the font just added
		void MergeExtras(float a_size, const std::vector<char>* a_mainData, int a_mainNo = 0)
		{
			static const std::vector<char> none;
			if (!a_mainData) {
				a_mainData = &none;
			}
			for (int g = 0; g < kGroups; ++g) {
				if (g_ranges[g].empty()) {
					continue;
				}
				for (const auto& c : g_loaded[g]) {
					const auto* data = FileData(c.file);
					if (!data) {
						continue;
					}
					ImFontConfig cfg;
					cfg.MergeMode = true;
					cfg.FontDataOwnedByAtlas = false;
					cfg.FontNo = c.fontNo;
					// the same em size as the interface font (see EmPixels)
					float size = a_size;
					if (const float mainEm = EmPixels(*a_mainData, a_mainNo, a_size), em1 = EmPixels(*data, c.fontNo, 1.0f); mainEm > 0 && em1 > 0) {
						size = mainEm / em1;
					}
					cfg.OversampleH = 1;  // (ImGui's advice for CJK: half the texture, no visible difference)
					cfg.PixelSnapH = true;
					ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<char*>(data->data()), static_cast<int>(data->size()), size, &cfg,
						g_ranges[g].data());
				}
			}
		}

		bool BuildOnce()
		{
			for (int g = 0; g < kGroups; ++g) {
				g_ranges[g].clear();
				for (auto it = g_wanted[g].begin(); it != g_wanted[g].end();) {
					const unsigned first = *it;
					unsigned       last = first;
					for (++it; it != g_wanted[g].end() && *it == last + 1; ++it) {
						last = *it;
					}
					g_ranges[g].push_back(static_cast<ImWchar>(first));
					g_ranges[g].push_back(static_cast<ImWchar>(last));
				}
				if (!g_ranges[g].empty()) {
					g_ranges[g].push_back(0);
				}
			}
			ImGuiIO& io = ImGui::GetIO();
			io.Fonts->Clear();
			const std::vector<char>* mainData = nullptr;
			const float              k = g_size / kDefaultSize;  // (131) the chosen text size
			const float              mainSize = g_size * g_scale;
			const std::vector<const char*> defaultFiles = { "C:\\Windows\\Fonts\\segoeui.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
				"/usr/share/fonts/TTF/DejaVuSans.ttf" };
			// (131) the chosen interface font first, then the default one merged in for the characters it lacks
			g_main = nullptr;
			int mainNo = 0;
			if (!g_faceFile.empty() && !g_faceFailed) {
				const auto* data = FileData(platform::FromUtf8(g_faceFile));
				if (data && Usable(*data, g_faceNo)) {
					ImFontConfig cfg;
					cfg.FontDataOwnedByAtlas = false;
					cfg.FontNo = g_faceNo;
					g_main = io.Fonts->AddFontFromMemoryTTF(const_cast<char*>(data->data()), static_cast<int>(data->size()), mainSize, &cfg, WideRanges());
				}
				if (g_main) {
					mainData = data;
					mainNo = g_faceNo;
					for (const char* f : defaultFiles) {
						std::error_code ec;
						const auto*     def = fs::exists(f, ec) ? FileData(f) : nullptr;
						if (!def || !Usable(*def, 0)) {
							continue;
						}
						ImFontConfig cfg;
						cfg.MergeMode = true;
						cfg.FontDataOwnedByAtlas = false;
						float size = mainSize;  // (the same em size as the chosen font, see EmPixels)
						if (const float mainEm = EmPixels(*data, g_faceNo, mainSize), em1 = EmPixels(*def, 0, 1.0f); mainEm > 0 && em1 > 0) {
							size = mainEm / em1;
						}
						io.Fonts->AddFontFromMemoryTTF(const_cast<char*>(def->data()), static_cast<int>(def->size()), size, &cfg, WideRanges());
						break;
					}
				} else {
					g_faceFailed = true;
				}
			}
			if (!g_main) {
				g_main = AddFirst(defaultFiles, mainSize, WideRanges(), true, &mainData);
				mainNo = 0;
			}
			MergeExtras(mainSize, mainData, mainNo);
			// fixed-width font for the script viewer
			g_mono = AddFirst({ "C:\\Windows\\Fonts\\consola.ttf", "C:\\Windows\\Fonts\\cour.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
								  "/usr/share/fonts/TTF/DejaVuSansMono.ttf" },
				16.0f * k * g_scale, WideRanges(), true, &mainData);
			if (g_monoExtras) {
				MergeExtras(16.0f * k * g_scale, mainData);
			}
			// the start page logo: a big bold font with only the characters it needs (a big font with every character
			// would take a lot of texture memory): space to Z, capitals, digits, +
			static const ImWchar titleRanges[] = { 0x0020, 0x005A, 0 };
			g_title = AddFirst({ "C:\\Windows\\Fonts\\segoeuib.ttf", "C:\\Windows\\Fonts\\arialbd.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
								   "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf" },
				110.0f * k * g_scale, titleRanges, false);
			g_builtScale = g_scale * k;
			return io.Fonts->Build();
		}

		void Build()
		{
			// the first font of each chain for the groups with characters; more of the chain while characters are missing
			for (int round = 0; round < 4; ++round) {
				bool more = false;
				for (int g = 0; g < kGroups; ++g) {
					if (!g_wanted[g].empty() && g_loaded[g].empty()) {
						for (auto& c : Chain(static_cast<Group>(g))) {
							if (g_tried[g].insert(c.file.generic_string()).second) {
								g_loaded[g].push_back(std::move(c));
								break;
							}
						}
					}
				}
				if (!BuildOnce() && !g_faceFile.empty() && !g_faceFailed) {
					// (131) the chosen font made the build fail after all: the default one
					g_faceFailed = true;
					BuildOnce();
				}
				for (int g = 0; g < kGroups && g_main; ++g) {
					std::size_t missing = 0;
					for (unsigned c : g_shown[g]) {
						missing += Core(c) && g_main->FindGlyphNoFallback(static_cast<ImWchar>(c)) == nullptr;
					}
					// a second font of the chain for what the first lacks (at most 2 per group: each costs memory)
					if (missing && g_loaded[g].size() < 2) {
						for (auto& c : Chain(static_cast<Group>(g))) {
							if (g_tried[g].insert(c.file.generic_string()).second) {
								g_loaded[g].push_back(std::move(c));
								more = true;
								break;
							}
						}
					}
				}
				// too big a texture for the graphics driver: the extra characters only in the interface font
				auto* atlas = ImGui::GetIO().Fonts;
				if ((atlas->TexHeight > g_maxTexture || atlas->TexWidth > g_maxTexture) && g_monoExtras) {
					g_monoExtras = false;
					more = true;
				}
				if (!more) {
					break;
				}
			}
			g_pending = false;
			g_lastBuild = std::chrono::steady_clock::now();
			// status
			auto*       atlas = ImGui::GetIO().Fonts;
			std::string s;
			const char* names[kGroups] = { "Chinese/Japanese", "Korean", "Thai" };
			for (int g = 0; g < kGroups; ++g) {
				if (g_wanted[g].empty()) {
					continue;
				}
				std::size_t found = 0;
				for (unsigned c : g_wanted[g]) {
					found += g_main && g_main->FindGlyphNoFallback(static_cast<ImWchar>(c)) != nullptr;
				}
				std::string fontsUsed;
				for (const auto& c : g_loaded[g]) {
					const auto f = c.file.filename().u8string();
					fontsUsed += (fontsUsed.empty() ? "" : ", ") + c.name + " (" + std::string(f.begin(), f.end()) + ")";
				}
				char buf[160];
				std::snprintf(buf, sizeof(buf), "%s: %zu of %zu characters from ", names[g], found, g_wanted[g].size());
				s += (s.empty() ? "" : "; ") + std::string(buf) + (fontsUsed.empty() ? "no font found" : fontsUsed);
			}
			char buf[96];
			std::snprintf(buf, sizeof(buf), "%sfont atlas %d x %d%s", s.empty() ? "" : "; ", atlas->TexWidth, atlas->TexHeight,
				g_monoExtras ? "" : " (fixed-width font without them: too big)");
			g_status = (s.empty() ? std::string("no extra characters") + "; " : s) + buf;
			char sz[96];
			std::snprintf(sz, sizeof(sz), "; text size %.0f px (interface scale %.2f)", g_size, g_builtScale);
			g_status += sz;
			if (!g_faceFile.empty()) {
				g_status += (g_faceFailed ? "; chosen font NOT usable, default used: " : "; font: ") + g_faceFile +
							(g_faceNo ? " #" + std::to_string(g_faceNo) : std::string());
			}
		}

		// ---- (131) the installed fonts, for Options > Text size and font ----------------------------------------
		std::uint32_t U32(const unsigned char* p) { return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3]; }
		std::uint16_t U16(const unsigned char* p) { return static_cast<std::uint16_t>((p[0] << 8) | p[1]); }

		bool ReadAt(std::ifstream& a_f, std::uint64_t a_at, std::size_t a_n, std::vector<unsigned char>& a_out)
		{
			a_out.resize(a_n);
			a_f.clear();
			a_f.seekg(static_cast<std::streamoff>(a_at));
			return a_n == 0 || (a_f.read(reinterpret_cast<char*>(a_out.data()), static_cast<std::streamsize>(a_n)) && a_f.gcount() == static_cast<std::streamsize>(a_n));
		}

		void AppendUtf8(std::string& a_s, unsigned a_c)
		{
			if (a_c < 0x80) {
				a_s.push_back(static_cast<char>(a_c));
			} else if (a_c < 0x800) {
				a_s.push_back(static_cast<char>(0xC0 | (a_c >> 6)));
				a_s.push_back(static_cast<char>(0x80 | (a_c & 0x3F)));
			} else if (a_c < 0x10000) {
				a_s.push_back(static_cast<char>(0xE0 | (a_c >> 12)));
				a_s.push_back(static_cast<char>(0x80 | ((a_c >> 6) & 0x3F)));
				a_s.push_back(static_cast<char>(0x80 | (a_c & 0x3F)));
			} else {
				a_s.push_back(static_cast<char>(0xF0 | (a_c >> 18)));
				a_s.push_back(static_cast<char>(0x80 | ((a_c >> 12) & 0x3F)));
				a_s.push_back(static_cast<char>(0x80 | ((a_c >> 6) & 0x3F)));
				a_s.push_back(static_cast<char>(0x80 | (a_c & 0x3F)));
			}
		}

		// one font of a file (a_off: its table directory): its name from the 'name' table ("" when it has no usable
		// character map, as symbol fonts, or cannot be read). Only the table directory, 'cmap' header and 'name' table
		// are read, not the whole file (CJK fonts are 10-30 MB).
		std::string FaceName(std::ifstream& a_f, std::uint64_t a_off, std::uint64_t a_fileSize)
		{
			std::vector<unsigned char> b;
			if (!ReadAt(a_f, a_off, 12, b)) {
				return {};
			}
			const unsigned numTables = U16(&b[4]);
			if (numTables == 0 || numTables > 512 || !ReadAt(a_f, a_off + 12, numTables * 16u, b)) {
				return {};
			}
			std::uint64_t nameAt = 0, nameLen = 0, cmapAt = 0, cmapLen = 0;
			for (unsigned i = 0; i < numTables; ++i) {
				const unsigned char* r = &b[i * 16u];
				if (std::memcmp(r, "name", 4) == 0) {
					nameAt = U32(r + 8), nameLen = U32(r + 12);
				} else if (std::memcmp(r, "cmap", 4) == 0) {
					cmapAt = U32(r + 8), cmapLen = U32(r + 12);
				}
			}
			if (!nameAt || !cmapAt || nameAt + nameLen > a_fileSize || cmapAt + cmapLen > a_fileSize || nameLen < 6 || cmapLen < 4) {
				return {};
			}
			// a Unicode character map, as stb_truetype needs: Windows Unicode (3,1) / (3,10), or any Unicode (0,x)
			if (!ReadAt(a_f, cmapAt, 4, b)) {
				return {};
			}
			const unsigned subtables = std::min<unsigned>(U16(&b[2]), static_cast<unsigned>((cmapLen - 4) / 8));
			if (!ReadAt(a_f, cmapAt + 4, subtables * 8u, b)) {
				return {};
			}
			bool unicode = false;
			for (unsigned i = 0; i < subtables; ++i) {
				const unsigned pl = U16(&b[i * 8u]), enc = U16(&b[i * 8u + 2]);
				unicode |= pl == 0 || (pl == 3 && (enc == 1 || enc == 10));
			}
			if (!unicode || !ReadAt(a_f, nameAt, static_cast<std::size_t>(std::min<std::uint64_t>(nameLen, 4u << 20)), b)) {
				return {};
			}
			const unsigned count = U16(&b[2]), strings = U16(&b[4]);
			// the best record for a name id: Windows English (US), Windows any language, Unicode, Mac Roman English
			auto find = [&](unsigned a_id) -> std::string {
				int best = -1, bestRank = 99;
				for (unsigned i = 0; i < count && 6 + (i + 1) * 12u <= b.size(); ++i) {
					const unsigned char* r = &b[6 + i * 12u];
					if (U16(r + 6) != a_id) {
						continue;
					}
					const unsigned pl = U16(r), enc = U16(r + 2), lang = U16(r + 4);
					const int      rank = pl == 3 && lang == 0x409 ? 0 : pl == 3 && (enc == 1 || enc == 10) ? 1 : pl == 0 ? 2 : pl == 1 && enc == 0 && lang == 0 ? 3 : 99;
					if (rank < bestRank) {
						best = static_cast<int>(i), bestRank = rank;
					}
				}
				if (best < 0) {
					return {};
				}
				const unsigned char* r = &b[6 + static_cast<unsigned>(best) * 12u];
				const std::size_t    len = U16(r + 8), at = strings + static_cast<std::size_t>(U16(r + 10));
				if (at + len > b.size()) {
					return {};
				}
				std::string s;
				if (bestRank == 3) {  // Mac Roman: the ASCII part is enough for a name
					for (std::size_t k = 0; k < len; ++k) {
						const unsigned char c = b[at + k];
						s.push_back(c < 0x80 ? static_cast<char>(c) : '?');
					}
					return s;
				}
				for (std::size_t k = 0; k + 1 < len; k += 2) {  // UTF-16 big-endian
					unsigned c = U16(&b[at + k]);
					if (c >= 0xD800 && c <= 0xDBFF && k + 3 < len) {
						const unsigned lo = U16(&b[at + k + 2]);
						c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
						k += 2;
					}
					if (c) {
						AppendUtf8(s, c);
					}
				}
				return s;
			};
			std::string family = find(16), sub = find(17);
			if (family.empty()) {
				family = find(1);
			}
			if (sub.empty()) {
				sub = find(2);
			}
			if (family.empty()) {
				return {};
			}
			return sub.empty() || sub == "Regular" || sub == "Normal" || sub == "Book" || sub == "Roman" ? family : family + " " + sub;
		}

		std::vector<Face> ListFaces()
		{
			std::vector<fs::path> dirs = WindowsFontDirs();
#ifdef _WIN32
			if (const auto l = ess::text::EnvPath("LOCALAPPDATA"); !l.empty()) {
				dirs.push_back(l / "Microsoft" / "Windows" / "Fonts");  // fonts installed for this user only (Windows 10 1809 and later)
			}
#else
			dirs.emplace_back("/usr/share/fonts");  // (Linux test runs)
#endif
			std::vector<Face>     out;
			std::set<std::string> seenFiles, seenNames;
			for (const auto& dir : dirs) {
				std::error_code ec;
				if (!fs::is_directory(dir, ec)) {
					continue;
				}
				std::vector<fs::path> files;
				for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
					if (ec || it.depth() > 3) {
						if (it.depth() > 3) {
							it.disable_recursion_pending();
						}
						continue;
					}
					std::string ext = platform::ToUtf8(it->path().extension());
					for (auto& c : ext) {
						c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
					}
					if ((ext == ".ttf" || ext == ".otf" || ext == ".ttc") && it->is_regular_file(ec)) {
						files.push_back(it->path());
					}
				}
				for (const auto& file : files) {
					std::error_code e2;
					const auto      canon = fs::weakly_canonical(file, e2);
					std::string     key = platform::ToUtf8(e2 ? file : canon);
					for (auto& c : key) {
						c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
					}
					if (!seenFiles.insert(key).second) {
						continue;  // (%WINDIR%\Fonts and C:\Windows\Fonts are the same folder)
					}
					const auto size = fs::file_size(file, e2);
					if (e2 || size < 1024) {
						continue;
					}
					std::ifstream              f(file, std::ios::binary);
					std::vector<unsigned char> h;
					if (!f || !ReadAt(f, 0, 12, h)) {
						continue;
					}
					std::vector<std::uint64_t> offsets;
					if (std::memcmp(h.data(), "ttcf", 4) == 0) {
						const unsigned n = std::min<unsigned>(U32(&h[8]), 64);
						std::vector<unsigned char> o;
						if (ReadAt(f, 12, n * 4u, o)) {
							for (unsigned i = 0; i < n; ++i) {
								offsets.push_back(U32(&o[i * 4u]));
							}
						}
					} else {
						offsets.push_back(0);
					}
					for (std::size_t i = 0; i < offsets.size(); ++i) {
						if (offsets[i] + 12 > size) {
							continue;
						}
						std::string name = FaceName(f, offsets[i], size);
						if (name.empty()) {
							continue;  // no Unicode character map (symbol font), or not readable
						}
						if (!seenNames.insert(name).second) {
							continue;  // the same font twice (also in the user's folder): the first one
						}
						out.push_back({ name, platform::ToUtf8(file), static_cast<int>(i) });
					}
				}
			}
			std::sort(out.begin(), out.end(), [](const Face& a, const Face& b) {
				std::string x = a.name, y = b.name;
				for (auto& c : x) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
				for (auto& c : y) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
				return x < y;
			});
			return out;
		}

		struct FaceList
		{
			std::mutex        m;
			bool              done = false;
			std::vector<Face> faces;
		};
		std::shared_ptr<FaceList> g_faceList;
	}

	void Init(float a_scale, int a_maxTexture)
	{
		g_scale = a_scale;
		g_maxTexture = a_maxTexture > 0 ? a_maxTexture : 16384;
		GImFontMissingGlyphHook = OnMissingGlyph;
		Build();
	}

	void SetPreference(const std::string& a_ui, unsigned a_cp, const std::string& a_game)
	{
		std::string key = a_ui + "|" + std::to_string(a_cp) + "|" + a_game;
		if (key == g_prefKey) {
			return;
		}
		g_prefKey = key;
		char        pref = 'S';
		bool        cjk = false;
		std::string game;
		for (char c : a_game) {
			game.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
		}
		if (a_ui.rfind("zh", 0) == 0) {
			pref = a_ui.find("Hant") != std::string::npos || a_ui.find("TW") != std::string::npos || a_ui.find("HK") != std::string::npos ? 'T' : 'S';
			cjk = true;
		} else if (a_ui == "ja") {
			pref = 'J', cjk = true;
		} else if (a_ui == "ko") {
			pref = 'K', cjk = true;
		} else if (a_cp == 936 || a_cp == 950 || a_cp == 932 || a_cp == 949) {
			pref = a_cp == 950 ? 'T' : a_cp == 932 ? 'J' : a_cp == 949 ? 'K' : 'S';
			cjk = true;
		} else if (game == "chinese" || game == "cn" || game == "zhhans" || game == "zhhant" || game == "japanese" || game == "ja" ||
				   game == "korean" || game == "ko") {
			pref = game == "zhhant" ? 'T' : (game == "japanese" || game == "ja") ? 'J' : (game == "korean" || game == "ko") ? 'K' : 'S';
			cjk = true;
		}
		g_cjk = cjk;
		if (pref != g_pref) {
			g_pref = pref;
			// another font first for Chinese characters: choose again at the next build
			g_loaded[kHan].clear();
			g_tried[kHan].clear();
			if (!g_wanted[kHan].empty()) {
				g_pending = true;
			}
		}
	}

	void Want(const std::string& a_utf8)
	{
		for (std::size_t i = 0; i < a_utf8.size();) {
			const auto c = static_cast<unsigned char>(a_utf8[i]);
			const int  n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
			unsigned   u = n == 1 ? c : n == 2 ? (c & 0x1F) : n == 3 ? (c & 0x0F) : (c & 0x07);
			for (int k = 1; k < n && i + k < a_utf8.size(); ++k) {
				u = (u << 6) | (static_cast<unsigned char>(a_utf8[i + k]) & 0x3F);
			}
			i += static_cast<std::size_t>(n);
			if (u >= 0x0E00 && u <= 0xFFFF) {
				Ask(u);
			}
		}
	}

	bool Rebuild()
	{
		if (!g_pending) {
			return false;
		}
		if (std::chrono::steady_clock::now() - g_lastBuild < std::chrono::milliseconds(150)) {
			return false;
		}
		Build();
		return true;
	}

	void Configure(float a_size, const std::string& a_file, int a_fontNo)
	{
		const float size = std::clamp(a_size, kMinSize, kMaxSize);
		const int   no = std::max(0, a_fontNo);
		if (size == g_size && a_file == g_faceFile && (a_file.empty() || no == g_faceNo)) {
			return;
		}
		if (a_file != g_faceFile || no != g_faceNo) {
			g_faceFailed = false;  // (a new choice gets a new try)
		}
		g_size = size;
		g_faceFile = a_file;
		g_faceNo = a_file.empty() ? 0 : no;
		g_pending = true;
		g_lastBuild = {};  // (no 150 ms wait: the player is waiting for it)
	}

	float       Size() { return g_size; }
	std::string FaceFile() { return g_faceFile; }
	int         FaceNo() { return g_faceNo; }
	bool        FaceFailed() { return g_faceFailed; }
	float       UiScale() { return g_builtScale; }

	const std::vector<Face>* Installed()
	{
		if (!g_faceList) {
			g_faceList = std::make_shared<FaceList>();
			std::thread([list = g_faceList] {
				auto faces = ListFaces();
				std::lock_guard l(list->m);
				list->faces = std::move(faces);
				list->done = true;
			}).detach();
			return nullptr;
		}
		std::lock_guard l(g_faceList->m);
		return g_faceList->done ? &g_faceList->faces : nullptr;  // (not changed once done: safe to read without the lock)
	}

	ImFont*     Main() { return g_main; }
	ImFont*     Mono() { return g_mono; }
	ImFont*     Title() { return g_title; }
	std::string Status() { return g_status; }
}
