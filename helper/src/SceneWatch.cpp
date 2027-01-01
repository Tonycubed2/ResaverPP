#include "PCH.h"
#include "SceneWatch.h"

#include "Game.h"
#include "Nearby.h"
#include "SceneLive.h"
#include "Settings.h"

#include <cmath>
#include <ctime>
#include <map>
#include <sstream>

namespace SceneWatch
{
	namespace
	{
		using Stop_t = void (*)(RE::BGSScene*, bool);
		Stop_t            g_original = nullptr;
		std::atomic<bool> g_hooked{ false };

		struct Note
		{
			RE::FormID    scene;
			std::uint32_t phase, phases;
			int           stage;
			bool          natural;
		};
		std::mutex        g_lock;
		std::vector<Note> g_notes;  // from the hook, looked at by the next tick
		std::vector<Cut>  g_cuts;   // newest last
		struct Later
		{
			RE::FormID                            scene;
			std::chrono::steady_clock::time_point until;
		};
		std::vector<Later>                  g_reason;  // the reason is not known yet: a fight shows a moment later
		std::map<RE::FormID, std::uint32_t> g_seen;    // without the hook: the phase each playing scene was in
		std::vector<std::string>            g_others;  // lines of other characters in the file
		bool                                g_dirty = false;
		std::map<RE::FormID, int>           g_tried;  // continued by itself: at most twice per scene and session
		std::chrono::steady_clock::time_point g_calmSince{};

		constexpr std::size_t kKeep = 60;

		void StopHook(RE::BGSScene* a_scene, bool a_start)
		{
			if (a_scene && !a_start && a_scene->isPlaying && !a_scene->isShuttingDown && Game::InGame()) {
				const auto count = a_scene->phases.size();
				const auto at = a_scene->currentPhaseIndex;
				std::scoped_lock l(g_lock);
				if (g_notes.size() < 500) {
					g_notes.push_back({ a_scene->GetFormID(), at == 0xFFFFFFFF ? 0 : at, count, a_scene->parentQuest ? a_scene->parentQuest->GetCurrentStageID() : 0,
						at != 0xFFFFFFFF && at >= count });
				}
			}
			g_original(a_scene, a_start);
		}

		// push rdi / sub rsp, 40h / mov qword ptr [rsp+20h], -2: 15 bytes that can run anywhere; a 14-byte jump goes over them
		bool Hook()
		{
			static constexpr std::array<std::uint8_t, 15> entry{ 0x40, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0xC7, 0x44, 0x24, 0x20, 0xFE, 0xFF, 0xFF, 0xFF };
			if (!REL::Module::IsAE()) {
				return false;
			}
			const auto at = REL::ID(24140).address();
			if (!at || std::memcmp(reinterpret_cast<const void*>(at), entry.data(), entry.size()) != 0) {
				return false;
			}
			auto jump = [](std::uint8_t* a_to, std::uintptr_t a_target) {
				static constexpr std::uint8_t op[6]{ 0xFF, 0x25, 0, 0, 0, 0 };
				std::memcpy(a_to, op, 6);
				std::memcpy(a_to + 6, &a_target, 8);
			};
			auto* gate = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
			if (!gate) {
				return false;
			}
			std::memcpy(gate, entry.data(), entry.size());
			jump(gate + entry.size(), at + entry.size());
			g_original = reinterpret_cast<Stop_t>(gate);
			std::array<std::uint8_t, 15> patch{};
			jump(patch.data(), reinterpret_cast<std::uintptr_t>(&StopHook));
			patch[14] = 0x90;
			REL::safe_write(at, patch.data(), patch.size());
			FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<const void*>(at), patch.size());
			return true;
		}

		std::filesystem::path File()
		{
			const auto d = SKSE::log::log_directory();
			return d ? *d / "ReSaverHelper" / "CutOffScenes.txt" : std::filesystem::path();
		}

		std::string PlayerName()
		{
			const auto* p = RE::PlayerCharacter::GetSingleton();
			std::string n = p && p->GetName() ? p->GetName() : "";
			std::ranges::replace(n, '\t', ' ');
			return n;
		}

		std::string PluginOf(RE::FormID a_id)
		{
			const auto* f = RE::TESForm::LookupByID(a_id);
			const auto* file = f ? f->GetFile(0) : nullptr;
			return file ? std::string(file->GetFilename()) : std::string("?");
		}

		// g_lock held, main thread
		void Save()
		{
			g_dirty = false;
			const auto p = File();
			if (p.empty()) {
				return;
			}
			std::error_code ec;
			std::filesystem::create_directories(p.parent_path(), ec);
			std::ofstream f(p, std::ios::binary | std::ios::trunc);
			for (const auto& l : g_others) {
				f << l << "\n";
			}
			for (const auto& c : g_cuts) {
				f << PlayerName() << '\t' << std::format("{:08X}\t{}\t{:08X}\t{}\t{}\t{}\t{:.5f}\t{}\t{}\t{}\t{}", c.scene, PluginOf(c.scene), c.quest, c.phase, c.phases, c.stage, c.day,
					c.when, c.questScene ? 1 : 0, c.sure ? 1 : 0, c.why)
				  << "\n";
			}
		}

		float Today()
		{
			const auto* c = RE::Calendar::GetSingleton();
			return c ? c->GetCurrentGameTime() : 0.0f;
		}

		// why it was cut off, as far as one can see now ("" = not known)
		std::string Reason(const RE::BGSScene* a_scene, const SceneLive::Fills& a_fills)
		{
			const auto* q = a_scene->parentQuest;
			if (q && !Game::Running(const_cast<RE::TESQuest*>(q))) {
				return "its quest ended";
			}
			auto* mtm = RE::MenuTopicManager::GetSingleton();
			const auto talking = mtm ? mtm->speaker.get() : nullptr;
			for (const auto id : a_scene->actors) {
				const auto r = SceneLive::FillOf(a_fills, id);
				auto*      a = r ? r->As<RE::Actor>() : nullptr;
				if (!a || a->IsPlayerRef()) {
					continue;
				}
				if (a->IsDead()) {
					return SceneLive::RefName(a) + " died";
				}
				if (a->IsInCombat()) {
					return "a fight";
				}
				if (talking && talking.get() == a) {
					return "somebody talked to " + SceneLive::RefName(a);
				}
			}
			const auto* player = RE::PlayerCharacter::GetSingleton();
			return player && player->IsInCombat() ? "a fight" : "";
		}

		bool Here(const RE::BGSScene* a_scene, const SceneLive::Fills& a_fills, float a_far)
		{
			const auto* player = RE::PlayerCharacter::GetSingleton();
			for (const auto id : a_scene->actors) {
				if (const auto r = SceneLive::FillOf(a_fills, id); r && (r.get() == player || SceneLive::Distance(r.get()) <= a_far)) {
					if (r.get() != player || a_scene->actors.size() == 1) {
						return true;
					}
				}
			}
			return false;
		}

		// g_lock held, main thread
		void Took(const Note& a_note, bool a_sure)
		{
			std::erase_if(g_cuts, [&](const Cut& c) { return c.scene == a_note.scene; });
			std::erase_if(g_reason, [&](const Later& r) { return r.scene == a_note.scene; });
			g_dirty = true;
			if (a_note.natural) {
				return;  // it ran to its end
			}
			auto* sc = RE::TESForm::LookupByID<RE::BGSScene>(a_note.scene);
			if (!sc || !sc->parentQuest || a_note.phases == 0) {
				return;
			}
			auto*      q = sc->parentQuest;
			const auto fills = SceneLive::FillsOf(q);
			if (!Here(sc, fills, 8000.0f)) {
				return;  // somewhere else in the world: the game starts and stops those all the time
			}
			Cut c;
			c.scene = a_note.scene;
			c.quest = q->GetFormID();
			c.phase = std::min(a_note.phase, a_note.phases - 1);
			c.phases = a_note.phases;
			c.stage = a_note.stage;
			c.day = Today();
			c.when = static_cast<std::int64_t>(std::time(nullptr));
			c.questScene = !q->objectives.empty() || static_cast<int>(q->GetType()) != 0;
			c.sure = a_sure;
			c.why = Reason(sc, fills);
			if (c.why.empty()) {
				g_reason.push_back({ c.scene, std::chrono::steady_clock::now() + 4s });
			}
			spdlog::info("Scene cut off: {} in phase {} of {}, quest {} at stage {}{}{}", SceneLive::Label(sc), c.phase + 1, c.phases, SceneLive::Label(q), c.stage,
				c.why.empty() ? "" : ", because of ", c.why);
			g_cuts.push_back(std::move(c));
			if (g_cuts.size() > kKeep) {
				// town talk goes first
				const auto it = std::ranges::find_if(g_cuts, [](const Cut& x) { return !x.questScene; });
				g_cuts.erase(it == g_cuts.end() ? g_cuts.begin() : it);
			}
		}

		void Tick()
		{
			if (!Game::InGame()) {
				return;
			}
			auto* dh = RE::TESDataHandler::GetSingleton();
			auto* ui = RE::UI::GetSingleton();
			if (!dh || !ui) {
				return;
			}
			RE::FormID goOn = 0;
			{
				std::scoped_lock l(g_lock);
				const auto       notes = std::exchange(g_notes, {});
				for (const auto& n : notes) {
					Took(n, true);
				}
				if (!g_hooked) {
					std::map<RE::FormID, std::uint32_t> now;
					for (const auto* sc : dh->GetFormArray<RE::BGSScene>()) {
						if (sc && sc->isPlaying) {
							now.emplace(sc->GetFormID(), sc->currentPhaseIndex);
						}
					}
					for (const auto& [id, phase] : g_seen) {
						if (!now.contains(id)) {
							const auto* sc = RE::TESForm::LookupByID<RE::BGSScene>(id);
							const auto  count = sc ? sc->phases.size() : 0;
							Took({ id, phase == 0xFFFFFFFF ? 0 : phase, count, sc && sc->parentQuest ? sc->parentQuest->GetCurrentStageID() : 0, phase != 0xFFFFFFFF && phase + 1 >= count },
								false);
						}
					}
					g_seen = std::move(now);
				}
				const auto t = std::chrono::steady_clock::now();
				for (auto& r : g_reason) {
					const auto  it = std::ranges::find_if(g_cuts, [&](const Cut& c) { return c.scene == r.scene; });
					const auto* sc = RE::TESForm::LookupByID<RE::BGSScene>(r.scene);
					if (it == g_cuts.end() || !sc) {
						r.scene = 0;
						continue;
					}
					it->why = Reason(sc, SceneLive::FillsOf(sc->parentQuest));
					if (!it->why.empty() || t > r.until) {
						if (it->why.empty()) {
							it->why = "a script or another scene";
						}
						spdlog::info("Scene {:08X} was cut off because of: {}", r.scene, it->why);
						r.scene = 0;
						g_dirty = true;
					}
				}
				std::erase_if(g_reason, [](const Later& r) { return !r.scene; });
				if (g_dirty) {
					Save();
				}

				// ---- on by itself (bContinueScenes): only quest scenes a fight cut off, here, everybody well, the quest as it was
				const auto* player = RE::PlayerCharacter::GetSingleton();
				if (player->IsInCombat() || ui->GameIsPaused()) {
					g_calmSince = {};
				} else if (g_calmSince == std::chrono::steady_clock::time_point{}) {
					g_calmSince = t;
				}
				if (Settings::Get().continueScenes && g_calmSince != std::chrono::steady_clock::time_point{} && t - g_calmSince > 5s) {
					for (auto it = g_cuts.rbegin(); it != g_cuts.rend() && !goOn; ++it) {
						const auto& c = *it;
						if (!c.questScene || c.why != "a fight" || !c.sure || std::time(nullptr) - c.when > 900 || g_tried[c.scene] >= 2) {
							continue;
						}
						auto* sc = RE::TESForm::LookupByID<RE::BGSScene>(c.scene);
						if (!sc || sc->isPlaying || !sc->parentQuest || !Game::Running(sc->parentQuest) || sc->parentQuest->GetCurrentStageID() != c.stage) {
							continue;
						}
						const auto fills = SceneLive::FillsOf(sc->parentQuest);
						bool       well = true;
						for (std::uint32_t i = 0; i < sc->actors.size(); ++i) {
							const auto r = SceneLive::FillOf(fills, sc->actors[i]);
							const bool optional = i < sc->actorFlags.size() && sc->actorFlags[i].any(RE::SCENE_ACTOR_FLAG::kOptional);
							if (r ? (!r->IsPlayerRef() && (!SceneLive::Trouble(r.get()).empty() || r->GetCurrentScene() || SceneLive::Distance(r.get()) > 5000.0f)) : !optional) {
								well = false;
							}
						}
						if (well) {
							goOn = c.scene;
							++g_tried[c.scene];
						}
					}
				}
			}
			if (goOn) {
				spdlog::info("Scene {:08X}: the fight is over, it goes on by itself", goOn);
				std::thread([goOn] {
					const auto r = Nearby::SceneDo(goOn, "resume");
					spdlog::info("Scene {:08X}: {}", goOn, r);
				}).detach();
			}
		}
	}

	bool Hooked() { return g_hooked; }

	void Install()
	{
		static bool once = false;
		if (std::exchange(once, true)) {
			return;
		}
		g_hooked = Hook();
		spdlog::info("Scene watch: {}", g_hooked ? "on (the scene's end is hooked)" : "on (looking twice a second: the scene's end could not be hooked in this game version)");
		std::thread([] {
			while (true) {
				std::this_thread::sleep_for(500ms);
				if (Game::InGame()) {
					Game::RunOnMain([] {
						try {
							Tick();
						} catch (const std::exception& e) {
							spdlog::error("Scene watch: {}", e.what());
						}
					});
				}
			}
		}).detach();
	}

	void OnPreLoad()
	{
		std::scoped_lock l(g_lock);
		g_notes.clear();
		g_cuts.clear();
		g_reason.clear();
		g_seen.clear();
		g_tried.clear();
		g_others.clear();
	}

	void OnLoaded()
	{
		std::scoped_lock l(g_lock);
		g_notes.clear();
		g_cuts.clear();
		g_others.clear();
		std::ifstream f(File(), std::ios::binary);
		const auto    me = PlayerName();
		const auto    today = Today();
		for (std::string line; std::getline(f, line);) {
			while (!line.empty() && line.back() == '\r') {
				line.pop_back();
			}
			std::vector<std::string> p;
			std::istringstream       in(line);
			for (std::string x; std::getline(in, x, '\t');) {
				p.push_back(x);
			}
			if (p.size() < 11) {
				continue;
			}
			if (p[0] != me) {
				if (g_others.size() < 600) {
					g_others.push_back(line);
				}
				continue;
			}
			Cut c;
			c.scene = static_cast<RE::FormID>(std::strtoul(p[1].c_str(), nullptr, 16));
			c.quest = static_cast<RE::FormID>(std::strtoul(p[3].c_str(), nullptr, 16));
			c.phase = static_cast<std::uint32_t>(std::atoi(p[4].c_str()));
			c.phases = static_cast<std::uint32_t>(std::atoi(p[5].c_str()));
			c.stage = std::atoi(p[6].c_str());
			c.day = static_cast<float>(std::atof(p[7].c_str()));
			c.when = std::atoll(p[8].c_str());
			c.questScene = p[9] == "1";
			c.sure = p[10] == "1";
			c.why = p.size() > 11 ? p[11] : "";
			const auto* sc = RE::TESForm::LookupByID<RE::BGSScene>(c.scene);
			// a later game time: it happened after this save was made, so here it did not happen
			if (!sc || PluginOf(c.scene) != p[2] || sc->phases.size() != c.phases || c.day > today + 0.0005f) {
				if (c.day > today + 0.0005f && g_others.size() < 600) {
					g_others.push_back(line);  // kept for that later save
				}
				continue;
			}
			std::erase_if(g_cuts, [&](const Cut& x) { return x.scene == c.scene; });
			g_cuts.push_back(std::move(c));
		}
		spdlog::info("Scene watch: {} cut-off scene(s) of this character remembered", g_cuts.size());
	}

	std::vector<Cut> List()
	{
		std::scoped_lock l(g_lock);
		std::vector<Cut> out;
		for (auto it = g_cuts.rbegin(); it != g_cuts.rend(); ++it) {
			const auto* sc = RE::TESForm::LookupByID<RE::BGSScene>(it->scene);
			if (sc && !sc->isPlaying && sc->parentQuest && Game::Running(sc->parentQuest)) {
				out.push_back(*it);
			}
		}
		std::ranges::stable_sort(out, [](const Cut& a, const Cut& b) { return a.questScene > b.questScene; });
		return out;
	}

	std::optional<Cut> Find(RE::FormID a_scene)
	{
		std::scoped_lock l(g_lock);
		const auto       it = std::ranges::find_if(g_cuts, [&](const Cut& c) { return c.scene == a_scene; });
		return it == g_cuts.end() ? std::nullopt : std::optional<Cut>(*it);
	}

	void Forget(RE::FormID a_scene)
	{
		std::scoped_lock l(g_lock);
		g_dirty |= std::erase_if(g_cuts, [&](const Cut& c) { return c.scene == a_scene; }) != 0;
	}

	std::string Text(std::size_t a_max)
	{
		std::string o;
		std::size_t n = 0;
		const auto  list = List();
		for (const auto& c : list) {
			if (++n > a_max) {
				o += std::format("  ... and {} more (command SCENES)\n", list.size() - a_max);
				break;
			}
			const auto* sc = RE::TESForm::LookupByID<RE::BGSScene>(c.scene);
			const auto  fills = SceneLive::FillsOf(sc->parentQuest);
			const auto  min = (static_cast<std::int64_t>(std::time(nullptr)) - c.when) / 60;
			o += std::format("  scene {}{}: cut off in phase {} of {} by {}, {}\n", SceneLive::Label(sc), c.questScene ? "" : " (talk, not a quest's scene)", c.phase + 1, c.phases,
				c.why.empty() ? "something" : c.why, min < 1 ? "just now" : min < 120 ? std::format("{} minutes ago", min) : std::format("{} hours ago", min / 60));
			const auto stage = static_cast<int>(sc->parentQuest->GetCurrentStageID());
			o += "    of quest " + SceneLive::Label(sc->parentQuest) + std::format(", stage {}", stage) +
			     (stage != c.stage ? std::format(" (it was {}: the quest has moved on since, the scene may not be needed any more)", c.stage) : std::string()) + "\n    actors: ";
			std::string who;
			for (const auto id : sc->actors) {
				const auto r = SceneLive::FillOf(fills, id);
				who += (who.empty() ? "" : "; ") + (r ? r->IsPlayerRef() ? std::string("the player") : SceneLive::RefName(r.get()) + ", " + SceneLive::DistText(r.get()) : std::string("nobody"));
				if (r && !r->IsPlayerRef()) {
					if (const auto t = SceneLive::Trouble(r.get()); !t.empty()) {
						who += " <-- " + t;
					}
				}
			}
			o += who + "\n";
		}
		return o;
	}
}
