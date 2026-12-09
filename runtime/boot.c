/* Host harness: loads arm9.bin and runs the lifted entry point. usage: boot <arm9.bin> [max_blocks] */
#include "arm_rt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
uint8_t *rt_ram(void);
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: boot arm9.bin [max_blocks]\n"); return 2; }
    FILE *f = fopen(argv[1], "rb"); if (!f) { perror("arm9"); return 2; }
    size_t n = fread(rt_ram(), 1, 0x400000, f); fclose(f);
    static Cpu c; memset(&c, 0, sizeof c);
    c.cpsr_ctl = 0xD3;                       /* svc mode, IRQ/FIQ disabled: state after BIOS boot */
    if (argc > 2) c.user = (void *)(uintptr_t)strtoull(argv[2], 0, 0);
    /* fake ARM7: every PXI tag is "ready" (SDK keeps the ready bitmaps in shared main RAM at 0x027FFF88/8C) */
    memset(rt_ram() + 0x3FFF88, 0xFF, 8);
    fprintf(stderr, "loaded %zu bytes, starting at 02000800\n", n);
    arm9_run(&c, 0x02000800u, 0xFFFFFFFFu);
    return 0;
}
