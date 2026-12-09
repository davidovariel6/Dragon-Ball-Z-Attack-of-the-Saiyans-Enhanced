/* ARM9 system model: memory bus, CPSR/banking, CP15, SWI, dispatcher. MIT licensed. */
#include "arm_rt.h"
#include "blocks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RAM_MASK 0x3FFFFFu
static uint8_t ram[0x400000];
static uint8_t itcm[0x8000];
static uint8_t dtcm[0x4000];
static uint8_t swram[0x8000];
static uint8_t pal[0x800];
static uint8_t vram[0x800000];
static uint8_t oam[0x800];
static uint8_t io[0x1100];
static uint32_t dtcm_base = 0x027C0000, dtcm_size = 0x4000;
static uint32_t cp15_ctrl, cp15_dtcm_reg, cp15_itcm_reg;
static uint32_t vcount_ctr;
static int log_budget = 60;
static uint32_t blocks_run;

uint8_t *rt_ram(void) { return ram; }

static void unmapped(const char *what, uint32_t a, uint32_t v) {
    if (log_budget-- > 0) fprintf(stderr, "[bus] unmapped %s %08X (%08X)\n", what, a, v);
}

/* returns pointer to backing store for a plain-memory address, or NULL */
static uint8_t *mem_ptr(uint32_t a) {
    if (a - dtcm_base < dtcm_size) return dtcm + (a - dtcm_base);
    switch (a >> 24) {
    case 0x00: case 0x01: return itcm + (a & 0x7FFF);
    case 0x02: return ram + (a & RAM_MASK);
    case 0x03: return swram + (a & 0x7FFF);
    case 0x05: return pal + (a & 0x7FF);
    case 0x06: return vram + (a & 0x7FFFFF);
    case 0x07: return oam + (a & 0x7FF);
    }
    return NULL;
}

static uint32_t io_read(uint32_t a, int size) {
    uint32_t off = a & 0xFFFFFF;
    if (off >= sizeof io) return 0;
    if ((off & ~1u) == 0x006) return vcount_ctr++ % 263;           /* VCOUNT */
    if ((off & ~1u) == 0x004) return ((vcount_ctr % 263) >= 192 ? 1u : 0u) | (io[4] & 0xF8); /* DISPSTAT */
    if ((off & ~1u) == 0x180) {                                      /* IPCSYNC: ARM7 side is faked as a free-running counter */
        static uint32_t ctr; uint32_t v = ((uint32_t)io[0x181] << 8) | (ctr++ & 0xF);
        return size == 1 ? (off & 1 ? io[0x181] : (v & 0xFF)) : v;
    }
    uint32_t v = 0;
    memcpy(&v, io + off, size);
    return v;
}
static void dma_run(int ch) {
    uint32_t base = 0xB0 + ch * 12, sad, dad, cnt;
    memcpy(&sad, io + base, 4); memcpy(&dad, io + base + 4, 4); memcpy(&cnt, io + base + 8, 4);
    uint32_t n = cnt & 0x1FFFFF; if (!n) n = ch == 3 ? 0x200000 : 0x4000;
    int w32 = (cnt >> 26) & 1, dinc = (cnt >> 21) & 3, sinc = (cnt >> 23) & 3, step = w32 ? 4 : 2;
    sinc = (cnt >> 23) & 3; dinc = (cnt >> 21) & 3;
    for (uint32_t i = 0; i < n; i++) {
        if (w32) bus_wr32(dad, bus_rd32(sad)); else bus_wr16(dad, bus_rd16(sad));
        sad += sinc == 0 ? step : sinc == 1 ? -step : 0;
        dad += (dinc == 0 || dinc == 3) ? step : dinc == 1 ? -step : 0;
    }
    cnt &= ~0x80000000u;                                     /* immediate transfer finished: clear enable */
    memcpy(io + base, &sad, 4); memcpy(io + base + 4, &dad, 4); memcpy(io + base + 8, &cnt, 4);
}
static void io_write(uint32_t a, uint32_t v, int size) {
    uint32_t off = a & 0xFFFFFF;
    if (off >= sizeof io) return;
    if (off == 0x214 && size == 4) { uint32_t f; memcpy(&f, io + 0x214, 4); f &= ~v; memcpy(io + 0x214, &f, 4); return; } /* IF write-1-clear */
    memcpy(io + off, &v, size);
    /* DMA 0-3: CNT_L/CNT_H at 0xB8 + 12*n */
    for (int ch = 0; ch < 4; ch++) {
        uint32_t cnt_off = 0xB8 + ch * 12;
        if (off + size > cnt_off + 2 && off <= cnt_off + 3 && (io[cnt_off + 3] & 0x80) && ((io[cnt_off + 3] >> 3) & 7) == 0) dma_run(ch);
    }
}

uint32_t bus_rd32(uint32_t a) {
    uint8_t *p = mem_ptr(a);
    if (p) { uint32_t v; memcpy(&v, p, 4); return v; }
    if ((a >> 24) == 4) return io_read(a, 4);
    unmapped("rd32", a, 0); return 0;
}
uint32_t bus_rd16(uint32_t a) {
    uint8_t *p = mem_ptr(a);
    if (p) { uint16_t v; memcpy(&v, p, 2); return v; }
    if ((a >> 24) == 4) return io_read(a, 2);
    unmapped("rd16", a, 0); return 0;
}
uint32_t bus_rd8(uint32_t a) {
    uint8_t *p = mem_ptr(a);
    if (p) return *p;
    if ((a >> 24) == 4) return io_read(a, 1);
    unmapped("rd8", a, 0); return 0;
}
void bus_wr32(uint32_t a, uint32_t v) {
    uint8_t *p = mem_ptr(a);
    if (p) { memcpy(p, &v, 4); return; }
    if ((a >> 24) == 4) { io_write(a, v, 4); return; }
    unmapped("wr32", a, v);
}
void bus_wr16(uint32_t a, uint32_t v) {
    uint8_t *p = mem_ptr(a);
    if (p) { uint16_t h = (uint16_t)v; memcpy(p, &h, 2); return; }
    if ((a >> 24) == 4) { io_write(a, v & 0xFFFF, 2); return; }
    unmapped("wr16", a, v);
}
void bus_wr8(uint32_t a, uint32_t v) {
    uint8_t *p = mem_ptr(a);
    if (p) { *p = (uint8_t)v; return; }
    if ((a >> 24) == 4) { io_write(a, v & 0xFF, 1); return; }
    unmapped("wr8", a, v);
}

/* ---- CPSR / banking ---- */
static int mode_idx(uint32_t mode) {
    switch (mode & 0x1F) {
    case 0x10: case 0x1F: return 0;
    case 0x11: return 1;
    case 0x12: return 2;
    case 0x13: return 3;
    case 0x17: return 4;
    case 0x1B: return 5;
    }
    return 0;
}
uint32_t rt_cpsr_get(Cpu *c) {
    return ((uint32_t)c->n << 31) | ((uint32_t)c->z << 30) | ((uint32_t)c->cf << 29) | ((uint32_t)c->vf << 28) | ((uint32_t)c->q << 27) | (c->cpsr_ctl & 0xFF);
}
static void switch_mode(Cpu *c, uint32_t newctl) {
    int o = mode_idx(c->cpsr_ctl), n = mode_idx(newctl);
    if (o != n) {
        c->bank_sp[o] = c->r[13]; c->bank_lr[o] = c->r[14]; c->bank_spsr[o] = c->spsr;
        if (o == 1) { memcpy(c->fiq_r8_12, c->r + 8, 20); memcpy(c->r + 8, c->usr_r8_12, 20); }
        if (n == 1) { memcpy(c->usr_r8_12, c->r + 8, 20); memcpy(c->r + 8, c->fiq_r8_12, 20); }
        c->r[13] = c->bank_sp[n]; c->r[14] = c->bank_lr[n]; c->spsr = c->bank_spsr[n];
    }
    c->cpsr_ctl = newctl & 0xFF;
}
void rt_cpsr_set(Cpu *c, uint32_t v, uint32_t mask) {
    if (mask & 8) { c->n = v >> 31; c->z = (v >> 30) & 1; c->cf = (v >> 29) & 1; c->vf = (v >> 28) & 1; c->q = (v >> 27) & 1; }
    if (mask & 1) switch_mode(c, v & 0xFF);
}
uint32_t rt_spsr_get(Cpu *c) { return c->spsr; }
void rt_spsr_set(Cpu *c, uint32_t v, uint32_t mask) {
    uint32_t m = (mask & 1 ? 0xFF : 0) | (mask & 8 ? 0xFF000000u : 0);
    c->spsr = (c->spsr & ~m) | (v & m);
}
void rt_cpsr_from_spsr(Cpu *c) {
    uint32_t s = c->spsr;
    c->n = s >> 31; c->z = (s >> 30) & 1; c->cf = (s >> 29) & 1; c->vf = (s >> 28) & 1; c->q = (s >> 27) & 1;
    switch_mode(c, s & 0xFF);
}


/* ---- CP15 ---- */
uint32_t rt_mrc(Cpu *c, int cp, int op1, int crn, int crm, int op2) {
    (void)c; (void)op1;
    if (cp != 15) { fprintf(stderr, "[cp] mrc p%d\n", cp); return 0; }
    if (crn == 0 && crm == 0) return op2 == 1 ? 0x0F0D2112u : 0x41059461u;
    if (crn == 1 && crm == 0) return cp15_ctrl;
    if (crn == 9 && crm == 1) return op2 == 0 ? cp15_dtcm_reg : cp15_itcm_reg;
    return 0;
}
void rt_mrc15_flags(Cpu *c, int cp, int op1, int crn, int crm, int op2) { (void)cp; (void)op1; (void)crn; (void)crm; (void)op2; (void)c; }
void rt_mcr(Cpu *c, int cp, int op1, int crn, int crm, int op2, uint32_t v) {
    (void)c; (void)op1;
    if (cp != 15) { fprintf(stderr, "[cp] mcr p%d\n", cp); return; }
    if (crn == 1 && crm == 0) cp15_ctrl = v;
    else if (crn == 9 && crm == 1 && op2 == 0) { cp15_dtcm_reg = v; dtcm_base = v & 0xFFFFF000u; dtcm_size = 512u << ((v >> 1) & 31); if (dtcm_size > 0x4000) dtcm_size = 0x4000; }
    else if (crn == 9 && crm == 1 && op2 == 1) cp15_itcm_reg = v;
}

/* ---- BIOS SWI (ARM9) ---- */
void rt_swi(Cpu *c, uint32_t num) {
    uint32_t *R = c->r;
    switch (num >> 16) {
    case 0x03: break;                                           /* WaitByLoop */
    case 0x06: case 0x04: case 0x05: break;                     /* Halt / IntrWait / VBlankIntrWait: handled by the host loop */
    case 0x09: {                                                 /* Div */
        int32_t n = (int32_t)R[0], d = (int32_t)R[1];
        if (d == 0) d = 1;
        int32_t q = n / d, r = n % d;
        R[0] = (uint32_t)q; R[1] = (uint32_t)r; R[3] = (uint32_t)(q < 0 ? -q : q);
        break; }
    case 0x0B: {                                                 /* CpuSet */
        uint32_t src = R[0], dst = R[1], ctl = R[2], n = ctl & 0x1FFFFF;
        int fill = (ctl >> 24) & 1, w32 = (ctl >> 26) & 1;
        uint32_t fv = 0; if (fill) fv = w32 ? bus_rd32(src) : bus_rd16(src);
        for (uint32_t i = 0; i < n; i++) {
            if (w32) bus_wr32(dst + i * 4, fill ? fv : bus_rd32(src + i * 4));
            else bus_wr16(dst + i * 2, fill ? fv : bus_rd16(src + i * 2));
        }
        break; }
    case 0x0C: {                                                 /* CpuFastSet */
        uint32_t src = R[0], dst = R[1], ctl = R[2], n = 0;
        int fill = (ctl >> 24) & 1;
        n = ((ctl & 0x1FFFFF) + 7) & ~7u;
        uint32_t fv = bus_rd32(src);
        for (uint32_t i = 0; i < n; i++) bus_wr32(dst + i * 4, fill ? fv : bus_rd32(src + i * 4));
        break; }
    default:
        fprintf(stderr, "[swi] unimplemented BIOS call %#x at lr=%08X\n", num >> 16, R[14]);
        exit(4);
    }
}

void rt_undefined(Cpu *c, uint32_t addr, uint32_t word) {
    fprintf(stderr, "[cpu] undefined instruction %08X at %08X\n", word, addr);
    (void)c; exit(5);
}

/* ---- minimal Thumb interpreter ----
 * Only 6 tiny Thumb functions exist in the ARM9 image (BIOS SWI wrappers and 3D matrix initialisers).
 * Anything else is reported instead of silently mis-executed. */
static uint32_t thumb_exec(Cpu *c, uint32_t pc) {
    uint32_t *R = c->r;
    for (;;) {
        uint32_t a = pc & ~1u;
        uint16_t w = (uint16_t)bus_rd16(a);
        pc = a + 2;
        if ((w & 0xFF00) == 0xDF00) { rt_swi(c, (uint32_t)(w & 0xFF) << 16); continue; }          /* svc */
        if ((w & 0xFF87) == 0x4700) return R[(w >> 3) & 15];                                       /* bx rm */
        if ((w & 0xF800) == 0xC000) {                                                              /* stmia rn!, {list} */
            uint32_t rn = (w >> 8) & 7, ad = R[rn];
            for (int i = 0; i < 8; i++) if (w & (1u << i)) { bus_wr32(ad, R[i]); ad += 4; }
            R[rn] = ad; continue;
        }
        if ((w & 0xF800) == 0x2000) { uint32_t rd = (w >> 8) & 7; R[rd] = w & 0xFF; c->n = 0; c->z = (w & 0xFF) == 0; continue; }   /* movs rd, #imm */
        if ((w & 0xF800) == 0x0000) {                                                              /* lsls rd, rm, #imm */
            uint32_t sh = (w >> 6) & 31, rm = (w >> 3) & 7, rd = w & 7, v = R[rm];
            if (sh) { c->cf = (v >> (32 - sh)) & 1; v <<= sh; }
            R[rd] = v; c->n = v >> 31; c->z = v == 0; continue;
        }
        if ((w & 0xFFC0) == 0x4240) {                                                              /* rsbs rd, rn, #0 */
            uint32_t rd = w & 7, rn = (w >> 3) & 7, r;
            SUB_F(r, 0u, R[rn], 1u); R[rd] = r; continue;
        }
        if ((w & 0xF800) == 0x6000) {                                                              /* str rd, [rn, #imm5*4] */
            bus_wr32(R[(w >> 3) & 7] + (((w >> 6) & 31) << 2), R[w & 7]); continue;
        }
        if ((w & 0xF800) == 0x3000) {                                                              /* adds rd, #imm8 */
            uint32_t rd = (w >> 8) & 7, r; ADD_F(r, R[rd], (uint32_t)(w & 0xFF), 0u); R[rd] = r; continue;
        }
        fprintf(stderr, "[thumb] unsupported opcode %04X at %08X\n", w, a);
        exit(7);
    }
}

/* ---- dispatcher ---- */
static void fatal_pc(Cpu *c, uint32_t pc, const char *why);
uint32_t *rt_user_reg(Cpu *c, int r) {
    int m = mode_idx(c->cpsr_ctl);
    if (m == 0 || r < 8 || r == 15) return &c->r[r];
    if (r < 13) return m == 1 ? &c->usr_r8_12[r - 8] : &c->r[r];
    return r == 13 ? &c->bank_sp[0] : &c->bank_lr[0];
}
#define TRACE 64
static uint32_t trace[TRACE]; static unsigned trace_i;

static void fatal_pc(Cpu *c, uint32_t pc, const char *why) {
    fprintf(stderr, "[run] %s at pc=%08X (blocks run: %u)\nlast blocks:", why, pc, blocks_run);
    for (unsigned i = 0; i < TRACE; i++) fprintf(stderr, " %08X", trace[(trace_i + i) % TRACE]);
    fprintf(stderr, "\nregs:");
    for (int i = 0; i < 16; i++) fprintf(stderr, " r%d=%08X", i, c->r[i]);
    fprintf(stderr, " mode=%02X\n", c->cpsr_ctl & 0x1F);
    exit(6);
}

uint32_t arm9_run(Cpu *c, uint32_t pc, uint32_t stop) {
    uint64_t budget = c->user ? (uint64_t)(uintptr_t)c->user : 0;
    for (;;) {
        if (pc == stop) return pc;
        if (pc & 1) { trace[trace_i++ % TRACE] = pc; pc = thumb_exec(c, pc); continue; }
        ArmBlock b = 0;
        uint32_t idx;
        if ((idx = (pc - 0x02000000u) >> 2) < ARM9_TABLE_SIZE) b = arm9_table[idx];
        else if ((idx = (pc - 0x01FF8000u) >> 2) < ITCM_TABLE_SIZE) b = itcm_table[idx];
        if (!b) fatal_pc(c, pc, "no lifted block");
        if (trace[(trace_i + TRACE - 1) % TRACE] != pc) trace[trace_i++ % TRACE] = pc;
        c->pc_in = pc;
        pc = b(c);
        blocks_run++;
        if (budget && blocks_run >= budget) { fatal_pc(c, pc, "block budget exhausted"); }
    }
}
