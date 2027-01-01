#include "PCH.h"
#include "Nearby.h"

#include "Game.h"

#include <algorithm>
#include <map>
#include <set>

#undef GetObject  // wingdi.h: RE::BSScript::Variable::GetObject

namespace Nearby
{
	namespace
	{
		using VM = RE::BSScript::Internal::VirtualMachine;

		std::string S(const char* a) { return a ? a : ""; }

		// The editor ID: the game keeps it for quests only; powerofthree's Tweaks keeps it for every form.
		std::string EditorID(const RE::TESForm* a_form)
		{
			if (!a_form) {
				return {};
			}
			auto ed = S(a_form->GetFormEditorID());
			if (ed.empty()) {
				using Fn = const char* (*)(std::uint32_t);
				static const auto fn = [] {
					const auto m = GetModuleHandleW(L"po3_Tweaks.dll");
					return m ? reinterpret_cast<Fn>(GetProcAddress(m, "GetFormEditorID")) : nullptr;
				}();
				if (fn) {
					ed = S(fn(a_form->GetFormID()));
				}
			}
			return ed;
		}

		std::string Label(const RE::TESForm* a_form)
		{
			if (!a_form) {
				return "(none)";
			}
			std::string o = std::format("{:08X}", a_form->GetFormID());
			if (const auto ed = EditorID(a_form); !ed.empty()) {
				o += " " + ed;
			}
			if (const auto n = S(a_form->GetName()); !n.empty()) {
				o += " \"" + n + "\"";
			}
			return o;
		}

		std::string RefName(RE::TESObjectREFR* a_ref)
		{
			auto n = S(a_ref->GetDisplayFullName());
			if (n.empty()) {
				const auto* base = a_ref->GetBaseObject();
				n = base ? EditorID(base) : std::string();
				if (n.empty()) {
					n = base ? std::string(RE::FormTypeToString(base->GetFormType())) : "?";
				}
			}
			return std::format("{} (ref {:08X})", n, a_ref->GetFormID());
		}

		std::string Plugin(const RE::TESForm* a_form)
		{
			const auto* f = a_form ? a_form->GetFile(0) : nullptr;
			return f ? std::string(f->GetFilename()) : std::string("made in game");
		}

		constexpr float kFar = 1.0e9f;

		// distance to the player; kFar when the reference is somewhere else (another interior, another worldspace)
		float Distance(RE::TESObjectREFR* a_ref)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!a_ref || !player) {
				return kFar;
			}
			const auto* pc = player->GetParentCell();
			if (pc && pc->IsInteriorCell()) {
				auto* cell = a_ref->GetParentCell() ? a_ref->GetParentCell() : a_ref->GetSaveParentCell();
				if (cell != pc) {
					return kFar;
				}
			} else {
				if (!player->GetWorldspace() || a_ref->GetWorldspace() != player->GetWorldspace()) {
					return kFar;
				}
			}
			return a_ref->GetPosition().GetDistance(player->GetPosition());
		}

		std::string DistText(RE::TESObjectREFR* a_ref)
		{
			const auto d = Distance(a_ref);
			if (d < kFar) {
				return std::format("{:.0f} units away", d);
			}
			const auto* cell = a_ref->GetParentCell();
			const auto  n = cell ? S(cell->GetName()) : std::string();
			return n.empty() ? std::string("somewhere else") : "somewhere else: " + n;
		}

		// what can keep a person from doing their part ("" when nothing)
		std::string Trouble(RE::TESObjectREFR* a_ref)
		{
			std::string o;
			auto        add = [&](const char* t) { o += (o.empty() ? "" : ", ") + std::string(t); };
			if (a_ref->IsDeleted()) {
				add("DELETED");
			}
			if (a_ref->IsDisabled()) {
				add("DISABLED");
			}
			auto* a = a_ref->As<RE::Actor>();
			if (a && a->IsDead()) {
				add("DEAD");
			}
			if (!a_ref->IsDisabled() && !a_ref->Is3DLoaded()) {
				add("not loaded");
			}
			if (a) {
				if (a->IsInCombat()) {
					add("in combat");
				}
				if (!a->IsAIEnabled()) {
					add("AI SWITCHED OFF");
				}
				if (a->AsActorState()->GetLifeState() == RE::ACTOR_LIFE_STATE::kUnconcious) {
					add("unconscious");
				}
				if (a->AsActorState()->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal) {
					add("knocked down");
				}
			}
			return o;
		}

		const RE::BGSBaseAlias* AliasOf(const RE::TESQuest* a_quest, std::uint32_t a_id)
		{
			for (const auto* al : a_quest->aliases) {
				if (al && al->aliasID == a_id) {
					return al;
				}
			}
			return nullptr;
		}

		std::string AliasName(const RE::TESQuest* a_quest, std::uint32_t a_id)
		{
			const auto* al = AliasOf(a_quest, a_id);
			const auto  n = al ? S(al->aliasName.c_str()) : std::string();
			return n.empty() ? "alias " + std::to_string(a_id) : n;
		}

		using Fills = std::vector<std::pair<std::uint32_t, RE::NiPointer<RE::TESObjectREFR>>>;
		Fills FillsOf(const RE::TESQuest* a_quest)
		{
			Fills               out;
			RE::BSReadLockGuard l{ a_quest->aliasAccessLock };
			for (const auto& [id, handle] : a_quest->refAliasMap) {
				if (auto r = handle.get()) {
					out.emplace_back(id, r);
				}
			}
			return out;
		}

		RE::NiPointer<RE::TESObjectREFR> FillOf(const Fills& a_fills, std::uint32_t a_id)
		{
			for (const auto& [id, r] : a_fills) {
				if (id == a_id) {
					return r;
				}
			}
			return nullptr;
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

		const char* ActionName(const RE::BGSSceneAction* a_a)
		{
			switch (a_a->GetType()) {
			case RE::BGSSceneAction::Type::kDialogue:
				return static_cast<const RE::BGSSceneActionDialogue*>(a_a)->topic ? "speaks" : "looks on";
			case RE::BGSSceneAction::Type::kPackage:
				return "follows a package";
			case RE::BGSSceneAction::Type::kTimer:
				return "a timer runs";
			default:
				return "acts";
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

		// the scene's lines, each starting with a_pad
		std::string SceneText(const RE::BGSScene* a_scene, const Fills& a_fills, const std::string& a_pad, bool a_full)
		{
			const auto* q = a_scene->parentQuest;
			std::string o = a_pad + "scene " + Label(a_scene) + ": ";
			const auto  phase = a_scene->currentPhaseIndex;
			if (a_scene->isPlaying) {
				o += std::format("PLAYING, phase {} of {}", phase == 0xFFFFFFFF ? 0 : phase + 1, a_scene->phases.size());
				if (a_scene->isShuttingDown) {
					o += ", ending";
				}
			} else {
				o += std::format("not playing ({} phases)", a_scene->phases.size());
			}
			if (a_scene->flags.any(RE::BGSScene::Flag::kBeginOnQuestStart)) {
				o += ", starts with its quest";
			}
			o += "\n";
			for (std::uint32_t i = 0; i < a_scene->actors.size(); ++i) {
				const auto id = a_scene->actors[i];
				const auto r = FillOf(a_fills, id);
				o += a_pad + "  actor " + (q ? AliasName(q, id) : std::to_string(id)) + ": ";
				if (!r) {
					o += "NOBODY (the alias is empty)\n";
					continue;
				}
				o += r->IsPlayerRef() ? std::string("the player") : RefName(r.get()) + ", " + DistText(r.get());
				if (!r->IsPlayerRef()) {
					if (const auto t = Trouble(r.get()); !t.empty()) {
						o += "  <-- " + t;
					}
					if (const auto* other = r->GetCurrentScene(); other && other != a_scene) {
						o += "  (is playing another scene now: " + Label(other) + ")";
					}
				}
				o += "\n";
			}
			for (const auto* a : a_scene->actions) {
				if (!a) {
					continue;
				}
				const bool now = a_scene->isPlaying && phase != 0xFFFFFFFF && phase >= a->startPhase && phase <= a->endPhase;
				if (!now && !a_full) {
					continue;
				}
				o += std::format("{}  {}phase {}{}: {} {}\n", a_pad, now ? "NOW " : "", a->startPhase + 1,
					a->endPhase != a->startPhase ? "-" + std::to_string(a->endPhase + 1) : std::string(), q ? AliasName(q, a->actorID) : std::to_string(a->actorID),
					ActionName(a));
			}
			return o;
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
					o += SceneText(sc, fills, "  ", false);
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
		return o + SceneText(sc, q ? FillsOf(q) : Fills{}, "", true);
	}

	std::string SceneDo(RE::FormID a_scene, const std::string& a_what)
	{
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
		if (a_what == "stop" || a_what == "restart") {
			if (before.playing && !call("Stop")) {
				return "0 the game did not run Scene.Stop";
			}
			for (int i = 0; i < 40 && state().playing; ++i) {
				std::this_thread::sleep_for(250ms);
			}
			if (a_what == "stop") {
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
