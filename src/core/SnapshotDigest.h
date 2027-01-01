// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// The Snapshot mod's "Snapshot report.txt" (and ReSaverHelper's report_<date>.txt, the same layout) cut down to what goes on
// around the player: a report is 10 MB and more, far too much for an AI. Used by "Ask the AI" when the game is not running
// (or its helper is too old to look around itself), and when the player asks about a snapshot.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace ess::snapshot
{
	struct Found
	{
		std::filesystem::path           path;
		std::filesystem::file_time_type time;
	};
	// Every report under the game's SKSE folder(s) (Snapshot\Snapshot_<date>\Snapshot report.txt and
	// ReSaverHelper\report_<date>.txt), newest first. a_folders: ...\My Games\<game>\SKSE
	std::vector<Found> FindReports(const std::vector<std::filesystem::path>& a_folders);

	// The player's place, the people near by, the quests with something here (the likeliest first) with their stage,
	// objectives, playing scenes and the aliases that are here; then the report's sections with their line numbers.
	// a_quests: how many quests in full. Empty text with a_error set when the file is not such a report.
	std::string Digest(const std::filesystem::path& a_report, std::size_t a_quests, std::string& a_error);
}
