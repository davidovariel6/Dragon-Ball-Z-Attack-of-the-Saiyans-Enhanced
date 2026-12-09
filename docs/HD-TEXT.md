# HD text (work in progress)

Goal: draw the game's letters again at full resolution with TrueType fonts in Enhanced mode, like sackchief's DQIX Enhanced (`docs/HD-TEXT.md` there). The game runs exactly the same; only the picture changes. This file records what was found so far and the plan.

## How the game draws text (EU build, found 2026-12-09 with the debug aids below)
- **Dialogue and menu text lives on its own layer: BG1 of engine A (top screen) and of engine B (bottom screen).** Rendering one layer at a time (`DBZ_LAYERS=02`) shows only the letters (and button icons like the (A) in "Next"); BG2 holds the box frame, BG3 the picture behind.
- BG1 is a *tile canvas*: 32 x 24 tiles of 4 bit, tile number = 24 * column + row + 64 (column-major), char base and map base both 0, so the 24 KiB of tile data sit at VRAM + 0x2000 (`0x06002000`).
- The canvas is built in **main RAM at 0x020A17B8** (24 KiB) and copied to VRAM by **DMA0** (`sad 020A17B8, dad 06002000, 0x1800 words`) when it changed.
- The letters are plotted **byte by byte into that RAM canvas by one routine, `0x02008318`** (EU): `push {r3-fp, lr}` ... it reads a **2 bit per pixel anti-aliased glyph bitmap** (4 coverage levels, so the game's font is already smoothed at DS resolution), merges it into 4 bit pixels (nibble read-modify-write `strb r3, [r5, r4, asr #1]` at 0x02008440) using two small lookup tables at `r0 + 4` / `r0 + 8` (the shade -> palette nibble tables). Arguments: `r0` = glyph / palette context (`[r0]` = bytes per glyph), `r1` = canvas descriptor (`[r1]` base, `[r1+4]` row stride, `[r1+8]` tile stride, `[r1+0x10]` glyph data base, `[r1+0x14]` / `[r1+0x16]` width / height), `r2` = x in pixels, `r3` = y (tile row), glyph index on the stack (`[sp+0x38]` after the prologue).
- Fonts: `data/latin0.fnt`, `data/latin1.fnt` (glyph tables). Button icons and some labels are probably separate pictures (like the DQIX "labels").

## Debug aids (all in the repository)
- `DBZ_LAYERS=<hex mask>`: render only some layers (bit n = BG n, bit 4 = OBJ).
- `DBZ_TILEDBG=<bg>,<y>`: prints, for engine A at screen row y, the tile number and the VRAM addresses of the map entry and tile data of every 8th pixel.
- `DBZ_VW=<lo>,<hi>` (hex bus addresses) with `DBZ_VWFRAME=<frame>`: prints the first 60 non-zero writes into that range after that frame, with the value, `r0-r3`, the last six lifted blocks and the DMA registers (this is how the DMA and the glyph routine were found; run `dev/bin/boot.exe` through `python dev/route.py`).

## Plan
1. **Capture** (next): give `armlift` a generic "entry hook" (like the experience / AP hook): at the glyph routine's entry, call `rt_glyph(r0..r3, stack arg)` and record `(canvas, x, y, glyph index, colour table)` in a per-frame list; the routine itself still runs, so nothing changes in Classic mode. The routine is found by its instruction words (not by address) so the USA build works too.
2. **Tags**: while the routine runs, mark the canvas nibbles it sets (a parallel array; a CPU write by other code or a DMA clears the mark, like in DQIX) so the 2D compositor knows which BG1 pixels are letters.
3. **Compose**: in `rt_render_screens`, for the hi-res picture, drop the tagged BG1 pixels (the picture behind the letters shows through, which needs the layer stack composed once more without them) and draw the recorded glyphs at S times the size from a TTF font (glyph index -> character through the game's font table; an own font such as Nunito / Merriweather, both OFL, shipped like in DQIX) with the game's colour; text shadows / outlines as in the original.
4. **3D text and pictures**: battle messages and some labels are 4 bit textures in the 3D layer and button icons are pictures: later, with tags on texels and a small hash table of label pictures (as in DQIX `labels.bin`).
5. Setting *Graphics > HD text* (off by default at first), `hd_text` in `settings.ini`.
