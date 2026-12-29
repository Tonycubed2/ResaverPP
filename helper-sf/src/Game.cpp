#include "PCH.h"
#include "Game.h"
#include "Settings.h"

namespace Game
{
	namespace
	{
		std::uint32_t             g_version = 0;
		sfse::SFSETaskInterface*  g_tasks = nullptr;
		std::atomic<State>        g_state = State::kMainMenu;
		std::uintptr_t            g_base = 0;
		std::uintptr_t            g_executeCommand = 0;  // the console's "run this command" (id 113576)
		std::uintptr_t            g_consolePtr = 0;      // where the console object pointer is kept (id 938528)
		std::uintptr_t            g_lookupByID = 0;      // TESForm::LookupByID (id 47401)

		constexpr std::uint64_t kId_ExecuteCommand = 113576;
		constexpr std::uint64_t kId_ConsoleObject = 938528;
		constexpr std::uint64_t kId_LookupByID = 47401;

		// the fleet reads (Game.h, Fleet): optional, a missing one only turns the fleet commands off
		std::uintptr_t g_playerPtr = 0, g_gameSystems = 0, g_ownedShips = 0, g_sharedRelease = 0, g_handleTablePtr = 0,
		               g_handleLookup = 0, g_aliasIndex = 0, g_readLock = 0;
		constexpr std::uint64_t kId_PlayerPtr = 922868, kId_GameSystems = 126578, kId_OwnedShips = 83099, kId_SharedRelease = 126666,
		                        kId_HandleTablePtr = 883285, kId_HandleLookup = 139363, kId_AliasIndex = 68420, kId_ReadLock = 123862;

		// whether a save is loaded (Game.h, State)
		std::uintptr_t g_statePlayerPtr = 0, g_uiPtr = 0, g_isMenuOpen = 0, g_nameMainMenu = 0, g_nameLoadingMenu = 0;
		constexpr std::uint64_t kId_UI = 937580, kId_IsMenuOpen = 130467, kId_NameMainMenu = 130404, kId_NameLoadingMenu = 130402;
		constexpr std::size_t   kRef_ParentCell = 0xB0;

		// keeping the game running behind another window (Game.h, Awake)
		std::uintptr_t          g_alwaysActive = 0;  // the game's setting bAlwaysActive:General
		constexpr std::uint64_t kId_AlwaysActive = 922871;

		std::filesystem::path PluginDir()
		{
			HMODULE self = nullptr;
			GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				reinterpret_cast<LPCWSTR>(&PluginDir), &self);
			wchar_t buf[MAX_PATH * 2]{};
			GetModuleFileNameW(self, buf, static_cast<DWORD>(std::size(buf)));
			return std::filesystem::path(buf).parent_path();
		}

		// The Address Library for SFSE Plugins, format 5 (the one for 1.15.216 and later; versionlib-1-16-244-0.bin is
		// format 5): i32 format (5), u32 game version[4], char name[64], i32 pointer size, i32 data format, i32 count,
		// then count u32 offsets: the offset of id N is entry N (0 = no such id). (Read the same way by CommonLibSF's
		// REL::IDDB::load_v5, github.com/libxse/commonlib-shared.)
		bool LoadOffsets()
		{
			const auto name = std::format("versionlib-{}-{}-{}-0.bin", (g_version >> 24) & 0xFF, (g_version >> 16) & 0xFF, (g_version >> 4) & 0xFFF);
			const auto path = PluginDir() / name;
			std::ifstream f(path, std::ios::binary);
			if (!f) {
				spdlog::error("Address Library file {} not found: install Address Library for SFSE Plugins for this game version", path.string());
				return false;
			}
			std::int32_t  format = 0;
			std::uint32_t game[4]{};
			char          libName[64]{};
			std::int32_t  pointerSize = 0, dataFormat = 0, count = 0;
			f.read(reinterpret_cast<char*>(&format), 4);
			f.read(reinterpret_cast<char*>(game), 16);
			f.read(libName, 64);
			f.read(reinterpret_cast<char*>(&pointerSize), 4);
			f.read(reinterpret_cast<char*>(&dataFormat), 4);
			f.read(reinterpret_cast<char*>(&count), 4);
			if (!f || format != 5 || count <= 0 || count > 50'000'000) {
				spdlog::error("{} is not an Address Library file this helper can read (format {}; the helper reads format 5)", path.string(), format);
				return false;
			}
			const auto expect = std::format("{}.{}.{}", (g_version >> 24) & 0xFF, (g_version >> 16) & 0xFF, (g_version >> 4) & 0xFFF);
			if (std::format("{}.{}.{}", game[0], game[1], game[2]) != expect) {
				spdlog::error("{} is for Starfield {}.{}.{}, the game is {}", path.string(), game[0], game[1], game[2], expect);
				return false;
			}
			std::vector<std::uint32_t> offsets(static_cast<std::size_t>(count));
			f.read(reinterpret_cast<char*>(offsets.data()), static_cast<std::streamsize>(offsets.size() * 4));
			if (!f) {
				spdlog::error("{} is cut short", path.string());
				return false;
			}
			auto find = [&](std::uint64_t a_id) -> std::uint64_t { return a_id < offsets.size() ? offsets[static_cast<std::size_t>(a_id)] : 0; };
			const auto exe = find(kId_ExecuteCommand);
			const auto con = find(kId_ConsoleObject);
			const auto look = find(kId_LookupByID);
			spdlog::info("Address Library {}: {} ids; console command id {} -> +{:X}, console id {} -> +{:X}, LookupByID id {} -> +{:X}", name, count,
				kId_ExecuteCommand, exe, kId_ConsoleObject, con, kId_LookupByID, look);
			if (!exe || !con || !look) {
				spdlog::error("an address the helper needs is not in {}", name);
				return false;
			}
			g_executeCommand = g_base + exe;
			g_consolePtr = g_base + con;
			g_lookupByID = g_base + look;
			const std::pair<std::uint64_t, std::uintptr_t*> fleetIds[] = { { kId_PlayerPtr, &g_playerPtr }, { kId_GameSystems, &g_gameSystems },
				{ kId_OwnedShips, &g_ownedShips }, { kId_SharedRelease, &g_sharedRelease }, { kId_HandleTablePtr, &g_handleTablePtr },
				{ kId_HandleLookup, &g_handleLookup }, { kId_AliasIndex, &g_aliasIndex }, { kId_ReadLock, &g_readLock } };
			std::string missing;
			for (const auto& [id, where] : fleetIds) {
				const auto off = find(id);
				*where = off ? g_base + off : 0;
				if (!off) {
					missing += (missing.empty() ? "" : ", ") + std::to_string(id);
				}
			}
			if (!missing.empty()) {
				for (const auto& [id, where] : fleetIds) {
					*where = 0;
				}
				spdlog::warn("fleet: Address Library ids {} not in {}: the fleet commands are off", missing, name);
			} else {
				spdlog::info("fleet: player +{:X}, owned ships +{:X}, handle table +{:X}, alias index +{:X}", g_playerPtr - g_base,
					g_ownedShips - g_base, g_handleTablePtr - g_base, g_aliasIndex - g_base);
			}
			const std::pair<std::uint64_t, std::uintptr_t*> stateIds[] = { { kId_PlayerPtr, &g_statePlayerPtr }, { kId_UI, &g_uiPtr },
				{ kId_IsMenuOpen, &g_isMenuOpen }, { kId_NameMainMenu, &g_nameMainMenu }, { kId_NameLoadingMenu, &g_nameLoadingMenu } };
			missing.clear();
			for (const auto& [id, where] : stateIds) {
				const auto off = find(id);
				*where = off ? g_base + off : 0;
				if (!off) {
					missing += (missing.empty() ? "" : ", ") + std::to_string(id);
				}
			}
			if (!missing.empty()) {
				spdlog::error("game state: Address Library ids {} not in {}: the helper cannot tell when a save is loaded, so its commands stay off", missing, name);
				g_isMenuOpen = 0;
			}
			const auto active = find(kId_AlwaysActive);
			g_alwaysActive = active ? g_base + active : 0;
			if (!active) {
				spdlog::warn("Address Library id {} not in {}: the game only answers while its window is in front", kId_AlwaysActive, name);
			}
			return true;
		}

		class Task final : public sfse::ITaskDelegate
		{
		public:
			explicit Task(std::function<void()> a_fn) :
				_fn(std::move(a_fn)) {}
			void Run() override
			{
				try {
					_fn();
				} catch (...) {
					spdlog::error("a main thread task failed");
				}
			}
			void Destroy() override { delete this; }

		private:
			std::function<void()> _fn;
		};

		std::string Clean(std::string a_text)
		{
			// a console string cannot hold quotes or new lines
			for (auto& c : a_text) {
				if (c == '"') {
					c = '\'';
				} else if (c == '\n' || c == '\r' || c == '\t') {
					c = ' ';
				}
			}
			return a_text;
		}

		template <class T>
		T Read(const void* a_form, std::size_t a_offset)
		{
			T v{};
			std::memcpy(&v, static_cast<const std::uint8_t*>(a_form) + a_offset, sizeof(T));
			return v;
		}
	}

	bool Init(std::uint32_t a_runtimeVersion, sfse::SFSETaskInterface* a_tasks)
	{
		g_version = a_runtimeVersion;
		g_tasks = a_tasks;
		g_base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
		if (!g_tasks || !g_tasks->AddTask) {
			spdlog::error("SFSE's task interface is not available");
			return false;
		}
		return LoadOffsets();
	}

	std::string GameVersion()
	{
		return std::format("{}.{}.{}.{}", (g_version >> 24) & 0xFF, (g_version >> 16) & 0xFF, (g_version >> 4) & 0xFFF, g_version & 0xF);
	}

	State CurrentState() { return g_state; }
	bool  InGame() { return g_state == State::kInGame; }

	const char* StateName()
	{
		switch (g_state.load()) {
		case State::kInGame: return "game";
		case State::kLoading: return "loading";
		default: return "menu";
		}
	}

	namespace
	{
		std::atomic<bool> g_statePending = false, g_stateBroken = false;

		// in the game's main loop
		void ReadState()
		{
			static bool first = true;
			try {
				void* ui = *reinterpret_cast<void**>(g_uiPtr);
				if (!ui) {
					return;  // (the game is still starting)
				}
				using Name_t = const void* (*)();
				using IsMenuOpen_t = bool (*)(void*, const void*);
				const auto  open = reinterpret_cast<IsMenuOpen_t>(g_isMenuOpen);
				const bool  menu = open(ui, reinterpret_cast<Name_t>(g_nameMainMenu)());
				const bool  loading = open(ui, reinterpret_cast<Name_t>(g_nameLoadingMenu)());
				const void* player = *reinterpret_cast<void**>(g_statePlayerPtr);
				const bool  cell = player && Read<std::uintptr_t>(player, kRef_ParentCell) != 0;
				const State old = g_state;
				const State now = menu ? State::kMainMenu : loading ? State::kLoading : cell ? State::kInGame : old;
				if (now != old || first) {
					first = false;
					g_state = now;
					spdlog::info("game state: {} (main menu {}, loading screen {}, player {})",
						now == State::kInGame ? "a save is loaded" : now == State::kLoading ? "loading screen" : "main menu, no save loaded",
						menu ? "open" : "closed", loading ? "open" : "closed", cell ? "in a cell" : "not in a cell");
				}
			} catch (...) {
				g_stateBroken = true;
				g_state = State::kMainMenu;
				spdlog::error("game state: reading it failed; the helper's commands stay off until the game is restarted");
			}
		}
	}

	namespace
	{
		std::mutex                            g_awakeLock;
		int                                   g_awakeCount = 0;
		bool                                  g_awakeOurs = false;  // the setting was off and is on because of us
		std::chrono::steady_clock::time_point g_awakeUntil;

		// the setting's value byte, or null when what is there is not bAlwaysActive:General (then nothing is written)
		volatile std::uint8_t* AlwaysActive()
		{
			static bool said = false;
			if (!g_alwaysActive) {
				return nullptr;
			}
			try {
				const char* name = Read<const char*>(reinterpret_cast<const void*>(g_alwaysActive), 0x18);
				auto*       value = reinterpret_cast<volatile std::uint8_t*>(g_alwaysActive + 8);
				if (name && std::strcmp(name, "bAlwaysActive:General") == 0 && *value <= 1) {
					return value;
				}
			} catch (...) {
			}
			if (!said) {
				said = true;
				spdlog::error("bAlwaysActive:General is not where the helper expects it: the game only answers while its window is in front");
			}
			return nullptr;
		}
	}

	Awake::Awake()
	{
		std::scoped_lock l(g_awakeLock);
		++g_awakeCount;
		auto* v = AlwaysActive();
		if (v && !*v) {
			*v = 1;
			g_awakeOurs = true;
			spdlog::info("the game is kept running while its window is not in front (bAlwaysActive on)");
		}
	}

	Awake::~Awake()
	{
		std::scoped_lock l(g_awakeLock);
		if (--g_awakeCount || !g_awakeOurs) {
			return;
		}
		// a moment longer: what the console was given last (a save, a notification) still has to run
		g_awakeUntil = std::chrono::steady_clock::now() + 3s;
		std::thread([] {
			std::this_thread::sleep_for(3100ms);
			std::scoped_lock l2(g_awakeLock);
			if (g_awakeCount || !g_awakeOurs || std::chrono::steady_clock::now() < g_awakeUntil) {
				return;  // another request came: its own end puts it back
			}
			if (auto* v = AlwaysActive()) {
				*v = 0;
			}
			g_awakeOurs = false;
			spdlog::info("bAlwaysActive is off again, as it was");
		}).detach();
	}

	bool RefreshState(std::chrono::milliseconds a_timeout)
	{
		if (!g_isMenuOpen || g_stateBroken) {
			return true;  // (said in the log; the state stays "main menu", so commands are refused)
		}
		return RunOnMain([] { ReadState(); }, a_timeout);
	}

	void StartStateWatch()
	{
		if (!g_isMenuOpen) {
			return;  // (said in LoadOffsets)
		}
		std::thread([] {
			auto sent = std::chrono::steady_clock::now();
			bool said = false;
			while (!g_stateBroken) {
				if (!g_statePending) {
					said = false;
					sent = std::chrono::steady_clock::now();
					g_statePending = true;
					if (!AddTask([] {
							ReadState();
							g_statePending = false;
						})) {
						g_statePending = false;
					}
				} else if (!said && std::chrono::steady_clock::now() - sent > 30s) {
					said = true;
					// (normal while another window is in front: the game stops its main loop then)
					spdlog::info("game state: the game's main loop has not run for 30 seconds (it stops while another window is in front)");
				}
				std::this_thread::sleep_for(500ms);
			}
		}).detach();
	}

	bool AddTask(std::function<void()> a_fn)
	{
		if (!g_tasks || !g_tasks->AddTask) {
			return false;
		}
		g_tasks->AddTask(new Task(std::move(a_fn)));
		return true;
	}

	bool RunOnMain(std::function<void()> a_fn, std::chrono::milliseconds a_timeout)
	{
		auto done = std::make_shared<std::promise<void>>();
		auto fut = done->get_future();
		if (!AddTask([fn = std::move(a_fn), done]() {
				try {
					fn();
				} catch (...) {
					spdlog::error("main thread task failed");
				}
				try {
					done->set_value();
				} catch (...) {
				}
			})) {
			return false;
		}
		return fut.wait_for(a_timeout) == std::future_status::ready;
	}

	bool Console(const std::string& a_command)
	{
		if (!g_executeCommand || !g_consolePtr) {
			spdlog::error("console: the helper did not start (see above); not run: {}", a_command);
			return false;
		}
		try {
			// (the game calls it as (console, format, ...) with the pointer kept at id 938528; the function itself never
			// reads that first argument (0x141ea1e10 overwrites rcx before any use), so it is passed as the game passes it,
			// null or not. "%s" so a '%' in the command is not read as a format.)
			void* console = *reinterpret_cast<void**>(g_consolePtr);
			using ExecuteCommand_t = void (*)(void*, const char*, ...);
			reinterpret_cast<ExecuteCommand_t>(g_executeCommand)(console, "%s", a_command.c_str());
			spdlog::info("console: {}", a_command);
			return true;
		} catch (...) {
			spdlog::error("console: '{}' failed", a_command);
			return false;
		}
	}

	void Notify(const std::string& a_mode, const std::string& a_text)
	{
		const auto mode = (a_mode.empty() || a_mode == "ini") ? Settings::Get().notify : a_mode;
		if (mode == "none") {
			return;
		}
		const auto cmd = std::format("cgf \"Debug.{}\" \"{}\"", mode == "box" ? "MessageBox" : "Notification", Clean(a_text));
		AddTask([cmd] { Console(cmd); });
	}

	int FormType(std::uint32_t a_formID)
	{
		if (!g_lookupByID || !a_formID) {
			return -1;
		}
		try {
			using LookupByID_t = void* (*)(std::uint32_t);
			const void* form = reinterpret_cast<LookupByID_t>(g_lookupByID)(a_formID);
			return form ? Read<std::uint8_t>(form, 0x2E) : -1;
		} catch (...) {
			spdlog::error("form {:08X}: reading it failed", a_formID);
			return -1;
		}
	}

	QuestState Quest(std::uint32_t a_formID)
	{
		QuestState q;
		if (!g_lookupByID) {
			return q;
		}
		try {
			using LookupByID_t = void* (*)(std::uint32_t);
			const void* form = reinterpret_cast<LookupByID_t>(g_lookupByID)(a_formID);
			if (!form || Read<std::uint8_t>(form, 0x2E) != kFormType_QUST) {
				return q;
			}
			q.found = true;
			q.flags = Read<std::uint32_t>(form, 0x114);
			q.currentStage = Read<std::uint16_t>(form, 0x328);
			q.completed = (q.flags & 0x2) != 0;
			q.running = (q.flags & 0x1) && !(q.flags & 0x80) && Read<std::uint64_t>(form, 0x338) == 0 && Read<std::uint8_t>(form, 0x32C) == 0;
			const auto count = Read<std::uint32_t>(form, 0x138);
			const auto list = Read<const std::uint8_t* const*>(form, 0x140);
			for (std::uint32_t i = 0; list && i < count && i < 4096; ++i) {
				if (const auto* st = list[i]) {
					q.stages.emplace_back(Read<std::uint16_t>(st, 0x10), (Read<std::uint8_t>(st, 0x12) & 1) != 0);
				}
			}
		} catch (...) {
			spdlog::error("quest {:08X}: reading it failed", a_formID);
			q = QuestState{};
		}
		return q;
	}

	namespace
	{
		// 0x1428ccc40 calls the functor's third virtual (vtable +0x10) as (functor, reference, handle) while it holds the
		// handle table's read lock; the reference is only read there, never kept
		struct HandleToFormID
		{
			virtual void Unused0() {}
			virtual void Unused1() {}
			virtual void Found(const void* a_ref, std::uint32_t)
			{
				if (a_ref) {
					formID = Read<std::uint32_t>(a_ref, 0x28);
				}
			}
			std::uint32_t formID = 0;
		};

		std::uint32_t FormIDOfHandle(std::uint32_t a_handle)
		{
			if (!a_handle) {
				return 0;
			}
			void* table = *reinterpret_cast<void**>(g_handleTablePtr);
			if (!table) {
				return 0;
			}
			HandleToFormID f;
			using Lookup_t = void (*)(void*, std::uint32_t, void*);
			reinterpret_cast<Lookup_t>(g_handleLookup)(table, a_handle, &f);
			return f.formID;
		}
	}

	Fleet ReadFleet()
	{
		Fleet fl;
		if (!g_playerPtr || !g_lookupByID) {
			fl.why = "this game version's Address Library lacks what the fleet commands need (see the helper's log)";
			return fl;
		}
		std::vector<std::uint32_t> aliasHandles, ownedHandles;
		std::uint32_t              homeHandle = 0;
		try {
			// the game's own owned-ship list (as Game.GetPlayerOwnedShips reads it)
			const void* player = *reinterpret_cast<void**>(g_playerPtr);
			if (!player) {
				fl.why = "no player yet";
				return fl;
			}
			std::uint32_t key = Read<std::uint32_t>(player, 0x28);
			using Systems_t = void* (*)();
			void* systems = reinterpret_cast<Systems_t>(g_gameSystems)();
			void* manager = systems ? *reinterpret_cast<void**>(static_cast<std::uint8_t*>(systems) + 0x8b0) : nullptr;
			if (!manager) {
				fl.why = "the game's ship list is not set up yet";
				return fl;
			}
			struct Result
			{
				const std::uint8_t* component = nullptr;
				std::uint8_t*       block = nullptr;
			} res;
			using Owned_t = Result* (*)(void*, Result*, void*, std::uint32_t*);
			reinterpret_cast<Owned_t>(g_ownedShips)(manager, &res, nullptr, &key);
			if (res.component) {
				const auto count = Read<std::uint32_t>(res.component, 0x08);
				const auto list = Read<const std::uint32_t*>(res.component, 0x10);
				for (std::uint32_t i = 0; list && i < count && i < 4096; ++i) {
					ownedHandles.push_back(list[i]);
				}
				homeHandle = Read<std::uint32_t>(res.component, 0x18);
			}
			if (res.block) {
				auto* counts = reinterpret_cast<volatile LONG64*>(res.block - 0x20);
				if (InterlockedExchangeAdd64(counts, static_cast<LONG64>(0xFFFFFFFEFFFFFFFFull)) == 0x100000001ll) {
					using Release_t = void (*)(void*);
					reinterpret_cast<Release_t>(g_sharedRelease)(res.block - 0x20);
				}
			}

			// SQ_PlayerShip's PlayerShips (as RefCollectionAlias.GetCount / GetAt read it)
			using LookupByID_t = std::uint8_t* (*)(std::uint32_t);
			std::uint8_t* quest = reinterpret_cast<LookupByID_t>(g_lookupByID)(kQuest_SQ_PlayerShip);
			if (!quest || Read<std::uint8_t>(quest, 0x2E) != kFormType_QUST) {
				fl.why = "quest SQ_PlayerShip (000174A2) is not in this game";
				return fl;
			}
			std::uint8_t* lock = quest + 0xE0;
			using ReadLock_t = void (*)(void*);
			reinterpret_cast<ReadLock_t>(g_readLock)(lock);
			try {
				using AliasIndex_t = std::uint32_t (*)(void*, std::uint32_t);
				const auto idx = reinterpret_cast<AliasIndex_t>(g_aliasIndex)(quest, kAlias_PlayerShips);
				if (idx != 0xFFFFFFFF) {
					const std::uint8_t* entry = Read<const std::uint8_t*>(quest, 0xD8) + static_cast<std::size_t>(idx) * 24;
					const auto          count = Read<std::uint32_t>(entry, 0);
					const auto* list = Read<std::int32_t>(entry, 8) < 0 ? reinterpret_cast<const std::uint32_t*>(entry + 0x10)
					                                                    : Read<const std::uint32_t*>(entry, 0x10);
					for (std::uint32_t i = 0; list && i < count && i < 4096; ++i) {
						aliasHandles.push_back(list[i]);
					}
				}
			} catch (...) {
				spdlog::error("fleet: reading PlayerShips failed");
			}
			auto* readers = reinterpret_cast<volatile LONG*>(lock + 4);
			const LONG old = InterlockedExchangeAdd(readers, -1);
			if ((old & 0xFFC00FFF) == 1 && (old & 0x3FF000)) {
				WakeByAddressSingle(const_cast<LONG*>(readers));
			}

			for (const auto h : ownedHandles) {
				const auto id = FormIDOfHandle(h);
				id ? fl.owned.push_back(id) : void(++fl.lost);
			}
			for (const auto h : aliasHandles) {
				const auto id = FormIDOfHandle(h);
				id ? fl.alias.push_back(id) : void(++fl.lost);
			}
			fl.home = FormIDOfHandle(homeHandle);
			fl.ok = true;
		} catch (...) {
			spdlog::error("fleet: reading the fleet failed");
			fl = Fleet{};
			fl.why = "reading the fleet failed (see the helper's log)";
		}
		return fl;
	}
}
