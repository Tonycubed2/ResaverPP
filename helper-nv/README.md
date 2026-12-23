# ReSaverHelper for Fallout New Vegas

An xNVSE plugin (32-bit) for Fallout New Vegas 1.4.0.525 that lets ReSaver Plus finish a Transplant in the running
game: perks, items, quest stages and quest objectives are put in with the game's own console commands. It also
answers SAVEGAME, CONTROLS and RESCUE (hold Ctrl for 8 seconds in the game: a new save and your controls back on).

Needs xNVSE 6 or later. Install: Data\NVSE\Plugins\ReSaverHelper.dll. Log: Documents\My Games\FalloutNV\NVSE\ReSaverHelper.log.
Settings: Data\NVSE\Plugins\ReSaverHelper.ini (written on first start).

Build: Visual Studio 2022, `cmake --preset vs2022-win32` then `cmake --build build --config Release`.
