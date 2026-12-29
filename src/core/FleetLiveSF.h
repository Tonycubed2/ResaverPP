// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Starfield: the player's fleet as the running game has it, from ReSaverHelper for Starfield 4's FLEET reply
// (helper-sf/src/Protocol.h): OK <result 1|0|?> <text> <PlayerShips ids> <owned-list ids> <home ship id>, ids as
// 8 hex digits, comma separated. The same two lists as PlayerFleetSF reads from a save (Save.h, SfPlayerFleet).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ess
{
	struct SfLiveFleet
	{
		bool                       ok = false;  // the reply was read
		std::string                result;      // "1" done, "0" refused, "?" sent but not shown yet
		std::string                text;        // what the helper ran / why it refused
		std::vector<std::uint32_t> alias;       // SQ_PlayerShip's PlayerShips
		std::vector<std::uint32_t> owned;       // the game's own owned-ship list (Game.GetPlayerOwnedShips)
		std::uint32_t              home = 0;    // the home ship (0: none)

		bool inAlias(std::uint32_t a_ref) const;
		bool inOwnedList(std::uint32_t a_ref) const;
	};

	// a_reply: the reply fields after the request id ("OK", then the fields). False (a_why) when it is not a FLEET reply.
	bool ParseFleetReplySF(const std::vector<std::string>& a_reply, SfLiveFleet& a_out, std::string* a_why = nullptr);

	// ships in a_owned (the game's list) that a_alias (PlayerShips) lacks, in a_owned's order
	std::vector<std::uint32_t> OnlyInOwnedListSF(const std::vector<std::uint32_t>& a_alias, const std::vector<std::uint32_t>& a_owned);
	// ships in a_alias that a_owned lacks
	std::vector<std::uint32_t> OnlyInAliasSF(const std::vector<std::uint32_t>& a_alias, const std::vector<std::uint32_t>& a_owned);
}
