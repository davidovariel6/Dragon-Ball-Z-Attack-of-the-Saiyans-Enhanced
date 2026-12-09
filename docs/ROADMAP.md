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
- Dark setup wizard + uninstaller fully tested mouse-free (tests\wizard-test.ps1, tests\uninstall-test.ps1); install into a fresh folder takes ~1 minute when build tools exist.
- Menu entries marked "planned" are greyed placeholders (Enhanced mode, 2x/4x, widescreen).
- Not tested: gamepad (not implemented), "Play now" launch from the wizard, folder picker, Reset menu item, Wizard on a PC without build tools (winget installs).

## Next steps
1. Listen to the audio, then refine (first version done 2026-12-09: runtime/audio.c mixes the 16 channels PCM8/PCM16/ADPCM/PSG/noise at 32768 Hz into an SDL stream, volume/mute wired, `DBZ_WAV=file.wav` dumps audio headless): needs a listening check; open: sample interpolation/accuracy, capture units, sound latency/underruns, BIOS volume table is an approximation.
2. Play on (NEXT): story intro, first field scene (Gohan's house, walking, rooms, main menu) now run headless (9000+ frames, fixed a switch-table lifter bug); master brightness + alpha/brighten/darken blend done in render.c (unverified in a live fade). Open: first battle, save point/save+load, toon/specular/fog/edge marking/AA, window/mosaic effects, BOX_TEST/POS_TEST.
3. Gamepad support and a controls editor (menu "Controls...").
4. Enhanced mode: render 3D at 2x-8x internal resolution on the GPU (OpenGL/SDL GPU), smooth textures, HD text.
5. Widescreen layouts (basic + dynamic), small-screen corner/opacity.
6. Save slots, export/import save, bug report (F10), update check.
7. Installer polish: app icon, version stamp, ROM hash check, rebuild/update flow, Linux/Steam Deck.
