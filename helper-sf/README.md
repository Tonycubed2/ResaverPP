# ReSaverHelper for Starfield (beta)

An optional SFSE plugin for ReSaver Plus: it lets ReSaver Plus act in the running game, and gives you a rescue key for
a stuck game.

- **Quests (from the quest's details in ReSaver Plus):** read a quest's state from the game (running, completed,
  current stage, stages done), and the game's own console commands for it: `setstage`, `completequest`, `stopquest`,
  `resetquest`.
- **Get my controls back:** your controls are forced back on (the game's `ForceEnablePlayerControls`). **Give the
  controls back to the game** undoes it once the scene or mod that stuck them is over.
- **Save the game now:** a new save, `ReSaverPP_Rescue_<date>_<time>`. Your other saves are not touched.
- **Move to me (version 2, Find NPCs in ReSaver Plus):** a lost companion or any NPC is put next to you (the game's
  `moveto player`) and picks its AI package again (`evp`).
- **Give in the running game (version 2, the player's inventory in ReSaver Plus):** the item you picked is given to
  your character with the game's own `player.additem`, without editing the save.
- **Change outfit in the running game (version 3, Find NPCs in ReSaver Plus):** the game's own `setoutfit` on the
  NPC: its default outfit becomes the one you picked and the NPC puts it on. It changes the NPC's base record, so
  every copy of that NPC (a generic guard, say) gets it too. Save in the game to keep it.
- **Fix my fleet (version 4, Ships window in ReSaver Plus):** the game keeps two lists of your ships: its own
  owned-ship list and the PlayerShips list of the quest SQ_PlayerShip that the ship scripts use. When a ship is only in
  the game's list, the helper runs the game's own `SQ_PlayerShipScript.debugUpdatePlayerShips` (every ship of the game's
  list is added to PlayerShips). **Remove from fleet (in game)** runs the game's own `SQ_PlayerShipScript.RemovePlayerShip`
  for one ship (what the game runs when you sell a ship; never the home ship). Both lists are read back from the game
  afterwards and shown in ReSaver Plus.
- **Ask the AI** can use the same commands (`APPLY` additem / removeitem / addperk / setstage / completequest /
  objective / moveto / setoutfit, `MOVETO`, `GATHER`). Every form id is checked in the game first (it must exist and be the right
  kind: an item, a perk, a quest, an actor or object), so nothing but these fixed commands can run.
- **Hold Ctrl for 8 seconds in the game:** the save and the controls at once, even when ReSaver Plus is not running.

## Requirements

- Starfield (Steam) with **SFSE** (Starfield Script Extender) installed.
- **Address Library for SFSE Plugins** for your game version (`versionlib-1-16-244-0.bin` for 1.16.244) in
  `Data\SFSE\Plugins`.

## Install

Put `ReSaverHelper.dll` (and `ReSaverHelper.ini`) in `Data\SFSE\Plugins` (or install the zip as a mod in your mod
manager). Start the game with `sfse_loader.exe`.

A new version needs a restart of the game. ReSaver Plus shows the version the running game has.

**Versions 1 to 4 do not work in a loaded game:** they waited for a message SFSE never sends, so they always said "main
menu" and refused every command. Version 5 asks the game itself whether a save is loaded.

**Version 5 only worked while the game's window was in front:** Starfield stops completely while another window is in
front, so with ReSaver Plus in front it answered "the game is busy". Version 6 keeps the game running while it answers
(the game's own setting `bAlwaysActive`, in memory only, put back 3 seconds after the answer). The game world runs
during that time, so be somewhere safe.

Version 7 can put a ship back into your fleet that a quest took away ("Add to fleet (in game)" in ReSaver Plus 139).

The helper's log (it names the version, and says when a save is loaded) is `Documents\My Games\Starfield\SFSE\ReSaverHelper.log`.

## Settings (ReSaverHelper.ini)

- `sNotify` - how the helper confirms what it did: `hud` (a notification), `box` (a message box) or `none`
- `bListen` - `0` = do not accept commands from ReSaver Plus
- `bRescueHotkey` / `iRescueHoldSeconds` - the hold-Ctrl rescue and how long Ctrl must be held (3 to 60 seconds)

## How it works

Everything it does in the game goes through the game's own console (the function Starfield itself uses to run console
commands) and reads quests, the ship lists and whether a save is loaded straight from the game. Its addresses come from the
Address Library by id, so a game
update needs only the new Address Library file, as long as Bethesda does not change those functions.

## License

Apache License 2.0, like ReSaver Plus. It uses no SFSE or CommonLib code (the few SFSE declarations it needs are in
`src/SFSE.h`, written from SFSE's documented plugin API).
