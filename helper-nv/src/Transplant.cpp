#include "PCH.h"
#include "Transplant.h"

namespace Transplant
{
	namespace
	{
		// exactly 8 hex digits (a form id as ReSaver Plus writes it)
		bool FormID(const std::string& a_text, std::string& a_out)
		{
			if (a_text.size() != 8 || a_text == "00000000") {
				return false;
			}
			for (const char c : a_text) {
				if (!std::isxdigit(static_cast<unsigned char>(c))) {
					return false;
				}
			}
			a_out = a_text;
			return true;
		}

		// a plain decimal number in [a_min, a_max]
		bool Number(const std::string& a_text, long long a_min, long long a_max, long long& a_out)
		{
			if (a_text.empty() || a_text.size() > 10) {
				return false;
			}
			long long v = 0;
			for (const char c : a_text) {
				if (c < '0' || c > '9') {
					return false;
				}
				v = v * 10 + (c - '0');
			}
			if (v < a_min || v > a_max) {
				return false;
			}
			a_out = v;
			return true;
		}
	}

	bool Commands(const std::vector<std::string>& a_record, std::vector<std::string>& a_out, std::string& a_why)
	{
		a_out.clear();
		const auto& kind = a_record.empty() ? std::string() : a_record[0];
		auto        at = [&](std::size_t i) { return i < a_record.size() ? a_record[i] : std::string(); };
		const std::size_t fields = kind == "completequest" ? 2 : kind == "objective" ? 4 : kind == "objectiveset" ? 5 : 3;
		std::string id;
		long long   n = 0;
		if (kind != "additem" && kind != "addperk" && kind != "setstage" && kind != "completequest" && kind != "objective" && kind != "objectiveset") {
			a_why = "unknown record: " + kind;
			return false;
		}
		if (a_record.size() > fields) {
			a_why = "too many fields for " + kind;
			return false;
		}
		if (!FormID(at(1), id)) {
			a_why = "not a form id: " + at(1);
			return false;
		}
		if (kind == "additem") {
			if (!Number(at(2), 1, 1000000, n)) {
				a_why = "not a count (1 to 1000000): " + at(2);
				return false;
			}
			a_out.push_back(std::format("player.additem {} {}", id, n));
		} else if (kind == "addperk") {
			if (!Number(at(2), 1, 100, n)) {
				a_why = "not a number of ranks (1 to 100): " + at(2);
				return false;
			}
			for (long long i = 0; i < n; ++i) {
				a_out.push_back(std::format("player.addperk {}", id));
			}
		} else if (kind == "setstage") {
			if (!Number(at(2), 0, 255, n)) {
				a_why = "not a stage (0 to 255): " + at(2);
				return false;
			}
			a_out.push_back(std::format("setstage {} {}", id, n));
		} else if (kind == "objective") {
			long long state = 0;
			if (!Number(at(2), 0, 65535, n)) {
				a_why = "not an objective index (0 to 65535): " + at(2);
				return false;
			}
			if (!Number(at(3), 1, 3, state)) {
				a_why = "not an objective state New Vegas has (1 to 3): " + at(3);
				return false;
			}
			if (state & 1) {
				a_out.push_back(std::format("setobjectivedisplayed {} {} 1", id, n));
			}
			if (state & 2) {
				a_out.push_back(std::format("setobjectivecompleted {} {} 1", id, n));
			}
		} else if (kind == "objectiveset") {
			// (2) the Quests page: an objective shown or not, completed or not (both set as asked)
			long long shown = 0, done = 0;
			if (!Number(at(2), 0, 65535, n) || !Number(at(3), 0, 1, shown) || !Number(at(4), 0, 1, done)) {
				a_why = "objectiveset needs <quest> <index 0-65535> <shown 0|1> <completed 0|1>";
				return false;
			}
			a_out.push_back(std::format("setobjectivedisplayed {} {} {}", id, n, shown));
			a_out.push_back(std::format("setobjectivecompleted {} {} {}", id, n, done));
		} else {
			a_out.push_back(std::format("completequest {}", id));
		}
		return true;
	}
}
