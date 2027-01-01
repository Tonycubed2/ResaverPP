#include "PCH.h"
#include "SceneLive.h"

#include "core/ConditionFunctionNames.h"
#include "core/ConditionFunctions.h"

#include <cmath>
#include <cstring>

namespace SceneLive
{
	namespace
	{
		std::string S(const char* a) { return a ? a : ""; }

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

		const char* FunctionName(std::uint16_t a_id)
		{
			for (const auto& f : ess::merge::kConditionFunctionNames) {
				if (f.index == a_id) {
					return f.name;
				}
			}
			return nullptr;
		}

		bool IsForm(std::uint16_t a_id, int a_n)
		{
			for (const auto& f : ess::merge::kConditionFunctions) {
				if (f.index == a_id) {
					return (a_n ? f.p2 : f.p1) == 1;
				}
			}
			return false;
		}

		const char* Op(RE::CONDITION_ITEM_DATA::OpCode a_op)
		{
			static const char* const k[] = { "==", "!=", ">", ">=", "<", "<=" };
			const auto               i = static_cast<std::size_t>(a_op);
			return i < 6 ? k[i] : "?";
		}

		// The value the function gives now. The game only answers yes or no, so the answer is narrowed down with ">=".
		bool ValueNow(const RE::TESConditionItem* a_item, RE::ConditionCheckParams& a_params, double& a_value)
		{
			alignas(RE::TESConditionItem) std::byte raw[sizeof(RE::TESConditionItem)];
			std::memcpy(raw, a_item, sizeof(raw));
			auto* t = reinterpret_cast<RE::TESConditionItem*>(raw);
			t->next = nullptr;
			t->data.flags.isOR = false;
			t->data.flags.global = false;
			t->data.flags.opCode = RE::CONDITION_ITEM_DATA::OpCode::kGreaterThanOrEqualTo;
			auto atLeast = [&](double v) {
				t->data.comparisonValue.f = static_cast<float>(v);
				return t->IsTrue(a_params);
			};
			double lo = -1.0e6, hi = 1.0e6;
			if (!atLeast(lo) || atLeast(hi)) {
				return false;  // it could not be asked (nobody to ask it about), or it is beyond that
			}
			for (int i = 0; i < 48 && hi - lo > 0.005; ++i) {
				const double mid = (lo + hi) / 2;
				(atLeast(mid) ? lo : hi) = mid;
			}
			const double whole = std::round((lo + hi) / 2);
			a_value = std::fabs(whole - (lo + hi) / 2) < 0.02 ? whole : (lo + hi) / 2;
			return true;
		}
	}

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
		} else if (!player->GetWorldspace() || a_ref->GetWorldspace() != player->GetWorldspace()) {
			return kFar;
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

	std::string AliasName(const RE::TESQuest* a_quest, std::uint32_t a_id)
	{
		for (const auto* al : a_quest->aliases) {
			if (al && al->aliasID == a_id) {
				if (const auto n = S(al->aliasName.c_str()); !n.empty()) {
					return n;
				}
			}
		}
		return "alias " + std::to_string(a_id);
	}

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

	std::string Conditions(const RE::TESCondition& a_list, RE::TESQuest* a_quest, const std::string& a_pad)
	{
		std::string              o;
		RE::ConditionCheckParams params(RE::PlayerCharacter::GetSingleton(), nullptr);
		params.quest = a_quest;
		int n = 0;
		for (const auto* c = a_list.head; c && ++n <= 12; c = c->next) {
			const auto& d = c->data;
			const auto  id = static_cast<std::uint16_t>(d.functionData.function.underlying());
			std::string who = "player.";
			switch (d.object.get()) {
			case RE::CONDITIONITEMOBJECT::kSelf:
				break;
			case RE::CONDITIONITEMOBJECT::kRef:
				if (const auto r = d.runOnRef.get()) {
					who = (r->IsPlayerRef() ? std::string("player") : RefName(r.get())) + ".";
				} else {
					who = "(NOBODY).";
				}
				break;
			case RE::CONDITIONITEMOBJECT::kQuestAlias:
				who = (a_quest ? AliasName(a_quest, d.dataID) : std::string("alias")) + ".";
				break;
			case RE::CONDITIONITEMOBJECT::kLinkedRef:
				who = "linked ref.";
				break;
			default:
				who = "other.";
				break;
			}
			const auto* name = FunctionName(id);
			std::string args;
			for (int i = 0; i < 2; ++i) {
				if (const auto p = d.functionData.params[i]) {
					std::string a;
					if (d.flags.usesAliases && i == 0 && a_quest && IsForm(id, 0)) {
						a = AliasName(a_quest, static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p)));
					} else if (IsForm(id, i)) {
						const auto* f = static_cast<const RE::TESForm*>(p);
						a = const_cast<RE::TESForm*>(f)->AsReference() ? RefName(const_cast<RE::TESForm*>(f)->AsReference()) : Label(f);
					} else {
						a = std::to_string(static_cast<std::int32_t>(reinterpret_cast<std::uintptr_t>(p)));
					}
					args += (args.empty() ? "" : ", ") + a;
				}
			}
			const float want = d.flags.global ? (d.comparisonValue.g ? d.comparisonValue.g->value : 0.0f) : d.comparisonValue.f;
			const bool  yes = c->IsTrue(params);
			o += std::format("{}{}{}({}) {} {:g}: {}", a_pad, who, name ? name : "function " + std::to_string(id), args, Op(d.flags.opCode), want, yes ? "true" : "NOT TRUE");
			double v = 0;
			if (!(name && std::strstr(name, "Random")) && ValueNow(c, params, v)) {
				o += std::format(" (now {:g})", v);
			}
			o += d.flags.isOR && c->next ? "  OR\n" : "\n";
		}
		return o;
	}

	std::string Text(const RE::BGSScene* a_scene, const Fills& a_fills, const std::string& a_pad, bool a_full)
	{
		auto*             q = a_scene->parentQuest;
		const auto*       raw = reinterpret_cast<const std::uint8_t*>(a_scene);
		const auto        phase = a_scene->currentPhaseIndex;
		const std::size_t count = a_scene->phases.size();
		const bool        inPhase = a_scene->isPlaying && phase < count;
		std::string       o = a_pad + "scene " + Label(a_scene) + ": ";
		if (!a_scene->isPlaying) {
			o += std::format("not playing ({} phases)", count);
		} else if (phase == 0xFFFFFFFF) {
			o += std::format("WAITING TO BEGIN ({} phases): its actors are not all here and free", count);
		} else {
			o += std::format("PLAYING, phase {} of {}", phase + 1, count);
			if (a_scene->isShuttingDown) {
				o += ", ending";
			}
		}
		if (a_scene->flags.any(RE::BGSScene::Flag::kBeginOnQuestStart)) {
			o += ", starts with its quest";
		}
		o += "\n";
		if (a_scene->isPlaying && raw[0xB2]) {
			std::string by;
			if (raw[0xB6]) by += " combat";
			if (raw[0xB7]) by += std::string(by.empty() ? "" : " +") + " somebody talking to one of its actors";
			if (raw[0xB8]) by += std::string(by.empty() ? "" : " +") + " an actor watching a fight";
			o += a_pad + "  HELD UP by" + (by.empty() ? std::string(" its own start (a script, or an actor another scene has)") : by) + "\n";
		}
		if (inPhase && a_scene->phases[phase]) {
			const auto* ph = a_scene->phases[phase];
			const auto* pr = reinterpret_cast<const std::uint8_t*>(ph);
			if (pr[0x11] && !pr[0x12]) {
				o += a_pad + "  WAITS for the phase's script to finish\n";
			} else if (pr[0x10]) {
				if (ph->completionConditions.head) {
					o += a_pad + "  this phase ends when:\n" + Conditions(ph->completionConditions, q, a_pad + "    ");
				} else {
					o += a_pad + "  this phase ends when what happens in it is done\n";
				}
			}
		}
		for (std::uint32_t i = 0; i < a_scene->actors.size(); ++i) {
			const auto id = a_scene->actors[i];
			const auto r = FillOf(a_fills, id);
			o += a_pad + "  actor " + (q ? AliasName(q, id) : std::to_string(id)) + ": ";
			if (!r) {
				const bool optional = i < a_scene->actorFlags.size() && a_scene->actorFlags[i].any(RE::SCENE_ACTOR_FLAG::kOptional);
				o += optional ? "nobody (optional)\n" : "NOBODY (the alias is empty)\n";
				continue;
			}
			o += r->IsPlayerRef() ? std::string("the player") : RefName(r.get()) + ", " + DistText(r.get());
			if (!r->IsPlayerRef()) {
				if (const auto t = Trouble(r.get()); !t.empty()) {
					o += "  <-- " + t;
				}
				if (const auto* other = r->GetCurrentScene(); other && other != a_scene) {
					o += "  (is in another scene now: " + Label(other) + ")";
				}
			}
			o += "\n";
		}
		for (const auto* a : a_scene->actions) {
			if (!a) {
				continue;
			}
			const bool now = inPhase && phase >= a->startPhase && phase <= a->endPhase;
			if (!now && !a_full) {
				continue;
			}
			// unk14: 1 the action runs, 2 it is done (24160)
			const char* st = !now ? "" : (a->unk14 & 2) ? " (done)" : (a->unk14 & 1) ? " (going on)" : " (NOT BEGUN)";
			o += std::format("{}  {}phase {}{}: {} {}{}\n", a_pad, now ? "NOW " : "", a->startPhase + 1, a->endPhase != a->startPhase ? "-" + std::to_string(a->endPhase + 1) : std::string(),
				q ? AliasName(q, a->actorID) : std::to_string(a->actorID), ActionName(a), st);
		}
		return o;
	}
}
