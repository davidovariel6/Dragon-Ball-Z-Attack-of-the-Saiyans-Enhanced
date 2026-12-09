# Roadmap

1. **Extract** - ndsx dumps ARM9/ARM7 + files (done, 7010 files).
2. **Analyse** - see ANALYSIS.md (done as far as needed so far).
3. **Recompile ARM9 + ARM7** - armlift (done).
4. **Runtime** - 2D engines, 3D engine (gx.c), VRAM banks, input, touch, saves, HW divider (done); audio and 3D extras open.
5. **Application shell** (done 2026-12-09, basis): dark SDL3 window with native dark menu bar (Game / Graphics / View / Help), settings.ini + controls.ini, layouts (stacked / side by side / swap), window size, integer scaling, fullscreen, pause, fast forward, screenshots (PNG), reset; dark setup wizard (Install.bat -> tools/setup-wizard.ps1 -> tools/prepare.ps1: installs VS Build Tools / Rust / LLVM via winget, downloads SDL3 with checksum, builds from the user's ROM), shortcuts, uninstaller.
6. **Enhancements** - internal resolution scale, widescreen, mod loader, QoL (fast text/battles).

## Current state (2026-12-09, end of day)
- Game boots to the title screen (3D logo, both screens), intro runs, 60 fps in a dark SDL3 window with native dark menu bar; settings.ini/controls.ini; layouts, fullscreen, pause, fast forward, PNG screenshots.
- Audio: first version (audio.c), levels verified headless via DBZ_WAV, not yet checked by ear.
- Dark setup wizard + uninstaller fully tested mouse-free (dev\tests\wizard-test.ps1, dev\tests\uninstall-test.ps1); install into a fresh folder takes ~1 minute when build tools exist.
- Menu entries marked "planned" are greyed placeholders (Enhanced mode, 2x/4x, widescreen).
- Not tested: gamepad (not implemented), folder picker, Reset menu item, Export/Import save dialogs (code path only), Wizard on a PC without build tools (winget installs).

## Next steps
1. Listen to the audio, then refine (runtime: src/core/audio.c; `DBZ_WAV=file.wav` dumps audio headless): open: sample interpolation/accuracy, capture units, latency/underruns, BIOS volume table is an approximation.
2. Play on (NEXT): scripted headless route (dev/route.py) plays the intro, Gohan's house, Master Roshi's briefing and reaches the Kame House island scene (~frame 20000). There the field stops responding to every button and touch while the game keeps animating, and the 3D scene looks wrong (grey outlines/translucent shapes, cut-off water): suspect missing 3D features (polygon alpha, toon/edge marking, fog) or a stalled event. Find the cause, then reach the first battle, save point save/load, window/mosaic effects, BOX_TEST/POS_TEST.
3. **USA ROM support**: a second ROM (`rom/...(USA).nds`) is present locally. Make ndsx/armlift/prepare.ps1 handle both regions (detect by game code, per-region offsets for the few hard-coded addresses such as the IPC/FS/save quirks, separate `data` folders, ROM picker in the wizard and settings), keep one shared runtime.
4. **Cheats from usrcheat.dat** like the DQIX Enhanced AR project: parse usrcheat.dat (R4/AR format, per game code), live cheats applied every frame to ARM9 memory, a Cheats menu/tab with folders and per-cheat toggles, search box, enabled set remembered in settings, import/update of usrcheat.dat from the menu.
5. Gamepad support and a controls editor (menu "Controls...").
6. Enhanced mode: render 3D at 2x-8x internal resolution on the GPU (OpenGL/SDL GPU), smooth textures, HD text.
7. Widescreen layouts (basic + dynamic), small-screen corner/opacity.
8. Save slots and bug report (F10), update check. (Export/import of the save file is done: Game menu.)
9. Installer polish: app icon, version stamp, ROM hash check, rebuild/update flow, Linux/Steam Deck.

## Repository layout
- `Install.bat` start the installer (everything it starts runs without console windows, see installer/launch-hidden.vbs)
- `src/core` emulation runtime (CPUs, bus, 2D/3D, audio), `src/app` SDL3 front end (window, menu, settings)
- `tools/ndsx`, `tools/armlift` Rust tools (ROM extractor, ARM-to-C lifter), `installer/` wizard, build driver and uninstaller, `scripts/build.bat` compiles the game
- `docs/` notes; `dev/` (boot harness, tests, analysis scripts, scripted routes) and `deps/` are local only and git-ignored
