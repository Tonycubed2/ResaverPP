#include "PCH.h"
#include "Server.h"

#include "AiPage.h"
#include "Game.h"
#include "GhostRemove.h"
#include "Nearby.h"
#include "SceneWatch.h"
#include "Protocol.h"
#include "Report.h"
#include "Rescue.h"
#include "Settings.h"
#include "SkyFix.h"
#include "Transplant.h"

namespace Server
{
	namespace
	{
		std::atomic<bool> g_connected{ false };  // ReSaver Plus has the pipe open (version 15: shown on the F1 page)

		std::string RuntimeName()
		{
			if (REL::Module::IsVR()) {
				return "VR";
			}
			return REL::Module::IsAE() ? "AE" : "SE";
		}

		// how long a request waits for the game's main thread (a heavily modded game can stall for many seconds)
		constexpr auto kWait = 30s;

		std::uint32_t ParseHex(const std::string& s)
		{
			try {
				return static_cast<std::uint32_t>(std::stoul(s, nullptr, 16));
			} catch (...) {
				return 0;
			}
		}

		std::vector<std::string> Handle(const std::vector<std::string>& f)
		{
			const auto& cmd = f.size() > 1 ? f[1] : std::string();
			auto        arg = [&](std::size_t i) { return f.size() > i + 2 ? f[i + 2] : std::string(); };
			auto        err = [](std::string m) { return std::vector<std::string>{ "ERR", std::move(m) }; };

			if (cmd == "HELLO") {
				return { "OK", "ReSaverHelper", std::to_string(proto::kHelperVersion), REL::Module::get().version().string(), RuntimeName(),
					Game::InGame() ? "1" : "0" };
			}
			if (cmd == "GETOPTION") {
				const auto v = Settings::GetOption(arg(0));
				return v.empty() ? err("unknown option " + arg(0)) : std::vector<std::string>{ "OK", v };
			}
			if (cmd == "SETOPTION") {
				if (!Settings::SetOption(arg(0), arg(1))) {
					return err("invalid option or value: " + arg(0) + "=" + arg(1));
				}
				if (!Settings::Save()) {
					return err("could not write " + Settings::IniPath().string());
				}
				spdlog::info("Option {} set to {} by ReSaver++", arg(0), arg(1));
				return { "OK" };
			}
			if (cmd == "AICONFIG") {  // version 23: ReSaver Plus hands its AI settings over for the F1 page's "Ask the AI"
				std::vector<std::string> a(f.begin() + 2, f.end());
				const auto               why = AiPage::Configure(a);
				return why.empty() ? std::vector<std::string>{ "OK" } : err(why);
			}
			if (cmd == "NOTIFY") {
				Game::Notify(arg(0), arg(1));
				return { "OK" };
			}
			if (cmd == "PROGRESS") {
				const auto p = Game::RefreshProgress();
				return { "OK", std::to_string(p.done), std::to_string(p.total), p.running ? "1" : "0" };
			}
			if (!Game::InGame()) {
				return err("no game loaded yet (load a save first)");
			}
			// Everything a main-thread task touches is owned by the task (values and shared_ptr copies),
			// never by this function's stack: when the game is busy the task can run long after this
			// request has given up waiting (version 1 crashed that way after a long stall).
			// version 12: rescue tools for a running game that is stuck
			if (cmd == "RESCUE") {
				// waits for the main thread twice (save first, the followers a few seconds later)
				const auto line = Rescue::RunAll();
				Game::Notify(arg(0), line);
				return { "OK", line };
			}
			if (cmd == "FOLLOWERS") {
				auto list = std::make_shared<std::vector<std::string>>();
				if (!Game::RunOnMain([list] { *list = Rescue::ListFollowers(); }, kWait)) {
					return err("the game is busy (it did not answer within 30 seconds)");
				}
				std::vector<std::string> out{ "OK", std::to_string(list->size()) };
				out.insert(out.end(), list->begin(), list->end());
				return out;
			}
			if (cmd == "GATHER" || cmd == "CONTROLS" || cmd == "SAVEGAME") {
				struct State
				{
					std::vector<std::string> names;
					std::string              save;
					std::vector<RE::FormID>  only;  // GATHER <notify> <ids>: just these (picked in ReSaver Plus)
				};
				auto st = std::make_shared<State>();
				for (std::size_t a = 0, b; cmd == "GATHER" && a < arg(1).size(); a = b + 1) {
					b = arg(1).find(',', a);
					if (b == std::string::npos) {
						b = arg(1).size();
					}
					if (const auto id = ParseHex(arg(1).substr(a, b - a))) {
						st->only.push_back(id);
					}
				}
				if (!Game::RunOnMain(
						[st, cmd] {
							if (cmd == "GATHER") {
								st->names = Rescue::GatherFollowers(st->only.empty() ? nullptr : &st->only);
							} else if (cmd == "CONTROLS") {
								Rescue::RestoreControls();
							} else {
								st->save = Rescue::SaveGame();
							}
						},
						kWait)) {
					return err("the game is busy (it did not answer within 30 seconds)");
				}
				std::string names;
				for (const auto& n : st->names) {
					names += (names.empty() ? "" : ", ") + n;
				}
				if (cmd == "GATHER") {
					Game::Notify(arg(0), st->names.empty() ? "ReSaver++: no followers to bring" :
														 std::format("ReSaver++: {} follower(s) brought to you: {}", st->names.size(), names));
					return { "OK", std::to_string(st->names.size()), names };
				}
				if (cmd == "CONTROLS") {
					Game::Notify(arg(0), "ReSaver++: your controls are switched back on");
					return { "OK" };
				}
				Game::Notify(arg(0), "ReSaver++: game saved as " + st->save);
				return { "OK", st->save };
			}
			// version 29: "Take me to" a follower (Rescue::GoToFollower); GOTO <notify> <id> [<others, comma separated>]:
			// once the player has arrived (after the loading screen), the others are brought to the player there, so the
			// whole group comes to her
			if (cmd == "GOTO") {
				const auto id = ParseHex(arg(1));
				std::vector<RE::FormID> others;
				for (std::size_t a = 0, b; a < arg(2).size(); a = b + 1) {
					b = arg(2).find(',', a);
					if (b == std::string::npos) {
						b = arg(2).size();
					}
					if (const auto o = ParseHex(arg(2).substr(a, b - a)); o && o != id) {
						others.push_back(o);
					}
				}
				auto st = std::make_shared<std::pair<std::string, std::string>>();  // name, why not
				if (!Game::RunOnMain([st, id, others, notify = arg(0)] { st->first = Rescue::GoToWithGroup(id, others, notify, st->second); }, kWait)) {
					return err("the game is busy (it did not answer within 30 seconds)");
				}
				if (st->first.empty()) {
					return { "OK", "0", st->second };
				}
				return { "OK", "1", st->first, std::to_string(others.size()) };
			}
			// version 13: follower and beast form fixes, done by the game's own scripts (SkyFix.h)
			if (cmd == "FOLLOWERSET" || cmd == "TEAMMATE" || cmd == "BEASTREVERT") {
				auto       why = std::make_shared<std::string>("the game did not run it");
				const auto id = ParseHex(arg(0));
				const auto a1 = arg(1);
				const bool ran = Game::RunOnMain(
					[why, cmd, id, a1, which = arg(0)] {
						if (cmd == "FOLLOWERSET") {
							*why = SkyFix::SetFollower(id);
						} else if (cmd == "TEAMMATE") {
							*why = SkyFix::Teammate(id, a1 == "1");
						} else {
							*why = SkyFix::BeastRevert(which);
						}
					},
					kWait);
				if (!ran) {
					return err("the game is busy (it did not answer within 30 seconds)");
				}
				const auto notify = cmd == "TEAMMATE" ? arg(2) : arg(1);
				if (!why->empty()) {
					Game::Notify(notify, "ReSaverHelper: " + *why);
					return { "OK", "0", *why };
				}
				Game::Notify(notify, cmd == "FOLLOWERSET" ? "ReSaverHelper: follower taken back" : cmd == "TEAMMATE" ? "ReSaverHelper: teammate flag changed" : "ReSaverHelper: turning you back");
				return { "OK", "1" };
			}
			// version 15: ghost actors, the console's disable + markfordelete on each (GhostRemove.h); one main-thread task per
			// id, so the log shows which id the game was on if it crashes
			if (cmd == "GHOSTREMOVE") {
				const auto ids = proto::ParseIdList(arg(0));
				if (ids.empty()) {
					return err("no ids given (GHOSTREMOVE <id>[,<id>...])");
				}
				spdlog::info("ghost: removing {} actor(s) asked for by ReSaver++", ids.size());
				std::vector<std::string> out{ "OK", std::to_string(ids.size()) };
				std::size_t              done = 0;
				for (const auto id : ids) {
					auto       res = std::make_shared<std::atomic<int>>(-1);
					const bool ran = Game::RunOnMain([id, res] { res->store(static_cast<int>(GhostRemove::Remove(id))); }, kWait);
					const int  r = res->load();
					std::string word = !ran || r < 0 ? "the game did not answer within 30 seconds" : GhostRemove::Word(static_cast<GhostRemove::Result>(r));
					done += word == "done";
					out.push_back(std::format("{:08X}*{}", id, word));
				}
				Game::Notify(arg(1), std::format("ReSaverHelper: {} of {} ghost actor(s) disabled and marked for delete. Save the game now.", done, ids.size()));
				return out;
			}
			if (cmd == "QUEST") {
				struct State
				{
					Game::QuestInfo q;
				};
				auto       st = std::make_shared<State>();
				const auto formID = ParseHex(arg(0));
				if (!Game::RunOnMain([st, formID] { st->q = Game::GetQuest(formID); }, kWait)) {
					return err("the game is busy (it did not answer within 30 seconds)");
				}
				const auto& q = st->q;
				if (!q.found) {
					return err("no quest " + arg(0) + " in this game");
				}
				std::string objs;
				for (const auto& [i, o] : q.objectives) {
					objs += (objs.empty() ? "" : ",") + std::to_string(i) + ":" + std::to_string(o);
				}
				return { "OK", q.editorID, std::format("{:04X}", q.flags), std::to_string(q.currentStage), q.running ? "1" : "0",
					q.completed ? "1" : "0", objs };
			}
			if (cmd == "SETSTAGE") {
				const auto formID = ParseHex(arg(0));
				int        stage = -1;
				try {
					stage = std::stoi(arg(1));
				} catch (...) {
				}
				if (!formID || stage < 0 || stage > 0xFFFF) {
					return err("bad quest or stage");
				}
				struct Outcome
				{
					bool          ok = false, running = false, completed = false;
					std::uint16_t stage = 0;
				};
				auto       result = std::make_shared<std::promise<Outcome>>();
				auto       fut = result->get_future();
				const auto notify = arg(2), message = arg(3);
				const auto st16 = static_cast<std::uint16_t>(stage);
				const bool ran = Game::RunOnMain(
					[formID, st16, result, notify, message] {
						Game::SetStage(formID, st16, [formID, result, notify, message](bool ok) {
							Game::Notify(notify, ok ? (message.empty() ? "ReSaverHelper: quest stage set" : message) : "ReSaverHelper: the game refused that stage");
							Outcome o;
							o.ok = ok;
							if (auto* q = RE::TESForm::LookupByID<RE::TESQuest>(formID)) {
								o.running = Game::Running(q);
								o.completed = q->IsCompleted();
								o.stage = q->GetCurrentStageID();
							}
							try {
								result->set_value(o);
							} catch (...) {
							}
						});
					},
					kWait);
				if (!ran) {
					return { "OK", "?" };  // queued: the game is busy and does it as soon as it can
				}
				if (fut.wait_for(15s) != std::future_status::ready) {
					return { "OK", "?" };  // still running (a long stage script): it continues in the game
				}
				const auto o = fut.get();
				return { "OK", o.ok ? "1" : "0", o.running ? "1" : "0", o.completed ? "1" : "0", std::to_string(o.stage) };
			}
			if (cmd == "STOP" || cmd == "RESET") {
				const auto formID = ParseHex(arg(0));
				if (!formID) {
					return err("bad quest");
				}
				struct Outcome
				{
					bool          ok = false, running = false, completed = false;
					std::uint16_t stage = 0;
				};
				auto       result = std::make_shared<std::promise<Outcome>>();
				auto       fut = result->get_future();
				const auto notify = arg(1), message = arg(2);
				const bool reset = cmd == "RESET";
				const bool ran = Game::RunOnMain(
					[formID, result, notify, message, reset] {
						auto then = [formID, result, notify, message, reset](bool ok) {
							Game::Notify(notify, ok ? (message.empty() ? (reset ? "ReSaverHelper: quest reset" : "ReSaverHelper: quest stopped") : message)
												  : (reset ? "ReSaverHelper: the quest could not be reset" : "ReSaverHelper: the quest could not be stopped"));
							Outcome o;
							o.ok = ok;
							if (auto* q = RE::TESForm::LookupByID<RE::TESQuest>(formID)) {
								o.running = Game::Running(q);
								o.completed = q->IsCompleted();
								o.stage = q->GetCurrentStageID();
							}
							try {
								result->set_value(o);
							} catch (...) {
							}
						};
						if (reset) {
							Game::Reset(formID, then);
						} else {
							Game::Stop(formID, then);
						}
					},
					kWait);
				if (!ran || fut.wait_for(15s) != std::future_status::ready) {
					return { "OK", "?" };
				}
				const auto o = fut.get();
				return { "OK", o.ok ? "1" : "0", o.running ? "1" : "0", o.completed ? "1" : "0", std::to_string(o.stage) };
			}
			if (cmd == "COMPLETE") {
				const auto formID = ParseHex(arg(0));
				if (!formID) {
					return err("bad quest");
				}
				auto       result = std::make_shared<std::promise<bool>>();
				auto       fut = result->get_future();
				const auto notify = arg(1), message = arg(2);
				const bool ran = Game::RunOnMain(
					[formID, result, notify, message] {
						Game::Complete(formID, [result, notify, message](bool ok) {
							Game::Notify(notify, ok ? (message.empty() ? "ReSaverHelper: quest marked completed" : message) : "ReSaverHelper: the quest could not be marked completed");
							try {
								result->set_value(ok);
							} catch (...) {
							}
						});
					},
					kWait);
				if (!ran || fut.wait_for(15s) != std::future_status::ready) {
					return { "OK", "?" };
				}
				return { "OK", fut.get() ? "1" : "0" };
			}
			if (cmd == "NEARBY") {  // version 31
				const float radius = arg(0).empty() ? 4000.0f : std::clamp(static_cast<float>(std::atof(arg(0).c_str())), 200.0f, 30000.0f);
				const auto  quests = arg(1).empty() ? std::size_t{ 10 } : static_cast<std::size_t>(std::clamp(std::atoi(arg(1).c_str()), 1, 40));
				auto        text = std::make_shared<std::string>();
				if (!Game::RunOnMain([text, radius, quests] { *text = Nearby::Look(radius, quests); }, kWait)) {
					return err("the game is busy (it did not answer in time)");
				}
				return text->empty() ? err("could not look around (see ReSaverHelper.log)") : std::vector<std::string>{ "OK", *text };
			}
			if (cmd == "SCENES") {  // version 34
				auto text = std::make_shared<std::string>();
				if (!Game::RunOnMain([text] { *text = SceneWatch::Text(40); }, kWait)) {
					return err("the game is busy (it did not answer in time)");
				}
				return { "OK", text->empty() ? "no cut-off scene is known (since this game session, and earlier ones of this character with ReSaverHelper 34)" : *text };
			}
			if (cmd == "SCENE") {  // version 31
				const auto id = static_cast<RE::FormID>(std::strtoul(arg(0).c_str(), nullptr, 16));
				if (arg(1).empty()) {
					auto text = std::make_shared<std::string>();
					if (!Game::RunOnMain([text, id] { *text = Nearby::Scene(id); }, kWait)) {
						return err("the game is busy (it did not answer in time)");
					}
					return text->empty() ? err("no scene with this form ID") : std::vector<std::string>{ "OK", *text };
				}
				const auto what = arg(1);
				if (what != "start" && what != "stop" && what != "force" && what != "restart" && what != "skip" && what != "finish" && what != "resume") {
					return err("SCENE <form id> [start|stop|force|restart|skip [<phase>]|finish|resume [<phase>]]");
				}
				auto done = std::make_shared<std::promise<std::string>>();
				auto fut = done->get_future();
				const auto phase = static_cast<std::uint32_t>(std::max(0, std::atoi(arg(2).c_str())));
				std::thread([done, id, what, phase] { done->set_value(Nearby::SceneDo(id, what, phase)); }).detach();
				if (fut.wait_for(20s) != std::future_status::ready) {
					return { "OK", "? not done yet: with a menu open the game is paused, and it is done when the menu is closed; a long scene takes a while. Ask SCENE again then" };
				}
				return { "OK", fut.get() };
			}
			if (cmd == "SNAPSHOT") {
				struct State
				{
					std::filesystem::path path;
					std::string           error;
					std::size_t           lines = 0;
				};
				auto st = std::make_shared<State>();
				if (!Game::RunOnMain([st] { st->path = Transplant::Snapshot(st->error, st->lines); }, 60s)) {
					return err("the game is busy (it did not answer within 60 seconds)");
				}
				if (st->path.empty()) {
					return err(st->error);
				}
				return { "OK", st->path.string(), std::to_string(st->lines) };
			}
			if (cmd == "REPORT") {
				struct State
				{
					std::filesystem::path path;
					std::string           error;
					std::size_t           lines = 0;
				};
				auto st = std::make_shared<State>();
				if (!Game::RunOnMain([st] { st->path = Report::Write(st->error, st->lines); }, 60s)) {
					return err("the game is busy (it did not answer within 60 seconds)");
				}
				if (st->path.empty()) {
					return err(st->error);
				}
				return { "OK", st->path.string(), std::to_string(st->lines) };
			}
			// version 25: console lines, as typed in the game's console (each argument one line; a line may also hold
			// several, separated by ';'); answers OK, the number of lines run, then one field per line: what it printed
			if (cmd == "CONSOLE") {
				std::vector<std::string> lines;
				for (std::size_t i = 2; i < f.size(); ++i) {
					std::size_t a = 0;
					while (a <= f[i].size()) {
						auto b = f[i].find(';', a);
						if (b == std::string::npos) {
							b = f[i].size();
						}
						auto one = f[i].substr(a, b - a);
						one.erase(0, one.find_first_not_of(' '));
						while (!one.empty() && one.back() == ' ') {
							one.pop_back();
						}
						if (!one.empty()) {
							lines.push_back(one);
						}
						a = b + 1;
					}
				}
				if (lines.empty()) {
					return err("no console line given");
				}
				if (lines.size() > 30) {
					return err("at most 30 console lines in one call");
				}
				auto out = std::make_shared<std::vector<std::string>>();
				if (!Game::RunOnMain([out, lines] { *out = Game::ConsoleLines(lines); }, kWait)) {
					return { "OK", "?" };
				}
				std::vector<std::string> r{ "OK", std::to_string(lines.size()) };
				r.insert(r.end(), out->begin(), out->end());
				return r;
			}
			if (cmd == "APPLY") {
				auto       why = std::make_shared<std::string>("the game did not run it");
				const auto record = std::vector<std::string>(f.begin() + 2, f.end());
				if (!Game::RunOnMain([why, record] {
						*why = Transplant::Apply(record);
						std::string what;
						for (std::size_t i = 0; i < record.size() && i < 6; ++i) {
							what += (i ? " " : "") + record[i];
						}
						spdlog::info("Apply {}: {}", what, why->empty() ? "done" : *why);
					}, kWait)) {
					return { "OK", "?" };
				}
				return why->empty() ? std::vector<std::string>{ "OK", "1" } : std::vector<std::string>{ "OK", "0", *why };
			}
			if (cmd == "RESOLVE") {
				auto       id = std::make_shared<std::uint32_t>(0);
				const auto plugin = arg(0), local = arg(1);
				if (!Game::RunOnMain([id, plugin, local] {
						auto* dh = RE::TESDataHandler::GetSingleton();
						std::uint32_t l = 0;
						try {
							l = static_cast<std::uint32_t>(std::stoul(local, nullptr, 16));
						} catch (...) {
						}
						auto* form = dh ? dh->LookupForm(l, plugin) : nullptr;
						*id = form ? form->GetFormID() : 0;
					}, kWait)) {
					return err("the game is busy");
				}
				if (!*id) {
					return err(local + " from " + plugin + " is not in this game");
				}
				return { "OK", std::format("{:08X}", *id) };
			}
			if (cmd == "REFRESH") {
				auto       n = std::make_shared<std::atomic<std::size_t>>(0);
				const auto notify = arg(0);
				auto blocked = std::make_shared<std::atomic<bool>>(false);
				if (!Game::RunOnMain([blocked] { blocked->store(Game::MenuBlocksRefresh()); }, kWait)) {
					return err("the game is busy (it did not answer within 30 seconds)");
				}
				if (blocked->load()) {
					return err("close the game's menus first (the journal is refreshed only while you are playing)");
				}
				if (!Game::RunOnMain([n, notify] { n->store(Game::StartRefresh(notify)); }, kWait)) {
					return err("the game is busy (it did not answer within 30 seconds); the refresh starts when it can");
				}
				return { "OK", std::to_string(n->load()) };
			}
			return err("unknown command " + cmd);
		}

		// security attributes: only the current user (and SYSTEM) may open the pipe
		bool OwnerOnly(SECURITY_ATTRIBUTES& a_sa)
		{
			HANDLE token = nullptr;
			if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
				return false;
			}
			std::vector<std::uint8_t> buf(512);
			DWORD                     len = 0;
			const bool                ok = GetTokenInformation(token, TokenUser, buf.data(), static_cast<DWORD>(buf.size()), &len);
			CloseHandle(token);
			if (!ok) {
				return false;
			}
			LPWSTR sid = nullptr;
			if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &sid)) {
				return false;
			}
			const std::wstring   sddl = L"D:P(A;;GA;;;" + std::wstring(sid) + L")(A;;GA;;;SY)";
			LocalFree(sid);
			PSECURITY_DESCRIPTOR sd = nullptr;
			if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) {
				return false;
			}
			a_sa.nLength = sizeof(a_sa);
			a_sa.lpSecurityDescriptor = sd;  // kept for the life of the process
			a_sa.bInheritHandle = FALSE;
			return true;
		}

		void Serve()
		{
			SECURITY_ATTRIBUTES sa{};
			if (!OwnerOnly(sa)) {
				spdlog::error("Server: could not build owner-only pipe security; not listening");
				return;
			}
			spdlog::info("Server: listening on \\\\.\\pipe\\ReSaverHelper");
			while (true) {
				if (!Settings::Get().listen) {
					std::this_thread::sleep_for(2s);
					continue;
				}
				HANDLE pipe = CreateNamedPipeW(proto::kPipeName, PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
					64 * 1024, 64 * 1024, 0, &sa);
				if (pipe == INVALID_HANDLE_VALUE) {
					spdlog::error("Server: CreateNamedPipe failed ({})", GetLastError());
					std::this_thread::sleep_for(5s);
					continue;
				}
				const bool connected = ConnectNamedPipe(pipe, nullptr) ? true : (GetLastError() == ERROR_PIPE_CONNECTED);
				if (connected) {
					g_connected = true;
					spdlog::info("Server: ReSaver++ connected");
					std::string pending;
					char        buf[4096];
					DWORD       got = 0;
					while (ReadFile(pipe, buf, sizeof(buf), &got, nullptr) && got) {
						pending.append(buf, got);
						for (std::size_t nl; (nl = pending.find('\n')) != std::string::npos;) {
							const auto line = pending.substr(0, nl);
							pending.erase(0, nl + 1);
							const auto fields = proto::Split(line);
							const auto cmd = fields.size() > 1 ? fields[1] : std::string();
							const bool quiet = cmd == "HELLO" || cmd == "APPLY" || cmd == "PROGRESS";  // APPLY logs itself
							if (!quiet) {
								std::string what;
								for (std::size_t i = 1; i < fields.size() && i < 5; ++i) {
									what += (i > 1 ? " " : "") + fields[i];
								}
								spdlog::info("Request: {}", what);
							}
							auto reply = Handle(fields);
							if (!quiet || (!reply.empty() && reply[0] != "OK")) {
								spdlog::info("Reply to {}: {}{}", cmd, reply.empty() ? "?" : reply[0], reply.size() > 1 ? " " + reply[1].substr(0, 300) : "");
							}
							reply.insert(reply.begin(), fields.empty() ? std::string("0") : fields[0]);
							const auto out = proto::Join(reply) + "\n";
							DWORD      wrote = 0;
							WriteFile(pipe, out.data(), static_cast<DWORD>(out.size()), &wrote, nullptr);
						}
						if (pending.size() > 1024 * 1024) {
							break;  // not a ReSaver++ client
						}
					}
					g_connected = false;
					spdlog::info("Server: ReSaver++ disconnected");
				}
				DisconnectNamedPipe(pipe);
				CloseHandle(pipe);
			}
		}
	}

	void Start()
	{
		std::thread(Serve).detach();
	}

	bool Connected() { return g_connected.load(); }

	std::vector<std::string> Run(const std::vector<std::string>& a_fields) { return Handle(a_fields); }
}
