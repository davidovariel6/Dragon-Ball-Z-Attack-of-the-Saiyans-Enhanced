/* Host harness: loads arm9.bin and runs the lifted entry point. usage: boot <arm9.bin> [max_blocks] */
#include "arm_rt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
uint8_t *rt_ram(void);
void rt_card_set_rom(FILE *f);
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: boot arm9.bin [max_blocks]\n"); return 2; }
    FILE *f = fopen(argv[1], "rb"); if (!f) { perror("arm9"); return 2; }
    size_t n = fread(rt_ram(), 1, 0x400000, f); fclose(f);
    static Cpu c; memset(&c, 0, sizeof c);
    c.cpsr_ctl = 0xD3;                       /* svc mode, IRQ/FIQ disabled: state after BIOS boot */
    if (argc > 2) c.user = (void *)(uintptr_t)strtoull(argv[2], 0, 0);
    /* the firmware copies the cartridge header to 0x027FFE00 (the SDK reads FNT/FAT offsets from it) */
    {
        char path[512]; snprintf(path, sizeof path, "%s", argv[1]);
        char *slash = strrchr(path, '/'); char *bslash = strrchr(path, '\\'); if (bslash > slash) slash = bslash;
        snprintf(slash ? slash + 1 : path, 64, "header.bin");
        FILE *h = fopen(path, "rb");
        if (h) { size_t got = fread(rt_ram() + 0x3FFE00, 1, 0x200, h); fclose(h); fprintf(stderr, "header: %zu bytes -> 027FFE00\n", got); }
        else fprintf(stderr, "warning: %s not found (run ndsx)\n", path);
        uint32_t chip = 0x00000FC2; memcpy(rt_ram() + 0x3FF800, &chip, 4); memcpy(rt_ram() + 0x3FFC00, &chip, 4);
    }
    /* fake ARM7: every PXI tag is "ready" (SDK keeps the ready bitmaps in shared main RAM at 0x027FFF88/8C) */
    memset(rt_ram() + 0x3FFF88, 0xFF, 8);
    if (getenv("DBZ_ROM")) { FILE *r = fopen(getenv("DBZ_ROM"), "rb"); if (r) rt_card_set_rom(r); else perror("rom"); }
    fprintf(stderr, "loaded %zu bytes, starting at 02000800\n", n);
    arm9_run(&c, 0x02000800u, 0xFFFFFFFFu);
    return 0;
}
