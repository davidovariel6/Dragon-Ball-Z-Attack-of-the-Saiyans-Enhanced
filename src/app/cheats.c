/* usrcheat.dat reader (same format as DeSmuME / R4 / DeadSkullzJr databases) and an Action Replay code executor for main RAM. MIT licensed. */
#include "cheats.h"
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Cheat *g_cheats; int g_ncheats;
static char ini[700], title[160];
const char *cheats_title(void) { return title; }

static uint32_t rd_u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static char *dup_clean(const char *s) {                       /* collapses whitespace and line breaks */
    char *o = malloc(strlen(s) + 1), *w = o; int sp = 0;
    for (; *s; s++) { if (*s == ' ' || *s == '\r' || *s == '\n' || *s == '\t') { sp = 1; continue; } if (sp && w != o) *w++ = ' '; sp = 0; *w++ = *s; }
    *w = 0; return o;
}
static void free_all(void) {
    for (int i = 0; i < g_ncheats; i++) { free(g_cheats[i].name); free(g_cheats[i].note); free(g_cheats[i].words); }
    free(g_cheats); g_cheats = NULL; g_ncheats = 0; title[0] = 0;
}
static Cheat *add(void) { g_cheats = realloc(g_cheats, sizeof(Cheat) * (g_ncheats + 1)); Cheat *c = &g_cheats[g_ncheats++]; memset(c, 0, sizeof *c); c->parent = -1; return c; }

static void ini_save(void) {
    if (!ini[0]) return;
    FILE *f = fopen(ini, "w"); if (!f) return;
    fprintf(f, "# Enabled cheats (written by the game's Cheats window): on = <folder>/<code name>\n");
    for (int i = 0; i < g_ncheats; i++) if (g_cheats[i].on && !g_cheats[i].folder)
        fprintf(f, "on = %s%s%s\n", g_cheats[i].parent >= 0 ? g_cheats[g_cheats[i].parent].name : "", g_cheats[i].parent >= 0 ? "/" : "", g_cheats[i].name);
    fclose(f);
}
static void ini_load(void) {
    FILE *f = fopen(ini, "r"); if (!f) return; char line[400];
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "on = ", 5)) continue; line[strcspn(line, "\r\n")] = 0;
        for (int i = 0; i < g_ncheats; i++) {
            if (g_cheats[i].folder) continue; char key[400];
            snprintf(key, sizeof key, "%s%s%s", g_cheats[i].parent >= 0 ? g_cheats[g_cheats[i].parent].name : "", g_cheats[i].parent >= 0 ? "/" : "", g_cheats[i].name);
            if (!strcmp(key, line + 5)) g_cheats[i].on = 1;
        }
    }
    fclose(f);
}

int cheats_load(const char *dat, const char *game, uint32_t crc, const char *ini_path) {
    free_all(); snprintf(ini, sizeof ini, "%s", ini_path);
    FILE *f = fopen(dat, "rb"); if (!f) return 0;
    uint8_t hd[16]; uint64_t offs[20000]; uint32_t crcs[20000]; char ids[20000][4]; int n = 0;
    fseek(f, 0, SEEK_END); long fsz = ftell(f);
    for (long p = 0x100; n < 20000; p += 16) {
        fseek(f, p, SEEK_SET); if (fread(hd, 1, 16, f) != 16) break;
        uint64_t off = rd_u32(hd + 8) | (uint64_t)rd_u32(hd + 12) << 32; if (!off) break;
        memcpy(ids[n], hd, 4); crcs[n] = rd_u32(hd + 4); offs[n] = off; n++;
    }
    int pick = -1;
    for (int i = 0; i < n; i++) if (!memcmp(ids[i], game, 4) && (pick < 0 || crcs[i] == crc)) pick = i;
    if (pick < 0 || offs[pick] >= (uint64_t)fsz) { fclose(f); return 0; }
    uint64_t end = (uint64_t)fsz; for (int i = 0; i < n; i++) if (offs[i] > offs[pick] && offs[i] < end) end = offs[i];
    size_t sz = (size_t)(end - offs[pick]); if (sz < 64 || sz > ((size_t)64 << 20)) { fclose(f); return 0; }
    uint8_t *d = malloc(sz + 8); if (!d || fseek(f, (long)offs[pick], SEEK_SET)) { free(d); fclose(f); return 0; }
    sz = fread(d, 1, sz, f); fclose(f); memset(d + sz, 0, 8);
    size_t p = 0;
/* bounded: the text must end inside the buffer, otherwise the entry is cut off at the end of the data */
#define CSTR(align) ({ const char *s = (const char *)d + p; const void *z = p < sz ? memchr(s, 0, sz - p) : NULL; if (!z) { p = sz; s = ""; } else { p += (const char *)z - s + 1; if (align) p = (p + 3) & ~(size_t)3; } s; })
    char *t = dup_clean(CSTR(1)); snprintf(title, sizeof title, "%s", t); free(t);
    if (p + 36 > sz) { free(d); return 0; }
    int items = d[p] | d[p + 1] << 8; p += 4 + 32;
    int folder = -1, left = 0;
    for (int i = 0; i < items && p + 4 <= sz && g_ncheats < CHEATS_MAX; i++) {   /* CHEATS_MAX keeps the front end's list array large enough */
        int count = d[p] | d[p + 1] << 8, flags = d[p + 2] | d[p + 3] << 8; p += 4;
        char *name = dup_clean(CSTR(0)), *note = dup_clean(CSTR(1));
        if (flags & 0x1000) {
            Cheat *c = add(); c->name = *name ? name : strdup("Codes"); if (*name) ; else free(name); c->note = note; c->folder = 1; c->one_only = (flags & 0x100) != 0;
            folder = g_ncheats - 1; left = count; if (!count) folder = -1; continue;
        }
        if (p + 4 > sz) { free(name); free(note); break; }
        size_t nw = rd_u32(d + p) & 0xFFFFFF; p += 4;
        if (nw > (sz - p) / 4) { free(name); free(note); break; }               /* more words than the file holds: stop here */
        Cheat *c = add(); c->name = *name ? name : strdup("Code"); if (!*name) free(name); c->note = note;
        c->nwords = (int)(nw & ~(size_t)1); c->words = malloc(4 * (nw + 1)); for (size_t k = 0; k < nw; k++) c->words[k] = rd_u32(d + p + 4 * k); p += 4 * nw;
        if (folder >= 0) { c->depth = 1; c->parent = folder; if (--left <= 0) folder = -1; }
    }
    free(d);
    int codes = 0; for (int i = 0; i < g_ncheats; i++) codes += !g_cheats[i].folder;
    ini_load();
    return codes;
}

void cheats_toggle(int i) {
    Cheat *c = &g_cheats[i];
    if (c->folder) { c->open = !c->open; return; }
    c->on = !c->on;
    if (c->on && c->parent >= 0 && g_cheats[c->parent].one_only)
        for (int k = 0; k < g_ncheats; k++) if (k != i && g_cheats[k].parent == c->parent) g_cheats[k].on = 0;
    ini_save();
}
int cheats_active(void) { int n = 0; for (int i = 0; i < g_ncheats; i++) n += g_cheats[i].on; return n; }

/* ---- Action Replay executor: main RAM only (0x02000000 mirrored), data codes ---- */
static int in_ram(uint32_t a) { return (a >> 24) == 2; }
static uint32_t m32(uint32_t a) { if (!in_ram(a)) return 0; a &= 0x3FFFFC; return rd_u32(ram + a); }
static uint32_t m16(uint32_t a) { if (!in_ram(a)) return 0; a &= 0x3FFFFE; return ram[a] | ram[a + 1] << 8; }
static uint32_t m8(uint32_t a) { return in_ram(a) ? ram[a & 0x3FFFFF] : 0; }
static void w32(uint32_t a, uint32_t v) { if (in_ram(a)) { a &= 0x3FFFFC; ram[a] = v; ram[a + 1] = v >> 8; ram[a + 2] = v >> 16; ram[a + 3] = v >> 24; } }
static void w16(uint32_t a, uint32_t v) { if (in_ram(a)) { a &= 0x3FFFFE; ram[a] = v; ram[a + 1] = v >> 8; } }
static void w8(uint32_t a, uint32_t v) { if (in_ram(a)) ram[a & 0x3FFFFF] = v; }

static void run_code(const uint32_t *w, int n) {
    uint32_t off = 0, data = 0; int skip = 0;
    struct { int start; uint32_t left; } loop = { -1, 0 };
    for (int i = 0; i + 1 < n; i += 2) {
        uint32_t a = w[i], y = w[i + 1], op = a >> 28, x = a & 0x0FFFFFFF;
        if (op == 0xE && (uint64_t)(y + 7) / 8 * 2 > (uint64_t)(n - (i + 2))) break;      /* a patch longer than the code: stop */
        if (skip) { skip--; if (op == 0xE) i += (y + 7) / 8 * 2; continue; }      /* a failed condition skips one line */
        switch (op) {
        case 0: w32(x + off, y); break;
        case 1: w16(x + off, y); break;
        case 2: w8(x + off, y); break;
        case 3: if (!(y > m32(x))) skip = 1; break;
        case 4: if (!(y < m32(x))) skip = 1; break;
        case 5: if (!(y == m32(x))) skip = 1; break;
        case 6: if (!(y != m32(x))) skip = 1; break;
        case 7: case 8: case 9: case 10: {
            uint32_t v = m16(x) & ~(y >> 16), c = y & 0xFFFF; int ok = op == 7 ? c > v : op == 8 ? c < v : op == 9 ? c == v : c != v;
            if (!ok) skip = 1; break; }
        case 11: off = m32(x + off); break;
        case 12: if (y == 0 && 0) break; loop.start = i; loop.left = y; break;
        case 13:
            switch (x >> 24) {
            case 0: break;                                                       /* endif */
            case 1: case 2: if (loop.start >= 0 && loop.left-- > 0) i = loop.start; else if (x >> 24 == 2) { loop.start = -1; off = 0; data = 0; } break;
            case 3: off = y; break;
            case 4: data += y; break;
            case 5: data = y; break;
            case 6: w32(off, data); off += 4; break;
            case 7: w16(off, data); off += 2; break;
            case 8: w8(off, data); off += 1; break;
            case 9: data = m32(off); break;
            case 10: data = m16(off); break;
            case 11: data = m8(off); break;
            case 12: off += y; break;
            default: break;
            }
            break;
        case 14: { uint32_t dst = x + off; const uint8_t *src = (const uint8_t *)&w[i + 2]; for (uint32_t k = 0; k < y; k++) w8(dst + k, src[k]); i += (y + 7) / 8 * 2; break; }
        case 15: { uint32_t src = off, dst = x; if (y > 0x400000) y = 0x400000; for (uint32_t k = 0; k < y; k++) w8(dst + k, m8(src + k)); break; }
        }
    }
}
void cheats_apply(void) {
    for (int i = 0; i < g_ncheats; i++) if (g_cheats[i].on && g_cheats[i].words) run_code(g_cheats[i].words, g_cheats[i].nwords);
}
