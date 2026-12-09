/* Cheats from an R4 / Action Replay database (usrcheat.dat): parser, per-frame executor, enabled set in cheats.ini. MIT licensed. */
#pragma once
#include <stdint.h>

typedef struct {
    char *name, *note;
    int depth;                  /* 0 = top level, 1 = inside a folder */
    int folder, one_only;       /* folder; only one code of it may be on */
    int parent;                 /* index of the folder, or -1 */
    int on, open;               /* code enabled / folder expanded */
    uint32_t *words; int nwords;
} Cheat;

#define CHEATS_MAX 19999
extern Cheat *g_cheats; extern int g_ncheats;
int cheats_load(const char *dat_path, const char *game, uint32_t hdr_crc, const char *ini_path);   /* number of codes found (0 = none for this game) */
void cheats_toggle(int i);      /* flips a code (and saves cheats.ini) */
void cheats_apply(void);        /* once per frame: runs every enabled code against main RAM */
int cheats_active(void);
const char *cheats_title(void);
