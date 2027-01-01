#include "PCH.h"
#include "Nearby.h"

#include "Game.h"
#include "SceneLive.h"
#include "SceneWatch.h"

#include <algorithm>
#include <map>
#include <set>

#undef GetObject  // wingdi.h: RE::BSScript::Variable::GetObject

namespace Nearby
{
	namespace
	{
		using VM = RE::BSScript::Internal::VirtualMachine;
		using namespace SceneLive;

		std::string S(const char* a) { return a ? a : ""; }

		std::string Plugin(const RE::TESForm* a_form)
		{
			const auto* f = a_form ? a_form->GetFile(0) : nullptr;
			return f ? std::string(f->GetFilename()) : std::string("made in game");
		}

		// "ms13 alias Arvel" for every alias the reference fills
		std::vector<std::pair<RE::TESQuest*, std::string>> AliasesOf(RE::TESObjectREFR* a_ref)
		{
			std::vector<std::pair<RE::TESQuest*, std::string>> out;
			if (auto* x = a_ref->extraList.GetByType<RE::ExtraAliasInstanceArray>()) {
				RE::BSReadLockGuard l{ x->lock };
				for (const auto* i : x->aliases) {
					if (i && i->quest && i->alias) {
						out.emplace_back(i->quest, S(i->alias->aliasName.c_str()));
					}
				}
			}
			return out;
		}

		// the scripts on a reference that point at a quest or a scene: how the game's own trigger boxes start things
		struct ScriptLink
		{
			std::string               script, text;
			std::vector<RE::TESQuest*> quests;
		};
		std::vector<ScriptLink> LinksOf(RE::TESObjectREFR* a_ref)
		{
			std::vector<ScriptLink> out;
			auto*                   vm = VM::GetSingleton();
			auto*                   policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
			if (!policy) {
				return out;
			}
			const auto handle = policy->GetHandleForObject(a_ref->GetFormType(), a_ref);
			if (handle == policy->EmptyHandle()) {
				return out;
			}
			std::vector<RE::BSTSmartPointer<RE::BSScript::Object>> objs;
			{
				RE::BSSpinLockGuard l(vm->attachedScriptsLock);
				if (const auto it = vm->attachedScripts.find(handle); it != vm->attachedScripts.end()) {
					for (auto& s : it->second) {
						if (auto* o = s.get()) {
							objs.emplace_back(o);
						}
					}
				}
			}
			for (auto& o : objs) {
				ScriptLink link;
				link.script = o->GetTypeInfo() ? S(o->GetTypeInfo()->GetName()) : "?";
				int guard = 0;
				for (const auto* t = o->GetTypeInfo(); t && guard++ < 20; t = t->GetParent()) {
					if (!t->IsLinkedValid()) {
						break;
					}
					const auto* p = t->GetPropertyIter();
					for (std::uint32_t i = 0; p && i < t->GetNumProperties(); ++i) {
						const auto* v = o->GetProperty(p[i].name);
						if (!v) {
							continue;
						}
						std::string val;
						if (v->IsInt()) {
							val = std::to_string(v->GetSInt());
						} else if (v->IsBool()) {
							val = v->GetBool() ? "true" : "false";
						} else if (v->IsObject()) {
							const auto x = v->GetObject();
							if (!x) {
								continue;
							}
							if (auto* q = static_cast<RE::TESQuest*>(x->Resolve(static_cast<RE::VMTypeID>(RE::FormType::Quest)))) {
								val = "quest " + Label(q);
								link.quests.push_back(q);
							} else if (auto* sc = static_cast<RE::BGSScene*>(x->Resolve(static_cast<RE::VMTypeID>(RE::FormType::Scene)))) {
								val = "scene " + Label(sc);
								if (sc->parentQuest) {
									link.quests.push_back(sc->parentQuest);
								}
							}
						}
						if (!val.empty() && link.text.size() < 400) {
							link.text += (link.text.empty() ? "" : ", ") + S(p[i].name.c_str()) + " = " + val;
						}
					}
				}
				if (!link.quests.empty()) {
					out.push_back(std::move(link));
				}
			}
			return out;
		}

		const char* ObjState(RE::QUEST_OBJECTIVE_STATE a_s)
		{
			switch (a_s) {
			case RE::QUEST_OBJECTIVE_STATE::kDisplayed:
				return "SHOWN NOW";
			case RE::QUEST_OBJECTIVE_STATE::kCompleted:
			case RE::QUEST_OBJECTIVE_STATE::kCompletedDisplayed:
				return "completed";
			case RE::QUEST_OBJECTIVE_STATE::kFailed:
			case RE::QUEST_OBJECTIVE_STATE::kFailedDisplayed:
				return "failed";
			default:
				return "not shown yet";
			}
		}

		bool SceneNear(const RE::BGSScene* a_scene, const Fills& a_fills, float a_radius)
		{
			for (const auto id : a_scene->actors) {
				if (const auto r = FillOf(a_fills, id); r && !r->IsPlayerRef() && Distance(r.get()) <= a_radius) {
					return true;
				}
			}
			return false;
		}

		// the quest's stages: one list with its first node inside TESQuest (see LiveInfo::ReadQuest); flag 1 = done
		// (SkyrimSE.exe 1.6.1170 0x3da8f0 sets it when a stage is set)
		std::string StagesText(const RE::TESQuest* a_quest)
		{
			struct Node
			{
				RE::TESQuestStage* item;
				Node*              next;
			};
			std::map<std::uint16_t, std::uint8_t> stages;
			for (const auto* n = reinterpret_cast<const Node*>(&a_quest->executedStages); n && stages.size() < 4096; n = n->next) {
				if (n->item) {
					stages.emplace(n->item->data.index, static_cast<std::uint8_t>(n->item->data.flags.underlying()));
				}
			}
			std::string o;
			for (const auto& [i, f] : stages) {
				o += (o.empty() ? "" : ", ") + std::to_string(i) + ((f & 1) ? " done" : "") + ((f & 2) ? " (start-up)" : "") + ((f & 4) ? " (shut-down)" : "");
				if (o.size() > 900) {
					o += ", ...";
					break;
				}
			}
			return o.empty() ? "none" : o;
		}

		struct Hit
		{
			RE::TESQuest*            quest = nullptr;
			float                    score = 0;
			float                    nearest = kFar;
			bool                     running = false;
			std::vector<std::string> why;
			void                     add(float a_score, const std::string& a_why)
			{
				score += a_score;
				if (why.size() < 8 && std::find(why.begin(), why.end(), a_why) == why.end()) {
					why.push_back(a_why);
				}
			}
		};

		std::string QuestText(const Hit& a_hit, float a_radius)
		{
			auto*       q = a_hit.quest;
			const auto  fills = FillsOf(q);
			std::string o = "QUEST " + Label(q) + "  <" + Plugin(q) + ">\n";
			o += std::format("  {}; current stage {}{}{}\n", a_hit.running ? "running" : q->IsStarting() ? "STARTING" : q->IsStopping() ? "STOPPING" : "NOT RUNNING",
				q->GetCurrentStageID(), q->IsCompleted() ? "; completed" : "", q->IsActive() ? "; the player follows it in the journal" : "");
			std::string why;
			for (const auto& w : a_hit.why) {
				why += (why.empty() ? "" : "; ") + w;
			}
			if (!why.empty()) {
				o += "  here because: " + why + "\n";
			}
			o += "  stages: " + StagesText(q) + "\n";
			int shown = 0;
			for (const auto* ob : q->objectives) {
				if (!ob || ++shown > 25) {
					continue;
				}
				o += std::format("  objective {} ({}): {}", ob->index, ObjState(ob->state.get()), S(ob->displayText.c_str()));
				if (ob->state.get() == RE::QUEST_OBJECTIVE_STATE::kDisplayed && ob->targets) {
					for (std::uint32_t i = 0; i < ob->numTargets && i < 6; ++i) {
						if (!ob->targets[i]) {
							continue;
						}
						const auto r = FillOf(fills, ob->targets[i]->alias);
						o += " -> " + AliasName(q, ob->targets[i]->alias) + ": " + (r ? RefName(r.get()) + ", " + DistText(r.get()) : std::string("EMPTY"));
						if (r) {
							if (const auto t = Trouble(r.get()); !t.empty() && t != "not loaded") {
								o += " <-- " + t;
							}
						}
					}
				}
				o += "\n";
			}
			int others = 0, nearScenes = 0;
			for (const auto* sc : q->scenes) {
				if (!sc) {
					continue;
				}
				if ((sc->isPlaying || SceneNear(sc, fills, a_radius)) && nearScenes < 12) {
					++nearScenes;
					o += SceneLive::Text(sc, fills, "  ", false);
				} else {
					++others;
				}
			}
			if (others) {
				o += std::format("  ({} more scene(s) of this quest: not playing, none of their people here)\n", others);
			}
			int n = 0;
			for (const auto& [id, r] : fills) {
				if (r->IsPlayerRef() || Distance(r.get()) > a_radius || ++n > 15) {
					continue;
				}
				const auto t = Trouble(r.get());
				o += "  alias " + AliasName(q, id) + ": " + RefName(r.get()) + ", " + DistText(r.get()) + (t.empty() ? "" : "  <-- " + t) + "\n";
			}
			return o;
		}
	}

	std::string Look(float a_radius, std::size_t a_quests)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* dh = RE::TESDataHandler::GetSingleton();
		if (!player || !dh || !Game::InGame() || !player->GetParentCell()) {
			return "no save is loaded in the game";
		}
		std::string o;
		const auto* cell = player->GetParentCell();
		o += "PLAYER " + S(player->GetName()) + "\n  cell " + Label(cell);
		if (cell->IsInteriorCell()) {
			o += " (indoors)";
		} else if (const auto* c = cell->IsInteriorCell() ? nullptr : const_cast<RE::TESObjectCELL*>(cell)->GetCoordinates()) {
			o += std::format(" (outdoors, grid {},{})", c->cellX, c->cellY);
		}
		if (const auto* ws = player->GetWorldspace()) {
			o += ", worldspace " + Label(ws);
		}
		for (auto* loc = player->GetCurrentLocation(); loc; loc = loc->parentLoc) {
			o += "\n  location " + Label(loc);
		}
		const auto pos = player->GetPosition();
		o += std::format("\n  position {:.0f}, {:.0f}, {:.0f}", pos.x, pos.y, pos.z);
		if (player->IsInCombat()) {
			o += ", in combat";
		}
		if (const auto* sc = player->GetCurrentScene()) {
			o += "\n  the player is an actor of scene " + Label(sc);
		}
		if (auto* pick = RE::CrosshairPickData::GetSingleton()) {
			if (const auto r = pick->GetActiveTarget().get()) {
				o += "\n  looking at " + RefName(r.get());
			}
		}
		if (auto* mtm = RE::MenuTopicManager::GetSingleton()) {
			if (const auto r = mtm->speaker.get()) {
				o += "\n  talking to " + RefName(r.get());
			}
		}
		o += "\n";

		std::map<RE::FormID, Hit> hits;
		auto                      hit = [&](RE::TESQuest* a_q) -> Hit& {
			auto& h = hits[a_q->GetFormID()];
			if (!h.quest) {
				h.quest = a_q;
				h.running = Game::Running(a_q);
			}
			return h;
		};

		// ---- everybody and everything near by
		struct Near
		{
			float                            d;
			RE::NiPointer<RE::TESObjectREFR> ref;
		};
		std::vector<Near> people, things;
		if (auto* tes = RE::TES::GetSingleton()) {
			tes->ForEachReferenceInRange(player, a_radius, [&](RE::TESObjectREFR* a_ref) {
				if (a_ref && !a_ref->IsPlayerRef() && !a_ref->IsDeleted()) {
					(a_ref->As<RE::Actor>() ? people : things).push_back({ Distance(a_ref), RE::NiPointer<RE::TESObjectREFR>(a_ref) });
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
		}
		auto nearer = [](const Near& a, const Near& b) { return a.d < b.d; };
		std::ranges::sort(people, nearer);
		std::ranges::sort(things, nearer);

		o += std::format("\nPEOPLE AND CREATURES WITHIN {:.0f} UNITS ({}), nearest first\n", a_radius, people.size());
		int n = 0;
		for (const auto& p : people) {
			if (++n > 40) {
				o += std::format("  ... and {} more\n", people.size() - 40);
				break;
			}
			auto* a = p.ref->As<RE::Actor>();
			o += std::format("  {}, {:.0f} units", RefName(a), p.d);
			if (a->IsPlayerTeammate()) {
				o += ", the player's follower";
			}
			if (const auto t = Trouble(a); !t.empty()) {
				o += "  <-- " + t;
			}
			if (const auto* sc = a->GetCurrentScene()) {
				o += "\n    in scene " + Label(sc) + (sc->parentQuest ? " of quest " + Label(sc->parentQuest) : std::string());
			}
			if (const auto* pk = a->GetCurrentPackage()) {
				o += "\n    package " + Label(pk) + (pk->ownerQuest ? " of quest " + Label(pk->ownerQuest) : std::string());
			}
			std::string al;
			for (const auto& [q, name] : AliasesOf(a)) {
				if (al.size() < 500) {
					al += (al.empty() ? "" : ", ") + EditorID(q) + ":" + name;
				}
			}
			if (!al.empty()) {
				o += "\n    quest aliases " + al;
			}
			o += "\n";
		}

		// ---- trigger boxes, doors, levers, items that belong to a quest
		std::string tt;
		n = 0;
		for (const auto& p : things) {
			const auto  links = LinksOf(p.ref.get());
			const auto  aliases = AliasesOf(p.ref.get());
			if (links.empty() && aliases.empty()) {
				continue;
			}
			const float w = 1.0f - std::min(p.d, a_radius) / (a_radius + 1.0f);
			for (const auto& l : links) {
				for (auto* q : l.quests) {
					auto& h = hit(q);
					h.nearest = std::min(h.nearest, p.d);
					h.add(20.0f + 20.0f * w, std::format("an object here drives it ({}, {:.0f} units)", l.script, p.d));
				}
			}
			if (++n > 40) {
				continue;
			}
			tt += std::format("  {}, {:.0f} units{}\n", RefName(p.ref.get()), p.d, p.ref->IsDisabled() ? "  <-- DISABLED" : "");
			for (const auto& l : links) {
				tt += "    script " + l.script + ": " + l.text + "\n";
			}
			std::string al;
			for (const auto& [q, name] : aliases) {
				if (al.size() < 300) {
					al += (al.empty() ? "" : ", ") + EditorID(q) + ":" + name;
				}
			}
			if (!al.empty()) {
				tt += "    quest aliases " + al + "\n";
			}
		}
		o += "\nTRIGGER BOXES AND OBJECTS HERE THAT BELONG TO QUESTS" + (tt.empty() ? std::string(": none\n") : (n > 40 ? std::format(" (40 of {})\n", n) : "\n") + tt);

		// ---- (version 34) the scenes that were cut off
		if (const auto cut = SceneWatch::Text(6); !cut.empty()) {
			o += "\nSCENES THAT WERE CUT OFF (SCENE <form id> resume: on from there; restart: from the beginning)\n" + cut;
		}

		// ---- the quests
		for (auto* q : dh->GetFormArray<RE::TESQuest>()) {
			if (!q || !(q->IsEnabled() || q->IsStarting() || q->IsStopping())) {
				continue;
			}
			const auto fills = FillsOf(q);
			for (const auto* sc : q->scenes) {
				if (!sc || !sc->isPlaying) {
					continue;
				}
				if (SceneNear(sc, fills, a_radius)) {
					hit(q).add(100.0f, "its scene is playing here");
				}
			}
			int people2 = 0;
			for (const auto& [id, r] : fills) {
				if (r->IsPlayerRef()) {
					continue;
				}
				const auto d = Distance(r.get());
				if (d > a_radius) {
					continue;
				}
				auto* a = r->As<RE::Actor>();
				auto& h = hit(q);
				h.nearest = std::min(h.nearest, d);
				const float w = 1.0f - d / (a_radius + 1.0f);
				if (a && a->IsPlayerTeammate()) {
					h.add(2.0f, "a follower of the player is in it");  // follower frameworks hold them in many quests
				} else if (++people2 <= 4) {
					h.add(12.0f + 15.0f * w, std::format("{} here is its {} ({:.0f} units)", S(r->GetDisplayFullName()).empty() ? "something" : S(r->GetDisplayFullName()),
													  AliasName(q, id), d));
				}
			}
			for (const auto* ob : q->objectives) {
				if (!ob || ob->state.get() != RE::QUEST_OBJECTIVE_STATE::kDisplayed || !ob->targets) {
					continue;
				}
				for (std::uint32_t i = 0; i < ob->numTargets; ++i) {
					const auto r = ob->targets[i] ? FillOf(fills, ob->targets[i]->alias) : nullptr;
					if (r && Distance(r.get()) <= a_radius) {
						hit(q).add(60.0f, "the target of a shown objective is here");
					}
				}
			}
			if (auto it = hits.find(q->GetFormID()); it != hits.end()) {
				if (q->IsActive()) {
					it->second.add(15.0f, "the player follows it in the journal");
				}
				if (!S(q->GetName()).empty() && !q->objectives.empty()) {
					it->second.score += 8.0f;
				}
			}
		}
		std::vector<const Hit*> order;
		for (const auto& [id, h] : hits) {
			order.push_back(&h);
		}
		std::ranges::sort(order, [](const Hit* a, const Hit* b) { return a->score != b->score ? a->score > b->score : a->nearest < b->nearest; });
		o += std::format("\nQUESTS WITH SOMETHING HERE ({}), the likeliest first\n", order.size());
		for (std::size_t i = 0; i < order.size() && i < a_quests && o.size() < 60000; ++i) {
			o += "\n" + QuestText(*order[i], a_radius);
		}
		if (order.size() > a_quests) {
			o += "\nLESS LIKELY:\n";
			for (std::size_t i = a_quests; i < order.size() && i < a_quests + 40; ++i) {
				o += "  " + Label(order[i]->quest) + std::format(", stage {}: {}\n", order[i]->quest->GetCurrentStageID(), order[i]->why.empty() ? "" : order[i]->why.front());
			}
		}
		return o;
	}

	std::string QuestNow(RE::FormID a_quest)
	{
		Hit h;
		h.quest = RE::TESForm::LookupByID<RE::TESQuest>(a_quest);
		if (!h.quest) {
			return "the running game does not have this quest";
		}
		h.running = Game::Running(h.quest);
		return QuestText(h, 6000.0f);
	}

	std::string Scene(RE::FormID a_scene)
	{
		const auto* sc = RE::TESForm::LookupByID<RE::BGSScene>(a_scene);
		if (!sc) {
			return {};
		}
		const auto* q = sc->parentQuest;
		std::string o = q ? std::format("of quest {}: {}, stage {}\n", Label(q), Game::Running(q) ? "running" : "NOT RUNNING (its scenes cannot start)", q->GetCurrentStageID())
		                  : std::string("no quest owns it\n");
		return o + SceneLive::Text(sc, q ? FillsOf(q) : Fills{}, "", true);
	}

	namespace
	{
		// A completion condition that is always met (GetRandomPercent >= -1). A phase with completion conditions ends when they are
		// true (24305); with this one in their place the game ends the phase itself: it runs the phase's script, then goes on.
		RE::TESConditionItem* AlwaysTrue()
		{
			static RE::TESConditionItem* item = [] {
				static std::byte raw[sizeof(RE::TESConditionItem)]{};
				auto*            c = reinterpret_cast<RE::TESConditionItem*>(raw);
				c->data.comparisonValue.f = -1.0f;
				c->data.dataID = 0xFFFFFFFF;
				c->data.functionData.function = static_cast<RE::FUNCTION_DATA::FunctionID>(77);
				c->data.flags.opCode = RE::CONDITION_ITEM_DATA::OpCode::kGreaterThanOrEqualTo;
				c->data.object = RE::CONDITIONITEMOBJECT::kSelf;
				return c;
			}();
			return item;
		}

		std::string SkipPhases(RE::FormID a_scene, std::uint32_t a_to, bool a_finish)
		{
			struct Now
			{
				bool          ok = false, playing = false, paused = false, held = false, waitsScript = false;
				std::uint32_t phase = 0, count = 0;
				int           stage = -1;
			};
			auto look = [a_scene] {
				auto s = std::make_shared<Now>();
				Game::RunOnMain([a_scene, s] {
					const auto* sc = RE::TESForm::LookupByID<RE::BGSScene>(a_scene);
					if (!sc) {
						return;
					}
					const auto* raw = reinterpret_cast<const std::uint8_t*>(sc);
					s->ok = true;
					s->playing = sc->isPlaying;
					s->phase = sc->currentPhaseIndex;
					s->count = sc->phases.size();
					s->held = raw[0xB2] && (raw[0xB6] || raw[0xB7] || raw[0xB8]);
					s->stage = sc->parentQuest ? sc->parentQuest->GetCurrentStageID() : -1;
					if (s->phase < s->count && sc->phases[s->phase]) {
						const auto* ph = reinterpret_cast<const std::uint8_t*>(sc->phases[s->phase]);
						s->waitsScript = ph[0x11] && !ph[0x12];
					}
					auto* ui = RE::UI::GetSingleton();
					s->paused = ui && ui->GameIsPaused();
				});
				return *s;
			};
			const auto first = look();
			if (!first.ok) {
				return "0 no scene with this form ID";
			}
			if (!first.playing) {
				return "0 the scene does not play, so there is no phase to skip";
			}
			if (first.phase == 0xFFFFFFFF) {
				return "0 the scene has not begun yet: it waits for its actors. Use force, or free / bring the actors SCENE shows";
			}
			const auto target = a_finish ? first.count : a_to ? std::min(a_to - 1, first.count) : first.phase + 1;
			if (target <= first.phase) {
				return std::format("0 the scene is in phase {} already; it can only go forward (restart begins again)", first.phase + 1);
			}
			auto now = first;
			auto stageText = [&] {
				return now.stage != first.stage ? std::format("; its quest went from stage {} to {}", first.stage, now.stage) : std::format("; its quest is at stage {}", now.stage);
			};
			while (now.playing && now.phase < target) {
				// the phase's own conditions are put back as soon as the game has gone on
				struct Swap
				{
					RE::BGSScenePhase*    phase = nullptr;
					RE::TESConditionItem* own = nullptr;
				};
				auto       swap = std::make_shared<Swap>();
				const auto at = now.phase;
				Game::RunOnMain([a_scene, at, swap] {
					auto* sc = RE::TESForm::LookupByID<RE::BGSScene>(a_scene);
					if (sc && sc->isPlaying && sc->currentPhaseIndex == at && at < sc->phases.size() && sc->phases[at]) {
						swap->phase = sc->phases[at];
						swap->own = swap->phase->completionConditions.head;
						swap->phase->completionConditions.head = AlwaysTrue();
						spdlog::info("Scene {:08X}: phase {} is ended", a_scene, at + 1);
					}
				});
				std::string why;
				double      ran = 0, heldFor = 0, pausedFor = 0;  // seconds
				while (true) {
					std::this_thread::sleep_for(100ms);
					now = look();
					if (!now.playing || now.phase != at) {
						break;
					}
					if (now.paused) {
						if ((pausedFor += 0.1) > 900) {
							why = "the game stayed paused";
							break;
						}
						continue;
					}
					if (now.held) {
						if ((heldFor += 0.1) > 20) {
							why = "the scene is held up (combat, or somebody talking to one of its actors): end that first";
							break;
						}
						continue;
					}
					ran += 0.1;
					if (now.waitsScript && ran > 8 && ran < 8.15 && REL::Module::get().version() == REL::Version(1, 6, 1170, 0)) {
						// its script was sent off and never came back: say it is done, as the script machine's own callback does (24306)
						spdlog::warn("Scene {:08X}: the script of phase {} never finished, going on without it", a_scene, at + 1);
						Game::RunOnMain([swap] {
							if (swap->phase) {
								reinterpret_cast<std::uint8_t*>(swap->phase)[0x12] = 1;
							}
						});
					}
					if (ran > 15) {
						why = "the game did not go on from this phase";
						break;
					}
				}
				Game::RunOnMain([swap] {
					if (swap->phase && swap->phase->completionConditions.head == AlwaysTrue()) {
						swap->phase->completionConditions.head = swap->own;
					}
				}, 10min);
				if (now.playing && now.phase != 0xFFFFFFFF && now.phase < at) {
					return "1 the scene came to its end and began again by itself: it repeats as long as its conditions are met (stop ends it)" + stageText();
				}
				if (!why.empty()) {
					return std::format("0 stopped in phase {} of {}: {}", at + 1, now.count, why) + stageText();
				}
			}
			if (a_finish || target >= first.count) {
				for (int i = 0; i < 60 && now.playing; ++i) {
					std::this_thread::sleep_for(250ms);
					now = look();
				}
			}
			if (!now.playing) {
				std::this_thread::sleep_for(1s);  // its last script may set the stage
				now = look();
				return "1 the scene ran to its end, with the scripts of its phases" + stageText();
			}
			return std::format("1 the scene is in phase {} of {} now", now.phase + 1, now.count) + stageText();
		}
	}

	std::string SceneDo(RE::FormID a_scene, const std::string& a_what, std::uint32_t a_phase)
	{
		if (a_what == "skip" || a_what == "finish") {
			return SkipPhases(a_scene, a_phase, a_what == "finish");
		}
		// calls a Papyrus function of the scene; false when the script machine did not take it or did not answer in time
		auto call = [a_scene](const char* a_fn) {
			class Done : public RE::BSScript::IStackCallbackFunctor
			{
			public:
				explicit Done(std::shared_ptr<std::promise<bool>> a_p) :
					p(std::move(a_p))
				{}
				void operator()(RE::BSScript::Variable) override { p->set_value(true); }
				void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}
				std::shared_ptr<std::promise<bool>> p;
			};
			auto p = std::make_shared<std::promise<bool>>();
			auto f = p->get_future();
			auto sent = std::make_shared<bool>(false);
			if (!Game::RunOnMain([a_scene, a_fn, p, sent] {
					auto* sc = RE::TESForm::LookupByID<RE::BGSScene>(a_scene);
					auto* vm = VM::GetSingleton();
					if (!sc || !vm) {
						return;
					}
					RE::BSScript::Variable v;
					v.Pack(sc);
					auto obj = v.IsObject() ? v.GetObject() : nullptr;
					RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb{ new Done(p) };
					*sent = obj && vm->DispatchMethodCall(obj, a_fn, RE::MakeFunctionArguments(), cb);
					spdlog::info("Scene {:08X}: {} {}", a_scene, a_fn, *sent ? "sent" : "NOT taken by the script machine");
				})) {
				return false;
			}
			// (the game paused by an open menu: it answers when the menu closes)
			return *sent && f.wait_for(10min) == std::future_status::ready;
		};
		struct State
		{
			bool          found = false, questRuns = false, playing = false;
			std::uint32_t phase = 0;
		};
		auto state = [a_scene] {
			auto s = std::make_shared<State>();
			Game::RunOnMain([a_scene, s] {
				if (const auto* sc = RE::TESForm::LookupByID<RE::BGSScene>(a_scene)) {
					s->found = true;
					s->questRuns = sc->parentQuest && Game::Running(sc->parentQuest);
					s->playing = sc->isPlaying;
					s->phase = sc->currentPhaseIndex + 1;
				}
			});
			return *s;
		};
		const auto before = state();
		if (!before.found) {
			return "0 no scene with this form ID";
		}
		if (a_what != "stop" && !before.questRuns) {
			return "0 its quest is not running: start the quest first (SETSTAGE to its start-up stage, or CONSOLE startquest)";
		}
		const bool fromTop = a_what == "restart" && !before.playing;  // the same way, from phase 1: after the fight
		if (a_what == "resume" || fromTop) {
			if (before.playing) {
				return "0 the scene plays already";
			}
			const auto cut = SceneWatch::Find(a_scene);
			if (!fromTop && !cut && !a_phase) {
				return "0 this scene was not seen being cut off, so the phase is not known: restart plays it from its beginning, or resume <phase>";
			}
			const auto to = fromTop ? 0u : a_phase ? a_phase - 1 : cut->phase;
			struct Look
			{
				bool        fight = false, paused = false, playing = false, set = false;
				std::uint32_t phase = 0, count = 0;
				std::string dead;
			};
			auto look = [a_scene, to](bool a_jump) {
				auto s = std::make_shared<Look>();
				Game::RunOnMain([a_scene, to, a_jump, s] {
					auto* sc = RE::TESForm::LookupByID<RE::BGSScene>(a_scene);
					auto* ui = RE::UI::GetSingleton();
					auto* player = RE::PlayerCharacter::GetSingleton();
					if (!sc || !sc->parentQuest || !ui || !player) {
						return;
					}
					s->paused = ui->GameIsPaused();
					s->fight = player->IsInCombat();
					s->count = sc->phases.size();
					const auto fills = FillsOf(sc->parentQuest);
					for (std::uint32_t i = 0; i < sc->actors.size(); ++i) {
						const auto r = FillOf(fills, sc->actors[i]);
						auto*      a = r ? r->As<RE::Actor>() : nullptr;
						if (a && !a->IsPlayerRef()) {
							s->fight = s->fight || a->IsInCombat();
							if (a->IsDead() && !(i < sc->actorFlags.size() && sc->actorFlags[i].any(RE::SCENE_ACTOR_FLAG::kOptional))) {
								s->dead = RefName(a);
							}
						}
					}
					s->playing = sc->isPlaying;
					s->phase = sc->currentPhaseIndex;
					// It begins with phase 0; before that gets going (its begin script runs first) the phase is set to the one
					// it was in. Nothing of the earlier phases runs again.
					if (a_jump && sc->isPlaying && !sc->isShuttingDown && s->phase != 0xFFFFFFFF && s->phase < to && to < s->count) {
						if (auto* ph = sc->phases[s->phase]) {
							std::memset(reinterpret_cast<std::uint8_t*>(ph) + 0x10, 0, 3);  // begun, script sent, script done
						}
						sc->currentPhaseIndex = to;
						s->phase = to;
						s->set = true;
						spdlog::info("Scene {:08X}: goes on in phase {} of {}", a_scene, to + 1, s->count);
					}
				});
				return *s;
			};
			auto now = look(false);
			if (!now.count || to >= now.count) {
				return std::format("0 the scene has only {} phases", now.count);
			}
			if (!now.dead.empty()) {
				return "0 " + now.dead + " is dead, and the scene needs them";
			}
			for (double waited = 0; now.fight || now.paused; now = look(false)) {
				std::this_thread::sleep_for(500ms);
				if (!now.paused && (waited += 0.5) > 300) {
					return "0 the fight did not end: try again when it is over";
				}
			}
			if (!call("ForceStart")) {
				return "0 the game did not run the scene's start";
			}
			double waited = 0;
			while (true) {
				now = look(true);
				if (now.playing && now.phase != 0xFFFFFFFF && now.phase >= to) {
					break;
				}
				std::this_thread::sleep_for(5ms);
				if (!now.paused && (waited += 0.02) > 60) {
					return now.playing ? "0 the scene is started, but waits for its actors: SCENE shows who is missing or busy" : "0 the game took the call, but the scene does not play: SCENE shows each actor";
				}
			}
			for (int i = 0; i < 12; ++i) {
				std::this_thread::sleep_for(250ms);
				now = look(false);
				if (!now.playing) {
					return now.fight ? "0 it went on, but a fight cut it off again" : "0 it went on, but ended at once: what it needs is not there any more (SCENE shows each actor)";
				}
			}
			return std::format("1 the scene {}, in phase {} of {}", fromTop ? "plays from its beginning" : "goes on", now.phase + 1, now.count);
		}
		if (a_what == "stop" || a_what == "restart") {
			if (before.playing && !call("Stop")) {
				return "0 the game did not run Scene.Stop";
			}
			for (int i = 0; i < 40 && state().playing; ++i) {
				std::this_thread::sleep_for(250ms);
			}
			if (a_what == "stop") {
				SceneWatch::Forget(a_scene);
				return state().playing ? "0 the scene still plays" : "1 the scene is stopped";
			}
			std::this_thread::sleep_for(500ms);
		}
		if (!call(a_what == "start" ? "Start" : "ForceStart")) {
			return "0 the game did not run the scene's start";
		}
		State after;
		for (int i = 0; i < 12; ++i) {
			std::this_thread::sleep_for(250ms);
			after = state();
			if (after.playing) {
				spdlog::info("Scene {:08X}: plays (phase {})", a_scene, after.phase);
				return std::format("1 the scene plays now, phase {}", after.phase);
			}
		}
		return "0 the game took the call, but the scene does not play: an actor is missing, dead, disabled or busy, or the scene's conditions are not met "
		       "(SCENE <form id> shows each actor), or it was so short that it already ended";
	}
}
