# Roadmap

1. **Extract** – ndsx dumps ARM9/ARM7 + files (done, build unverified until MSVC tools are installed).
2. **Analyse** – overlays (y9 table), compression (BLZ/LZ77/etc.), asset formats (NCGR/NCLR/NSCR/NANR/NSBMD), script/battle data.
3. **Recompile ARM9** – lift ARM/Thumb code to C/Rust (function discovery via entry + vtables/jump tables), generated at build time from the user's ROM, never committed.
4. **Runtime** – hardware layer for 2D engines A/B, 3D geometry engine, touch, input, audio (ARM7 sound), file system, saves (SDL3 + GPU renderer).
5. **Enhancements** – internal resolution scale, widescreen, frame pacing, keyboard/controller mapping, mod loader, QoL (fast text/battles).
6. **Packaging** – Windows build that asks for the ROM on first start.
