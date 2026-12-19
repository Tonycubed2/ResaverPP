// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// A worldspace's cell index (the OFST field of a WRLD record, Skyrim Special Edition and VR).
//
// The table has one 4-byte entry per cell of the worldspace's grid (NAM0 to NAM9, in 4096-unit cells), row by row:
// entry (y - minY) * width + (x - minX) is where that exterior CELL record starts, counted from the start of the WRLD
// record, or 0 when the plugin has no such cell. (Checked on Skyrim.esm: every entry of every worldspace lands on the
// CELL with those coordinates; the worldspace's persistent cell is not in it.) The game finds cells through it.
// xEdit 4.1.5+ writes it into plugins it saves (USSEP 4.4.0 has it). A tool that changes the size of anything in the
// worldspace without rebuilding it (translation tools, other editors) leaves it pointing at the wrong place: missing
// objects, NPCs acting oddly, cells that do not load, crashes.
#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace ess::cellindex
{
	struct World
	{
		std::string name;          // editor id
		std::size_t cells = 0;     // exterior cells of the plugin in it
		std::size_t wrong = 0;     // entries that are not where the cell is
	};
	struct Check
	{
		bool               ok = false;        // the file could be read
		std::string        error;
		std::vector<World> worlds;            // worldspaces with a cell index
		std::size_t        wrong() const;     // all wrong entries
	};

	// Reads only the plugin's worldspace group (the rest of the file is skipped).
	Check CheckPlugin(const std::filesystem::path& a_plugin);

	struct Repair
	{
		bool                  ok = false;
		std::string           message;
		std::filesystem::path backup;  // the original, next to it (<plugin>.<date>.resaverpp.bak)
		std::size_t           fixed = 0;
	};
	// Rebuilds every worldspace's cell index from where its cells really are (as xEdit does when it saves). The newer
	// cell size table (CLSZ) is removed, as the game runs without it (Skyrim.esm has none), and the WRLD records are
	// stored uncompressed. The original is kept as a backup; the result is checked before it replaces the plugin.
	Repair RepairPlugin(const std::filesystem::path& a_plugin);
}
