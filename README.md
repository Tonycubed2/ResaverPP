# ReSaver++

A C++ port of ReSaver (FallrimTools, by Mark Fairchild) for **Skyrim Special Edition / Anniversary
Edition / VR** saves, also Skyrim Legendary Edition, Fallout 4 and **Starfield** saves (see "Starfield" below).
Apache License 2.0, see `LICENSE` and `NOTICE.md` (the optional ReSaverHelper SKSE plugin has its own license).

## What it does

- Reads and writes `.ess` saves (LZ4, zlib or uncompressed) plus the `.skse` co-save.
  An unedited save writes back byte-for-byte identical (checked on the SE/AE saves in the test set; VR
  saves and every possible save layout are not covered yet). Edits follow ReSaver's rules but are not
  automatically compared with Java ReSaver's output.
- Shows everything ReSaver shows: plugins, change forms, the Papyrus string table, scripts,
  script instances (with named variables), references, arrays, active scripts (threads, with
  every stack frame and its variables), function messages, suspended stacks, queued unbinds.
- Cross-links: click `go` on any reference/array value to jump to it; every instance and array
  lists who refers to it.
- Edits: delete any element, terminate threads, delete instances together with the spawned
  objects they sit on, purge a script (threads + suspended stacks + messages + instances).
- Clean menu (same rules as ReSaver): remove unattached instances, remove undefined elements,
  terminate undefined threads, remove instances on missing spawned objects (grouped by the mod
  that provides their script, with its status: not installed, disabled, installed or game link;
  the leftovers of mods that are gone are ticked, and the ones another script still points to
  are kept unless you choose otherwise).
- Quests page: every quest in the save with its status, stages done, journal entries and objectives
  (read from your plugins), what its completion stage's script does (rewards it gives, quests it
  starts), and a warning when quests already completed still fill the journal. "Copy console
  command" gives the setstage command that completes a quest.
- Live game (optional ReSaverHelper.dll, an SKSE plugin): complete a quest or set a stage in the
  running game (the game's own stage scripts run, so rewards and follow-up quests happen normally),
  and refresh the quest journal (brings back quests and objectives the journal stopped showing),
  manually or after every save load. ReSaver++ talks to it over a local named pipe that only your
  Windows user can open. The game confirms each action with a notification or a message box.
- Enchanted items: the Mods view lists each mod's enchanted and charged items in every inventory
  (enchantment, max charge and charge stored on the item in the save, which xEdit does not show),
  and fixes items whose max charge is 0 so they can be recharged with soul gems.
- Mods view: every mod with how many scripts are on its objects, how many script instances
  and how many threads are running right now. Click a mod to see its scripts; terminate or
  kill one script or all of them. "Find script sources" scans your Mod Organizer mods folder
  (loose .pex and BSA contents, in your MO2 profile's priority order) so scripts on spawned
  objects are credited to the mod that ships them, and adds a "Provides" column.
  Per script: Terminate (threads end when resumed), Stop (delete its threads and queued calls,
  keep the script's data - safe for a mod you keep, e.g. a stuck MCM), Kill (threads + instances).
- Remove mod from save: a safety check first (refuses if another loaded plugin needs it as a
  master; warns about its DLL, running scripts, other mods' links to it, and whether it is still
  enabled in MO2), then removes its scripts, threads, queued calls, arrays only it used and the
  saved state of its forms, and writes a NEW save file next to the old one.
- Edit variable values (int, float, bool, string; object/array links can be cleared to None).
- Plugin names (ReSaver's "Parse ESP/ESMs"): once the mods folder is scanned, every plugin is read in
  the background (MO2 mods, the game's Data folder, localized names from the .STRINGS files in BSAs),
  so forms show as `00013BBF Nazeem 'Nazeem' [NPC_]`. Tools > Find form looks forms up by editor ID,
  name or form ID and shows the base object of placed references.
- Change forms are decoded (references, actors, NPCs, quests, form lists, leveled lists,
  relationships): change flags by name, base object, inventory, extra data, Havok data.
- Clean menu: Fix SkyUI MCM registration jam, Reset Havok, Purify FormLists, Batch Clean (ReSaver's
  list format, with Prefix* wildcards); "Delete all listed" deletes everything the filter shows.
- File > Compare to another save: what changed (threads, instances per script, change forms, plugins).
- File > Watch saves folder: new saves open automatically when the game writes them.
- Report (Mods view or Tools > Report): every mod with its scripts and instances, and the
  anomalies found, as a .txt or a PDF.
- ReSaver's filters (Filters button): scripts with no / missing parent, memberless instances, zeroed
  canaries, forms with scripts, long strings, form lists with null entries, cell(-1) change forms,
  empty REFR, decoding level, change-flag and form-flag masks, and the change form content search;
  "Set filter for this plugin". Sorting: alphabetical, size, mass or save order.
- Plugins: delete a plugin's change forms or script instances, purge one or several plugins,
  export the plugin list.
- Arrays: add, remove and move elements; "Find owner"; Tools > Analyze arrays block.
- Compression when saving: keep, LZ4, zlib or uncompressed (File menu or Options > Settings).
- Scripts: drop a .pex on the window (or File > Open script) to see it decompiled to Papyrus
  source and disassembled. The decompiler was checked against the Creation Kit compiler on 1,496
  vanilla scripts: every decompiled script compiles again, and 1,478 (98.8%) give exactly the same
  code; the other 18 do the same thing with temporaries numbered or cast in a different order.
  When the game's .psc sources are installed (Data/Source/Scripts or Data/Scripts/Source), the
  decompiler uses them for parameter defaults and named arguments. Comments and the original
  layout are not stored in a .pex.
- Script viewer: double-click a script anywhere (Scripts, Script Instances, Active Scripts,
  Function Messages, Suspended Stacks, a mod's script list) or drop a .psc/.pex on the window.
  It opens the script's .psc source from your mods or the game's Data folder; when there is none
  it offers to decompile the .pex (loose or inside a BSA). Double-clicking a thread opens the
  script at the line where the thread is stopped (from the .pex debug info) and marks it.
  - Papyrus syntax colours as in the npp-papyrus Notepad++ plugin (its dark and light themes),
    matching If/EndIf, Function/EndFunction... keywords highlighted, fold markers to collapse
    blocks, an outline of properties/functions/events/states, find (Ctrl+F, F3), go to line
    (Ctrl+G), Ctrl+double-click a script name to open it, Ctrl+mouse wheel to zoom.
  - Editing and saving (a .psc.bak of the original is kept the first time).
  - Compile (F7) with the game's own Papyrus compiler (PapyrusCompiler.exe, installed with the
    Creation Kit in the game folder; ReSaver++ only runs it). Errors are listed and marked on
    their lines; click one to go to it. Compile settings: compiler location, flags file,
    optimize, anonymize, where the .pex goes (the script's mod, MO2 Overwrite, or a folder),
    extra import folders. A .pex.bak of the replaced script is kept once.
  - The editor is ImGuiColorTextEdit by BalazsJako (MIT License), with changes for this.
- Uninstalled mods: when a save opens, ReSaver++ compares the plugins in it with your load order
  (the MO2 profile's or the game's plugins.txt) and lists the ones no longer enabled, telling
  uninstalled mods from disabled ones, plus scripts whose files are installed nowhere. After you
  review and confirm, their leftovers are removed with the "Remove mod from save" safety checks
  and a NEW save is written: no need to load the game and save again first.
- Skyrim VR: a VR save (it lists SkyrimVR.esm) switches to the VR setup by itself: its own mods
  folder, game folder, MO2 instance or Vortex staging folder, load order (Skyrim VR\plugins.txt) and
  saves folder, kept apart from the Special Edition ones (Options > Settings > Game).
- Mod managers: Mod Organizer 2 (mods folder, profile order, Overwrite; also when run from inside MO2)
  and Vortex (its staging folder and vortex.deployment.json: each file is credited to the mod Vortex
  deployed it from). Both are found by themselves on first start; without either, the game's Data
  folder is used.
- Non-English saves: names and text in the game's code page or UTF-8 are shown correctly
  (Options > Settings > Text encoding).
- Themes: Light (default), Grey and Dark (Options > Theme); the script editor follows the theme.
- Help > Show log, Options > Settings, Help > Support (links to ReSaver's author).
- Analysis: plain-language findings (runaway looping scripts such as the Firefly bug, a stuck
  SkyUI MCM registration, undefined scripts, ...) with one-click purge buttons.
- Saving keeps the previous file as `name.ess.bak` and re-reads the written save to verify it.
- Analyze Skyrim logs (AI and logs menu, or the Logs and AI buttons): reads every log under
  Documents\My Games\<game>\SKSE (SKSE's own log, crash logs from Crash Logger / Trainwreck /
  .NET Script Framework, the SKSE plugins' own logs) and Logs\Script (Papyrus), and lists the
  problems: plugins SKSE did not load and why (Address Library, wrong game version, error 126/193),
  crashes with the DLLs in their call stacks and known crash places, script lag stack dumps, missing
  scripts, and the error lines in each mod's log. Also `resaverpp-cli --analyze-logs`.
- Collect all logs (AI and logs menu): every Skyrim log (the SKSE folder with all its folders, crash logs,
  Papyrus), the INI files, the load order (plugins.txt / loadorder.txt), Mod Organizer's logs and profile
  lists, ReSaver Plus's own logs and a system-info.txt (computer, Windows or Wine, processor, memory, video
  card, screen, game version) in one dated zip on the desktop. No saves, and not the AI key.
- Unpack a BSA archive (File menu, or drop a .bsa on the window): the files inside a BSA (SE/AE and LE),
  filtered by name, unpacked into a folder of your choice; double-click a packed script to read its decompiled
  code. Command line: `--bsa-list`, `--bsa-extract`, `--bsa-find` (which archive in a folder has a file).
- File > Open: the saves folder as pictures (newest first, save number and how long ago) or a list sorted by
  any column, filtered by character.
- Ask the AI: a chat with an AI engine that uses ReSaver Plus for you, in plain English. Anthropic
  (Claude), OpenAI, Google Gemini, OpenRouter, or a free engine on your own PC (Ollama, LM Studio);
  your own API key, kept encrypted for your Windows user. The AI gets a "lesson book" (the program's
  guide plus the command line's help text, and `ReSaverPP AI notes.txt` next to the program if you
  write one) and tools: the whole command line, the running game through ReSaverHelper, the logs,
  listing and reading files, writing text files (backed up first). The chat's text can be selected with
  the mouse and copied. Edits always go to a new save;
  "Ask me before changes" (on by default) asks for your OK before each change.

## Starfield

ReSaver Plus opens Starfield saves (`.sfs`) too. Choose Starfield in Options > Settings > Game (or just open a
`.sfs`): the saves folder is `Documents\My Games\Starfield\Saves` and the game folder is found in your Steam
libraries. Checked with Starfield 1.16.244 (and saves made with 1.9.71).

What works:

- Open and browse a `.sfs`: File > Open, the saves folder as pictures or a list, drop a save on the window, watch
  the saves folder. Header, plugins, change forms, global data and the Papyrus section are shown.
- Plugins: full, light and medium plugins (medium form ids `FD:xx`), with the Creations details the save keeps.
- Change forms with names: the forms are named from the game's own plugins and strings files
  (`00012345 EditorID 'Name' [TYPE]`), read straight from the game folder (Starfield's BA2 archives, the
  `.strings` files, your language); no mods folder scan is needed. Tools > Read plugin names reads them again.
- Papyrus: scripts, script instances with their variables, references, arrays, active scripts (threads with every
  stack frame), function messages, suspended stacks, queued unbinds, in the same views as for Skyrim.
- Save check (Tools > Save check, F2), Analysis and Report.
- Cleanups (Clean menu): remove unattached instances, remove undefined elements, terminate undefined threads,
  purge a script; delete change forms.
- Mods no longer installed: the save's plugins the game does not load any more (compared with the game's own
  plugin list: `%LOCALAPPDATA%\Starfield\plugins.txt`, `Starfield.ccc` and the Data folders) are listed with what
  they left in the save (change forms, scripts, instances, threads), and removed after you confirm (Clean > Mods
  no longer installed..., the Mods view, the Save check). The game's own base files are never removed, and objects
  made during play are left alone.
- Writing saves the game loads: an edited save is written as a NEW save next to the old one, in the game's own
  format (the container is packed again, every size and offset is rebuilt); an unedited save writes back
  byte-for-byte identical. Edited saves were loaded in the game and tested there.
- Command line: `resaverpp-cli save.sfs` (the report), `--describe`, `--forms [TYPE]`, `--names`, `--name <id>`,
  `--delete-form <id>`, `--remove-unattached`, `--remove-undefined`, `--terminate-undefined`,
  `--mods-not-installed`, `--remove-not-installed [--also-disabled]`, `--game <folder>` / `--data <Data folder>`,
  `-o new.sfs`.

What is not there (yet):

- Editing the contents of records (change form data, inventories, quests, followers): change forms can be
  viewed and deleted, not edited. The Skyrim and Fallout 4 pages (Quests, Followers, Character effects and the
  other game-specific tools) are hidden for Starfield saves.
- An SFSE helper: there is no in-game helper for Starfield, so nothing is done in the running game, and the SFSE
  co-save (`.sfse`) is not read or written.
- A mod manager setup: Starfield uses the game's Data folders and plugins.txt only (no MO2 / Vortex profile).
- Names for placed references of plugins the save does not use, and noticing a renamed plugin.

## Programs

- `ReSaverPP.exe` - the GUI. Open a save with File > Open, by dropping a `.ess` on the window,
  or by passing it on the command line.
- `resaverpp-cli.exe` - command line: `resaverpp-cli save.ess` prints the analysis report;
  `resaverpp-cli save.ess --purge-script Firefly --delete-forms -o cleaned.ess` edits.
  Run it with `--help` for all options.
- `rs_roundtrip.exe` - test: loads saves and checks they write back identical.
- Tests: `ctest` runs the regression tests (`rs_unit`, no files needed); configure with
  `-DRESAVERPP_TEST_SAVES=<folder of .ess files>` to also load, write back and compare real saves.
- `rs_edit_test.exe` - test: edits variables, saves, reloads and checks the values.

`resaverpp-cli save.ess --mods --sources F:\SkyrimSEMOModfolder` prints the mod table.

`resaverpp-cli save.ess --purge-script QuickLootIEMCM --keep-instances -o fixed.ess` removes a stuck
script's threads and queued calls but keeps its data.

More command line options: `resaverpp-cli script.pex --psc` (decompile), `--fix-mcm`, `--reset-havok`, `--purify-formlists`,
`--batch list.txt`, `--compare other.ess`, `--report report.pdf`, `--find Nazeem --sources <folder>`.

`resaverpp-cli save.ess --remove-mod QuickLootIE.esp --sources F:\SkyrimSEMOModfolder -o new.ess`
removes a mod (add `--dry-run` to only see the safety check).

## Building (Visual Studio 2022)

No vcpkg packages are needed; all dependencies are in `third_party/`.
From the "x64 Native Tools Command Prompt for VS 2022":

```
cd /d C:\dllmaker\ReSaverPP
```

```
cmake --preset release
```

```
cmake --build --preset release
```

The programs are written to `build\release\`.

`prebuilt\` holds MinGW-built copies of both programs that run without building anything.

## Translations

- Russian (lang/ru.txt, README.ru.md): subirs (Sergei_iz)
