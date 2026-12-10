/* Debug software renderer for the two 2D engines (no 3D layer yet). Writes PPM files. GPL-3.0-or-later. */
#include "machine.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

void rt_video_state(const uint8_t **io, const uint8_t **pal, const uint8_t **vram, const uint8_t **oam);

static const uint8_t *g_io, *g_pal, *g_vram, *g_oam, *g_banks;   /* g_vram: per-region view for BG/OBJ, g_banks: raw banks in LCDC layout */
const uint8_t *rt_vram_banks(void);
static int tile_dn = -1, tile_dy = -1;                         /* DBZ_TILEDBG=bg,line (read once, before any worker thread draws) */
static int dbg_on, env_ready; static uint32_t layer_mask = 0xFFFFFFFFu;   /* DBZ_DBG / DBZ_LAYERS, read once */
uint32_t *rt_hires_buf[2]; int rt_hires_scale = 1, rt_hires_has[2];
static int skip_text, text_canvas[2] = { -1, -1};            /* HD text: leave the tagged letter pixels out; the canvas behind BG1 of each engine */
static uint8_t *m3d_out;
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32l(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint32_t rgb(uint16_t c) { uint32_t r = (c & 31) << 3, g = ((c >> 5) & 31) << 3, b = ((c >> 10) & 31) << 3; return (r << 16) | (g << 8) | b; }

/* top pixel + the pixel below it (second blend target); layer 0-3 BG, 4 OBJ, 5 backdrop.
   kind: 0 plain, 1 pixel of the 3D layer (a3d = its alpha 1-31), 2 semi-transparent OBJ. Layers are drawn strictly bottom to top. */
typedef struct { uint32_t col, col2; uint8_t prio, set, layer, layer2, kind, a3d; } Px;
static void put(Px *p, uint32_t col, int prio, int layer) {
    if (p->set) { p->col2 = p->col; p->layer2 = p->layer; } else p->layer2 = 5;
    p->col = col; p->prio = (uint8_t)prio; p->set = 1; p->layer = (uint8_t)layer; p->kind = 0;
}
static _Thread_local uint8_t g_wm[256];                        /* window mask of the current line: bits 0-3 BG, 4 OBJ, 5 colour effects (per thread: lines are composed in parallel) */

/* Extended palettes live in VRAM banks E-H; the game uploads them through LCDC addresses while the banks are in LCDC mode. */
static const uint8_t *extpal_ptr(int eng, int obj, uint32_t byteoff) {
    uint32_t vcnt = 0x240;
    if (!eng && !obj) {                                         /* BG ext palette, engine A: E (64K), F/G (16K each, offset picks slot pair) */
        uint8_t e = g_io[vcnt + 4], f = g_io[vcnt + 5], g = g_io[vcnt + 6];
        if ((e & 0x87) == 0x84) return g_banks + 0x880000 - 0x800000 + byteoff;
        if ((f & 0x87) == 0x84) { uint32_t o = ((f >> 3) & 3) * 0x4000; if (byteoff >= o && byteoff < o + 0x4000) return g_banks + (0x890000 & 0x7FFFFF) + (byteoff - o); }
        if ((g & 0x87) == 0x84) { uint32_t o = ((g >> 3) & 3) * 0x4000; if (byteoff >= o && byteoff < o + 0x4000) return g_banks + (0x894000 & 0x7FFFFF) + (byteoff - o); }
    } else if (!eng && obj) {                                   /* OBJ ext palette, engine A: F or G with MST 5 */
        uint8_t f = g_io[vcnt + 5], g = g_io[vcnt + 6];
        if ((f & 0x87) == 0x85) return g_banks + (0x890000 & 0x7FFFFF) + (byteoff & 0x3FFF);
        if ((g & 0x87) == 0x85) return g_banks + (0x894000 & 0x7FFFFF) + (byteoff & 0x3FFF);
    } else if (eng && !obj) {                                   /* BG ext palette, engine B: H */
        if ((g_io[0x248] & 0x87) == 0x82) return g_banks + (0x898000 & 0x7FFFFF) + byteoff;
    }
    return NULL;
}
static uint16_t bg_color(int eng, uint32_t dispcnt, int n, uint16_t cnt, int palnum, int idx, int bpp8) {
    if (bpp8 && ((dispcnt >> 30) & 1)) {
        int slot = n; if (n < 2 && (cnt & 0x2000)) slot += 2;
        const uint8_t *p = extpal_ptr(eng, 0, (uint32_t)slot * 0x2000 + (uint32_t)palnum * 0x200 + (uint32_t)idx * 2);
        if (p) return rd16(p);
    }
    return rd16(g_pal + (eng ? 0x400 : 0) + idx * 2);
}

static void draw_text_bg(Px *line, int y, int eng, int n, uint16_t cnt, uint32_t dispcnt) {
    uint32_t regb = eng ? 0x1000 : 0;
    int prio = cnt & 3, bpp8 = (cnt >> 7) & 1, size = (cnt >> 14) & 3;
    uint32_t cbase = (((cnt >> 2) & 15) * 0x4000) + (eng ? 0 : ((dispcnt >> 24) & 7) * 0x10000);
    uint32_t sbase = (((cnt >> 8) & 31) * 0x800) + (eng ? 0 : ((dispcnt >> 27) & 7) * 0x10000);
    uint32_t vbase = eng ? 0x06200000u : 0x06000000u;
    int hofs = rd16(g_io + regb + 0x10 + 4 * n) & 0x1FF, vofs = rd16(g_io + regb + 0x12 + 4 * n) & 0x1FF;
    int w = (size & 1) ? 512 : 256, h = (size & 2) ? 512 : 256;
    int yy = (y + vofs) % h;
    for (int x = 0; x < 256; x++) {
        int xx = (x + hofs) % w;
        uint32_t sb = sbase + ((yy / 256) * ((size & 1) ? 2 : 1) + (xx / 256)) * 0x800;
        int tx = (xx % 256) / 8, ty = (yy % 256) / 8;
        uint16_t e = rd16(g_vram + (vbase - 0x06000000u) + sb + 2 * (ty * 32 + tx));
        int tile = e & 0x3FF, fx = xx & 7, fy = yy & 7;
        if (e & 0x400) fx = 7 - fx;
        if (e & 0x800) fy = 7 - fy;
        uint32_t ta = (vbase - 0x06000000u) + cbase + tile * (bpp8 ? 64 : 32);
        int idx, palnum = e >> 12;
        if (bpp8) idx = g_vram[ta + fy * 8 + fx]; else { uint8_t b = g_vram[ta + fy * 4 + fx / 2]; idx = (fx & 1) ? b >> 4 : b & 15; if (idx) idx += palnum * 16; }
        { const int dn = tile_dn, dy = tile_dy; if (dn == n && !eng && y == dy && (x & 7) == 0) fprintf(stderr, "[tile] bg%d x%d y%d entry %04X tile %d data @%05X map @%05X\n", n, x, y, e, tile, (unsigned)(ta - (vbase - 0x06000000u)), (unsigned)(sbase + 2 * (ty * 32 + tx))); }
        if (rt_hd_text && n == 1 && !bpp8 && idx) {                              /* HD text: is this a letter the game's glyph routine drew? */
            uint32_t ni, addr = vbase + (uint32_t)((ta - (vbase - 0x06000000u)) + fy * 4 + fx / 2); int raw = idx & 15, c = rt_text_vram_pixel(addr, fx & 1, &ni);
            if (c >= 0) { text_canvas[eng] = c; if (skip_text && rt_text_tagged(c, ni, raw)) continue; }
        }
        if (!idx || !((g_wm[x] >> n) & 1)) continue;
        if (!line[x].set || prio <= line[x].prio) put(&line[x], rgb(bg_color(eng, dispcnt, n, cnt, palnum, idx, bpp8)), prio, n);
    }
}

static void draw_3d(Px *line, int y, int prio) {
    for (int x = 0; x < 256; x++) {
        uint32_t c = gx_frame[y * 256 + x]; if (!(c >> 24) || !(g_wm[x] & 1)) continue;
        if (!line[x].set || prio <= line[x].prio) { put(&line[x], c & 0xFFFFFF, prio, 0); line[x].kind = 1; line[x].a3d = (uint8_t)(c >> 27); }
    }
}

static void draw_ext_bg(Px *line, int y, int eng, int n, uint16_t cnt, uint32_t dispcnt) {
    uint32_t regb = eng ? 0x1000 : 0;
    int prio = cnt & 3, size = (cnt >> 14) & 3;
    uint32_t vbase = eng ? 0x06200000u : 0x06000000u;
    uint32_t pr = regb + 0x20 + (n - 2) * 0x10;
    int16_t pa = (int16_t)rd16(g_io + pr), pb_ = (int16_t)rd16(g_io + pr + 2), pc = (int16_t)rd16(g_io + pr + 4), pd = (int16_t)rd16(g_io + pr + 6);
    int32_t x0 = (int32_t)(rd32l(g_io + pr + 8) << 4) >> 4, y0 = (int32_t)(rd32l(g_io + pr + 12) << 4) >> 4;
    int bitmap = (cnt >> 7) & 1, direct = (cnt >> 2) & 1;
    int dim = bitmap ? (size == 0 ? 128 : size == 1 ? 256 : size == 2 ? 512 : 512) : (128 << size);
    int dimy = bitmap ? (size == 0 ? 128 : size == 1 ? 256 : size == 2 ? 256 : 512) : dim;
    uint32_t sbase = ((cnt >> 8) & 31) * (bitmap ? 0x4000 : 0x800), cbase = ((cnt >> 2) & 15) * 0x4000;
    for (int x = 0; x < 256; x++) {
        int32_t px = (x0 + pa * x + pb_ * y) >> 8, py = (y0 + pc * x + pd * y) >> 8;
        if (cnt & 0x2000) { px = ((px % dim) + dim) % dim; py = ((py % dimy) + dimy) % dimy; } else if (px < 0 || py < 0 || px >= dim || py >= dimy) continue;
        uint32_t base = vbase - 0x06000000u;
        uint32_t col; int set = 0;
        if (bitmap) {
            if (direct) { uint16_t c = rd16(g_vram + base + sbase + 2 * (py * dim + px)); if (c & 0x8000) { col = rgb(c); set = 1; } }
            else { int idx = g_vram[base + sbase + py * dim + px]; if (idx) { col = rgb(rd16(g_pal + (eng ? 0x400 : 0) + idx * 2)); set = 1; } }
        } else {
            uint16_t e = rd16(g_vram + base + sbase + 2 * ((py / 8) * (dim / 8) + px / 8));
            int tile = e & 0x3FF, fx = px & 7, fy = py & 7; if (e & 0x400) fx = 7 - fx; if (e & 0x800) fy = 7 - fy;
            int idx = g_vram[base + cbase + tile * 64 + fy * 8 + fx];
            if (idx) { col = rgb(bg_color(eng, dispcnt, n, cnt, e >> 12, idx, 1)); set = 1; if (dbg_on && y == 96 && x == 128) fprintf(stderr, "[render] eng %d bg%d e=%04X idx=%d pal=%d col=%06X extpal=%p\n", eng, n, e, idx, e >> 12, col, (const void *)extpal_ptr(eng, 0, 3 * 0x2000 + (e >> 12) * 0x200 + idx * 2)); }
        }
        if (set && ((g_wm[x] >> n) & 1) && (!line[x].set || prio <= line[x].prio)) put(&line[x], col, prio, n);
    }
}

/* One line of sprites: at most one sprite pixel per column (higher priority wins, then the lower OAM index), as on the hardware.
   Mode 1 sprites are semi-transparent; mode 2 sprites are not drawn: their shape is the OBJ window. */
typedef struct { uint32_t col; uint8_t set, prio, semi; } ObjPx;
static void obj_line(ObjPx *ol, uint8_t *objwin, int y, int eng, uint32_t dispcnt) {
    static const int sw[4][4] = { {8,16,32,64}, {16,32,32,64}, {8,8,16,32}, {0,0,0,0} }, sh[4][4] = { {8,16,32,64}, {8,8,16,32}, {16,32,32,64}, {0,0,0,0} };
    const uint8_t *oam = g_oam + (eng ? 0x400 : 0);
    uint32_t vbase = eng ? 0x06600000u : 0x06400000u;
    int map1d = (dispcnt >> 4) & 1; int bshift = eng ? ((dispcnt >> 20) & 3) : ((dispcnt >> 20) & 3);
    for (int pr = 3; pr >= 0; pr--) for (int i = 127; i >= 0; i--) {
        uint16_t a0 = rd16(oam + i * 8), a1 = rd16(oam + i * 8 + 2), a2 = rd16(oam + i * 8 + 4);
        int rs = (a0 >> 8) & 1, dis = (a0 >> 9) & 1, shape = (a0 >> 14) & 3, size = (a1 >> 14) & 3, omode = (a0 >> 10) & 3;
        if (!rs && dis) continue;
        if (((a2 >> 10) & 3) != pr) continue;
        if (omode == 3) continue;                              /* bitmap objects not supported */
        int w = sw[shape][size], h = sh[shape][size]; if (!w) continue;
        int ox = a1 & 0x1FF; if (ox >= 256) ox -= 512;
        int oy = a0 & 0xFF; int dw = w, dh = h; if (rs && (a0 & 0x200)) { dw *= 2; dh *= 2; }
        int ry = (y - oy) & 0xFF; if (ry >= dh) continue;
        int bpp8 = (a0 >> 13) & 1, tile = a2 & 0x3FF, pal = (a2 >> 12) & 15, prio = (a2 >> 10) & 3;
        int16_t pa = 0x100, pb = 0, pc = 0, pd = 0x100;
        if (rs) { int g = (a1 >> 9) & 31; const uint8_t *p = oam + g * 32; pa = (int16_t)rd16(p + 6); pb = (int16_t)rd16(p + 14); pc = (int16_t)rd16(p + 22); pd = (int16_t)rd16(p + 30); }
        for (int dx = 0; dx < dw; dx++) {
            int sx = ox + dx; if (sx < 0 || sx >= 256) continue;
            int tx, ty;
            if (rs) { int cx = dx - dw / 2, cy = ry - dh / 2; tx = ((pa * cx + pb * cy) >> 8) + w / 2; ty = ((pc * cx + pd * cy) >> 8) + h / 2; if (tx < 0 || ty < 0 || tx >= w || ty >= h) continue; }
            else { tx = dx; ty = ry; if (a1 & 0x1000) tx = w - 1 - tx; if (a1 & 0x2000) ty = h - 1 - ty; }
            int tcol = tx / 8, trow = ty / 8, fx = tx & 7, fy = ty & 7;
            int tn = map1d ? tile * (1 << bshift) + trow * (w / 8) * (bpp8 ? 2 : 1) + tcol * (bpp8 ? 2 : 1) : tile + trow * 32 * (bpp8 ? 1 : 1) + tcol * (bpp8 ? 2 : 1);
            uint32_t ta = (vbase - 0x06000000u) + (uint32_t)tn * 32 + (bpp8 ? fy * 8 + fx : fy * 4 + fx / 2);
            int idx = bpp8 ? g_vram[ta] : ((fx & 1) ? g_vram[ta] >> 4 : g_vram[ta] & 15);
            if (!idx) continue;
            if (omode == 2) { objwin[sx] = 1; continue; }
            uint16_t c16;
            if (bpp8 && ((dispcnt >> 31) & 1)) { const uint8_t *ep = extpal_ptr(eng, 1, (uint32_t)pal * 0x200 + (uint32_t)idx * 2); c16 = ep ? rd16(ep) : rd16(g_pal + (eng ? 0x600 : 0x200) + idx * 2); }
            else { if (!bpp8) idx += pal * 16; c16 = rd16(g_pal + (eng ? 0x600 : 0x200) + idx * 2); }
            ol[sx].col = rgb(c16); ol[sx].set = 1; ol[sx].prio = (uint8_t)prio; ol[sx].semi = omode == 1;
        }
    }
}

static uint8_t m3d[256 * 192], m3d_nt[256 * 192];              /* engine A: 1 where the visible pixel is the 3D layer (for the hi-res composition); 2 = the 3D layer blended with its own alpha over the pixel in below[] */
static uint32_t below3d[256 * 192], below3d_nt[256 * 192], *below_out;
static uint32_t master_bright(uint32_t c, uint32_t mb) {       /* master brightness (screen fades) */
    uint32_t mf = mb & 31, md = (mb >> 14) & 3, o = 0; if (mf > 16) mf = 16;
    if (!mf || (md != 1 && md != 2)) return c;
    for (int sh = 0; sh < 24; sh += 8) { uint32_t v = (c >> sh) & 255; if (md == 1) v += (255 - v) * mf / 16; else v -= v * mf / 16; o |= v << sh; }
    return o;
}
static uint32_t blend16(uint32_t c, uint32_t c2, uint32_t eva, uint32_t evb) {
    uint32_t o = 0; for (int sh = 0; sh < 24; sh += 8) { uint32_t v = (((c >> sh) & 255) * eva + ((c2 >> sh) & 255) * evb) / 16; if (v > 255) v = 255; o |= v << sh; }
    return o;
}
static uint32_t blend3d(uint32_t c, uint32_t c2, uint32_t a) { /* a 3D pixel over the layer below, by the 3D pixel's alpha (0-31) */
    if (a >= 31) return c;
    uint32_t o = 0; for (int sh = 0; sh < 24; sh += 8) o |= ((((c >> sh) & 255) * (a + 1) + ((c2 >> sh) & 255) * (31 - a)) >> 5) << sh;
    return o;
}
/* The window mask of one line: which layers (bits 0-3 BG, 4 OBJ) and whether colour effects (bit 5) are on at each column. */
static void win_line(const uint8_t *objwin, int y, uint32_t regb, uint32_t dispcnt) {
    if (!(dispcnt & 0xE000)) { memset(g_wm, 0x3F, 256); return; }
    memset(g_wm, g_io[regb + 0x4A], 256);
    if (dispcnt & 0x8000) for (int x = 0; x < 256; x++) if (objwin[x]) g_wm[x] = g_io[regb + 0x4B];
    for (int w = 1; w >= 0; w--) {
        if (!((dispcnt >> (13 + w)) & 1)) continue;
        int x1 = g_io[regb + 0x41 + 2 * w], x2 = g_io[regb + 0x40 + 2 * w], y1 = g_io[regb + 0x45 + 2 * w], y2 = g_io[regb + 0x44 + 2 * w];
        if (!(y1 <= y2 ? (y >= y1 && y < y2) : (y >= y1 || y < y2))) continue;
        for (int x = 0; x < 256; x++) if (x1 <= x2 ? (x >= x1 && x < x2) : (x >= x1 || x < x2)) g_wm[x] = g_io[regb + 0x48 + w];
    }
}
static void render_lines(uint32_t *fb, int eng, int y_from, int y_to) {
    uint32_t regb = eng ? 0x1000 : 0;
    uint32_t dispcnt = rd32l(g_io + regb);
    int mode = (dispcnt >> 16) & 3;
    uint32_t bld = rd16(g_io + regb + 0x50), eva = rd16(g_io + regb + 0x52), bly = rd16(g_io + regb + 0x54) & 31, bmode = (bld >> 6) & 3;
    uint32_t evb = (eva >> 8) & 31; eva &= 31; if (eva > 16) eva = 16; if (evb > 16) evb = 16; if (bly > 16) bly = 16;
    uint32_t mb = rd16(g_io + regb + 0x6C);
    for (int y = y_from; y < y_to; y++) {
        Px line[256]; memset(line, 0, sizeof line);
        ObjPx ol[256]; uint8_t objwin[256]; memset(ol, 0, sizeof ol); memset(objwin, 0, sizeof objwin);
        uint32_t back = rgb(rd16(g_pal + (eng ? 0x400 : 0)));
        int obj_on = mode == 1 && ((dispcnt >> 12) & 1);
        if (obj_on) obj_line(ol, objwin, y, eng, dispcnt);
        win_line(objwin, y, regb, dispcnt);
        if (mode == 1) {
            for (int pri = 3; pri >= 0; pri--) {               /* bottom to top: per priority the BGs 3..0, then the sprites of that priority */
                for (int n = 3; n >= 0; n--) {
                    if (!((dispcnt >> (8 + n)) & 1)) continue;
                    if (!((layer_mask >> n) & 1)) continue;
                    uint16_t cnt = rd16(g_io + regb + 8 + 2 * n);
                    if ((cnt & 3) != pri) continue;
                    int bgmode = dispcnt & 7;
                    if (n == 0 && !eng && (dispcnt & 8)) { draw_3d(line, y, cnt & 3); continue; }       /* 3D layer */
                    int ext = (bgmode == 3 && n == 3) || (bgmode >= 4 && n == 2) || (bgmode == 5 && n == 3) || (bgmode == 1 && n == 2) || (bgmode == 2 && (n == 2 || n == 3)) || (bgmode == 6 && n == 2);
                    if (bgmode == 3 && n == 3 || bgmode == 4 && n == 3 && 0) draw_ext_bg(line, y, eng, n, cnt, dispcnt);
                    else if (ext && (bgmode == 5)) draw_ext_bg(line, y, eng, n, cnt, dispcnt);
                    else draw_text_bg(line, y, eng, n, cnt, dispcnt);
                }
                if (obj_on && ((layer_mask >> 4) & 1)) for (int x = 0; x < 256; x++)
                    if (ol[x].set && ol[x].prio == pri && (g_wm[x] & 0x10)) { put(&line[x], ol[x].col, pri, 4); if (ol[x].semi) line[x].kind = 2; }
            }
        }
        for (int x = 0; x < 256; x++) {
            Px *p = &line[x];
            uint32_t c = (mode == 0) ? 0xFFFFFF : (p->set ? p->col : back); int m3 = 0;
            if (mode != 0) {
                /* colour effects, in the order the hardware decides them: a semi-transparent sprite and a 3D pixel blend with a
                   second-target pixel below them whatever the effect mode is; otherwise the effect selected in BLDCNT */
                int l1 = p->set ? p->layer : 5, l2 = p->set ? p->layer2 : -1; uint32_t c2 = p->set ? (p->layer2 == 5 ? back : p->col2) : 0;
                int t2 = l2 >= 0 && ((bld >> (8 + l2)) & 1);
                if (p->set && p->kind == 2 && t2) c = blend16(c, c2, eva, evb);
                else if (p->set && p->kind == 1 && t2) { c = blend3d(c, c2, p->a3d); m3 = 2; }
                else {
                    if (p->set && p->kind == 1) m3 = 1;
                    if (bmode && ((bld >> l1) & 1) && (g_wm[x] & 0x20)) {
                        if (bmode == 1) { if (t2) c = blend16(c, c2, eva, evb); }
                        else { uint32_t o = 0; for (int sh = 0; sh < 24; sh += 8) { uint32_t v = (c >> sh) & 255; v = bmode == 2 ? v + (255 - v) * bly / 16 : v - v * bly / 16; o |= v << sh; } c = o; }
                    }
                }
                if (!eng && m3 == 2) below_out[y * 256 + x] = c2;
            }
            fb[y * 256 + x] = master_bright(c, mb);
            if (!eng) m3d_out[y * 256 + x] = (uint8_t)((dispcnt & 8) && (layer_mask & 1) ? m3 : 0);
        }
    }
}

static void render_engine(uint32_t *fb, int eng) { render_lines(fb, eng, 0, 192); }
/* Both screens, composed in bands of lines on the worker threads (every line is independent). The compositor is a
   constant cost of every frame (about 4 ms on one core); HD text keeps the single-threaded path (its letter bookkeeping
   is per frame, not per line). */
#define RB_BANDS 4
typedef struct { uint32_t *fb[2]; } RenderJob;
static void render_band(int i, void *arg) { RenderJob *j = arg; int eng = i / RB_BANDS, b = i % RB_BANDS; render_lines(j->fb[eng], eng, 192 * b / RB_BANDS, 192 * (b + 1) / RB_BANDS); }
static void render_both(uint32_t *a, uint32_t *b) {
    static int warm;
    if (rt_hd_text || dbg_on || !warm || rt_par_threads() == 0) { warm = 1; render_engine(a, 0); render_engine(b, 1); return; }
    RenderJob j = { { a, b } }; rt_par_run(render_band, &j, 2 * RB_BANDS);
}

/* Renders both engines into XRGB8888 buffers of 256x192; top/bottom follow POWCNT1. */
void rt_render_screens(uint32_t *top, uint32_t *bottom) {
    rt_video_state(&g_io, &g_pal, &g_vram, &g_oam); g_banks = rt_vram_banks();
    if (!env_ready) { env_ready = 1; dbg_on = getenv("DBZ_DBG") != NULL; { const char *e = getenv("DBZ_TILEDBG"); if (e) sscanf(e, "%d,%d", &tile_dn, &tile_dy); } if (getenv("DBZ_LAYERS")) layer_mask = (uint32_t)strtoul(getenv("DBZ_LAYERS"), 0, 16); }
    static uint32_t a[256 * 192], b[256 * 192], a_nt[256 * 192], b_nt[256 * 192];
    rt_text_begin_frame(); text_canvas[0] = text_canvas[1] = -1;
    skip_text = 0; m3d_out = m3d; below_out = below3d; render_both(a, b);
    uint32_t powcnt = rd16(g_io + 0x304);
    if (getenv("DBZ_REGS")) { fprintf(stderr, "[regs] powcnt %04X\n", powcnt); for (int e = 0; e < 2; e++) { uint32_t rb = e ? 0x1000 : 0; fprintf(stderr, "[regs] eng %c dispcnt %08X bgcnt %04X %04X %04X %04X\n", 'A' + e, rd32l(g_io + rb), rd16(g_io + rb + 8), rd16(g_io + rb + 10), rd16(g_io + rb + 12), rd16(g_io + rb + 14)); } }
    memcpy(top, (powcnt & 0x8000) ? a : b, sizeof a); memcpy(bottom, (powcnt & 0x8000) ? b : a, sizeof a);
    /* Enhanced mode: the screens that have something at hi-res again at hs times the size. Engine A's 3D layer comes from gx_hi (corrected by the ratio of the composed colour to the
       DS-resolution 3D colour, which keeps fades and blends); HD text: the pictures without the letters are the base and the letters are drawn on top from a TrueType font. */
    int hd_eng[2] = { rt_hd_text && text_canvas[0] >= 0, rt_hd_text && text_canvas[1] >= 0 };
    int has3d = gx_scale > 1 && gx_hi, hs = has3d ? gx_scale : (hd_eng[0] || hd_eng[1]) ? 4 : 1;
    rt_hires_has[0] = rt_hires_has[1] = 0; rt_hires_scale = hs;
    if (hs > 1) {
        if (hd_eng[0] || hd_eng[1]) { skip_text = 1; m3d_out = m3d_nt; below_out = below3d_nt; render_engine(a_nt, 0); render_engine(b_nt, 1); skip_text = 0; }
        static uint32_t *hb[2]; static int hb_n;
        int W = 256 * hs;
        if (hb_n != hs) { free(hb[0]); free(hb[1]); hb[0] = malloc(4 * (size_t)W * 192 * hs); hb[1] = malloc(4 * (size_t)W * 192 * hs); hb_n = hs; }
        for (int e = 0; e < 2; e++) {
            int scr = (powcnt & 0x8000) ? e : 1 - e, use3d = e == 0 && has3d, usetext = hd_eng[e];
            if (!use3d && !usetext) continue;
            const uint32_t *L = e ? (usetext ? b_nt : b) : (usetext ? a_nt : a); const uint8_t *m = (e == 0 && usetext) ? m3d_nt : m3d;
            const uint32_t *bel = (e == 0 && usetext) ? below3d_nt : below3d; uint32_t mbr = rd16(g_io + 0x6C);
            uint32_t *out = hb[scr];
            for (int y = 0; y < 192; y++) for (int x = 0; x < 256; x++) {
                uint32_t Lc = L[y * 256 + x], C3 = gx_frame[y * 256 + x] & 0xFFFFFF; int is3 = use3d && m[y * 256 + x];
                for (int sy = 0; sy < hs; sy++) for (int sx = 0; sx < hs; sx++) {
                    uint32_t o = Lc, H = is3 ? gx_hi[(y * hs + sy) * W + x * hs + sx] : 0;
                    if (is3 == 2) o = master_bright((H >> 24) ? blend3d(H & 0xFFFFFF, bel[y * 256 + x], H >> 27) : bel[y * 256 + x], mbr);   /* blended 3D: redo the blend per hi-res pixel */
                    else if (is3 && (H >> 24)) {
                        if (Lc == C3) o = H & 0xFFFFFF;
                        else { o = 0; for (int sh = 0; sh < 24; sh += 8) { int h = (H >> sh) & 255, c3 = (C3 >> sh) & 255, l = (Lc >> sh) & 255; int v = c3 > 8 ? h * l / c3 : h + (l - c3); if (v < 0) v = 0; if (v > 255) v = 255; o |= (uint32_t)v << sh; } }
                    }
                    out[(y * hs + sy) * W + x * hs + sx] = o;
                }
            }
            if (usetext) { uint32_t regb = e ? 0x1000 : 0; rt_text_draw(text_canvas[e], out, hs, e ? b : a, e ? b_nt : a_nt, rd16(g_io + regb + 0x14) & 0x1FF, rd16(g_io + regb + 0x16) & 0x1FF); }
            rt_hires_buf[scr] = out; rt_hires_has[scr] = 1;
        }
    }
}

/* test harness: DBZ_RENDERFROM renders every frame like the window does (the HD text bookkeeping runs once per rendered frame) */
void rt_render_discard(void) { static uint32_t top[256 * 192], bot[256 * 192]; rt_render_screens(top, bot); }
void rt_dump_screens(const char *prefix) {
    static uint32_t top[256 * 192], bot[256 * 192];
    rt_render_screens(top, bot);
    char name[600];
    for (int s = 0; s < 2; s++) {
        snprintf(name, sizeof name, "%s_%s.ppm", prefix, s ? "bottom" : "top");
        FILE *f = fopen(name, "wb"); if (!f) continue;
        fprintf(f, "P6\n256 192\n255\n");
        const uint32_t *src = s ? bot : top;
        for (int i = 0; i < 256 * 192; i++) { fputc((src[i] >> 16) & 255, f); fputc((src[i] >> 8) & 255, f); fputc(src[i] & 255, f); }
        fclose(f);
    }
    for (int sc = 0; sc < 2; sc++) if (rt_hires_has[sc]) {            /* Enhanced mode / HD text: also the hi-res picture of that screen */
        int W = 256 * rt_hires_scale, H = 192 * rt_hires_scale; snprintf(name, sizeof name, "%s_hires_%s.ppm", prefix, sc ? "bottom" : "top"); FILE *f = fopen(name, "wb");
        if (f) { fprintf(f, "P6\n%d %d\n255\n", W, H); for (int i = 0; i < W * H; i++) { uint32_t v = rt_hires_buf[sc][i]; fputc((v >> 16) & 255, f); fputc((v >> 8) & 255, f); fputc(v & 255, f); } fclose(f); }
    }
}
