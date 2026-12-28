// ReSaver++ - the interface scale (131): Options > Text size makes the text bigger or smaller, and every size the
// code gives in pixels (window, button, column, box widths...) grows with it through ui::S.
//
// The scale is the window's content scale (Windows display scaling) times the chosen text size / 17 (17 px is the
// size the layout was made for). main.cpp sets it between frames, when the font atlas is built again, so it never
// changes in the middle of a frame.
#pragma once

#include "imgui.h"

namespace ui
{
	inline float g_scale = 1.0f;

	inline float Scale() { return g_scale; }

	// a size in pixels of the 100 % / 17 px layout, at the current scale
	inline float  S(float a_px) { return a_px * g_scale; }
	inline ImVec2 S(float a_x, float a_y) { return ImVec2(a_x * g_scale, a_y * g_scale); }
}
