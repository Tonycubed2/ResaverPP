#include "PCH.h"
#include "Server.h"
#include "Game.h"
#include "Protocol.h"
#include "Records.h"
#include "Rescue.h"
#include "Settings.h"

namespace Server
{
	namespace
	{
		// how long a request waits for the game's main thread (a heavily modded game can stall for many seconds)
		constexpr auto kWait = 30s;

		std::uint32_t ParseHex(const std::string& a_text)
		{
			try {
				std::size_t used = 0;
				const auto  v = std::stoul(a_text, &used, 16);
				return used == a_text.size() ? static_cast<std::uint32_t>(v) : 0;
			} catch (...) {
				return 0;
			}
		}

		// the quest after a console command: read on the main thread a moment later (the console runs a queued
		// command on its next update, so the state is read on a later frame)
		Game::QuestState QuestAfter(std::uint32_t a_formID)
		{
			std::this_thread::sleep_for(500ms);
			auto st = std::make_shared<Game::QuestState>();
			Game::RunOnMain([st, a_formID] { *st = Game::Quest(a_formID); }, kWait);
			return *st;
		}

		std::vector<std::string> QuestReply(const Game::QuestState& q, const char* a_result)
		{
			return { "OK", a_result, q.running ? "1" : "0", q.completed ? "1" : "0", std::to_string(q.currentStage) };
		}

		std::string IdList(const std::vector<std::uint32_t>& a_ids)
		{
			std::string o;
			for (const auto id : a_ids) {
				o += std::format("{}{:08X}", o.empty() ? "" : ",", id);
			}
			return o;
		}

		bool Has(const std::vector<std::uint32_t>& a_ids, std::uint32_t a_id)
		{
			return std::find(a_ids.begin(), a_ids.end(), a_id) != a_ids.end();
		}

		// the fleet read on the main thread; false when the game did not answer in time
		bool FleetNow(Game::Fleet& a_out)
		{
			auto fl = std::make_shared<Game::Fleet>();
			if (!Game::RunOnMain([fl] { *fl = Game::ReadFleet(); }, kWait)) {
				return false;
			}
			a_out = *fl;
			return true;
		}

		// FLEET reply: OK <result 1 done, 0 refused / not done, ? still busy> <text> <PlayerShips ids> <owned list ids> <home ship>
		std::vector<std::string> FleetReply(const char* a_result, const std::string& a_text, const Game::Fleet& a_fl)
		{
			return { "OK", a_result, a_text, IdList(a_fl.alias), IdList(a_fl.owned), a_fl.home ? std::format("{:08X}", a_fl.home) : std::string() };
		}

		void LogFleet(const char* a_when, const Game::Fleet& a_fl)
		{
			spdlog::info("fleet {}: PlayerShips {} [{}], the game's owned-ship list {} [{}], home ship {:08X}{}", a_when, a_fl.alias.size(),
				IdList(a_fl.alias), a_fl.owned.size(), IdList(a_fl.owned), a_fl.home,
				a_fl.lost ? std::format(", {} handles named no reference", a_fl.lost) : std::string());
		}

		// (version 4) FLEET LIST | FLEET SYNC <notify> | FLEET REMOVE <ref> <notify> | (version 7) FLEET ADD <ref> <notify>: the game's own SQ_PlayerShipScript
		// functions, run through the console's cqf (CallQuestFunction, "second parameter is the function"), then the two
		// lists read back from the game (Game::ReadFleet)
		std::vector<std::string> FleetCommand(const std::vector<std::string>& f)
		{
			auto arg = [&](std::size_t i) { return f.size() > i + 2 ? f[i + 2] : std::string(); };
			const auto sub = arg(0);
			Game::Fleet before;
			if (!FleetNow(before)) {
				return { "ERR", "the game is busy (it did not answer within 30 seconds)" };
			}
			if (!before.ok) {
				return { "ERR", "the fleet could not be read from the game: " + before.why };
			}
			LogFleet(sub == "LIST" ? "read" : "before", before);
			if (sub == "LIST") {
				return FleetReply("1", "", before);
			}
			std::string   line, notifyMode;
			std::uint32_t ship = 0;
			if (sub == "SYNC") {
				// debugUpdatePlayerShips: PlayerShips.AddRef for every ship of Game.GetPlayerOwnedShips()
				notifyMode = arg(1);
				std::size_t missing = 0;
				for (const auto id : before.owned) {
					missing += !Has(before.alias, id);
				}
				if (!missing) {
					return FleetReply("1", "every ship of the game's list is already in PlayerShips: nothing to do", before);
				}
				line = std::format("cqf {:08X} \"SQ_PlayerShipScript.debugUpdatePlayerShips\"", Game::kQuest_SQ_PlayerShip);
			} else if (sub == "REMOVE") {
				// RemovePlayerShip(ship): what the game runs when a ship is sold (PlayerShips.RemoveRef, then
				// Game.RemovePlayerOwnedShip); the script itself does nothing for the home ship or a ship not in PlayerShips
				notifyMode = arg(2);
				std::string id;
				if (!Records::FormID(arg(1), id)) {
					return { "ERR", "bad ship " + arg(1) };
				}
				ship = ParseHex(id);
				if (ship == before.home) {
					return FleetReply("0", "that is your home ship: the game never takes the home ship out of the fleet (make another ship the home ship first)", before);
				}
				if (!Has(before.alias, ship)) {
					return FleetReply("0", Has(before.owned, ship) ? "the ship is not in PlayerShips, so the game's RemovePlayerShip does nothing for it: fix the fleet first"
					                                               : "the ship is not in your fleet", before);
				}
				line = std::format("cqf {:08X} \"SQ_PlayerShipScript.RemovePlayerShip\" {:08X}", Game::kQuest_SQ_PlayerShip, ship);
			} else if (sub == "ADD") {
				// (version 7) AddPlayerOwnedShip(ship): what the game runs when a quest gives the player a ship (Game.AddPlayerOwnedShip,
				// then PlayerShips.AddRef). Read in Starfield.exe 1.16.244: the native (0x142008640 -> 0x14130bf70) adds the ship to the
				// player's owned-ship list once and makes the player its owner. Only for a ship PlayerShips still holds: one that was the
				// player's and that a quest took back with Game.RemovePlayerOwnedShip (CF05 stage 1903, SFTA00 stage 1900)
				notifyMode = arg(2);
				std::string id;
				if (!Records::FormID(arg(1), id)) {
					return { "ERR", "bad ship " + arg(1) };
				}
				ship = ParseHex(id);
				if (!Has(before.alias, ship)) {
					return FleetReply("0", "the ship is not in PlayerShips: only a ship that was yours before can be added back", before);
				}
				if (Has(before.owned, ship)) {
					return FleetReply("1", "the ship is already in your fleet: nothing to do", before);
				}
				line = std::format("cqf {:08X} \"SQ_PlayerShipScript.AddPlayerOwnedShip\" {:08X}", Game::kQuest_SQ_PlayerShip, ship);
			} else {
				return { "ERR", "FLEET LIST, SYNC, REMOVE or ADD" };
			}
			auto ok = std::make_shared<std::atomic<bool>>(false);
			if (!Game::RunOnMain([ok, line] { *ok = Game::Console(line); }, kWait)) {
				return FleetReply("?", "the game is busy: it runs " + line + " when it gets to it", before);
			}
			if (!*ok) {
				return { "ERR", "the console could not run: " + line };
			}
			// the console runs it on its next update and the script runs in Papyrus after that: read again until it shows
			// (up to 10 seconds)
			Game::Fleet after = before;
			bool        done = false;
			for (int i = 0; i < 40 && !done; ++i) {
				std::this_thread::sleep_for(250ms);
				Game::Fleet now;
				if (!FleetNow(now) || !now.ok) {
					continue;
				}
				after = now;
				if (sub == "SYNC") {
					done = std::all_of(after.owned.begin(), after.owned.end(), [&](std::uint32_t id) { return Has(after.alias, id); });
				} else if (sub == "ADD") {
					done = Has(after.alias, ship) && Has(after.owned, ship);
				} else {
					done = !Has(after.alias, ship) && !Has(after.owned, ship);
				}
			}
			LogFleet("after", after);
			const auto text = done ? (sub == "SYNC" ? std::string("every ship of the game's list is in PlayerShips now")
			                               : sub == "ADD" ? std::format("ship {:08X} is in your fleet", ship)
			                                              : std::format("ship {:08X} is out of your fleet", ship))
			                       : "the game ran " + line + ", but the lists do not show it yet";
			spdlog::info("fleet {}: {} -> {}", sub, line, text);
			Game::Notify(notifyMode, "ReSaver Plus: " + (done ? text : std::string("fleet change sent to the game")));
			return FleetReply(done ? "1" : "?", line + ": " + text, after);
		}

		std::vector<std::string> Handle(const std::vector<std::string>& f)
		{
			const auto& cmd = f.size() > 1 ? f[1] : std::string();
			auto        arg = [&](std::size_t i) { return f.size() > i + 2 ? f[i + 2] : std::string(); };
			auto        err = [](std::string m) { return std::vector<std::string>{ "ERR", std::move(m) }; };

			if (cmd == "HELLO") {
				return { "OK", "ReSaverHelper", std::to_string(proto::kHelperVersion), Game::GameVersion(), "SF", Game::InGame() ? "1" : "0", Game::StateName() };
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
				spdlog::info("Option {} set to {} by ReSaver Plus", arg(0), arg(1));
				return { "OK" };
			}
			if (cmd == "NOTIFY") {
				Game::Notify(arg(0), arg(1));
				return { "OK" };
			}
			// the game stands still behind ReSaver's window: keep it running until this request is answered (Game.h, Awake).
			// What it was doing when it stopped may be old news, so whether a save is loaded is read again first.
			const Game::Awake awake;
			if (!Game::RefreshState(kWait)) {
				return err("the game is busy (it did not answer within 30 seconds)");
			}
			if (!Game::InGame()) {
				return err(Game::CurrentState() == Game::State::kLoading ? "the game is on a loading screen" : "no game loaded yet (load a save first)");
			}
			if (cmd == "QUEST") {
				const auto formID = ParseHex(arg(0));
				auto       st = std::make_shared<Game::QuestState>();
				if (!Game::RunOnMain([st, formID] { *st = Game::Quest(formID); }, kWait)) {
					return err("the game is busy (it did not answer within 30 seconds)");
				}
				const auto& q = *st;
				if (!q.found) {
					return err("no quest " + arg(0) + " in this game");
				}
				// (Starfield: the last field is the quest's stages, index:1 done / index:0 not done; the editor id is not
				// kept by the game, so it is empty)
				std::string stages;
				for (const auto& [i, done] : q.stages) {
					stages += (stages.empty() ? "" : ",") + std::to_string(i) + ":" + (done ? "1" : "0");
				}
				return { "OK", "", std::format("{:08X}", q.flags), std::to_string(q.currentStage), q.running ? "1" : "0", q.completed ? "1" : "0", stages };
			}
			if (cmd == "SETSTAGE" || cmd == "COMPLETE" || cmd == "STOP" || cmd == "RESET") {
				const auto formID = ParseHex(arg(0));
				int        stage = -1;
				if (cmd == "SETSTAGE") {
					try {
						stage = std::stoi(arg(1));
					} catch (...) {
					}
					if (stage < 0 || stage > 0xFFFF) {
						return err("bad stage " + arg(1));
					}
				}
				if (!formID) {
					return err("bad quest " + arg(0));
				}
				auto before = std::make_shared<Game::QuestState>();
				if (!Game::RunOnMain([before, formID] { *before = Game::Quest(formID); }, kWait)) {
					return err("the game is busy (it did not answer within 30 seconds)");
				}
				if (!before->found) {
					return err("no quest " + arg(0) + " in this game");
				}
				const auto line = cmd == "SETSTAGE" ? std::format("setstage {:08X} {}", formID, stage)
				                  : cmd == "COMPLETE" ? std::format("completequest {:08X}", formID)
				                  : cmd == "STOP"     ? std::format("stopquest {:08X}", formID)
				                                      : std::format("resetquest {:08X}", formID);
				auto ok = std::make_shared<std::atomic<bool>>(false);
				if (!Game::RunOnMain([ok, line] { *ok = Game::Console(line); }, kWait)) {
					return { "OK", "?", "", "", "" };  // queued: the game is busy and runs it when it can
				}
				if (!*ok) {
					return err("the console could not run: " + line);
				}
				const auto q = QuestAfter(formID);
				const std::size_t notifyArg = cmd == "SETSTAGE" ? 2 : 1;
				bool              done = false;
				if (cmd == "SETSTAGE") {
					for (const auto& [i, d] : q.stages) {
						done = done || (i == stage && d);
					}
				} else if (cmd == "COMPLETE") {
					done = q.completed;
				} else if (cmd == "STOP") {
					done = !q.running;
				} else {
					done = true;  // (reset: nothing simple tells; the quest is as its plugin starts it)
				}
				const auto message = arg(notifyArg + 1);
				Game::Notify(arg(notifyArg), message.empty() ? "ReSaver Plus: " + line : message);
				return QuestReply(q, done ? "1" : "?");
			}
			if (cmd == "APPLY" || cmd == "MOVETO" || cmd == "GATHER") {
				// (version 2) APPLY <record...>; MOVETO <ref> <notify> <message> = APPLY moveto <ref> with a notification;
				// GATHER <notify> <refs, comma separated> = moveto for each of them (the followers ReSaver Plus picked)
				std::vector<std::vector<std::string>> records;
				std::string                           notifyMode, message;
				if (cmd == "APPLY") {
					records.emplace_back(f.begin() + std::min<std::size_t>(2, f.size()), f.end());
				} else if (cmd == "MOVETO") {
					records.push_back({ "moveto", arg(0) });
					notifyMode = arg(1);
					message = arg(2);
				} else {
					notifyMode = arg(0);
					const auto list = arg(1);
					for (std::size_t a = 0; a < list.size();) {
						auto b = list.find(',', a);
						if (b == std::string::npos) {
							b = list.size();
						}
						if (b > a) {
							records.push_back({ "moveto", list.substr(a, b - a) });
						}
						a = b + 1;
					}
					if (records.empty()) {
						return err("GATHER needs the form ids of the followers to bring (comma separated)");
					}
					if (records.size() > 64) {
						return err("too many at once (64 at most)");
					}
				}
				// every record checked first: a wrong one stops the whole request before anything runs
				std::vector<std::string> commands;
				std::vector<std::uint32_t> checkIds;
				std::vector<std::string>   checkKinds;
				for (const auto& rec : records) {
					std::vector<std::string> one;
					std::string              why;
					if (!Records::Commands(rec, one, why)) {
						return { "OK", "0", why };
					}
					checkIds.push_back(ParseHex(rec[1]));
					checkKinds.push_back(rec[0]);
					if (rec[0] == "setoutfit") {  // the outfit too
						checkIds.push_back(ParseHex(rec[2]));
						checkKinds.push_back("outfit");
					}
					commands.insert(commands.end(), one.begin(), one.end());
				}
				// the forms must exist in this game, and be what the record needs
				auto types = std::make_shared<std::vector<int>>();
				if (!Game::RunOnMain(
						[types, checkIds] {
							for (const auto id : checkIds) {
								types->push_back(Game::FormType(id));
							}
						},
						kWait)) {
					return err("the game is busy (it did not answer within 30 seconds)");
				}
				std::set<std::string> drop;  // (evp only for actors)
				for (std::size_t i = 0; i < checkIds.size() && i < types->size(); ++i) {
					const int   t = (*types)[i];
					const auto  idText = std::format("{:08X}", checkIds[i]);
					const auto& k = checkKinds[i];
					if (t < 0) {
						return { "OK", "0", "no form " + idText + " in this game (another load order, or the object is gone)" };
					}
					if (k == "moveto" && t != Game::kFormType_REFR && t != Game::kFormType_ACHR) {
						return { "OK", "0", idText + " is not a placed object or actor" };
					}
					if (k == "moveto" && t != Game::kFormType_ACHR) {
						drop.insert(idText + ".evp");
					}
					if ((k == "setstage" || k == "completequest" || k == "objective") && t != Game::kFormType_QUST) {
						return { "OK", "0", idText + " is not a quest" };
					}
					if (k == "setoutfit" && t != Game::kFormType_ACHR) {
						return { "OK", "0", idText + " is not an actor" };
					}
					if (k == "outfit" && t != Game::kFormType_OTFT) {
						return { "OK", "0", idText + " is not an outfit" };
					}
					if (k == "addperk" && t != Game::kFormType_PERK) {
						return { "OK", "0", idText + " is not a perk" };
					}
					if ((k == "additem" || k == "removeitem") && (t == Game::kFormType_REFR || t == Game::kFormType_ACHR || t == Game::kFormType_QUST || t == Game::kFormType_PERK)) {
						return { "OK", "0", idText + " is not an item" };
					}
				}
				std::erase_if(commands, [&](const std::string& c) { return drop.contains(c); });
				auto ok = std::make_shared<std::atomic<bool>>(true);
				if (!Game::RunOnMain(
						[ok, commands] {
							for (const auto& c : commands) {
								if (!Game::Console(c)) {
									*ok = false;
								}
							}
						},
						kWait)) {
					return { "OK", "?", "the game is busy: the command runs when it gets to it" };
				}
				std::string text;
				for (const auto& c : commands) {
					text += (text.empty() ? "" : "; ") + c;
				}
				if (!*ok) {
					return { "OK", "0", "the console could not run: " + text };
				}
				if (cmd == "MOVETO") {
					Game::Notify(notifyMode, message.empty() ? "ReSaver Plus: brought " + arg(0) + " to you" : message);
				} else if (cmd == "GATHER") {
					Game::Notify(notifyMode, std::format("ReSaver Plus: brought {} to you", records.size() == 1 ? std::string("1 follower") : std::to_string(records.size()) + " followers"));
				}
				return { "OK", cmd == "GATHER" ? std::to_string(records.size()) : std::string("1"), text };
			}
			if (cmd == "FLEET") {
				return FleetCommand(f);
			}
			if (cmd == "RESCUE") {
				const auto line = Rescue::RunAll();
				Game::Notify(arg(0), line);
				return { "OK", line };
			}
			if (cmd == "CONTROLS" || cmd == "CONTROLSRESET" || cmd == "SAVEGAME") {
				// (Everything a main-thread task touches is owned by the task: it can run after this request gave up.)
				auto save = std::make_shared<std::string>();
				if (!Game::RunOnMain(
						[save, cmd] {
							if (cmd == "CONTROLS") {
								Rescue::RestoreControls();
							} else if (cmd == "CONTROLSRESET") {
								Rescue::ResetControls();
							} else {
								*save = Rescue::SaveGame();
							}
						},
						kWait)) {
					return err("the game is busy (it did not answer within 30 seconds)");
				}
				if (cmd == "CONTROLS") {
					Game::Notify(arg(0), "ReSaver Plus: your controls are forced back on");
					return { "OK" };
				}
				if (cmd == "CONTROLSRESET") {
					Game::Notify(arg(0), "ReSaver Plus: your controls are back to the game's own settings");
					return { "OK" };
				}
				Game::Notify(arg(0), "ReSaver Plus: game saved as " + *save);
				return { "OK", *save };
			}
			return err("not available in the Starfield helper: " + cmd);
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
			spdlog::info("Server: listening on \\\\.\\pipe\\ReSaverHelper (game process {})", GetCurrentProcessId());
			bool busyLogged = false;
			while (true) {
				if (!Settings::Get().listen) {
					std::this_thread::sleep_for(2s);
					continue;
				}
				HANDLE pipe = CreateNamedPipeW(proto::kPipeName, PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
					64 * 1024, 64 * 1024, 0, &sa);
				if (pipe == INVALID_HANDLE_VALUE) {
					const auto err = GetLastError();
					if (err == ERROR_PIPE_BUSY) {
						// another running copy of the game (a second Starfield.exe with this plugin) already serves the pipe:
						// said once, then this copy waits quietly for it to go away
						if (!busyLogged) {
							spdlog::warn("Server: another running copy of the game already serves the pipe; this one (process {}) waits",
								GetCurrentProcessId());
							busyLogged = true;
						}
					} else {
						spdlog::error("Server: CreateNamedPipe failed ({})", err);
					}
					std::this_thread::sleep_for(5s);
					continue;
				}
				if (busyLogged) {
					spdlog::info("Server: the other copy of the game is gone; this one (process {}) serves the pipe now", GetCurrentProcessId());
					busyLogged = false;
				}
				const bool connected = ConnectNamedPipe(pipe, nullptr) ? true : (GetLastError() == ERROR_PIPE_CONNECTED);
				if (connected) {
					spdlog::info("Server: ReSaver Plus connected");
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
							const bool quiet = cmd == "HELLO";
							if (!quiet) {
								std::string what;
								for (std::size_t i = 1; i < fields.size() && i < 5; ++i) {
									what += (i > 1 ? " " : "") + fields[i];
								}
								spdlog::info("Request: {}", what);
							}
							auto reply = Handle(fields);
							if (!quiet || (!reply.empty() && reply[0] != "OK")) {
								spdlog::info("Reply to {}: {}{}", cmd, reply.empty() ? "?" : reply[0], reply.size() > 1 ? " " + reply[1] : "");
							}
							reply.insert(reply.begin(), fields.empty() ? std::string("0") : fields[0]);
							const auto out = proto::Join(reply) + "\n";
							DWORD      wrote = 0;
							WriteFile(pipe, out.data(), static_cast<DWORD>(out.size()), &wrote, nullptr);
						}
						if (pending.size() > 1024 * 1024) {
							break;  // not a ReSaver Plus client
						}
					}
					spdlog::info("Server: ReSaver Plus disconnected");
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
}
