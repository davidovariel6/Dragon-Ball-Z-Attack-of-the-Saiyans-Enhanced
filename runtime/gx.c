/* Nintendo DS 3D engine: GXFIFO command processor (matrix stacks, vertex transform, lighting), polygon clipper and a perspective-correct
   software rasterizer with textures. Commands run immediately (the FIFO is always "empty"); the frame is rendered on SWAP_BUFFERS. MIT licensed. */
#include "machine.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

void rt_video_state(const uint8_t **io, const uint8_t **p, const uint8_t **v, const uint8_t **o);
const uint8_t *rt_vram_banks(void);

/* ---------------------------------------------------------------- state ---- */
typedef struct { double m[16]; } Mat;               /* OpenGL layout: m[col*4 + row] */
typedef struct { double x, y, z, w, r, g, b, s, t; } Vtx;
typedef struct {
    int n; Vtx v[4];
    uint32_t attr, texparam, pltt;
    int texon;
} Poly;

static Mat mproj, mpos, mvec, mtex, spos[32], svec[32], sproj_s, stex_s;
static int mode_, sp_pos;
static Mat clipm; static int clip_dirty = 1;
static uint32_t cmd_pending[4]; static int cmd_n, cmd_i;   /* packed GXFIFO command word being executed */
static uint32_t params[32]; static int nparams;
static int cur_cmd;
static double vx, vy, vz;                                  /* last vertex (for XY/XZ/YZ/DIFF) */
static double cr = 1, cg = 1, cb = 1, tex_s, tex_t;
static uint32_t cur_attr, cur_texparam, cur_pltt;
static int begin_type = -1, vcount; static Vtx strip[4], qs[4]; static int qs_n;
static uint32_t dif_amb, spe_emi; static double light_dir[4][3]; static uint32_t light_col[4];
static uint32_t vp_x1, vp_y1, vp_x2 = 255, vp_y2 = 191;
static int swap_pending;
static uint32_t gxstat_irq, gxstat_err;
#define MAXPOLY 4096
static Poly polys[MAXPOLY]; static int npoly;
uint32_t gx_frame[256 * 192];                              /* last completed frame: 0xAARRGGBB, A = 0 where nothing was drawn */
static float zbuf[256 * 192];
int gx_frames;

static const uint8_t *g_io, *g_pal, *g_vram, *g_oam;

static void ident(Mat *a) { memset(a, 0, sizeof *a); a->m[0] = a->m[5] = a->m[10] = a->m[15] = 1; }
static Mat mul(const Mat *a, const Mat *b) {            /* a * b (column-vector convention) */
    Mat r;
    for (int c = 0; c < 4; c++) for (int rw = 0; rw < 4; rw++) { double s = 0; for (int k = 0; k < 4; k++) s += a->m[k * 4 + rw] * b->m[c * 4 + k]; r.m[c * 4 + rw] = s; }
    return r;
}
static double fx(uint32_t v) { return (int32_t)v / 4096.0; }

void gx_reset(void) {
    ident(&mproj); ident(&mpos); ident(&mvec); ident(&mtex);
    for (int i = 0; i < 32; i++) { ident(&spos[i]); ident(&svec[i]); }
    ident(&sproj_s); ident(&stex_s);
    cur_texparam = 0; rt_video_state(&g_io, &g_pal, &g_vram, &g_oam); g_vram = rt_vram_banks();
}

static Mat *cur_mat(void) { return mode_ == 0 ? &mproj : mode_ == 3 ? &mtex : &mpos; }
static void apply(const Mat *a) {                        /* current = current * a */
    Mat *c = cur_mat(); *c = mul(c, a); if (mode_ == 2) mvec = mul(&mvec, a);
    clip_dirty = 1;
}
static void load(const Mat *a) { *cur_mat() = *a; if (mode_ == 2) mvec = *a; clip_dirty = 1; }

/* ---------------------------------------------------------------- vertices ---- */
static void light_vertex(double nx, double ny, double nz) {
    double dr = (dif_amb & 31) / 31.0, dg = ((dif_amb >> 5) & 31) / 31.0, db = ((dif_amb >> 10) & 31) / 31.0;
    double ar = ((dif_amb >> 16) & 31) / 31.0, ag = ((dif_amb >> 21) & 31) / 31.0, ab = ((dif_amb >> 26) & 31) / 31.0;
    double er = ((spe_emi >> 16) & 31) / 31.0, eg = ((spe_emi >> 21) & 31) / 31.0, eb = ((spe_emi >> 26) & 31) / 31.0;
    double tx = mvec.m[0] * nx + mvec.m[4] * ny + mvec.m[8] * nz, ty = mvec.m[1] * nx + mvec.m[5] * ny + mvec.m[9] * nz, tz = mvec.m[2] * nx + mvec.m[6] * ny + mvec.m[10] * nz;
    double r = er, g = eg, b = eb;
    for (int i = 0; i < 4; i++) {
        if (!((cur_attr >> i) & 1)) continue;
        double lr = (light_col[i] & 31) / 31.0, lg = ((light_col[i] >> 5) & 31) / 31.0, lb = ((light_col[i] >> 10) & 31) / 31.0;
        double d = -(light_dir[i][0] * tx + light_dir[i][1] * ty + light_dir[i][2] * tz); if (d < 0) d = 0; if (d > 1) d = 1;
        r += lr * (dr * d + ar); g += lg * (dg * d + ag); b += lb * (db * d + ab);
    }
    cr = r > 1 ? 1 : r; cg = g > 1 ? 1 : g; cb = b > 1 ? 1 : b;
}

static void emit_poly(const Vtx *v, int n) {
    if (npoly >= MAXPOLY) return;
    Poly *p = &polys[npoly++]; p->n = n; memcpy(p->v, v, n * sizeof(Vtx));
    p->attr = cur_attr; p->texparam = cur_texparam; p->pltt = cur_pltt; p->texon = 1;
}

static void add_vertex(void) {
    if (clip_dirty) { clipm = mul(&mproj, &mpos); clip_dirty = 0; }
    Vtx v; const double *m = clipm.m;
    v.x = m[0] * vx + m[4] * vy + m[8] * vz + m[12]; v.y = m[1] * vx + m[5] * vy + m[9] * vz + m[13];
    v.z = m[2] * vx + m[6] * vy + m[10] * vz + m[14]; v.w = m[3] * vx + m[7] * vy + m[11] * vz + m[15];
    v.r = cr; v.g = cg; v.b = cb;
    double s = tex_s, t = tex_t; int gen = cur_texparam >> 30;
    if (gen == 1) { const double *T = mtex.m; double s2 = s * T[0] + t * T[4] + T[8] * 16 + T[12] * 16, t2 = s * T[1] + t * T[5] + T[9] * 16 + T[13] * 16; s = s2; t = t2; }
    v.s = s / 16.0; v.t = t / 16.0;                      /* texel units */
    if (begin_type < 0) return;
    vcount++;
    switch (begin_type) {
    case 0: strip[(vcount - 1) % 3] = v; if (vcount % 3 == 0) emit_poly(strip, 3); break;
    case 1: strip[(vcount - 1) % 4] = v; if (vcount % 4 == 0) emit_poly(strip, 4); break;
    case 2: {
        static Vtx h[3]; h[(vcount - 1) % 3] = v; if (vcount < 3) break;
        int k = vcount - 3; Vtx a = h[k % 3], b = h[(k + 1) % 3], c = h[(k + 2) % 3], t3[3];
        if (k & 1) { t3[0] = b; t3[1] = a; } else { t3[0] = a; t3[1] = b; } t3[2] = c; emit_poly(t3, 3); break; }
    case 3:                                              /* quad strip: window of 4, emitted as (0,1,3,2), then slides by two */
        qs[qs_n++] = v;
        if (qs_n == 4) { Vtx o[4] = { qs[0], qs[1], qs[3], qs[2] }; emit_poly(o, 4); qs[0] = qs[2]; qs[1] = qs[3]; qs_n = 2; }
        break;
    }
}

/* ---------------------------------------------------------------- textures ---- */
static const uint8_t *tex_ptr(uint32_t a) {
    uint32_t slot = (a >> 17) & 3;
    for (int b = 0; b < 4; b++) { uint8_t c = g_io[0x240 + b]; if ((c & 0x87) == 0x83 && (uint32_t)((c >> 3) & 3) == slot) return g_vram + b * 0x20000 + (a & 0x1FFFF); }
    return NULL;
}
static const uint8_t *pal_ptr(uint32_t a) {
    uint32_t slot = a >> 14;
    uint8_t e = g_io[0x244], f = g_io[0x245], g = g_io[0x246];
    if ((e & 0x87) == 0x83 && slot < 4) return g_vram + 0x80000 + a;
    if ((f & 0x87) == 0x83) { uint32_t s = ((f >> 3) & 1) + ((f >> 3) & 2) * 2; if (slot == s) return g_vram + 0x90000 + (a & 0x3FFF); }
    if ((g & 0x87) == 0x83) { uint32_t s = ((g >> 3) & 1) + ((g >> 3) & 2) * 2; if (slot == s) return g_vram + 0x94000 + (a & 0x3FFF); }
    return NULL;
}
static uint16_t pal16(uint32_t a) { const uint8_t *p = pal_ptr(a); return p ? (uint16_t)(p[0] | (p[1] << 8)) : 0; }

/* returns texel as 5-5-5 colour in *c (r bits 0-4) and alpha 0..31 */
static int texel(const Poly *p, int u, int v, uint16_t *c) {
    uint32_t tp = p->texparam; int fmt = (tp >> 26) & 7, sw = 8 << ((tp >> 20) & 7), th = 8 << ((tp >> 23) & 7);
    if (u < 0 || v < 0 || u >= sw || v >= th) return 0;
    uint32_t base = (tp & 0xFFFF) * 8, idx = (uint32_t)(v * sw + u); const uint8_t *t;
    switch (fmt) {
    case 1: { if (!(t = tex_ptr(base + idx))) return 0; int i = *t & 31, a = *t >> 5; *c = pal16(p->pltt * 16 + i * 2); return (a * 4 + a / 2); }
    case 2: { if (!(t = tex_ptr(base + idx / 4))) return 0; int i = (*t >> ((idx & 3) * 2)) & 3; *c = pal16(p->pltt * 8 + i * 2); return (i == 0 && (tp >> 29 & 1)) ? 0 : 31; }
    case 3: { if (!(t = tex_ptr(base + idx / 2))) return 0; int i = (idx & 1) ? *t >> 4 : *t & 15; *c = pal16(p->pltt * 16 + i * 2); return (i == 0 && (tp >> 29 & 1)) ? 0 : 31; }
    case 4: { if (!(t = tex_ptr(base + idx))) return 0; int i = *t; *c = pal16(p->pltt * 16 + i * 2); return (i == 0 && (tp >> 29 & 1)) ? 0 : 31; }
    case 5: {
        uint32_t blk = (uint32_t)((v / 4) * (sw / 4) + u / 4);
        if (!(t = tex_ptr(base + blk * 4 + (v & 3)))) return 0;
        int i = (*t >> ((u & 3) * 2)) & 3;
        uint32_t ia = 0x20000 + ((base & 0x1FFFF) >> 1) + blk * 2; const uint8_t *ip = tex_ptr(ia); if (!ip) return 0;
        uint16_t info = (uint16_t)(ip[0] | (ip[1] << 8)); uint32_t pb = p->pltt * 16 + (info & 0x3FFF) * 4; int md = info >> 14;
        uint16_t c0 = pal16(pb), c1 = pal16(pb + 2), c2 = pal16(pb + 4), c3 = pal16(pb + 6), r;
        #define MIX(a, b, wa, wb, sh) (uint16_t)(((((a) & 31) * (wa) + ((b) & 31) * (wb)) >> (sh)) | (((((a) >> 5 & 31) * (wa) + ((b) >> 5 & 31) * (wb)) >> (sh)) << 5) | (((((a) >> 10 & 31) * (wa) + ((b) >> 10 & 31) * (wb)) >> (sh)) << 10))
        switch (i) {
        case 0: r = c0; break; case 1: r = c1; break;
        case 2: r = md == 0 ? c2 : md == 1 ? MIX(c0, c1, 1, 1, 1) : md == 2 ? c2 : MIX(c0, c1, 5, 3, 3); break;
        default: if (md < 2) { *c = 0; return 0; } r = md == 2 ? c3 : MIX(c0, c1, 3, 5, 3); break;
        }
        *c = r; return 31; }
    case 6: { if (!(t = tex_ptr(base + idx))) return 0; int i = *t & 7, a = *t >> 3; *c = pal16(p->pltt * 16 + i * 2); return a; }
    case 7: { if (!(t = tex_ptr(base + idx * 2))) return 0; uint16_t d = (uint16_t)(t[0] | (t[1] << 8)); *c = d & 0x7FFF; return (d >> 15) ? 31 : 0; }
    }
    return 0;
}

/* ---------------------------------------------------------------- rasterizer ---- */
typedef struct { double x, y, z, iw, r, g, b, s, t; } SV;      /* screen vertex, attributes pre-divided by w */

static void raster_tri(const Poly *p, const SV *a, const SV *b, const SV *c, int front, int tex_on, int blend_on) {
    double area = (b->x - a->x) * (c->y - a->y) - (b->y - a->y) * (c->x - a->x);
    if (fabs(area) < 1e-9) return;
    int minx = (int)floor(fmin(a->x, fmin(b->x, c->x))), maxx = (int)ceil(fmax(a->x, fmax(b->x, c->x)));
    int miny = (int)floor(fmin(a->y, fmin(b->y, c->y))), maxy = (int)ceil(fmax(a->y, fmax(b->y, c->y)));
    if (minx < 0) minx = 0; if (miny < 0) miny = 0; if (maxx > 255) maxx = 255; if (maxy > 191) maxy = 191;
    int alpha_p = (p->attr >> 16) & 31, mode = (p->attr >> 4) & 3, depth_eq = (p->attr >> 14) & 1, wire = alpha_p == 0;
    if (wire) alpha_p = 31;
    int use_tex = tex_on && ((p->texparam >> 26) & 7) != 0;
    int sw = 8 << ((p->texparam >> 20) & 7), th = 8 << ((p->texparam >> 23) & 7);
    int rs = (p->texparam >> 16) & 1, rt = (p->texparam >> 17) & 1, fs = (p->texparam >> 18) & 1, ft = (p->texparam >> 19) & 1;
    (void)front;
    for (int y = miny; y <= maxy; y++) for (int x = minx; x <= maxx; x++) {
        double px = x + 0.5, py = y + 0.5;
        double w0 = ((b->x - px) * (c->y - py) - (b->y - py) * (c->x - px)) / area;
        double w1 = ((c->x - px) * (a->y - py) - (c->y - py) * (a->x - px)) / area;
        double w2 = 1.0 - w0 - w1;
        if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) continue;
        double z = w0 * a->z + w1 * b->z + w2 * c->z;
        double d = (z + 1.0) * 0.5; if (d < 0 || d > 1) continue;
        int o = y * 256 + x;
        if (depth_eq) { if (fabs(d - zbuf[o]) > 0.0002) continue; } else if (!(d < zbuf[o])) continue;
        double iw = w0 * a->iw + w1 * b->iw + w2 * c->iw; if (iw <= 0) continue;
        double r = (w0 * a->r + w1 * b->r + w2 * c->r) / iw, g = (w0 * a->g + w1 * b->g + w2 * c->g) / iw, bl = (w0 * a->b + w1 * b->b + w2 * c->b) / iw;
        int ta = 31;
        if (use_tex) {
            double s = (w0 * a->s + w1 * b->s + w2 * c->s) / iw, t = (w0 * a->t + w1 * b->t + w2 * c->t) / iw;
            int u = (int)floor(s), v = (int)floor(t);
            if (rs) { int k = u >= 0 ? u / sw : -((-u + sw - 1) / sw); int um = u - k * sw; u = (fs && (k & 1)) ? sw - 1 - um : um; } else { if (u < 0) u = 0; if (u >= sw) u = sw - 1; }
            if (rt) { int k = v >= 0 ? v / th : -((-v + th - 1) / th); int vm = v - k * th; v = (ft && (k & 1)) ? th - 1 - vm : vm; } else { if (v < 0) v = 0; if (v >= th) v = th - 1; }
            uint16_t tc; ta = texel(p, u, v, &tc);
            double tr = (tc & 31) / 31.0, tg = ((tc >> 5) & 31) / 31.0, tb = ((tc >> 10) & 31) / 31.0;
            if (mode == 1) { double k = ta / 31.0; r = tr * k + r * (1 - k); g = tg * k + g * (1 - k); bl = tb * k + bl * (1 - k); ta = 31; }
            else { r *= tr; g *= tg; bl *= tb; }
        }
        int pa = ta * alpha_p / 31; if (pa <= 0) continue;
        if (r < 0) r = 0; if (r > 1) r = 1; if (g < 0) g = 0; if (g > 1) g = 1; if (bl < 0) bl = 0; if (bl > 1) bl = 1;
        uint32_t R = (uint32_t)(r * 255), G = (uint32_t)(g * 255), B = (uint32_t)(bl * 255);
        uint32_t old = gx_frame[o];
        if (pa < 31 && blend_on && (old >> 24)) {
            uint32_t oa = (old >> 24) ? 1 : 0; (void)oa;
            R = (R * pa + ((old >> 16) & 255) * (31 - pa)) / 31; G = (G * pa + ((old >> 8) & 255) * (31 - pa)) / 31; B = (B * pa + (old & 255) * (31 - pa)) / 31;
        }
        gx_frame[o] = 0xFF000000u | (R << 16) | (G << 8) | B;
        if (pa >= 31 || ((p->attr >> 11) & 1)) zbuf[o] = (float)d;
    }
}

typedef struct { Vtx v[10]; int n; } Clip;
static void clip_plane(Clip *c, int axis_z, int sign) {          /* keep points with w + sign*z >= 0 (z plane) or w > eps (axis_z == 2) */
    Clip o; o.n = 0;
    for (int i = 0; i < c->n; i++) {
        const Vtx *a = &c->v[i], *b = &c->v[(i + 1) % c->n];
        double da = axis_z == 2 ? a->w - 1e-4 : a->w + sign * a->z, db = axis_z == 2 ? b->w - 1e-4 : b->w + sign * b->z;
        if (da >= 0) o.v[o.n++] = *a;
        if ((da >= 0) != (db >= 0) && o.n < 10) {
            double t = da / (da - db); Vtx n; const double *pa = &a->x, *pb = &b->x; double *pn = &n.x;
            for (int k = 0; k < 9; k++) pn[k] = pa[k] + (pb[k] - pa[k]) * t;
            o.v[o.n++] = n;
        }
    }
    *c = o;
}

static void render_frame(void) {
    uint32_t cc = *(uint32_t *)(g_io + 0x350), cd = *(uint16_t *)(g_io + 0x354) & 0x7FFF;
    uint32_t ccol = cc & 0x7FFF, calpha = (cc >> 16) & 31;
    uint32_t bg = calpha ? (0xFF000000u | (((ccol & 31) * 255 / 31) << 16) | ((((ccol >> 5) & 31) * 255 / 31) << 8) | (((ccol >> 10) & 31) * 255 / 31)) : 0;
    for (int i = 0; i < 256 * 192; i++) { gx_frame[i] = bg; zbuf[i] = cd / 32767.0f; }
    uint32_t d3 = *(uint32_t *)(g_io + 0x60); int tex_on = d3 & 1, blend_on = (d3 >> 3) & 1;
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < npoly; i++) {
        Poly *p = &polys[i]; int alpha = (p->attr >> 16) & 31, trans = alpha > 0 && alpha < 31;
        if (trans != pass) continue;
        Clip c; c.n = p->n; memcpy(c.v, p->v, p->n * sizeof(Vtx));
        clip_plane(&c, 2, 0); if (c.n < 3) continue;
        clip_plane(&c, 0, 1); if (c.n < 3) continue;
        clip_plane(&c, 0, -1); if (c.n < 3) continue;
        SV s[10];
        for (int k = 0; k < c.n; k++) {
            const Vtx *v = &c.v[k]; double iw = 1.0 / v->w;
            double xn = v->x * iw, yn = v->y * iw;
            s[k].x = vp_x1 + (xn + 1) * 0.5 * (double)(vp_x2 - vp_x1 + 1);
            s[k].y = 191.0 - (vp_y1 + (yn + 1) * 0.5 * (double)(vp_y2 - vp_y1 + 1));
            s[k].z = v->z * iw; s[k].iw = iw; s[k].r = v->r * iw; s[k].g = v->g * iw; s[k].b = v->b * iw; s[k].s = v->s * iw; s[k].t = v->t * iw;
        }
        double area = 0; for (int k = 0; k < c.n; k++) { const SV *a = &s[k], *b = &s[(k + 1) % c.n]; area += a->x * b->y - b->x * a->y; }
        int front = area < 0;                                    /* y is flipped: CCW in NDC is negative here */
        if (front ? !((p->attr >> 7) & 1) : !((p->attr >> 6) & 1)) continue;
        for (int k = 1; k + 1 < c.n; k++) raster_tri(p, &s[0], &s[k], &s[k + 1], front, tex_on, blend_on);
    }
}

/* ---------------------------------------------------------------- command processor ---- */
static const uint8_t cmd_params[256] = {
    [0x10] = 1, [0x12] = 1, [0x13] = 1, [0x14] = 1, [0x16] = 16, [0x17] = 12, [0x18] = 16, [0x19] = 12, [0x1A] = 9, [0x1B] = 3, [0x1C] = 3,
    [0x20] = 1, [0x21] = 1, [0x22] = 1, [0x23] = 2, [0x24] = 1, [0x25] = 1, [0x26] = 1, [0x27] = 1, [0x28] = 1, [0x29] = 1, [0x2A] = 1, [0x2B] = 1,
    [0x30] = 1, [0x31] = 1, [0x32] = 1, [0x33] = 1, [0x34] = 32, [0x40] = 1, [0x50] = 1, [0x60] = 1, [0x70] = 3, [0x71] = 2, [0x72] = 1 };
static int valid_cmd(int c) { return c == 0 || c == 0x11 || c == 0x15 || c == 0x41 || cmd_params[c]; }
static int sext(uint32_t v, int bits) { return (int32_t)(v << (32 - bits)) >> (32 - bits); }
uint32_t gx_cmd_count[256];

static void exec(int c, const uint32_t *p) {
    gx_cmd_count[c]++;
    switch (c) {
    case 0x10: mode_ = p[0] & 3; break;
    case 0x11: if (mode_ == 0) sproj_s = mproj; else if (mode_ == 3) stex_s = mtex; else { if (sp_pos < 31) { spos[sp_pos] = mpos; svec[sp_pos] = mvec; } else gxstat_err = 1; sp_pos++; } break;
    case 0x12: { int n = sext(p[0], 6); if (mode_ == 0) { mproj = sproj_s; clip_dirty = 1; } else if (mode_ == 3) mtex = stex_s; else { sp_pos -= n; if (sp_pos < 0 || sp_pos > 30) { gxstat_err = 1; if (sp_pos < 0) sp_pos = 0; if (sp_pos > 30) sp_pos = 30; } mpos = spos[sp_pos]; mvec = svec[sp_pos]; clip_dirty = 1; } break; }
    case 0x13: { int i = p[0] & 31; if (mode_ == 0) sproj_s = mproj; else if (mode_ == 3) stex_s = mtex; else if (i < 31) { spos[i] = mpos; svec[i] = mvec; } break; }
    case 0x14: { int i = p[0] & 31; if (mode_ == 0) { mproj = sproj_s; } else if (mode_ == 3) mtex = stex_s; else if (i < 31) { mpos = spos[i]; mvec = svec[i]; } clip_dirty = 1; break; }
    case 0x15: { Mat i; ident(&i); load(&i); break; }
    case 0x16: { Mat a; for (int k = 0; k < 16; k++) a.m[k] = fx(p[k]); load(&a); break; }
    case 0x17: { Mat a; ident(&a); for (int col = 0; col < 4; col++) for (int r = 0; r < 3; r++) a.m[col * 4 + r] = fx(p[col * 3 + r]); load(&a); break; }
    case 0x18: { Mat a; for (int k = 0; k < 16; k++) a.m[k] = fx(p[k]); apply(&a); break; }
    case 0x19: { Mat a; ident(&a); for (int col = 0; col < 4; col++) for (int r = 0; r < 3; r++) a.m[col * 4 + r] = fx(p[col * 3 + r]); apply(&a); break; }
    case 0x1A: { Mat a; ident(&a); for (int col = 0; col < 3; col++) for (int r = 0; r < 3; r++) a.m[col * 4 + r] = fx(p[col * 3 + r]); apply(&a); break; }
    case 0x1B: { Mat a; ident(&a); a.m[0] = fx(p[0]); a.m[5] = fx(p[1]); a.m[10] = fx(p[2]); Mat *cm = cur_mat(); *cm = mul(cm, &a); clip_dirty = 1; break; }   /* vector matrix is not scaled */
    case 0x1C: { Mat a; ident(&a); a.m[12] = fx(p[0]); a.m[13] = fx(p[1]); a.m[14] = fx(p[2]); apply(&a); break; }
    case 0x20: cr = (p[0] & 31) / 31.0; cg = ((p[0] >> 5) & 31) / 31.0; cb = ((p[0] >> 10) & 31) / 31.0; break;
    case 0x21: light_vertex(sext(p[0], 10) / 512.0, sext(p[0] >> 10, 10) / 512.0, sext(p[0] >> 20, 10) / 512.0); break;
    case 0x22: tex_s = sext(p[0], 16); tex_t = sext(p[0] >> 16, 16); break;
    case 0x23: vx = sext(p[0], 16) / 4096.0; vy = sext(p[0] >> 16, 16) / 4096.0; vz = sext(p[1], 16) / 4096.0; add_vertex(); break;
    case 0x24: vx = sext(p[0], 10) / 64.0; vy = sext(p[0] >> 10, 10) / 64.0; vz = sext(p[0] >> 20, 10) / 64.0; add_vertex(); break;
    case 0x25: vx = sext(p[0], 16) / 4096.0; vy = sext(p[0] >> 16, 16) / 4096.0; add_vertex(); break;
    case 0x26: vx = sext(p[0], 16) / 4096.0; vz = sext(p[0] >> 16, 16) / 4096.0; add_vertex(); break;
    case 0x27: vy = sext(p[0], 16) / 4096.0; vz = sext(p[0] >> 16, 16) / 4096.0; add_vertex(); break;
    case 0x28: vx += sext(p[0], 10) / 4096.0; vy += sext(p[0] >> 10, 10) / 4096.0; vz += sext(p[0] >> 20, 10) / 4096.0; add_vertex(); break;
    case 0x29: cur_attr = p[0]; break;
    case 0x2A: cur_texparam = p[0]; break;
    case 0x2B: cur_pltt = p[0] & 0x1FFF; break;
    case 0x30: dif_amb = p[0]; if (p[0] & 0x8000) { cr = (p[0] & 31) / 31.0; cg = ((p[0] >> 5) & 31) / 31.0; cb = ((p[0] >> 10) & 31) / 31.0; } break;
    case 0x31: spe_emi = p[0]; break;
    case 0x32: { int i = p[0] >> 30; double x = sext(p[0], 10) / 512.0, y = sext(p[0] >> 10, 10) / 512.0, z = sext(p[0] >> 20, 10) / 512.0;
        light_dir[i][0] = mvec.m[0] * x + mvec.m[4] * y + mvec.m[8] * z; light_dir[i][1] = mvec.m[1] * x + mvec.m[5] * y + mvec.m[9] * z; light_dir[i][2] = mvec.m[2] * x + mvec.m[6] * y + mvec.m[10] * z; break; }
    case 0x33: light_col[p[0] >> 30] = p[0] & 0x7FFF; break;
    case 0x40: begin_type = p[0] & 3; vcount = 0; qs_n = 0; break;
    case 0x41: begin_type = -1; break;
    case 0x50: swap_pending = 1; break;
    case 0x60: vp_x1 = p[0] & 255; vp_y1 = (p[0] >> 8) & 255; vp_x2 = (p[0] >> 16) & 255; vp_y2 = (p[0] >> 24) & 255; break;
    case 0x70: *(uint32_t *)(g_io + 0x600) |= 1; break;       /* BOX_TEST: always visible */
    default: break;
    }
}

static void feed(int c, uint32_t v) {
    if (nparams == 0 && cmd_params[c] == 0) { exec(c, params); return; }
    params[nparams++] = v;
    if (nparams >= cmd_params[c]) { exec(c, params); nparams = 0; }
}

void gx_write_fifo(uint32_t v) {                               /* word written to GXFIFO (packed commands) or a parameter of the pending command */
    if (cmd_i < cmd_n) {                                       /* parameter of the current packed command */
        int c = (cmd_pending[cmd_i] & 0xFF);
        params[nparams++] = v;
        if (nparams >= cmd_params[c]) { exec(c, params); nparams = 0; cmd_i++; }
        while (cmd_i < cmd_n && cmd_params[cmd_pending[cmd_i] & 0xFF] == 0) { exec(cmd_pending[cmd_i] & 0xFF, params); cmd_i++; }
        return;
    }
    cmd_n = 0; cmd_i = 0;
    for (int k = 0; k < 4; k++) { int c = (v >> (8 * k)) & 0xFF; if (c == 0) continue; if (!valid_cmd(c)) continue; cmd_pending[cmd_n++] = (uint32_t)c; }
    nparams = 0;
    while (cmd_i < cmd_n && cmd_params[cmd_pending[cmd_i] & 0xFF] == 0) { exec(cmd_pending[cmd_i] & 0xFF, params); cmd_i++; }
}

void gx_write_port(uint32_t off, uint32_t v) {                 /* direct command port 0x04000440 + 4*(cmd-0x10) */
    int c = (int)((off - 0x400) >> 2);
    if (c < 0x10 || c > 0x72 || !valid_cmd(c)) return;
    if (cmd_params[c] == 0) { exec(c, params); return; }
    feed(c, v);
}

void gx_vblank(void) {                                         /* called at the start of VBlank: finish a pending SWAP_BUFFERS */
    if (swap_pending) {
        swap_pending = 0; rt_video_state(&g_io, &g_pal, &g_vram, &g_oam); g_vram = rt_vram_banks();
        render_frame();
        static int dbg = -1; if (dbg < 0) dbg = getenv("DBZ_GXDBG") != NULL;
        if (dbg && (gx_frames % 100) == 0) {
            int px = 0; for (int i = 0; i < 256 * 192; i++) if ((gx_frame[i] & 0xFFFFFF)) px++;
            fprintf(stderr, "[gx] frame %d polys %d lit px %d dispcnt %08X d3 %08X vramcnt %02X %02X %02X %02X %02X %02X %02X vp %u,%u-%u,%u\n", gx_frames, npoly, px, *(uint32_t *)g_io, *(uint32_t *)(g_io + 0x60), g_io[0x240], g_io[0x241], g_io[0x242], g_io[0x243], g_io[0x244], g_io[0x245], g_io[0x246], vp_x1, vp_y1, vp_x2, vp_y2);
            for (int i = 0; i < npoly && i < 3; i++) { Poly *q = &polys[i]; fprintf(stderr, "  poly %d n%d attr %08X tex %08X pltt %X:", i, q->n, q->attr, q->texparam, q->pltt); for (int k = 0; k < q->n; k++) fprintf(stderr, " (%.2f %.2f %.2f w%.2f | %.1f %.1f)", q->v[k].x, q->v[k].y, q->v[k].z, q->v[k].w, q->v[k].s, q->v[k].t); fprintf(stderr, "\n"); }
        }
        gx_frames++; npoly = 0; sp_pos = 0;
    }
}

uint32_t gx_read(uint32_t off) {
    if (off == 0x600) return 0x06000000u | ((uint32_t)(sp_pos & 31) << 8) | (gxstat_err << 15) | (gxstat_irq << 30) | (*(uint32_t *)(g_io + 0x600) & 1);
    if (off >= 0x640 && off < 0x680) { if (clip_dirty) { clipm = mul(&mproj, &mpos); clip_dirty = 0; } return (uint32_t)(int32_t)(clipm.m[(off - 0x640) >> 2] * 4096.0); }
    if (off >= 0x680 && off < 0x6A4) { int k = (int)((off - 0x680) >> 2); return (uint32_t)(int32_t)(mvec.m[(k / 3) * 4 + k % 3] * 4096.0); }
    return *(uint32_t *)(g_io + off);
}
void gx_write_stat(uint32_t v) { gxstat_irq = v >> 30; if (v & 0x8000) gxstat_err = 0; }
int gx_irq_mode(void) { return (int)gxstat_irq; }
