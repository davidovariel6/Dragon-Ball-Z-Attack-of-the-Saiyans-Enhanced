/* Host harness: boots both lifted CPUs. usage: boot <dir-with-arm9.bin/arm7.bin/header.bin> [frames]   (ROM path in env DBZ_ROM) */
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t load(const char *dir, const char *name, uint8_t *dst, size_t max) {
    char path[600]; snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "rb"); if (!f) { fprintf(stderr, "cannot open %s\n", path); exit(2); }
    size_t n = fread(dst, 1, max, f); fclose(f); return n;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: boot <extracted-dir> [frames]\n"); return 2; }
    const char *dir = argv[1];
    unsigned long long frames = argc > 2 ? strtoull(argv[2], 0, 0) : 600;
    size_t n9 = load(dir, "arm9.bin", ram, 0x400000);
    size_t n7 = load(dir, "arm7.bin", ram + 0x380000, 0x80000);
    load(dir, "header.bin", ram + 0x3FFE00, 0x200);                 /* firmware copies the cartridge header here */
    uint32_t chip = 0x00000FC2; memcpy(ram + 0x3FF800, &chip, 4); memcpy(ram + 0x3FFC00, &chip, 4);
    uint16_t boot = 1; memcpy(ram + 0x3FFC40, &boot, 2);          /* normal boot indicator */
    if (getenv("DBZ_ROM")) { FILE *r = fopen(getenv("DBZ_ROM"), "rb"); if (r) rt_card_set_rom(r); else perror("rom"); }
    wramcnt = 3;                                                   /* power-on state: all shared WRAM belongs to the ARM7 */
    rt_eeprom_init(getenv("DBZ_SAVE"));                         /* optional save file, e.g. saves/dbz.sav */
    arm9_init(); arm7_init();
    if (getenv("DBZ_BREAK9")) arm9_ctx.break_pc = (uint32_t)strtoul(getenv("DBZ_BREAK9"), 0, 16);
    if (getenv("DBZ_BREAK7")) arm7_ctx.break_pc = (uint32_t)strtoul(getenv("DBZ_BREAK7"), 0, 16);
    { extern uint32_t watch_lo, watch_hi; if (getenv("DBZ_WATCH")) { watch_lo = (uint32_t)strtoul(getenv("DBZ_WATCH"), 0, 16); watch_hi = watch_lo + 4; } }
    fprintf(stderr, "loaded arm9 %zu bytes, arm7 %zu bytes; running %llu frames\n", n9, n7, frames);
    /* scripted input for headless tests: DBZ_INPUT="frame:keymask:frames,..." (keymask hex: KEYINPUT bits 0-9, bits 10/11 = X/Y); DBZ_TOUCH="frame:x:y:frames,..." */
    struct { unsigned long long f; unsigned m, n; } inp[512]; int ninp = 0;
    if (getenv("DBZ_INPUT")) { char *t = strdup(getenv("DBZ_INPUT")); for (char *s = strtok(t, ","); s && ninp < 512; s = strtok(NULL, ",")) { unsigned long long f; unsigned m, n; if (sscanf(s, "%llu:%x:%u", &f, &m, &n) == 3) { inp[ninp].f = f; inp[ninp].m = m; inp[ninp].n = n; ninp++; } } }
    struct { unsigned long long f; int x, y; unsigned n; } tch[512]; int ntch = 0;
    if (getenv("DBZ_TOUCH")) { char *t = strdup(getenv("DBZ_TOUCH")); for (char *s = strtok(t, ","); s && ntch < 512; s = strtok(NULL, ",")) { unsigned long long f; int x, y; unsigned n; if (sscanf(s, "%llu:%d:%d:%u", &f, &x, &y, &n) == 4) { tch[ntch].f = f; tch[ntch].x = x; tch[ntch].y = y; tch[ntch].n = n; ntch++; } } }
    FILE *wav = getenv("DBZ_WAV") ? fopen(getenv("DBZ_WAV"), "wb") : NULL; uint32_t wav_bytes = 0;     /* DBZ_WAV=file.wav: dump the audio */
    if (wav) { uint8_t h[44] = { 0 }; fwrite(h, 1, 44, wav); }
    for (unsigned long long line = 0; line < frames * 263; line++) {
        if (wav && line % 263 == 0) { static int16_t b[4096 * 2]; int n; while ((n = audio_drain(b, 4096)) > 0) { fwrite(b, 4, n, wav); wav_bytes += n * 4; } }
        if (line % 263 == 0) {
            unsigned long long fr = line / 263; unsigned m = 0; touch_down = 0;
            for (int i = 0; i < ninp; i++) if (fr >= inp[i].f && fr < inp[i].f + inp[i].n) m |= inp[i].m;
            for (int i = 0; i < ntch; i++) if (fr >= tch[i].f && fr < tch[i].f + tch[i].n) { touch_down = 1; touch_x = tch[i].x; touch_y = tch[i].y; }
            host_keys = (uint16_t)(m & 0x3FF); host_ext = (uint16_t)(m >> 10);
        }
        for (int k = 0; k < 16; k++) {                          /* fine interleaving: the CPUs poll each other */
            cpu_run_slice(&arm9_ctx, 50);
            cpu_run_slice(&arm7_ctx, 25);
        }
        machine_tick();
    }
    fprintf(stderr, "finished %llu frames; arm9 blocks %llu, arm7 blocks %llu\n", frames, (unsigned long long)arm9_ctx.blocks, (unsigned long long)arm7_ctx.blocks);
    for (int i = 0; i < 2; i++) {
        CpuCtx *x = cpu_ctx[i]; fprintf(stderr, "%s pc=%08X halted=%d last:", x->name, x->pc, x->halted);
        for (unsigned k = 0; k < 1024; k++) fprintf(stderr, " %08X", x->trace[(x->trace_i + k) % 1024]);
        fprintf(stderr, "\n  IME %u IE %08X IF %08X irqs:", x->io[0x208] & 1, *(uint32_t *)(x->io + 0x210), *(uint32_t *)(x->io + 0x214));
        for (int b = 0; b < 32; b++) if (x->irq_count[b]) fprintf(stderr, " %d:x%u", b, x->irq_count[b]);
        fprintf(stderr, "\n  regs:"); for (int r = 0; r < 16; r++) fprintf(stderr, " %08X", x->cpu.r[r]); fprintf(stderr, "\n");
    }
    {   /* ARM9 OS thread list (NitroSDK layout): OSi_ThreadInfo at 0x020D8600, list head +0x2C, thread: state +0x64, next +0x68, sleep queue +0x78 */
        uint32_t t; memcpy(&t, ram + (0x20D8600 - 0x2000000) + 0x2C, 4);
        for (int n = 0; t >= 0x2000000 && t < 0x2400000 && n < 20; n++) {
            uint8_t *m = ram + (t - 0x2000000); uint32_t st, nx, q, pri, ctx[24];
            memcpy(&st, m + 0x64, 4); memcpy(&nx, m + 0x68, 4); memcpy(&q, m + 0x78, 4); memcpy(&pri, m + 0x6C, 4); memcpy(ctx, m, 96);
            fprintf(stderr, "thread %08X state %u pri %u queue %08X | sp %08X lr %08X pc+4 %08X r0 %08X\n", t, st, pri, q, ctx[14], ctx[15], ctx[16], ctx[1]);
            {   /* return addresses found on the thread's stack show where it is waiting */
                uint32_t sp = ctx[14]; fprintf(stderr, "   stack:");
                for (int k = 0; k < 120; k++) { uint32_t a = sp + 4 * k, v = 0; { extern uint32_t rt_peek9(uint32_t); v = rt_peek9(a); } if (v >= 0x2000000 && v < 0x2093000 && !(v & 3)) fprintf(stderr, " %08X", v); }
                fprintf(stderr, "\n");
            }
            t = nx;
        }
    }
    { extern uint32_t rt_peek9(uint32_t); fprintf(stderr, "FS struct 0x020DA680+0x100:"); for (int i = 0; i < 12; i++) fprintf(stderr, " %08X", rt_peek9(0x20DA680 + 0x100 + 4 * i)); fprintf(stderr, "\n"); }
    { extern uint32_t rt_peek9(uint32_t); fprintf(stderr, "ARM9 irq check flags [27E3FF8]=%08X handler [27E3FFC]=%08X queue words 27E01A8:", rt_peek9(0x27E3FF8), rt_peek9(0x27E3FFC)); for (int i = 0; i < 4; i++) fprintf(stderr, " %08X", rt_peek9(0x27E01A8 + 4 * i)); fprintf(stderr, "\n"); }
    { extern uint32_t rt_peek9(uint32_t); fprintf(stderr, "vblank divider data 0x20AD800: %08X %08X %08X\n", rt_peek9(0x20AD800), rt_peek9(0x20AD804), rt_peek9(0x20AD808)); }
    { extern uint32_t ipc_tag_count[2][32]; for (int c = 0; c < 2; c++) { fprintf(stderr, "IPC %s sent by tag:", c ? "ARM7->9" : "ARM9->7"); for (int t = 0; t < 32; t++) if (ipc_tag_count[c][t]) fprintf(stderr, " %d:x%u", t, ipc_tag_count[c][t]); fprintf(stderr, "\n"); } }
    { uint32_t p; memcpy(&p, ram + (0x20DA580 - 0x2000000), 4); fprintf(stderr, "sound shared work ptr %08X:", p);
      if (p >= 0x2000000 && p < 0x2400000) for (int i = 0; i < 8; i++) { uint32_t w; memcpy(&w, ram + (p - 0x2000000) + 4 * i, 4); fprintf(stderr, " %08X", w); } fprintf(stderr, "\n"); }
    if (getenv("DBZ_FIND")) {                                        /* locate a string in main RAM */
        const char *needle = getenv("DBZ_FIND"); size_t nl = strlen(needle);
        for (size_t i = 0; i + nl < 0x400000; i++) if (!memcmp(ram + i, needle, nl)) fprintf(stderr, "found '%s' at %08zX\n", needle, 0x2000000 + i);
    }
    if (getenv("DBZ_FINDV")) {                                       /* find a byte pattern (hex) in VRAM/palette/main RAM */
        extern void rt_find_video(const char *hex); rt_find_video(getenv("DBZ_FINDV"));
    }
    { extern uint32_t gx_cmd_count[256]; fprintf(stderr, "3D frames %d; GX commands:", gx_frames); for (int c = 0; c < 256; c++) if (gx_cmd_count[c]) fprintf(stderr, " %02X:x%u", c, gx_cmd_count[c]); fprintf(stderr, "\n"); }
    { extern void rt_dump_screens(const char *); rt_dump_screens(getenv("DBZ_SHOT") ? getenv("DBZ_SHOT") : "build/shot"); }
    if (wav) { uint8_t h[44]; uint32_t v; memcpy(h, "RIFF", 4); v = 36 + wav_bytes; memcpy(h + 4, &v, 4); memcpy(h + 8, "WAVEfmt ", 8); v = 16; memcpy(h + 16, &v, 4);
        uint16_t t = 1, c = 2; memcpy(h + 20, &t, 2); memcpy(h + 22, &c, 2); v = 32768; memcpy(h + 24, &v, 4); v = 32768 * 4; memcpy(h + 28, &v, 4); t = 4; memcpy(h + 32, &t, 2); t = 16; memcpy(h + 34, &t, 2);
        memcpy(h + 36, "data", 4); memcpy(h + 40, &wav_bytes, 4); fseek(wav, 0, SEEK_SET); fwrite(h, 1, 44, wav); fclose(wav); }
    rt_eeprom_flush();
    rt_dump_state();
    return 0;
}
