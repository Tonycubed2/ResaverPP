// ReSaver++ - the fonts ImGui draws with: the interface font (Segoe UI / DejaVu Sans), the fixed-width font of the
// script viewer (Consolas / DejaVu Sans Mono), the big start page title, and characters other fonts are needed for.
//
// Chinese, Japanese, Korean and Thai characters are loaded only when the window first has to draw one: ImGui tells
// ImFont::FindGlyph's misses (GImFontMissingGlyphHook, a two-line addition in third_party/imgui), and before the next
// frame the font atlas is built again with those characters taken from a system font (Microsoft YaHei, SimSun,
// Microsoft JhengHei, Yu Gothic, Meiryo, Malgun Gothic, Leelawadee UI...; Noto Sans CJK / WenQuanYi on Linux and
// under Wine). Loading every Chinese character up front (ImGui's ChineseFull: 21 000 glyphs) made a 4096 x 8192
// texture (128 MB) at 100 % scaling and 4096 x 16384 at 150 %, more than many graphics drivers take, and half a
// second more at start; now the atlas holds only the characters seen (plus the 2 500 most common ones once Chinese
// text shows up when the interface or game is Chinese). Without such a font nothing changes (no error).
//
// (131) Options > Text size and font: the interface font can be any installed font (Windows\Fonts and the user's own
// fonts folder), at 12 to 36 px (17 is the default). The chosen font comes first; the default interface font is merged
// in after it for the characters it lacks (Cyrillic, Greek...), then the Chinese / Japanese / Korean / Thai fonts as
// before. A font file that cannot be read falls back to the default.
#pragma once

#include <string>
#include <vector>

struct ImFont;

namespace fonts
{
	// The first build, before the first frame (a_scale: the window's content scale; a_maxTexture: GL_MAX_TEXTURE_SIZE)
	void Init(float a_scale, int a_maxTexture);

	// Which font comes first for Chinese characters (they look different in Chinese, Japanese and Korean fonts): from
	// the interface language ("zh-Hans", "zh-Hant", "ja", "ko"), the text code page (936, 950, 932, 949) and the game's
	// language ("chinese", "cn", "japanese"...). Cheap when nothing changed: call it every frame.
	void SetPreference(const std::string& a_uiLanguage, unsigned a_codePage, const std::string& a_gameLanguage);

	// Load the characters of this text with the next build (the interface translation, so it is right in the first frame)
	void Want(const std::string& a_utf8);

	// Between frames: builds the atlas again when characters were asked for (at most every 150 ms). True when it did:
	// the caller then makes the font texture again (ImGui_ImplOpenGL3_DestroyFontsTexture) and takes the new font
	// pointers (Mono(), Title(): the old ones are gone).
	bool Rebuild();

	// (131) the text size (pixels at 100 % display scaling) and the interface font (a UTF-8 file path, "" for the
	// default; a_fontNo: the font in a .ttc collection). Cheap when nothing changed; a change is built by the next
	// Rebuild() (between frames).
	constexpr float kDefaultSize = 17.0f, kMinSize = 12.0f, kMaxSize = 36.0f;
	void            Configure(float a_size, const std::string& a_file, int a_fontNo);
	float           Size();
	std::string     FaceFile();
	int             FaceNo();
	bool            FaceFailed();  // the chosen font could not be used (the default is used)

	// the interface scale of the fonts built last: the window's content scale x Size() / 17 (main.cpp gives it to ui::)
	float UiScale();

	// the fonts installed (read in the background, the first call starts it): nullptr until the list is ready
	struct Face
	{
		std::string name;  // "Arial", "Arial Bold" (the font's own family name; the file name when it has none)
		std::string file;  // UTF-8 path
		int         fontNo = 0;
	};
	const std::vector<Face>* Installed();

	ImFont* Main();
	ImFont* Mono();
	ImFont* Title();

	// for the log and Options: "Microsoft YaHei (msyh.ttc): 312 characters; atlas 2048 x 1024"
	std::string Status();
}
