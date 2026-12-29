// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "core/FleetLiveSF.h"

#include <algorithm>

namespace ess
{
	namespace
	{
		bool Contains(const std::vector<std::uint32_t>& a_ids, std::uint32_t a_id)
		{
			return std::find(a_ids.begin(), a_ids.end(), a_id) != a_ids.end();
		}

		bool ParseId(const std::string& a_text, std::uint32_t& a_out)
		{
			if (a_text.size() != 8) {
				return false;
			}
			std::uint32_t v = 0;
			for (const char c : a_text) {
				const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
				if (d < 0) {
					return false;
				}
				v = (v << 4) | static_cast<std::uint32_t>(d);
			}
			a_out = v;
			return v != 0;
		}

		bool ParseList(const std::string& a_text, std::vector<std::uint32_t>& a_out)
		{
			a_out.clear();
			for (std::size_t a = 0; a < a_text.size();) {
				auto b = a_text.find(',', a);
				if (b == std::string::npos) {
					b = a_text.size();
				}
				std::uint32_t id = 0;
				if (!ParseId(a_text.substr(a, b - a), id)) {
					return false;
				}
				a_out.push_back(id);
				a = b + 1;
			}
			return true;
		}
	}

	bool SfLiveFleet::inAlias(std::uint32_t a_ref) const { return Contains(alias, a_ref); }
	bool SfLiveFleet::inOwnedList(std::uint32_t a_ref) const { return Contains(owned, a_ref); }

	bool ParseFleetReplySF(const std::vector<std::string>& a_reply, SfLiveFleet& a_out, std::string* a_why)
	{
		auto fail = [&](const std::string& a_text) {
			if (a_why) {
				*a_why = a_text;
			}
			return false;
		};
		a_out = SfLiveFleet{};
		if (a_reply.empty() || a_reply[0] != "OK") {
			return fail(a_reply.size() > 1 ? a_reply[1] : std::string("no reply"));
		}
		if (a_reply.size() < 6) {
			return fail("not a fleet reply (an older helper?)");
		}
		const auto& r = a_reply[1];
		if (r != "1" && r != "0" && r != "?") {
			return fail("not a fleet reply");
		}
		SfLiveFleet f;
		f.result = r;
		f.text = a_reply[2];
		if (!ParseList(a_reply[3], f.alias) || !ParseList(a_reply[4], f.owned)) {
			return fail("the ship lists in the reply are not form ids");
		}
		if (!a_reply[5].empty() && !ParseId(a_reply[5], f.home)) {
			return fail("the home ship in the reply is not a form id");
		}
		f.ok = true;
		a_out = std::move(f);
		return true;
	}

	std::vector<std::uint32_t> OnlyInOwnedListSF(const std::vector<std::uint32_t>& a_alias, const std::vector<std::uint32_t>& a_owned)
	{
		std::vector<std::uint32_t> o;
		for (const auto id : a_owned) {
			if (!Contains(a_alias, id) && !Contains(o, id)) {
				o.push_back(id);
			}
		}
		return o;
	}

	std::vector<std::uint32_t> OnlyInAliasSF(const std::vector<std::uint32_t>& a_alias, const std::vector<std::uint32_t>& a_owned)
	{
		return OnlyInOwnedListSF(a_owned, a_alias);
	}
}
