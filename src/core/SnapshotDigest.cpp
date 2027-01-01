// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "SnapshotDigest.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>

namespace ess::snapshot
{
	namespace
	{
		bool Starts(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

		// the 8 hex digits that follow a_after in the line ("" when there are none)
		std::string HexAfter(const std::string& s, const std::string& a_after, std::size_t a_from = 0)
		{
			auto p = s.find(a_after, a_from);
			if (p == std::string::npos) {
				return {};
			}
			p += a_after.size();
			if (p + 8 > s.size()) {
				return {};
			}
			for (std::size_t i = p; i < p + 8; ++i) {
				if (!std::isxdigit(static_cast<unsigned char>(s[i]))) {
					return {};
				}
			}
			return s.substr(p, 8);
		}

		// Label()'s form ID: `"Name" [EditorID] 0001A66B <Plugin.esp>` -> the digits before " <", from a_from on
		std::string LabelId(const std::string& s, std::size_t a_from)
		{
			for (auto p = s.find(" <", a_from); p != std::string::npos; p = s.find(" <", p + 1)) {
				if (p >= 8 && p - 8 >= a_from) {
					const auto id = s.substr(p - 8, 8);
					if (std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::isxdigit(c) != 0; })) {
						return id;
					}
				}
			}
			return {};
		}

		struct Place
		{
			std::string cell, world;
			bool        inside = false, hasGrid = false;
			int         x = 0, y = 0;
			bool        known() const { return !cell.empty(); }
		};
		Place ReadPlace(const std::string& s, std::size_t a_from)
		{
			Place      o;
			const auto c = s.find("cell ", a_from);
			if (c == std::string::npos) {
				return o;
			}
			o.cell = LabelId(s, c);
			o.inside = s.find("(interior)", c) != std::string::npos;
			if (const auto g = s.find("(exterior grid ", c); g != std::string::npos) {
				o.hasGrid = std::sscanf(s.c_str() + g, "(exterior grid %d,%d)", &o.x, &o.y) == 2;
			}
			if (const auto w = s.find("| worldspace ", c); w != std::string::npos) {
				o.world = LabelId(s, w);
			}
			return o;
		}
		// in the player's cell, or outdoors at most a_cells cells away
		bool Here(const Place& a_p, const Place& a_player, int a_cells = 1)
		{
			if (!a_p.known() || !a_player.known()) {
				return false;
			}
			if (a_p.cell == a_player.cell) {
				return true;
			}
			return !a_player.inside && a_p.hasGrid && a_player.hasGrid && a_p.world == a_player.world && std::abs(a_p.x - a_player.x) <= a_cells &&
			       std::abs(a_p.y - a_player.y) <= a_cells;
		}

		std::string Cut(const std::string& s, std::size_t a_max) { return s.size() <= a_max ? s : s.substr(0, a_max) + "..."; }

		struct Person
		{
			std::string label, ref, state, package, scene;
			double      distance = -1;
		};
		struct Quest
		{
			std::string              head, status;
			std::vector<std::string> objectives, scenes, aliases;
			double                   score = 0;
			std::vector<std::string> why;
			void                     add(double a_s, const std::string& a_w)
			{
				score += a_s;
				if (why.size() < 6 && std::find(why.begin(), why.end(), a_w) == why.end()) {
					why.push_back(a_w);
				}
			}
		};
	}

	std::vector<Found> FindReports(const std::vector<std::filesystem::path>& a_folders)
	{
		namespace fs = std::filesystem;
		std::vector<Found> out;
		for (const auto& dir : a_folders) {
			std::error_code ec;
			for (fs::directory_iterator it(dir / "Snapshot", fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
				const auto p = it->path() / "Snapshot report.txt";
				std::error_code e2;
				if (it->is_directory(e2) && fs::is_regular_file(p, e2)) {
					out.push_back({ p, fs::last_write_time(p, e2) });
				}
			}
			ec.clear();
			for (fs::directory_iterator it(dir / "ReSaverHelper", fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
				const auto n = it->path().filename().string();
				std::error_code e2;
				if (Starts(n, "report_") && it->path().extension() == ".txt") {
					out.push_back({ it->path(), fs::last_write_time(it->path(), e2) });
				}
			}
		}
		std::sort(out.begin(), out.end(), [](const Found& a, const Found& b) { return a.time > b.time; });
		return out;
	}

	std::string Digest(const std::filesystem::path& a_report, std::size_t a_quests, std::string& a_error)
	{
		std::ifstream f(a_report, std::ios::binary);
		if (!f) {
			a_error = "could not open the report";
			return {};
		}
		enum class In
		{
			kTop,
			kPlayer,
			kFollowers,
			kPeople,
			kQuests,
			kScenes,
			kOther
		} in = In::kTop;
		const std::string        bar(80, '='), dash(80, '-');
		std::vector<std::string> top, sections, player;
		std::vector<Person>      people;
		std::set<std::string>    followers;
		std::vector<Quest>       quests;
		Place                    where;
		std::string              line;
		bool                     title = false;  // a section title stands between two bars
		std::string              scenes;  // Snapshot 21: SCENES NEAR YOU, as it is
		std::size_t              n = 0;
		bool                     fresh = false;  // the next line starts a block (after a line of dashes)
		Person*                  person = nullptr;
		while (std::getline(f, line)) {
			++n;
			while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
				line.pop_back();
			}
			if (line == bar) {
				title = !title;
				continue;
			}
			if (title) {
				if (!line.empty() && line[0] != ' ') {
					sections.push_back(std::to_string(n) + ": " + Cut(line, 100));
					in = Starts(line, "PLAYER") ? In::kPlayer : Starts(line, "FOLLOWERS") ? In::kFollowers : Starts(line, "NPCs") || Starts(line, "NPCS") ? In::kPeople
					     : Starts(line, "RUNNING QUESTS") ? In::kQuests : Starts(line, "SCENES NEAR YOU") ? In::kScenes : In::kOther;
					person = nullptr;
				}
				continue;
			}
			if (line == dash) {
				fresh = true;
				continue;
			}
			switch (in) {
			case In::kTop:
				if (!line.empty() && top.size() < 8) {
					top.push_back(line);
				}
				break;
			case In::kPlayer:
				if (player.size() < 40 && (Starts(line, "\"") || Starts(line, "  race") || Starts(line, "  position") || Starts(line, "  where") || Starts(line, "  state") || Starts(line, "  scene") ||
											  Starts(line, "  CURRENT PACKAGE"))) {
					player.push_back(Cut(line, 500));
				}
				if (Starts(line, "  where") && !where.known()) {
					where = ReadPlace(line, 0);
				}
				break;
			case In::kFollowers:
				if (fresh && Starts(line, "\"")) {
					followers.insert(HexAfter(line, " ref "));
				}
				break;
			case In::kPeople:
				if (fresh && Starts(line, "\"")) {
					people.push_back({});
					person = &people.back();
					person->ref = HexAfter(line, " ref ");
					person->label = line.substr(0, line.find(" <"));
				} else if (person) {
					if (const auto d = line.find("distance to player "); d != std::string::npos && person->distance < 0) {
						person->distance = std::atof(line.c_str() + d + 19);
						if (line.find("3D loaded false") != std::string::npos) {
							person->state += " NOT LOADED";
						}
					} else if (Starts(line, "  state") && person->state.find("DEAD") == std::string::npos) {
						if (line.find("dead true") != std::string::npos) person->state += " DEAD";
						if (line.find("disabled true") != std::string::npos) person->state += " DISABLED";
						if (line.find("in combat true") != std::string::npos) person->state += " in combat";
						if (line.find("AI enabled false") != std::string::npos) person->state += " AI SWITCHED OFF";
					} else if (Starts(line, "  CURRENT PACKAGE")) {
						person->package = Cut(line.substr(18), 160);
					} else if (Starts(line, "  scene") || Starts(line, "  CURRENT SCENE")) {
						person->scene = Cut(line.substr(2), 200);
					}
				}
				break;
			case In::kScenes:
				if (scenes.size() < 16000) {
					scenes += line + "\n";
				}
				break;
			case In::kQuests:
				if (Starts(line, "QUEST ")) {
					quests.push_back({});
					quests.back().head = line;
				} else if (!quests.empty()) {
					auto& q = quests.back();
					if (Starts(line, "  stage")) q.status = line;
					else if (Starts(line, "  objective")) q.objectives.push_back(line);
					else if (Starts(line, "  scene")) q.scenes.push_back(line);
					else if (Starts(line, "  alias")) q.aliases.push_back(line);
				}
				break;
			default:
				break;
			}
			if (!line.empty()) {
				fresh = false;
			}
		}
		if (player.empty() || quests.empty()) {
			a_error = "this is not a Snapshot report (no player and quests in it)";
			return {};
		}
		std::sort(people.begin(), people.end(), [](const Person& a, const Person& b) { return a.distance < b.distance; });
		std::map<std::string, const Person*> byRef;
		for (const auto& p : people) {
			byRef.emplace(p.ref, &p);
		}

		for (auto& q : quests) {
			std::vector<std::string> keep;
			int                      here = 0;
			for (const auto& a : q.aliases) {
				const auto ref = HexAfter(a, " ref ");
				if (ref.empty() || ref == "00000014") {
					continue;
				}
				const auto at = a.find("  @ cell");
				const auto pit = byRef.find(ref);
				const bool mate = followers.contains(ref);
				const bool near = mate || (pit != byRef.end() && (where.inside || pit->second->distance <= 5000)) || (at != std::string::npos && Here(ReadPlace(a, at), where));
				if (!near) {
					continue;
				}
				std::string t = Cut(a.substr(0, at == std::string::npos ? a.size() : at), 170);
				if (pit != byRef.end()) {
					char b[48];
					std::snprintf(b, sizeof(b), ", %.0f units away", pit->second->distance);
					t += b + pit->second->state;
				}
				keep.push_back(t);
				if (mate) {
					q.add(2, "a follower of the player is in it");
				} else if (++here <= 4) {
					const double d = pit != byRef.end() ? pit->second->distance : 3000;
					q.add(12 + 15 * (1 - std::min(d, 5000.0) / 5000), "one of its people or objects is here");
				}
			}
			if (here && !q.scenes.empty()) {
				q.add(60, "one of its scenes plays and its people are here");
			}
			if (here && std::any_of(q.objectives.begin(), q.objectives.end(), [](const std::string& o) { return o.find("DISPLAYED") != std::string::npos; })) {
				q.add(25, "it shows an objective now");
			}
			if (q.score > 0 && q.status.find("active in journal true") != std::string::npos) {
				q.add(10, "the player follows it in the journal");
			}
			if (q.score > 0 && Starts(q.head, "QUEST \"\"")) {
				q.score -= 4;
			}
			q.aliases = std::move(keep);
		}
		std::vector<const Quest*> order;
		for (const auto& q : quests) {
			if (q.score > 0) {
				order.push_back(&q);
			}
		}
		std::stable_sort(order.begin(), order.end(), [](const Quest* a, const Quest* b) { return a->score > b->score; });

		std::string o;
		for (const auto& t : top) {
			o += t + "\n";
		}
		o += "\nPLAYER\n";
		for (const auto& t : player) {
			o += t + "\n";
		}
		o += "\nPEOPLE AND CREATURES NEAR THE PLAYER (" + std::to_string(people.size()) + "), nearest first\n";
		for (std::size_t i = 0; i < people.size() && i < 30; ++i) {
			const auto& p = people[i];
			char        b[48];
			std::snprintf(b, sizeof(b), ", %.0f units", p.distance);
			o += "  " + p.label + b + (followers.contains(p.ref) ? ", follower" : "") + (p.state.empty() ? "" : "  <--" + p.state) + "\n";
			if (!p.scene.empty()) {
				o += "    " + p.scene + "\n";
			}
			if (!p.package.empty()) {
				o += "    package" + p.package + "\n";
			}
		}
		if (!scenes.empty()) {
			o += "\nSCENES NEAR THE PLAYER (playing ones first)\n" + scenes;
		}
		o += "\nRUNNING QUESTS WITH SOMETHING NEAR THE PLAYER (" + std::to_string(order.size()) + " of " + std::to_string(quests.size()) + " running), the likeliest first\n";
		for (std::size_t i = 0; i < order.size() && i < a_quests && o.size() < 45000; ++i) {
			const auto& q = *order[i];
			o += "\n" + q.head + "\n" + Cut(q.status, 260) + "\n";
			std::string w;
			for (const auto& x : q.why) {
				w += (w.empty() ? "" : "; ") + x;
			}
			o += "  here because: " + w + "\n";
			for (const auto& s : q.scenes) {
				o += s + "\n";
			}
			for (std::size_t k = 0; k < q.objectives.size() && k < 20; ++k) {
				o += Cut(q.objectives[k], 200) + "\n";
			}
			for (std::size_t k = 0; k < q.aliases.size() && k < 14; ++k) {
				o += q.aliases[k] + "\n";
			}
		}
		if (order.size() > a_quests) {
			o += "\nLESS LIKELY:\n";
			for (std::size_t i = a_quests; i < order.size() && i < a_quests + 30; ++i) {
				o += "  " + order[i]->head.substr(6) + "\n";
			}
		}
		o += "\nTHE WHOLE REPORT (read_log with from_line and count), sections by line:\n";
		for (const auto& s : sections) {
			o += "  " + s + "\n";
		}
		return o;
	}
}
