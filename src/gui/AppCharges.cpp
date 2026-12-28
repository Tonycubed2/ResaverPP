// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Mods view: the enchanted and charged items of the selected mod found in inventories. Skyrim keeps
// an item's own enchantment and its max charge (ExtraEnchantment) and its charge left (ExtraCharge) in
// the save, on that one item, so xEdit never shows them. An item with an enchantment but max charge 0
// can never be recharged with soul gems; it can be fixed here.
#include "App.h"
#include "Ui.h"
#include "Watchdog.h"

#include <atomic>
#include <chrono>
#include <thread>
#ifdef _WIN32
#	include <windows.h>
#endif

#include "Theme.h"
#include "Tips.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

using namespace ess;

namespace
{
	std::string Fmt(const char* f, auto... args)
	{
		char buf[1024];
		std::snprintf(buf, sizeof(buf), f, args...);
		return buf;
	}

	bool EqualNoCase(const std::string& a, const std::string& b)
	{
		return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
			return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
		});
	}
}

const std::vector<cf::ChargedItem>& App::chargedItems()
{
	if (_chargedGen != _editGen) {
		if (analysisWillProvide(kAnFirst)) {
			static const std::vector<cf::ChargedItem> kNone;
			return kNone;  // worked out in the background (AppBackground.cpp)
		}
		watchdog::Step st("enchanted items (FindChargedItems)");
		_charged = _save ? cf::FindChargedItems(*_save) : std::vector<cf::ChargedItem>{};
		_chargedGen = _editGen;
	}
	return _charged;
}

// The path idle check reads every actor in the save (a full decode each), which takes a minute on some saves.
// It runs on its own thread over a copy of what it needs (the actors' change forms and the form id table), so
// the window never waits for it and edits made meanwhile cannot clash with it. stuckPathIdles() is the finished
// result only (empty while the check runs).
struct App::PathJob
{
	ess::SaveFile                       copy;  // header, form ids and the ACHR change forms only
	std::atomic<std::size_t>            done{ 0 }, total{ 0 };
	std::atomic<bool>                   cancel{ false }, finished{ false };
	std::vector<cf::StuckPathIdle>      found;
	std::size_t                         actors = 0, spawned = 0;
	double                              ms = 0;
	std::vector<std::string>            log;
};

void App::appendPathJob(std::vector<JobRow>& a_jobs)
{
	if (_pathJob && !_pathJob->finished) {
		JobRow r;
		r.name = tr("Checking the characters for the crash-on-load problem");
		r.done = _pathJob->done.load();
		r.total = _pathJob->total.load();
		auto job = _pathJob;
		r.cancel = [job] { job->cancel = true; };
		a_jobs.push_back(std::move(r));
	}
}

void App::stopPathJob()
{
	if (_pathJob) {
		_pathJob->cancel = true;
	}
}

const std::vector<cf::StuckPathIdle>& App::stuckPathIdles()
{
	return _stuckPath;
}

void App::pollPathIdles()
{
	if (_stuckPathGen != _editGen) {  // another save, or an edit: start again
		_stuckPathGen = _editGen;
		_stuckPath.clear();
		_stuckPathNext = 0;
		_stuckPathTotal = 0;
		_stuckPathDone = false;
		_stuckPathMs = 0;
		_stuckPathActors = _stuckPathSpawned = 0;
		if (_pathJob) {
			_pathJob->cancel = true;  // the old thread finishes on its own; it owns its data
			_pathJob.reset();
		}
		_pathJobPending = _save != nullptr && !_save->isFO4();  // (Skyrim's change forms)
	}
	// it waits for the mods scan and the plugin names: those come first, and on a slow PC (or under Wine) the
	// three at once crawled
	if (_pathJobPending && _save && !scanning() && !namesLoading() && !_openJob && !_analysisJob) {
		_pathJobPending = false;
		auto job = std::make_shared<PathJob>();
		job->copy.header = _save->header;
		job->copy.formVersion = _save->formVersion;
		job->copy.formIDs = _save->formIDs;
		for (const auto& c : _save->changeForms) {
			if (static_cast<ess::ChangeFormType>(c.typeCode()) == ess::ChangeFormType::ACHR) {
				job->copy.changeForms.push_back(c);
			}
		}
		job->total = job->copy.changeForms.size();
		std::thread([job] {
#ifdef _WIN32
			SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
			const auto t0 = std::chrono::steady_clock::now();
			for (const auto& c : job->copy.changeForms) {
				if (job->cancel) {
					return;
				}
				++job->actors;
				const auto id = c.refID.isZero() ? 0u : job->copy.formIDOf(c.refID);
				if ((id >> 24) == 0xFF) {
					++job->spawned;
				}
				const auto f0 = std::chrono::steady_clock::now();
				try {
					if (const auto n = cf::CountStuckPathIdles(job->copy, c)) {
						job->found.push_back({ c.refID.data, id, n });
					}
				} catch (...) {
				}
				if (const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - f0).count(); ms > 200) {
					char b[128];
					std::snprintf(b, sizeof(b), "Path idle check: actor %08X took %.0f ms to read", id, ms);
					job->log.push_back(b);
				}
				++job->done;
			}
			job->ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
			job->finished = true;
		}).detach();
		_pathJob = std::move(job);
		return;
	}
	if (!_pathJob || _stuckPathDone) {
		return;
	}
	_stuckPathNext = _pathJob->done;
	_stuckPathTotal = _pathJob->total;
	if (!_pathJob->finished) {
		return;
	}
	_stuckPathDone = true;
	_stuckPath = std::move(_pathJob->found);
	_stuckPathMs = _pathJob->ms;
	_stuckPathActors = _pathJob->actors;
	_stuckPathSpawned = _pathJob->spawned;
	for (auto& l : _pathJob->log) {
		_log.push_back(std::move(l));
	}
	_log.push_back(Fmt("Path idle check: %zu actors read in %.0f ms, %zu waiting for an idle", _stuckPathActors, _stuckPathMs,
		_stuckPath.size()));
	_pathJob.reset();
}

void App::drawModCharged(const std::string& a_plugin)
{
	if (!_save) {
		return;
	}
	std::vector<const cf::ChargedItem*> mine;
	for (const auto& c : chargedItems()) {
		if (EqualNoCase(_save->pluginOf(c.inv.item), a_plugin) || (c.inv.ench && EqualNoCase(_save->pluginOf(c.inv.ench), a_plugin))) {
			mine.push_back(&c);
		}
	}
	std::size_t broken = 0;
	for (const auto* c : mine) {
		broken += cf::NeedsChargeFix(c->inv) ? 1 : 0;
	}
	ImGui::SeparatorText(Fmt(tr("Enchanted and charged items from this mod (%zu)"), mine.size()).c_str());
	if (mine.empty()) {
		ImGui::TextDisabled("%s", tr("(none in any inventory)"));
		return;
	}
	ImGui::PushStyleColor(ImGuiCol_Text, theme::Dim());
	ImGui::TextWrapped("%s", tr("Items whose base record or enchantment comes from this mod, in any inventory (yours, followers', containers). "
					   "Enchantment and Max charge are stored on the item itself in the save (ExtraEnchantment), Charge is what is left "
					   "(ExtraCharge); xEdit does not show these. \"From the plugin\": the base record's own enchantment and EAMT apply. "
					   "An item with an enchantment but max charge 0 can never be recharged with soul gems."));
	ImGui::PopStyleColor();
	if (broken) {
		ImGui::PushStyleColor(ImGuiCol_Text, theme::Bad());
		ImGui::TextWrapped(tr("%zu item(s) cannot be recharged."), broken);
		ImGui::PopStyleColor();
	}

	if (ImGui::BeginTable("charged", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable)) {
		ImGui::TableSetupColumn(tr("Item"), ImGuiTableColumnFlags_WidthStretch, 2.2f);
		ImGui::TableSetupColumn(tr("Held by"), ImGuiTableColumnFlags_WidthStretch, 1.6f);
		ImGui::TableSetupColumn(tr("Enchantment"), ImGuiTableColumnFlags_WidthStretch, 2.0f);
		ImGui::TableSetupColumn(tr("Max charge"), ImGuiTableColumnFlags_WidthStretch, 0.9f);
		ImGui::TableSetupColumn(tr("Charge"), ImGuiTableColumnFlags_WidthStretch, 0.7f);
		ImGui::TableSetupColumn(tr("Status"), ImGuiTableColumnFlags_WidthStretch, 1.6f);
		ImGui::TableHeadersRow();
		for (const auto* c : mine) {
			const auto& e = c->inv;
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(formText(e.item).c_str());
			if (e.count > 1) {
				ImGui::SameLine();
				ImGui::TextDisabled("x%d", e.count);
			}
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(c->holder == 0x14 ? tr("Player") : formText(c->holder).c_str());
			ImGui::TableNextColumn();
			if (!e.hasEnchant) {
				ImGui::TextDisabled("%s", tr("from the plugin"));
			} else if (!e.enchRaw) {
				ImGui::TextDisabled("%s", tr("(none)"));
			} else {
				ImGui::TextUnformatted(formText(e.ench).c_str());
				if ((e.ench >> 24) == 0xFF) {
					ImGui::SameLine();
					ImGui::TextDisabled("%s", tr("(made in game)"));
				}
			}
			ImGui::TableNextColumn();
			if (e.hasEnchant) {
				ImGui::Text("%u", e.maxCharge);
			} else {
				ImGui::TextDisabled("%s", tr("EAMT"));
			}
			ImGui::TableNextColumn();
			if (e.hasCharge) {
				ImGui::Text("%.0f", e.charge);
			} else {
				ImGui::TextDisabled("%s", tr("full"));
			}
			ImGui::TableNextColumn();
			if (e.hasEnchant && e.enchRaw && e.maxCharge == 0) {
				ImGui::PushStyleColor(ImGuiCol_Text, theme::Bad());
				ImGui::TextUnformatted(tr("Cannot be recharged (max charge 0)"));
				ImGui::PopStyleColor();
			} else if (cf::NeedsChargeFix(e)) {
				ImGui::PushStyleColor(ImGuiCol_Text, theme::Warn());
				ImGui::TextUnformatted(tr("Charge above its max"));
				ImGui::PopStyleColor();
			} else if (e.hasEnchant && !e.enchRaw) {
				ImGui::TextDisabled("%s", tr("No enchantment set"));
			} else {
				ImGui::PushStyleColor(ImGuiCol_Text, theme::Good());
				ImGui::TextUnformatted(tr("OK"));
				ImGui::PopStyleColor();
			}
		}
		ImGui::EndTable();
	}

	if (broken) {
		ImGui::SetNextItemWidth(ui::S(120));
		ImGui::InputInt(tr("Max charge to give them"), &_chargeFixValue, 100, 500);
		tips::Tip(tr("The maximum enchantment charge given to the broken items. A grand or black soul gem holds 3000."));
		_chargeFixValue = std::clamp(_chargeFixValue, 1, 65535);
		ImGui::SameLine();
		ImGui::TextDisabled("%s", tr("(a grand or black soul gem holds 3000)"));
		if (ImGui::Button(Fmt(tr("Fix %zu item(s) so they can be recharged"), broken).c_str())) {
			std::vector<std::pair<std::uint32_t, std::uint32_t>> only;
			for (const auto* c : mine) {
				if (cf::NeedsChargeFix(c->inv)) {
					only.push_back({ c->holderRefID, c->inv.item });
				}
			}
			const auto n = cf::FixCharges(*_save, static_cast<std::uint16_t>(_chargeFixValue), only);
			markEdited(Fmt(tr("Gave %zu item(s) of %s a max charge of %d"), n, a_plugin.c_str(), _chargeFixValue));
		}
		tips::Tip(tr("Give these enchanted items a maximum charge so they can be recharged with soul gems again (their max charge was lost, often after a mod was removed)."));
		ImGui::TextDisabled("%s", tr("Only the edited save in memory changes; write it with File > Save As."));
	}
}
