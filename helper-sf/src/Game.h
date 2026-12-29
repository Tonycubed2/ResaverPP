#pragma once
#include "SFSE.h"

// The running game (Starfield, with SFSE). Every address comes from the Address Library for SFSE Plugins
// (versionlib-<game version>.bin in Data\SFSE\Plugins), by id, so a game update needs a new Address Library file, not
// a new helper (unless Bethesda changes the functions themselves). The ids and what they are were read in
// Starfield.exe 1.16.244 (addresses below are that version's):
//   113576  0x141ea1e10  the console's "run this command" (printf-style: (console, format, ...)); the game itself runs
//                        console commands through it (e.g. "ttl"); it puts the line in the console's queue (0x14591dc10),
//                        which the console works through on its next update (0x141ea3130)
//   938528  0x1461e26b0  the console object the game passes to it (a pointer)
//   47401   0x1405de3b0  TESForm* LookupByID(u32)  (CommonLibSF: TESForm::LookupByID)
// Quests are read straight from the form (offsets read in Starfield.exe 1.16.244: the save writer
// TESQuest::SaveGame 0x140d0f2e0 and the Papyrus natives Quest.IsCompleted 0x1420cdc30, IsRunning 0x1420cdca0,
// GetCurrentStageID 0x1420cdc00, IsStageDone 0x140d0dbd0): form type +0x2E (QUST = 0x5B), flags +0x114 (0x1 enabled,
// 0x2 completed; IsRunning also wants 0x80 clear, +0x338 null and +0x32C zero), current stage +0x328 (u16), stages
// +0x138 (u32 count) / +0x140 (stage pointers: +0x10 u16 index, +0x12 bit 0 done).
namespace Game
{
	// a_runtimeVersion: SFSEInterface::runtimeVersion. False (logged) when the Address Library file is missing or lacks
	// an id the helper needs.
	bool        Init(std::uint32_t a_runtimeVersion, sfse::SFSETaskInterface* a_tasks);
	std::string GameVersion();  // "1.16.244.0"

	// (version 5) Whether a save is loaded, read from the running game twice a second, in a task SFSE runs in its hook of
	// 0x1428d7fd0, which the game's main loop 0x141888410 calls every frame, before its main menu checks. SFSE 0.2.21 declares save / load messages
	// (types 4 to 7) but never sends them: its dispatcher is called for types 0 to 3 only (sfse_1_16_244.dll 0x1800085b3,
	// 0x1800085d1, 0x18000d274, 0x18000d28f). Read in Starfield.exe 1.16.244:
	//  - the menu system (pointer at id 937580, 0x145fd9b80) and its IsMenuOpen (id 130467, 0x142544220 (ui, name)): true
	//    while the menu's flag 0x40 is set (+0xC0; set by the menu's open virtual 0x142551d30, cleared by 0x142551d50)
	//  - the names "MainMenu" (id 130404, 0x14253d330) and "LoadingMenu" (id 130402, 0x14253d230), the game's own strings
	//  - the player (id 922868) and its parent cell, +0xB0 (what ObjectReference.GetParentCell, 0x14208b990, returns)
	// Main menu open: kMainMenu. Loading screen open: kLoading. Neither, and the player is in a cell: kInGame. Neither, and no
	// cell: the state stays what it was.
	enum class State
	{
		kMainMenu,
		kLoading,
		kInGame
	};
	void        StartStateWatch();
	State       CurrentState();
	const char* StateName();  // "menu", "loading", "game"
	bool        InGame();

	// (version 6) While another window is in front, the game stops its main loop, so no task runs. Read in Starfield.exe
	// 1.16.244, the outer loop 0x14189d520 (id 99488): at 0x14189d5ee it calls GetActiveWindow; when that is not the game's
	// window and the byte at 0x145f43260 is 0 (0x14189d631; two other tests before it) it does Sleep(16) and goes round
	// again without calling the main loop 0x141888410. That byte is the value of the game's own setting
	// bAlwaysActive:General (setting id 922871, 0x145f43258: value +8, name +0x18; built at 0x1401b9670, default 0).
	// An Awake turns the setting on in memory for as long as it lives and 3 seconds more, then puts it back; nothing is
	// written to an INI. A game that has it on already is left alone.
	class Awake
	{
	public:
		Awake();
		~Awake();
		Awake(const Awake&) = delete;
		Awake& operator=(const Awake&) = delete;
	};
	// the state read again now, on the main thread; false when the game did not get to it in time
	bool RefreshState(std::chrono::milliseconds a_timeout);

	// a_fn on the game's main thread; false if it did not run within a_timeout (it still runs later)
	bool AddTask(std::function<void()> a_fn);
	bool RunOnMain(std::function<void()> a_fn, std::chrono::milliseconds a_timeout = 30s);

	// Runs one console command, as typed in the console (queued: the console runs it this frame). Main thread only.
	bool Console(const std::string& a_command);

	// "hud", "box", "none" or "ini" (= the INI's sNotify). Safe from any thread.
	void Notify(const std::string& a_mode, const std::string& a_text);

	struct QuestState
	{
		bool          found = false;  // a quest with that form id exists
		std::uint32_t flags = 0;
		std::uint16_t currentStage = 0;
		bool          running = false, completed = false;
		std::vector<std::pair<std::uint16_t, bool>> stages;  // index, done
	};
	QuestState Quest(std::uint32_t a_formID);  // main thread

	// the form's type (TESForm +0x2E, the game's form type numbers: REFR 0x4A, ACHR 0x4B, QUST 0x5B, PERK 0x6A), or -1 when
	// the game has no form with that id. Main thread.
	int FormType(std::uint32_t a_formID);
	inline constexpr int kFormType_REFR = 0x4A, kFormType_ACHR = 0x4B, kFormType_QUST = 0x5B, kFormType_PERK = 0x6A, kFormType_OTFT = 0x8A;

	// (version 4) The player's fleet as the running game has it: the game keeps two lists of the player's ships.
	//  - owned: the game's own owned-ship list, the one Game.GetPlayerOwnedShips returns (and the hangar, crew menu and
	//    ship technician read). Read exactly as that native does (0x14200bd70 in 1.16.244): the player's form id
	//    (PlayerCharacter* at id 922868, +0x28) as the key, the owned-ship getter (id 83099, 0x14130feb0) on
	//    (id 126578, 0x1423ff640)()+0x8b0; it fills a 16-byte result {component, shared block}: component +0x08 u32 count,
	//    +0x10 u32 handles, +0x18 the home ship's handle (as the home ship getter 0x141a6be40 reads it). The block is
	//    let go as the native does it (64-bit add of 0xFFFFFFFEFFFFFFFF at block-0x20; 0x100000001 before: id 126666,
	//    0x1424047a0, frees it).
	//  - alias: SQ_PlayerShip (000174A2) alias 0x12 PlayerShips, read exactly as RefCollectionAlias.GetCount / GetAt
	//    (0x141ffa5b0 -> 0x140cfc3f0, 0x141ffa410) do: the quest's read lock at +0xE0 (id 123862, 0x1422cc350; let go
	//    with a 32-bit add of -1 at +0xE4 and WakeByAddressSingle when the game would wake a waiter), the alias's index
	//    (id 68420, 0x140cf72d0 (quest, alias id)), then the quest's +0xD8 array of 24-byte entries: u32 count, i32 at
	//    +8 (negative: the handles are kept in the entry at +0x10, else +0x10 points to them), u32 handles.
	//  - each handle is turned into its reference's form id through the game's reference handle table (pointer at
	//    id 883285; lookup id 139363, 0x1428ccc40 (table, handle, functor): the functor's third virtual gets the
	//    reference while the table's read lock is held; TESForm +0x28 form id).
	struct Fleet
	{
		bool                       ok = false;
		std::string                why;    // when not ok
		std::vector<std::uint32_t> alias;  // PlayerShips, in the alias's order
		std::vector<std::uint32_t> owned;  // the game's own list, in its order
		std::uint32_t              home = 0;  // the home ship (0: none)
		std::size_t                lost = 0;  // handles that named no reference
	};
	Fleet ReadFleet();  // main thread
	inline constexpr std::uint32_t kQuest_SQ_PlayerShip = 0x000174A2;
	inline constexpr std::uint32_t kAlias_PlayerShips = 0x12;
}
