// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Pictures of the game for "Ask the AI": finds the newest screenshots and makes one small enough to send (view_picture).
// Also built into ReSaverHelper (the in-game chat).
#pragma once

#include "Ai.h"
#include "core/Json.h"

#include <filesystem>
#include <string>
#include <vector>

namespace ai
{
	struct PictureFile
	{
		std::filesystem::path           path;
		std::filesystem::file_time_type time;
	};
	// Screenshots, newest first: the Windows Pictures folder (Super Screen Capture's "Skyrim <date>.png" and others put there
	// by hand), its Screenshots folder (Win+PrtScn), the Snapshot mod's pictures, and the game folder (ScreenShot0.png, ENB, ReShade).
	// a_skse: ...\My Games\<game>\SKSE folders; a_game: the game folder (may be empty)
	std::vector<PictureFile> FindPictures(const std::vector<std::filesystem::path>& a_skse, const std::filesystem::path& a_game);

	// The picture as a JPEG at most a_maxSide pixels wide and high, base64. False with a_error when it cannot be read.
	bool EncodePicture(const std::filesystem::path& a_path, unsigned a_maxSide, std::string& a_base64, std::string& a_mime, unsigned& a_width, unsigned& a_height,
		std::string& a_error);

	// The tools view_picture, read_snapshot and look_around, as the AI is told about them
	std::vector<Tool> LookTools();

	// view_picture: shows the AI the newest picture (or "path"), or lists them ("list": true)
	std::string ViewPicture(Chat& a_chat, const ess::json::Value& a_args, const std::vector<std::filesystem::path>& a_skse, const std::filesystem::path& a_game,
		std::string& a_shown, bool& a_error);
	// read_snapshot: what the newest Snapshot report (or "path") says about the player's surroundings
	std::string ReadSnapshot(const ess::json::Value& a_args, const std::vector<std::filesystem::path>& a_skse, std::string& a_shown, bool& a_error);
}
