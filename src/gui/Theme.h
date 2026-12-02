// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Colour themes: light (default), grey and dark. Text colours that carry meaning (warnings, errors,
// good news, dimmed text) come from here so they stay readable on every background.
#pragma once

#include "imgui.h"

#include <cstdint>

namespace theme
{
	enum class Kind
	{
		kLight = 0,
		kGrey = 1,
		kDark = 2
	};

	void        Apply(Kind a_kind);  // sets the ImGui style colours
	Kind        Current();
	const char* Name(Kind a_kind);

	std::uint32_t Warn();
	std::uint32_t Caution();  // a true yellow (Warn is orange): the "caution" colour of the Save check
	std::uint32_t Bad();
	std::uint32_t Good();
	std::uint32_t Dim();
	ImVec4        BannerBg();  // background of a warning banner
	ImVec4        Clear();     // behind every window
	bool          IsLight();   // light backgrounds (the script editor uses its light colours)

	// Safe / caution / risky colours chosen by the player (Options > Safe and risky colours): for colour-blind players.
	// When on, Good(), Caution() and Bad() return these on every theme. Colours are IM_COL32 values.
	struct RiskColors
	{
		bool          on = false;
		std::uint32_t good = 0, caution = 0, bad = 0;
		bool          preset = false;  // the colour-blind preset: its shades follow the theme (light / grey / dark)
	};
	RiskColors&   CustomRisk();
	RiskColors    ColorBlindPreset();  // blue / yellow / vermillion (Okabe-Ito), tuned for the current theme (preset = true)
	RiskColors    DefaultRisk();       // the theme's own colours

	// A risk mark on the current line, so the level can be told apart without colour: a circle for safe, a triangle
	// for caution, a square for risky (a small dimmed circle for information). a_level: 0 safe, 1 caution, 2 risky, -1 info.
	void          RiskMark(int a_level);
}
