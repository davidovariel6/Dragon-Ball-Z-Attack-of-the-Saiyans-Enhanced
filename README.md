# Dragon Ball Z - Attack of the Saiyans Enhanced

Work-in-progress "Enhanced" port: static recompilation of the Nintendo DS game *Dragon Ball Z: Attack of the Saiyans* (EU, game code `BRPP`) into a native Windows build, with extra features (higher resolution, widescreen, quality-of-life options, mod support). Same idea as Sackchief's DQIX project, applied to this game.

## Legal / ROMs
- **No ROM or game asset is ever committed.** `*.nds`, `rom/`, `extracted/` and saves are git-ignored.
- Put your own dump at `rom/Dragon Ball Z - Attack of the Saiyans (EU).nds`. Everything is extracted and built locally from it.
- Code and docs are MIT licensed (see [LICENSE](LICENSE)); the game itself is not covered.

## Status
The lifted ARM9+ARM7 code boots the real game to the title screen (3D logo) and into the intro in a 60 fps SDL3 window (see [docs/ANALYSIS.md](docs/ANALYSIS.md)). Install with `Install.bat` (builds everything from your ROM), or by hand: `scripts\build.bat` (needs the SDL3 VC dev package, `SDL3_DIR`), then run `build\dbz.exe extracted "rom\<file>.nds"` (arrows, Z/X = B/A, A/S = Y/X, Q/W = L/R, Enter = Start, Backspace = Select, mouse = touch, Tab = fast forward, F12 = screenshot). roadmap in [docs/ROADMAP.md](docs/ROADMAP.md).

## Tools
- `tools/ndsx` – reads the ROM locally, prints header info and extracts `arm9.bin`, `arm7.bin` and the file system to `extracted/`.
  ```
  cargo run --release -p ndsx -- "rom/Dragon Ball Z - Attack of the Saiyans (EU).nds"
  ```
  Requires the Rust MSVC toolchain plus Visual Studio Build Tools (C++ workload).

## ROM facts
| | |
|---|---|
| Title / code | `DB KAI RPG` / `BRPP` (EU), maker `AF` |
| ARM9 | file offset 0x4000, entry/load 0x02000800 / 0x02000000, size 0xA3278 |
| ARM7 | file offset 0xA7400, entry/load 0x02380000, size 0x27124 |
| FNT / FAT | 0xCE600 (96879 B) / 0xE6200 (56080 B) |
| ROM size | 128 MiB |
