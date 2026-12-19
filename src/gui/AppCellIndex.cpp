// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// (113) The open save's plugins with an out-of-date worldspace cell index (core/CellIndex.h): checked in the
// background once the mods are scanned, shown as a warning on the home page with a repair button per plugin.
#include "App.h"
#include "Theme.h"
#include "Tips.h"

#include "core/CellIndex.h"

#include "imgui.h"

#include <cstdio>
#include <thread>

using namespace ess;

namespace
{
	std::string Fmt(const char* f, auto... args)
	{
		char buf[1024];
		std::snprintf(buf, sizeof(buf), f, args...);
		return buf;
	}
	void TextColored(std::uint32_t col, const std::string& s)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, col);
		ImGui::TextWrapped("%s", s.c_str());
		ImGui::PopStyleColor();
	}
}

void App::drawCellIndexBanner()
{
	// Skyrim SE/AE/VR saves only (the table's layout was checked on Skyrim.esm)
	if (!_save || _save->isFO4() || _save->isSF() || _save->isLE()) {
		return;
	}
	if (_cellIdxFor != _save.get() || _cellIdxSources != _sources.get()) {
		if (!_sources->scanned() || scanning()) {
			return;  // (the plugins are found through the scan of the mods)
		}
		_cellIdxFor = _save.get();
		_cellIdxSources = _sources.get();
		_cellIdxDismissed = false;
		auto job = std::make_shared<CellIdxJob>();
		_cellIdxJob = job;
		std::vector<std::string> plugins = _save->plugins.full;
		plugins.insert(plugins.end(), _save->plugins.lite.begin(), _save->plugins.lite.end());
		std::thread([job, plugins, src = _sources, gf = gameFolder()] {
			for (const auto& name : plugins) {
				std::optional<std::filesystem::path> path = src->pluginPath(name);
				if (!path && !gf.empty()) {
					std::error_code ec;
					if (const auto f = gf / "Data" / name; std::filesystem::exists(f, ec)) {
						path = f;
					}
				}
				if (!path) {
					continue;
				}
				if (const auto c = cellindex::CheckPlugin(*path); c.ok && c.wrong()) {
					job->bad.push_back({ name, *path, c.wrong() });
				}
			}
			job->done = true;
		}).detach();
	}
	if (!_cellIdxJob || !_cellIdxJob->done || _cellIdxJob->bad.empty() || _cellIdxDismissed) {
		return;
	}
	auto& bad = _cellIdxJob->bad;
	ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::BannerBg());
	ImGui::BeginChild("##cellindex", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
	TextColored(theme::Bad(),
		Fmt(tr("This save needs %zu plugin(s) whose cell index is out of date. The game reads their outdoor cells from the wrong "
			   "place: missing objects, NPCs acting oddly, cells that do not load, crashes. It usually comes from a translation tool "
			   "or another editor that changed the plugin without rebuilding the index. Repair each one before you play (close the "
			   "game first); the save itself needs no change."),
			bad.size()));
	for (auto& b : bad) {
		ImGui::PushID(b.plugin.c_str());
		ImGui::Bullet();
		ImGui::SameLine();
		if (b.message.empty()) {
			ImGui::TextUnformatted(Fmt(tr("%s: %zu wrong entries"), b.plugin.c_str(), b.wrong).c_str());
			ImGui::SameLine();
			if (ImGui::SmallButton(tr("Repair cell index"))) {
				const auto r = cellindex::RepairPlugin(b.path);
				b.ok = r.ok;
				b.message = r.message;
			}
			tips::Tip(tr("Rebuilds the plugin's worldspace cell index from where its cells really are, as xEdit does when it saves. "
			          "The original file is kept next to it (.resaverpp.bak)."));
		} else {
			TextColored(b.ok ? theme::Good() : theme::Bad(), b.plugin + ": " + b.message);
		}
		ImGui::PopID();
	}
	if (ImGui::Button(tr("Hide"))) {
		_cellIdxDismissed = true;
	}
	tips::Tip(tr("Hides this until the next save is opened. Tools > Load order check lists these plugins too."));
	ImGui::EndChild();
	ImGui::PopStyleColor();
	ImGui::Spacing();
}
