<div align="center">

# Roadmap

**Where DBZ Attack of the Saiyans Enhanced stands and what comes next.**

![Done](https://img.shields.io/badge/done-13-2f855a?style=flat-square)
![In progress](https://img.shields.io/badge/in%20progress-1-b7791f?style=flat-square)
![Planned](https://img.shields.io/badge/planned-0-4a5568?style=flat-square)

*Last updated: 2026-12-09*

</div>

> **Rule:** this file is updated in the same commit as the work it describes. An item moves to **Done** only when it is finished *and* verified (built, run, and tested as far as it can be without a person watching). What was not verified is listed under *Not verified yet*.

## At a glance

| # | Step | State |
|---|------|:-----:|
| 1 | Extract the ROM (ndsx) | ✅ Done |
| 2 | Analyse the game | ✅ Done |
| 3 | Recompile ARM9 + ARM7 to C (armlift) | ✅ Done |
| 4 | Runtime: 2D engines, 3D engine, VRAM, input, touch, saves, divider, audio | ✅ Done (3D extras open) |
| 5 | Application shell: window, menu, settings, installer, uninstaller, icon | ✅ Done |
| 6 | Playing through the game (intro, house, island, save point) | 🔶 In progress |
| 7 | USA ROM support | ✅ Done |
| 8 | Cheats from `usrcheat.dat` | ✅ Done |
| 9 | Gamepad + controls editor | ✅ Done |
| 10 | Enhanced mode: hi-res 3D, smooth textures | ✅ Done |
| 10b | HD text (sackchief-style) | ✅ Done for 2D text (3D text open) |
| 11 | Widescreen | ✅ Done (layout) |
| 12 | Save slots, bug report, update check | ✅ Done |
| 13 | Installer polish, Linux / Steam Deck | ✅ Done |

## Done

- **Extract / analyse / lift / runtime.** The real game boots, plays the intro, runs Gohan's house, Master Roshi's briefing and the Kame House island at 60 fps. Notes: [ANALYSIS.md](ANALYSIS.md).
- **Application shell.** Dark SDL3 window with a native dark menu bar (Game / Graphics / View / Help), `settings.ini` + `controls.ini`, layouts (stacked, side by side, swap), window size, integer scaling, fullscreen, pause, fast forward, PNG screenshots, reset.
- **Installer.** `Install.bat` opens a dark wizard (ROM, folder, shortcuts), installs the build tools if missing, builds the game from your ROM, makes shortcuts and an uninstaller. Verified with the mouse-free wizard test: a full install runs through all pages and no console window shows up at any time (`installer/launch-hidden.vbs`); `dbz.exe` is a GUI program (it used to open a console).
- **Save file.** The game's 64 KiB EEPROM is saved every 2 seconds and on exit. *Game > Export save file...* / *Import save file...* (accepts `.sav` and DeSmuME `.dsv`; the old save is kept as `.bak`). Verified: a save point writes the EEPROM, and an imported save makes *Continue* available on the title screen.
- **Icon.** The game's own DS title icon (read from the ROM banner by ndsx) is embedded in `dbz.exe` and used for the window and the shortcuts.
- **Audio.** Music and sound effects play in the window; confirmed by ear (the volume menu, mute and fast forward drop / scale it).
- **2D effects.** Master brightness (fades) and alpha / brighten / darken blending.

- **Gamepad and controls editor.** Any SDL3 gamepad works (hot-plug), the left stick acts as the D-pad, defaults follow the DS layout (east = A, south = B). *Game > Controls...* (F1) opens an in-window editor: pick a button, press a key or gamepad button; saved to `controls.ini` (`pad_<button>` lines, older files are upgraded).
- **Cheats.** Own menu *Cheats* after *View* (*Cheat list...* F4, *Turn all cheats off*). `usrcheat.dat` (next to the game or in the project folder; drop a newer file on the window to update) is read for this game's code; the list shows folders and codes, Enter toggles, the note of the selected code ("Press Select" ...) is shown, the enabled set is kept in `cheats.ini`. Action Replay codes run on main RAM after every frame: writes, conditions (they guard everything up to `D0` / `D2`, including the Select / R+Up key conditions), loops (Y+1 passes), offsets and the `D6..DB` load / store codes. The experience and AP multipliers (x2..x128) patch an instruction, which cannot work in recompiled code, so `armlift` emits a shiftable add at those two places (`cheat_shift[]`) and the cheats set the shift. The DS backlight codes are left out (meaningless on a PC); any other code that rewrites program code or hardware is greyed out as not available. **Message speed** (own codes, not in the database): *Faster messages* (three letters per game tick instead of one) and *Instant messages* (no wait after a letter); a hook in the recompiled message parser (`rt_msg_delay`), found by instruction words, so it works for both releases and touches no save data. Verified: letters per frame 1 / 3 / all with the cheats off / faster / instant.
  Verified: 52 codes found; every code was run against a RAM snapshot taken at the first save point and changes exactly its own fields (all 8 party slots, none beyond; items; money); a headless run to the save point with money / item / rage cheats on writes a save that differs from the plain one only in the cheated fields and the checksum (`dev/cheat_save_test.py`, `dev/cheat_dump.c`).
- **Frame rate** is shown in the window title by default again (*View > Show the frame rate*).
- **USA ROM (BRPE).** Both releases are supported: `armlift` reads the ARM9 layout from the NitroSDK module parameters and knows both builds' code limits, the cheat hooks are found by instruction words, the wizard accepts BRPP and BRPE, the front end picks the ROM matching the built game and refuses the other release with a clear message. One game folder per release (run the installer again for the other). Verified: the USA ROM lifts, links and runs the intro, Gohan's house and its dialogue in the headless harness; `dbz.exe` starts with it (`scripts/build.bat` takes `EXTRACTED` / `BUILD` / `BOOT` for a second build).
- **Save slots, bug report, update check.** *Game > Save slot* 1 to 5 (own save file each, `dbz.sav` is slot 1; switching asks and restarts), *Help > Report a bug...* (F10: a folder `bugreports/<time>` with a screenshot, settings, active cheats and a copy of the save, opened for you, plus a pointer to the GitHub issues), *Help > Check for updates...* (asks the GitHub releases API, offers the download page when a newer tag exists). Verified: a configured slot makes the game use `dbz-slot3.sav`. Not verified: the menu dialogs, the bug report folder and the update check against a real release (the repository is private, so the check says "no published release").
- **Widescreen layout.** *View > Widescreen* (F2 cycles stacked / side by side / widescreen): the big DS screen in the middle of a 16:9 window, the other one small in a corner (4 corners, 25 / 33 / 50 % wide, opacity 100 / 75 / 50 / 25 %), *Dynamic* hides the small screen when the mouse rests. Swap (F9) trades the roles; touch input follows the scaled screen. Verified by screenshot (title screen). Note: this is a layout; the game itself still draws its 4:3 picture, a wider field of view for the 3D scenes is not part of it.
- **Installer polish.** `VERSION` file and a `game/version.txt` stamp (version, build date, ROM SHA-1) shown in *Help > About*; the installer checks the ROM against the two tested dumps (EU / USA SHA-1) and warns about others; `Update.bat` pulls the project (git checkout) and rebuilds the game from `rom\game.nds`.
- **Linux / Steam Deck.** `Install.sh <rom>`, `scripts/build.sh` (clang or gcc, SDL3 from the system or `SDL3_DIR`) and `src/app/menu_stub.c` (no menu bar: keys F1 / F2 / F4 / F10, SDL message boxes, save export / import via files in the game folder, curl for the update check). Verified: the generated code and the front end compile with gcc under WSL and the game runs there (dummy video / audio drivers) and writes its save. Not verified: `Install.sh` end to end (needs cargo there), real display / audio / gamepad on a Steam Deck.
- **Enhanced mode (hi-res 3D).** *Graphics > Enhanced* with 3D resolution 2x / 4x / 8x and *Smooth textures* (bilinear, alpha weighted). The 3D engine rasterizes a second, hi-res frame on 8 parallel bands (a small thread pool, every band sees all polygons in order); the 2D engines still compose at DS resolution, and where the 3D layer is what you see, the hi-res pixel replaces the DS one (corrected by the ratio of the composed to the DS-resolution colour, so fades and blends survive). A separate exact 1x pass keeps the Classic picture bit-identical (verified: top and bottom screens equal at 1x and 4x). Textures are decoded once per frame (cache). Speed in the headless harness on this PC (CPU emulation included): 1x 408 fps, 2x 314, 4x 162, 8x 58 (3D scenes). Verified: the Kame House island frame at 4x shows the same scene as 1x; `dbz.exe` runs with `res3d = 4`.
- **HD text.** *Graphics > HD text*: the game's dialogue, name tags and menu / button labels are drawn again at hi-res (4x, or the 3D resolution) from a system TrueType font, with the game's own spacing; button icons stay as drawn. How: hooks at the entry and end of the game's one glyph routine tag every canvas pixel it sets, the 2D renderer leaves tagged pixels out of the hi-res picture and `stb_truetype` draws the letters. Works for EU and USA. Verified by images (dialogues, labels, icons) and 60 fps in the window. Details: [HD-TEXT.md](HD-TEXT.md).

## In progress

### 6. Play on
- ✅ Intro, Gohan's house (walking, menu), Master Roshi, Kame House island (walking), save point (touch menu, Yes/No) all work in headless route tests (`dev/route.py`).
- ⬜ Reach and verify the **first battle**.
- ✅ 3D features the game uses: it sets `DISP3DCNT = 0x3019` (textures, alpha blending, anti-aliasing) and sends no lighting commands, so toon / specular / fog / edge marking are not needed; anti-aliasing is covered by the hi-res Enhanced mode. `BOX_TEST` / `POS_TEST` are unused so far.
- ⬜ 2D window and mosaic effects: sampled 120 frames from the intro to the island, the window is never enabled and the mosaic size is 0, so they are left out until a scene (a battle?) shows them.
- ⬜ The light, stepped (8x8 tile) translucent shapes on the island (top left of the house, a ring beside it): they are not 3D polygons (none covers that area; the 3D polygons there are 8x8 glyph / icon quads of a 256x512 atlas), so they come from a 2D layer and its blending; needs a reference picture (a DS emulator frame) to tell whether they are correct. Dev tools: `DBZ_POLYDUMP=<3D frame>` lists the polygons of a frame, `DBZ_TEXDUMP=1` writes the textures used to `dev/out/tex_*.ppm`.

*Lesson:* the "island ignores input" bug was the test harness silently dropping scripted inputs beyond 512 entries, not the game.

## Planned

### 10b. HD text, the rest
Battle messages (4 bit textures in the 3D layer, tags on texels) and labels that are pictures (a small hash table of label pictures, like `labels.bin` in DQIX): see [HD-TEXT.md](HD-TEXT.md).

## Not verified yet
- HD text in battles, on Linux (font search paths), and its look compared with a reference (font size / baseline are tuned by eye); the Windows font files are not shipped.
- `Update.bat`, the SHA-1 check output in the wizard, Linux with a real display and on a Steam Deck.
- USA: playing on to the save point and a USA save (the scripted route is timed for the EU text), the full installer run with a USA ROM, USA cheat codes in the game.
- Export / Import save dialogs (the code behind them is tested; the native dialogs were not opened).
- Cheats in a real fight: that the experience / AP multipliers (shift hook) really multiply, and that the save before the Radditz fight stays healthy with cheats on (the old report of a corrupted save: the first version ran codes wrongly: after a failed key condition it ran the rest of the code unconditionally, and the per-character load / store codes used wrong addresses; this could not be reproduced headless because the first fight cannot be reached automatically). The Cheats window and the new menu by eye.
- Enhanced mode in the window by eye (the hi-res picture is only verified by dumped images), 8x speed on slower PCs, the extra detail in 3D battles (the island scene is mostly 2D).
- Controls editor drawing and rebinding by eye, and a real gamepad (code builds, `controls.ini` round trip checked), folder picker in the wizard, *Reset* menu item.
- The wizard on a PC without the build tools (winget installs).

## Repository layout
| Path | What |
|---|---|
| `Install.bat`, `Install.sh`, `Update.bat` | Start the installer (Windows / Linux), rebuild after an update |
| `src/core` | Emulation runtime: CPUs, bus, 2D / 3D, audio |
| `src/app` | SDL3 front end: window, menu, settings |
| `tools/ndsx`, `tools/armlift` | Rust tools: ROM extractor, ARM-to-C lifter |
| `installer/` | Wizard, build driver, uninstaller, hidden launcher |
| `scripts/build.bat` | Compiles the game |
| `docs/` | Notes and this roadmap |
| `dev/`, `deps/` | Local only (git-ignored): test harness, routes, scripts, `dev/out` for screenshots |
