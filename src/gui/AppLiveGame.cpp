// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Work on the running game: no save needs to be open. Through ReSaverHelper (the optional SKSE plugin, version
// 12) in the game: bring every follower to the player, switch the player's controls back on, save the game, or
// all three at once - the same as holding Ctrl in the game for 8 seconds (that one works without ReSaver Plus).
#include "App.h"
#include "Ui.h"

#include "Platform.h"
#include "Theme.h"
#include "Tips.h"

#include "imgui.h"

#include <cctype>
#include <cstdlib>

namespace
{
	constexpr int kRescueHelper = 12;

	std::string Lower(std::string s)
	{
		for (auto& c : s) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return s;
	}  // the helper version with GATHER / CONTROLS / SAVEGAME / RESCUE

	void Colored(std::uint32_t a_col, const std::string& a_text)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, a_col);
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextUnformatted(a_text.c_str());
		ImGui::PopTextWrapPos();
		ImGui::PopStyleColor();
	}
}

void App::liveListFollowers()
{
	if (_liveGameBusy) {
		return;
	}
	if (liveSF()) {
		// Starfield: the followers come from the open save (followersSF); the helper's GATHER moves the ones ticked
		std::string why;
		if (!sfHelperReady(2, why)) {
			_liveGameResult = why;
			_liveGameResultOk = false;
			return;
		}
		why = followersSF(_liveFollowers);
		if (!why.empty()) {
			_liveGameResult = why;
			_liveGameResultOk = false;
			_liveFollowersShown = false;
			return;
		}
		_liveFollowersShown = true;
		_liveGameResultOk = true;
		_liveGameResult = _liveFollowers.empty() ? tr("Nobody follows you in the open save.")
												 : tr("Your followers in the open save. Tick the ones to bring, then press Bring.");
		return;
	}
	if (liveFO4()) {
		// Fallout 4: the game's own follower system brings the companion and Dogmeat; there is no list to pick from
		liveGameAction("GATHER", tr("Calling your companion and Dogmeat"));
		return;
	}
	_liveGameBusy = true;
	_liveGameResult = tr("Looking for your followers...");
	_liveGameResultOk = true;
	_live.request({ "GETOPTION", "sGatherSkip" }, [this](const LiveLink::Reply& r) { _gatherSkipRaw = LiveLink::Ok(r) ? LiveLink::Field(r, 0) : ""; });
	_live.request({ "FOLLOWERS" }, [this](const LiveLink::Reply& r) {
		_liveGameBusy = false;
		if (!LiveLink::Ok(r)) {
			// a helper before 12.2 has no list: gather the way it does
			liveGameAction("GATHER", tr("Bringing your followers"));
			return;
		}
		_liveFollowers.clear();
		const auto count = static_cast<std::size_t>(std::atoi(LiveLink::Field(r, 0).c_str()));
		for (std::size_t i = 0; i < count; ++i) {
			const auto rec = LiveLink::Field(r, i + 1);
			std::vector<std::string> p(1);
			for (char c : rec) {
				if (c == '*') {
					p.emplace_back();
				} else {
					p.back() += c;
				}
			}
			if (p.size() < 6) {
				continue;
			}
			LiveFollower f{ p[0], p[1], p[2], p[3], p[4] };
			f.wasSkipped = p[5] == "1";
			f.bring = !f.wasSkipped;
			_liveFollowers.push_back(std::move(f));
		}
		_liveFollowersShown = true;
		_liveGameResult = _liveFollowers.empty() ? tr("No followers found.")
						  : _liveFollowersGoto ? tr("Pick the follower to go to. The ones ticked come along.")
											   : tr("Tick the ones to bring, then press Bring.");
	});
}

void App::liveGameAction(const std::string& a_command, const std::string& a_what, const std::string& a_ids)
{
	if (_liveGameBusy) {
		return;
	}
	_liveGameBusy = true;
	_liveGameResult = a_what + "...";
	_liveGameResultOk = true;
	std::vector<std::string> cmd{ a_command, liveNotifyMode() };
	if (!a_ids.empty()) {
		cmd.push_back(a_ids);
	}
	_live.request(cmd, [this, a_command](const LiveLink::Reply& r) {
		_liveGameBusy = false;
		_liveGameResultOk = LiveLink::Ok(r);
		if (!_liveGameResultOk) {
			_liveGameResult = tr("The game said: ") + LiveLink::Error(r);
		} else if (a_command == "GATHER" && LiveLink::Field(r, 0) == "?") {
			_liveGameResult = tr("Your companion and Dogmeat were called to you (if they are with you: Fallout 4 does not say who came).");
		} else if (a_command == "CONTROLS" && (liveFO4() || liveSF())) {
			_liveGameResult = tr("Your controls are forced back on (ForceEnablePlayerControls). \"Give the controls back to the game\" undoes it.");
		} else if (a_command == "CONTROLSRESET") {
			_liveGameResult = tr("Your controls are back to what the game and its scripts set.");
		} else if (a_command == "GATHER" && liveSF()) {
			const auto f0 = LiveLink::Field(r, 0);
			_liveGameResultOk = f0 != "0";
			_liveGameResult = f0 == "0"   ? tr("The game did not move them: ") + LiveLink::Field(r, 1)
							  : f0 == "?" ? tr("Sent to the game (it was busy: they come when it gets to it): ") + _sfGatherNames
										  : tr("Brought next to you: ") + _sfGatherNames + tr(". Save in the game to keep it.");
		} else if (a_command == "GATHER") {
			const auto n = std::atoi(LiveLink::Field(r, 0).c_str());
			_liveGameResult = n == 0 ? std::string(tr("No followers found to bring (nobody is following you right now)."))
									 : std::to_string(n) + tr(" follower(s) brought next to you: ") + LiveLink::Field(r, 1);
		} else if (a_command == "CONTROLS") {
			_liveGameResult = tr("Your controls are switched back on.");
		} else if (a_command == "SAVEGAME") {
			_liveGameResult = tr("The game was saved as ") + LiveLink::Field(r, 0) + tr(" (a new save: nothing was overwritten).");
		} else {
			_liveGameResult = LiveLink::Field(r, 0);
		}
		_status = _liveGameResult;
	});
}

void App::drawLiveGame()
{
	ImGui::SetNextWindowSize(ImVec2(ui::S(640), 0), ImGuiCond_Appearing);
	const auto* vp = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.4f), ImGuiCond_Appearing,
		ImVec2(0.5f, 0.5f));
	if (!ImGui::Begin(trId("Work on the running game"), &_showLiveGame, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::End();
		return;
	}
	const bool fo4 = liveFO4();
	const bool sfg = liveSF();
	ImGui::PushTextWrapPos(ui::S(600));
	ImGui::TextDisabled("%s", tr("No save needs to be open: these act in the game while it runs, through ReSaverHelper (the optional SKSE plugin "
						"on the ReSaver Plus page; for Fallout 4 the F4SE one, for Starfield the SFSE one)."));
	ImGui::PopTextWrapPos();
	ImGui::Spacing();

	const auto info = _live.info();
	const bool nvg = info.connected && info.runtime == "NV";  // (124) New Vegas helper: save, controls, both (no followers)
	const bool ready = info.connected && info.inGame && helperAtLeast(kRescueHelper);
	if (!_liveEnabled) {
		Colored(theme::Caution(), tr("The link to the running game is switched off in Options > Settings."));
		if (ImGui::Button(tr("Switch it on"))) {
			_liveEnabled = true;
			saveSettings();
		}
	} else if (std::string why; sfg && !sfHelperReady(1, why)) {
		Colored(theme::Caution(), why);
	} else if (!info.connected) {
		Colored(theme::Caution(), tr("Not connected to the game. Start Skyrim (with SKSE) with ReSaverHelper.dll installed in Data\\SKSE\\Plugins, "
								  "or Fallout 4 (with F4SE and the Address Library) with the Fallout 4 ReSaverHelper.dll in Data\\F4SE\\Plugins "
								  "(or as a mod in Mod Organizer / Vortex), or Starfield (with SFSE and the Address Library) with the Starfield ReSaverHelper.dll in "
								  "Data\\SFSE\\Plugins; this window connects by itself once the game runs."));
	} else if (!helperAtLeast(kRescueHelper)) {
		Colored(theme::Caution(), tr("Connected, but the game has ReSaverHelper version ") + info.helperVersion +
									  tr(". These need version 12 or newer: update ReSaverHelper from the ReSaver Plus page") +
									  (info.runtime == "LE" ? tr(" (the Legendary Edition one: ReSaverHelper LE).") : "."));
	} else if (!info.inGame) {
		Colored(theme::Caution(), tr("Connected to the game (") + info.runtime + " " + info.gameVersion + tr("), but no save is loaded in it yet: load "
								  "your save in the game first."));
	} else {
		Colored(theme::Good(), tr("Connected to the running game (") + info.runtime + " " + info.gameVersion + tr(", ReSaverHelper ") + info.helperVersion + ").");
	}
	ImGui::Spacing();

	ImGui::BeginDisabled(!ready || _liveGameBusy);
	const ImVec2 big(ui::S(296), 0);
	if (sfg) {
		std::string why;
		const bool  v2 = sfHelperReady(2, why);
		ImGui::BeginDisabled(!v2);
		if (ImGui::Button(tr("Gather followers"), big)) {
			liveListFollowers();
		}
		ImGui::EndDisabled();
		tips::Tip(v2 ? tr("Your followers (anyone following you in the open save: companions, crew you took along, followers from mods) are "
						  "brought next to you in the running game, wherever they are. Open your latest save first: the list comes from it, "
						  "and you untick anyone you do not want moved.")
					 : why.c_str());
		ImGui::SameLine();
	}
	if (!sfg && !nvg && ImGui::Button(fo4 ? tr("Call my companion and Dogmeat") : tr("Gather followers"), big)) {
		_liveFollowersGoto = false;
		liveListFollowers();
	}
	if (!sfg && !nvg)
	tips::Tip(fo4 ? tr("Fallout 4: your current companion and Dogmeat are teleported to you by the game's own follower system (the same "
				   "teleport the game uses). Followers from mods that use their own system are not moved.")
				 : tr("Every follower you have (vanilla, DLC, and follower mods: anyone following you or set as your teammate) is brought next "
			  "to you, wherever they are: lost, stuck, left in another city or cell. They are placed in a half circle behind you. "
			  "You get the list first: untick anyone who is not with you (a follower you left at home), and they are remembered "
			  "for the hold-Ctrl rescue too (sGatherSkip in ReSaverHelper.ini)."));
	if (!sfg && !nvg) {
		ImGui::SameLine();
	} else if (sfg) {
		ImGui::NewLine();
	}
	// (126) Skyrim: "Take me to a follower" - the player goes to the one picked, the others ticked come along
	const bool skyrim = !sfg && !nvg && !fo4;
	const int  gotoHelper = info.runtime == "LE" ? 14 : 29;
	if (skyrim) {
		ImGui::BeginDisabled(!helperAtLeast(gotoHelper));
		if (ImGui::Button(tr("Take me to a follower"), big)) {
			_liveFollowersGoto = true;
			liveListFollowers();
		}
		ImGui::EndDisabled();
		tips::Tip(helperAtLeast(gotoHelper)
					  ? tr("Your followers, each with its own \"Take me to\" button: you are moved next to that one, wherever she is (another "
						   "city or dungeon: the game shows a loading screen). The other followers ticked \"Comes along\" are brought to you "
						   "there once you arrive, so the whole group meets at her.")
					  : (info.runtime == "LE" ? tr("Needs ReSaverHelper LE 14 or newer: update it from the ReSaver Plus page.")
											  : tr("Needs ReSaverHelper 29 or newer: update it from the ReSaver Plus page.")));
		ImGui::SameLine();
	}
	if (ImGui::Button(tr("Get my controls back"), big)) {
		liveGameAction("CONTROLS", tr("Switching your controls back on"));
	}
	tips::Tip(fo4 || sfg ? tr("ForceEnablePlayerControls - your controls are switched on whatever scripts or scenes disabled them. "
				   "Use \"Give the controls back to the game\" when the scene or mod that stuck them is over.")
				 : tr("Switches the player's controls back on (EnablePlayerControls): moving, fighting, menus, activating, looking around, "
			  "sneaking, the journal. For a scene or a mod that left you unable to move."));
	if (ImGui::Button(tr("Save the game now"), big)) {
		liveGameAction("SAVEGAME", tr("Saving the game"));
	}
	tips::Tip(tr("Saves the game as a new save, ReSaverPP_Rescue_<date>_<time>: your other saves are not touched."));
	ImGui::SameLine();
	if (sfg || nvg) {
		if (ImGui::Button(tr("Both: save, then controls"), big)) {
			liveGameAction("RESCUE", tr("Saving and switching your controls on"));
		}
		tips::Tip(tr("Saves the game (a new save), then forces your controls back on: the same as holding Ctrl in the game."));
	} else if (ImGui::Button(tr("All three: save, controls, followers"), big)) {
		liveGameAction("RESCUE", tr("Saving, switching your controls on and bringing your followers"));
	}
	if (!sfg && !nvg) {
		tips::Tip(tr("Saves the game (a new save), switches your controls back on and brings every follower next to you: the same as holding "
				  "Ctrl in the game. The save is made first, so it is the game as it was before the followers moved."));
	}
	if (fo4 || sfg) {
		if (ImGui::Button(tr("Give the controls back to the game"), big)) {
			liveGameAction("CONTROLSRESET", tr("Giving the controls back to the game"));
		}
		tips::Tip(tr("Undoes \"Get my controls back\" (ResetForceEnabledPlayerControls), so scenes and scripts can disable your "
				  "controls again as the game expects. Use it once the scene or mod that stuck them is over."));
	}
	ImGui::EndDisabled();
	if (_liveFollowersShown && ready) {
		ImGui::Spacing();
		ImGui::SeparatorText(tr("Your followers"));
		if (_liveFollowers.empty()) {
			ImGui::TextDisabled("%s", tr("Nobody is following you right now."));
		} else if (ImGui::BeginTable("##followers", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit,
					   ImVec2(ui::S(600), 0))) {
			ImGui::TableSetupColumn(_liveFollowersGoto ? tr("Comes along") : tr("Bring"));
			ImGui::TableSetupColumn(tr("Name"), ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn(tr("Why"), ImGuiTableColumnFlags_WidthFixed, ui::S(140));
			ImGui::TableSetupColumn(tr("Where"), ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableHeadersRow();
			for (std::size_t i = 0; i < _liveFollowers.size(); ++i) {
				auto& f = _liveFollowers[i];
				ImGui::PushID(static_cast<int>(i));
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::BeginDisabled(f.id.empty());  // (Starfield: a follower with no actor in the save)
				ImGui::Checkbox("##bring", &f.bring);
				ImGui::EndDisabled();
				ImGui::TableNextColumn();
				if (_liveFollowersGoto) {
					// (126) one button per follower: go to her, the ticked others come along
					ImGui::BeginDisabled(f.id.empty() || _liveGameBusy);
					if (ImGui::Button((tr("Take me to ") + f.name).c_str())) {
						std::string others, names;
						for (const auto& o : _liveFollowers) {
							if (&o != &f && o.bring && !o.id.empty()) {
								others += (others.empty() ? "" : ",") + o.id;
								names += (names.empty() ? "" : ", ") + o.name;
							}
						}
						_liveFollowersShown = false;
						_liveGameBusy = true;
						_liveGameResultOk = true;
						_liveGameResult = tr("Taking you to ") + f.name + "...";
						std::vector<std::string> cmd{ "GOTO", liveNotifyMode(), f.id };
						if (!others.empty()) {
							cmd.push_back(others);
						}
						_live.request(cmd, [this, names](const LiveLink::Reply& r) {
							_liveGameBusy = false;
							_liveGameResultOk = LiveLink::Ok(r) && LiveLink::Field(r, 0) == "1";
							if (!LiveLink::Ok(r)) {
								_liveGameResult = tr("The game said: ") + LiveLink::Error(r);
							} else if (!_liveGameResultOk) {
								_liveGameResult = tr("Not moved: ") + LiveLink::Field(r, 1);
							} else {
								_liveGameResult = tr("Taken to ") + LiveLink::Field(r, 1) +
												  (names.empty() ? std::string(".") : tr(". Coming along once you are there: ") + names + ".");
							}
							_status = _liveGameResult;
						});
					}
					ImGui::EndDisabled();
				} else {
					ImGui::TextUnformatted(f.name.c_str());
				}
				if (ImGui::IsItemHovered()) {
					ImGui::SetTooltip("%s (%s)", f.key.c_str(), f.id.c_str());
				}
				ImGui::TableNextColumn();
				ImGui::TextDisabled("%s", f.why.c_str());
				if (ImGui::IsItemHovered()) {
					ImGui::SetTooltip("%s", f.why == "teammate" ? tr("Marked as your teammate, but not in the follower faction: some follower mods keep "
															 "this on while the follower waits at home.")
															 : tr("In the game's follower faction or held by a follower quest."));
				}
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(f.where.c_str());
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		if (!sfg && !_liveFollowersGoto) {  // (Starfield's helper has no list of its own to skip)
			ImGui::Checkbox(tr("Remember the unticked ones (the hold-Ctrl rescue leaves them alone too)"), &_liveFollowersRemember);
		}
		std::size_t ticked = 0;
		for (const auto& f : _liveFollowers) {
			ticked += f.bring ? 1 : 0;
		}
		if (_liveFollowersGoto) {
			ImGui::TextDisabled("%s", tr("Press \"Take me to\" on the one to go to. The others ticked \"Comes along\" are brought to you there."));
		}
		ImGui::BeginDisabled(_liveGameBusy || _liveFollowers.empty());
		if (!_liveFollowersGoto && ImGui::Button((tr("Bring ") + std::to_string(ticked) + tr(" follower(s)")).c_str())) {
			if (_liveFollowersRemember && !sfg) {
				// sGatherSkip: what it had for characters not in this list, plus the unticked ones
				std::vector<std::string> keep;
				std::string              one;
				auto                     flush = [&] {
                    while (!one.empty() && one.front() == ' ') {
                        one.erase(0, 1);
                    }
                    while (!one.empty() && one.back() == ' ') {
                        one.pop_back();
                    }
                    bool listed = false;
                    for (const auto& f : _liveFollowers) {
                        listed = listed || Lower(one) == Lower(f.key) || Lower(one) == Lower(f.id);
                    }
                    if (!one.empty() && !listed) {
                        keep.push_back(one);
                    }
                    one.clear();
				};
				for (char c : _gatherSkipRaw) {
					if (c == ',' || c == ';') {
						flush();
					} else {
						one += c;
					}
				}
				flush();
				for (const auto& f : _liveFollowers) {
					if (!f.bring) {
						keep.push_back(f.key);
					}
				}
				std::string v;
				for (const auto& k : keep) {
					v += (v.empty() ? "" : ",") + k;
				}
				_gatherSkipRaw = v;
				_live.request({ "SETOPTION", "sGatherSkip", v }, [](const LiveLink::Reply&) {});
			}
			std::string ids;
			_sfGatherNames.clear();
			for (const auto& f : _liveFollowers) {
				if (f.bring && !f.id.empty()) {
					ids += (ids.empty() ? "" : ",") + f.id;
					_sfGatherNames += (_sfGatherNames.empty() ? "" : ", ") + f.name;
				}
			}
			_liveFollowersShown = false;
			if (ids.empty()) {
				_liveGameResult = tr("Nobody ticked: nobody moved.");
			} else {
				liveGameAction("GATHER", tr("Bringing your followers"), ids);
			}
		}
		ImGui::EndDisabled();
		if (!_liveFollowersGoto) {
			ImGui::SameLine();
		}
		if (ImGui::Button(tr("Cancel"))) {
			_liveFollowersShown = false;
			_liveGameResult.clear();
		}
	}
	if (!_liveGameResult.empty()) {
		ImGui::Spacing();
		Colored(_liveGameBusy ? ImGui::GetColorU32(ImGuiCol_TextDisabled) : _liveGameResultOk ? theme::Good() : theme::Bad(), _liveGameResult);
	}

	// the hold-Ctrl rescue in the game
	ImGui::Spacing();
	ImGui::SeparatorText(tr("Hold Ctrl in the game"));
	if (ready && !_rescueOptsAsked) {
		_rescueOptsAsked = true;
		_live.request({ "GETOPTION", "bRescueHotkey" }, [this](const LiveLink::Reply& r) {
			if (LiveLink::Ok(r)) {
				_rescueHotkey = LiveLink::Field(r, 0) == "1" ? 1 : 0;
			}
		});
		_live.request({ "GETOPTION", "iRescueHoldSeconds" }, [this](const LiveLink::Reply& r) {
			if (LiveLink::Ok(r)) {
				_rescueSeconds = std::atoi(LiveLink::Field(r, 0).c_str());
			}
		});
	}
	if (!info.connected) {
		_rescueOptsAsked = false;  // asked again on the next connection
	}
	ImGui::PushTextWrapPos(ui::S(600));
	ImGui::TextWrapped(tr("Holding Ctrl for %d seconds in the game saves it (a new save), switches your controls back on and brings your "
					   "followers to you, even when ReSaver Plus is not running. It works while the game is the window in front; let go of "
					   "Ctrl to do it again."),
		_rescueSeconds);
	ImGui::PopTextWrapPos();
	ImGui::BeginDisabled(!ready || _rescueHotkey < 0);
	bool on = _rescueHotkey == 1;
	if (ImGui::Checkbox(tr("On"), &on)) {
		_rescueHotkey = on ? 1 : 0;
		_live.request({ "SETOPTION", "bRescueHotkey", on ? "1" : "0" }, [](const LiveLink::Reply&) {});
	}
	tips::Tip(tr("Saved in ReSaverHelper.ini (bRescueHotkey) next to the DLL."));
	ImGui::SameLine();
	ImGui::SetNextItemWidth(ui::S(220));
	ImGui::SliderInt(tr("seconds to hold"), &_rescueSeconds, 3, 60);
	if (ImGui::IsItemDeactivatedAfterEdit()) {
		_live.request({ "SETOPTION", "iRescueHoldSeconds", std::to_string(_rescueSeconds) }, [](const LiveLink::Reply&) {});
	}
	tips::Tip(tr("How long Ctrl must be held (iRescueHoldSeconds in ReSaverHelper.ini). Ctrl is also Sneak, which is a press, not a hold, "
			  "so a long hold does not get in the way."));
	ImGui::EndDisabled();

	ImGui::Spacing();
	ImGui::SeparatorText(tr("More"));
	if (ImGui::Button(tr("Ask the AI about the running game"))) {
		_showAi = true;
	}
	tips::Tip(tr("The AI can also look at and fix quests in the running game (stage, complete, stop, reset, refresh the journal), and read "
			  "your logs, with no save open."));
	ImGui::SameLine();
	if (ImGui::Button(tr("Close"))) {
		_showLiveGame = false;
	}
	ImGui::End();
}
