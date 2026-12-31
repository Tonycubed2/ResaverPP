// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// "Replace with a placeholder": a plugin the save still lists but that is gone (a removed mod). Its entry in the save's
// plugin list is renamed to an empty placeholder plugin of the same kind (full / light / medium), and that plugin's file
// is made. With the placeholder installed the game finds every plugin the save lists, so it stops asking for the removed
// one. Nothing in the save is renumbered: the entry keeps its place in its list, so every form id stays as it was. The
// placeholder has no records: whatever the save still held from the removed plugin is dropped by the game as before.
#pragma once

#include "Save.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ess::placeholder
{
	struct Made
	{
		std::string               error;  // set: nothing was changed
		std::string               name;   // the placeholder plugin's file name (now in the save's plugin list)
		std::vector<std::uint8_t> file;   // its contents, to install in the game's Data folder
		const char*               kind = "";  // "full", "light" or "medium"
	};

	// the placeholder's file name for a_plugin: "<name> (placeholder)<extension>"; a_number 2 and up (the save already has a
	// placeholder from this mod): "<name> (placeholder 2)<extension>"
	std::string NameFor(const std::string& a_plugin, int a_number = 1);

	// a name NameFor made
	bool IsPlaceholder(const std::string& a_plugin);

	// one of the game's own files (base game, DLC): never replaced, the game always loads it
	bool IsGameFile(const SaveFile& s, const std::string& a_plugin);

	// renames a_plugin's entry in s to its placeholder and returns the placeholder's file (s unchanged on error);
	// a_apply false: only checks it can be done and makes the file (s unchanged)
	Made Make(SaveFile& s, const std::string& a_plugin, bool a_apply = true);
}
