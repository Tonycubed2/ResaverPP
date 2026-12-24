#include "PCH.h"
#include "Quests.h"
#include "Game.h"

namespace Quests
{
	namespace
	{
		struct Entry
		{
			Entry*        next;
			std::uint32_t key;
			void*         data;
		};
		struct FormMap
		{
			void*         vtbl;
			std::uint32_t numBuckets;
			Entry**       buckets;
			std::uint32_t numItems;
		};

		void* Lookup(std::uint32_t a_id)
		{
			auto* map = *reinterpret_cast<FormMap**>(0x11C54C0);
			if (!map || !map->numBuckets || !map->buckets) {
				return nullptr;
			}
			for (auto* e = map->buckets[a_id % map->numBuckets]; e; e = e->next) {
				if (e->key == a_id) {
					return e->data;
				}
			}
			return nullptr;
		}

		bool Id(const std::string& a_text, std::uint32_t& a_out)
		{
			if (a_text.size() != 8) {
				return false;
			}
			for (const char c : a_text) {
				if (!std::isxdigit(static_cast<unsigned char>(c))) {
					return false;
				}
			}
			a_out = static_cast<std::uint32_t>(std::stoul(a_text, nullptr, 16));
			return a_out != 0;
		}

		std::vector<std::string> After(const char* a_ok, const State& s)
		{
			return { "OK", a_ok, s.running ? "1" : "0", s.completed ? "1" : "0", std::to_string(s.stage) };
		}
	}

	State Read(std::uint32_t a_formID)
	{
		State s;
		try {
			auto* f = static_cast<std::uint8_t*>(Lookup(a_formID));
			if (!f || f[4] != 0x47) {
				return s;
			}
			s.found = true;
			s.flags = f[0x3C];
			s.stage = f[0x60];
			s.running = (s.flags & 1) != 0;
			s.completed = (s.flags & 2) != 0;
		} catch (...) {
			s = {};
		}
		return s;
	}

	std::vector<std::string> Handle(const std::string& a_cmd, const std::vector<std::string>& a_f)
	{
		static const std::set<std::string> kCmds = { "QUEST", "SETSTAGE", "COMPLETE", "STOP", "RESET", "START" };
		if (!kCmds.contains(a_cmd)) {
			return {};
		}
		auto at = [&](std::size_t i) { return i < a_f.size() ? a_f[i] : std::string(); };
		std::uint32_t id = 0;
		if (!Id(at(0), id)) {
			return { "ERR", "not a quest form id: " + at(0) };
		}
		if (!Game::InGame()) {
			return { "ERR", "no save is loaded in the game" };
		}
		int stage = -1;
		if (a_cmd == "SETSTAGE") {
			const auto t = at(1);
			if (t.empty() || t.size() > 3 || !std::all_of(t.begin(), t.end(), [](char c) { return c >= '0' && c <= '9'; }) || std::stoi(t) > 255) {
				return { "ERR", "not a stage (0 to 255): " + t };
			}
			stage = std::stoi(t);
		}
		const auto notifyMode = at(a_cmd == "SETSTAGE" ? 2 : 1);
		const auto message = at(a_cmd == "SETSTAGE" ? 3 : 2);
		const auto hex = std::format("{:08X}", id);
		auto       out = std::make_shared<std::vector<std::string>>();
		if (!Game::RunOnMain(
				[=] {
					const auto before = Read(id);
					if (!before.found) {
						*out = { "ERR", "no quest " + hex + " in the game's load order" };
						return;
					}
					if (a_cmd == "QUEST") {
						*out = { "OK", "", std::format("{:02X}", before.flags), std::to_string(before.stage), before.running ? "1" : "0",
							before.completed ? "1" : "0", "" };
						return;
					}
					if (a_cmd == "SETSTAGE") {
						Game::Console(std::format("setstage {} {}", hex, stage));
					} else if (a_cmd == "COMPLETE") {
						Game::Console("completeallobjectives " + hex);
						Game::Console("completequest " + hex);
					} else if (a_cmd == "STOP") {
						Game::Console("stopquest " + hex);
					} else if (a_cmd == "RESET") {
						Game::Console("resetquest " + hex);
					} else if (a_cmd == "START") {
						Game::Console("startquest " + hex);
					}
					const auto s = Read(id);
					const bool ok = a_cmd == "SETSTAGE" ? s.stage == stage
					              : a_cmd == "COMPLETE" ? s.completed
					              : a_cmd == "STOP"     ? !s.running
					              : a_cmd == "START"    ? s.running
					                                    : true;
					*out = a_cmd == "COMPLETE" ? std::vector<std::string>{ "OK", ok ? "1" : "0" } : After(ok ? "1" : "0", s);
				},
				30s)) {
			return { "OK", "?" };
		}
		if (!out->empty() && (*out)[0] == "OK" && a_cmd != "QUEST" && !message.empty()) {
			Game::Notify(notifyMode, message);
		}
		return *out;
	}
}
