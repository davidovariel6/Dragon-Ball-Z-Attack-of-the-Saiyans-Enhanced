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
static uint32_t rt_line(void);
static uint32_t card_ctrl_read(void);
static void card_start(uint32_t ctrl);
static uint32_t card_pop_word(void);
static uint32_t fifocnt_read(void);
static void arm7_pxi_send(uint32_t word);
static int log_budget = 60;
static uint32_t blocks_run;
static uint32_t rt_line(void) { return (blocks_run / 40) % 263; }

static uint32_t swi_count[0x40], swi_last_lr[0x40], irq_count[32];
uint8_t *rt_ram(void) { return ram; }
void rt_dump_state(void) {
    uint16_t v; uint32_t w;
    memcpy(&w, io + 0x000, 4); fprintf(stderr, "DISPCNT_A %08X", w);
    memcpy(&w, io + 0x1000, 4); fprintf(stderr, "  DISPCNT_B %08X", w);
    fprintf(stderr, "  VRAMCNT A-I:"); for (int i = 0; i < 9; i++) fprintf(stderr, " %02X", io[0x240 + i]);
    fprintf(stderr, "\nBGCNT_A:"); for (int i = 0; i < 4; i++) { memcpy(&v, io + 8 + 2 * i, 2); fprintf(stderr, " %04X", v); }
    fprintf(stderr, "  BGCNT_B:"); for (int i = 0; i < 4; i++) { memcpy(&v, io + 0x1008 + 2 * i, 2); fprintf(stderr, " %04X", v); }
    memcpy(&w, io + 0x208, 4); fprintf(stderr, "\nIME %u IE %08X IF %08X\n", io[0x208] & 1, *(uint32_t *)(io + 0x210), *(uint32_t *)(io + 0x214));
    for (int i = 0; i < 32; i++) if (irq_count[i]) fprintf(stderr, "IRQ bit %d delivered x%u\n", i, irq_count[i]);
    for (int i = 0; i < 0x40; i++) if (swi_count[i]) fprintf(stderr, "SWI %02X x%u (last lr %08X)\n", i, swi_count[i], swi_last_lr[i]);
    unsigned nz = 0; for (unsigned i = 0; i < sizeof vram; i++) nz += vram[i] != 0;
    fprintf(stderr, "non-zero VRAM bytes: %u, palette non-zero: ", nz); nz = 0; for (unsigned i = 0; i < sizeof pal; i++) nz += pal[i] != 0; fprintf(stderr, "%u, OAM: ", nz);
    nz = 0; for (unsigned i = 0; i < sizeof oam; i++) nz += oam[i] != 0; fprintf(stderr, "%u\n", nz);
}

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

/* ---- game card (the ROM image is read from a host file) ---- */
static FILE *rom_file;
void rt_card_set_rom(FILE *f) { rom_file = f; }
static uint8_t card_buf[0x4000]; static uint32_t card_len, card_pos; static int card_busy;
static uint32_t card_ctl_shadow;
static void card_finish_irq(void);
static uint32_t card_ctrl_read(void) {
    uint32_t v = card_ctl_shadow & 0x7F7FFFFFu;
    if (card_busy) { v |= 0x80000000u; if (card_pos < card_len) v |= 0x00800000u; }
    return v;
}
static uint32_t card_pop_word(void) {
    uint32_t v = 0;
    if (card_pos < card_len) { memcpy(&v, card_buf + card_pos, 4); card_pos += 4; if (card_pos >= card_len) { card_busy = 0; card_finish_irq(); } }
    return v;
}
static void dma_card_trigger(uint32_t words);
static void card_start(uint32_t ctrl) {
    static const uint32_t sizes[8] = { 0, 0x200, 0x400, 0x800, 0x1000, 0x2000, 0x4000, 4 };
    uint8_t *cmd = io + 0x1A8;
    uint32_t len = sizes[(ctrl >> 24) & 7];
    card_ctl_shadow = ctrl & ~0x80000000u; card_pos = 0; card_len = len;
    memset(card_buf, 0xFF, sizeof card_buf);
    if (cmd[0] == 0xB7 || cmd[0] == 0xB9) {                      /* normal-mode ROM read */
        uint32_t addr = ((uint32_t)cmd[1] << 24) | ((uint32_t)cmd[2] << 16) | ((uint32_t)cmd[3] << 8) | cmd[4];
        if (rom_file && len) {
            /* reads wrap inside the 4 KiB page like the real cartridge */
            uint32_t base = addr & ~0xFFFu, off = addr & 0xFFFu;
            for (uint32_t i = 0; i < len; i++) {
                uint32_t a = base + ((off + i) & 0xFFF);
                if (len > 0x1000) a = addr + i;
                fseek(rom_file, (long)a, SEEK_SET);
                if (fread(card_buf + i, 1, 1, rom_file) != 1) card_buf[i] = 0xFF;
            }
        }
    } else if (cmd[0] == 0x90 || cmd[0] == 0xB8) {               /* chip id */
        uint32_t id = 0x00000FC2; for (uint32_t i = 0; i + 4 <= len; i += 4) memcpy(card_buf + i, &id, 4);
    } else if (len) {
        fprintf(stderr, "[card] unhandled command %02X\n", cmd[0]);
    }
    card_busy = len != 0;
    if (!len) card_finish_irq();
    else dma_card_trigger(len / 4);
}

/* ---- IPC FIFO (ARM7 is emulated on the host) ---- */
static uint32_t recv_q[16]; static int recv_n;
static void irq_raise(uint32_t bit) { uint32_t f; memcpy(&f, io + 0x214, 4); f |= bit; memcpy(io + 0x214, &f, 4); }
static uint32_t fifocnt_read(void) {
    uint32_t en = io[0x184] | (io[0x185] << 8);
    return (en & 0xC404) | 1u | (recv_n == 0 ? 0x100u : 0) | (recv_n == 16 ? 0x200u : 0);
}
void rt_fifo_push_to_arm9(uint32_t w) {
    if (recv_n < 16) recv_q[recv_n++] = w;
    if (io[0x185] & 0x04) irq_raise(1u << 18);               /* recv FIFO not empty IRQ */
}
static uint32_t fifo_pop(void) {
    uint32_t v = recv_n ? recv_q[0] : 0;
    if (recv_n) { memmove(recv_q, recv_q + 1, (size_t)(recv_n - 1) * 4); recv_n--; }
    return v;
}

static uint32_t io_read(uint32_t a, int size) {
    uint32_t off = a & 0xFFFFFF;
    if (off >= sizeof io) return 0;
    if ((off & ~1u) == 0x006) return rt_line();                    /* VCOUNT */
    if ((off & ~1u) == 0x004) return (rt_line() >= 192 && rt_line() != 262 ? 1u : 0u) | (io[4] & 0xB8); /* DISPSTAT */
    if (off == 0x184 && size == 2) return fifocnt_read();
    if (off == 0x1A4 && size == 4) return card_ctrl_read();
    if (off == 0x188) return 0;
    if ((off & ~1u) == 0x180) {                                      /* IPCSYNC: ARM7 side is faked as a free-running counter */
        static uint32_t ctr; uint32_t v = ((uint32_t)io[0x181] << 8) | (ctr++ & 0xF);
        return size == 1 ? (off & 1 ? io[0x181] : (v & 0xFF)) : v;
    }
    uint32_t v = 0;
    memcpy(&v, io + off, size);
    return v;
}
static void card_finish_irq(void) { if (io[0x1A1] & 0x40) { uint32_t f; memcpy(&f, io + 0x214, 4); f |= 1u << 19; memcpy(io + 0x214, &f, 4); } }
static void dma_card_trigger(uint32_t words) {
    for (int ch = 0; ch < 4; ch++) {
        uint32_t base = 0xB0 + ch * 12, sad, dad, cnt;
        memcpy(&sad, io + base, 4); memcpy(&dad, io + base + 4, 4); memcpy(&cnt, io + base + 8, 4);
        if (!(cnt & 0x80000000u) || ((cnt >> 27) & 7) != 5) continue;
        int dinc = (cnt >> 21) & 3;
        for (uint32_t i = 0; i < words; i++) { bus_wr32(dad, card_pop_word()); dad += (dinc == 0 || dinc == 3) ? 4 : dinc == 1 ? (uint32_t)-4 : 0; }
        memcpy(io + base + 4, &dad, 4);
        if (!((cnt >> 25) & 1)) { cnt &= ~0x80000000u; memcpy(io + base + 8, &cnt, 4); }
        break;
    }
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
    if (off == 0x184 && size == 2) {
        uint32_t old = fifocnt_read();
        if (v & 0x4000) v &= ~0x4000u; else v |= (io[0x185] & 0x40) << 8;
        io[0x184] = (uint8_t)(v & 0xFF); io[0x185] = (uint8_t)(v >> 8);
        if ((v & 4) && !(old & 4)) irq_raise(1u << 17);          /* send FIFO empty IRQ enabled while empty */
        if ((v & 0x400) && recv_n) irq_raise(1u << 18);
        return;
    }
    if (off == 0x188 && size == 4) { arm7_pxi_send(v); return; }
    if (off == 0x1A4 && size == 4) { if (v & 0x80000000u) card_start(v); else card_ctl_shadow = v; return; }
    if (off == 0x1A4 && size != 4) { memcpy(io + off, &v, size); return; }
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
    if (a == 0x04100000u) return fifo_pop();
    if (a == 0x04100010u) return card_pop_word();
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
static int halted; static uint32_t wait_mask;
void rt_swi(Cpu *c, uint32_t num) {
    uint32_t *R = c->r;
    if ((num >> 16) < 0x40) { swi_count[num >> 16]++; swi_last_lr[num >> 16] = R[14]; }
    switch (num >> 16) {
    case 0x03: break;                                           /* WaitByLoop */
    case 0x06: halted = 1; wait_mask = 0; break;                /* Halt */
    case 0x04: case 0x05: {                                     /* IntrWait / VBlankIntrWait: wait for a BIOS IRQ flag set by the game's handler */
        uint32_t flags = (num >> 16) == 5 ? 1u : R[1];
        if ((num >> 16) == 5 || R[0]) { uint32_t f = bus_rd32(dtcm_base + 0x3FF8); bus_wr32(dtcm_base + 0x3FF8, f & ~flags); }
        halted = 1; wait_mask = flags; break; }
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

/* ---- host model of the ARM7 side of the PXI protocol ---- */
static int pxi_log = 40;
static uint32_t reply_q[32], reply_due[32]; static int n_replies;
static void arm7_pxi_send(uint32_t word) {
    uint32_t tag = word & 0x1F;
    if (pxi_log-- > 0) fprintf(stderr, "[pxi] ARM9 -> ARM7 word %08X (tag %u, err %u, data %06X)\n", word, tag, (word >> 5) & 1, word >> 6);
    if (tag == 7) {
        /* sound: the ARM7 engine would consume the queued commands and publish a new "finished command" counter in the shared work area */
        uint32_t p = bus_rd32(0x020DA580u);
        if (p >= 0x02000000u && p < 0x02400000u) bus_wr32(p, bus_rd32(p) + 1);
    }
    if (tag == 6) {
        /* touch panel service: every request is answered with "success" (data bit 24 = reply, bits 8..14 = command) */
        uint32_t cmd = ((word >> 6) >> 8) & 0x7F, data = 0x01000000u | (cmd << 8);
        if (n_replies < 32) { reply_q[n_replies] = 6u | (data << 6); reply_due[n_replies++] = blocks_run + 3000; }
        return;
    }
    /* default: acknowledge by echoing the word back on the same tag, delayed like a real ARM7 would */
    if (n_replies < 32) { reply_q[n_replies] = word; reply_due[n_replies++] = blocks_run + 5000; }
}

/* ---- interrupts ---- */
#define BIOS_IRQ_RET 0xFFFF0100u
static uint32_t irq_enter(Cpu *c, uint32_t ret_pc) {
    { uint32_t ie, f; memcpy(&ie, io + 0x210, 4); memcpy(&f, io + 0x214, 4); for (int i = 0; i < 32; i++) if ((ie & f) >> i & 1) irq_count[i]++; }
    uint32_t old = rt_cpsr_get(c);
    rt_cpsr_set(c, 0x92, 1);                                    /* switch to IRQ mode, I=1 */
    c->spsr = old;
    c->r[14] = ret_pc + 4;
    /* BIOS stub: stmfd sp!, {r0-r3, r12, lr} */
    c->r[13] -= 24;
    bus_wr32(c->r[13] + 0, c->r[0]); bus_wr32(c->r[13] + 4, c->r[1]); bus_wr32(c->r[13] + 8, c->r[2]);
    bus_wr32(c->r[13] + 12, c->r[3]); bus_wr32(c->r[13] + 16, c->r[12]); bus_wr32(c->r[13] + 20, c->r[14]);
    c->r[14] = BIOS_IRQ_RET;
    return bus_rd32(dtcm_base + 0x3FFC);                        /* game handler address */
}
static uint32_t irq_return(Cpu *c) {
    c->r[0] = bus_rd32(c->r[13] + 0); c->r[1] = bus_rd32(c->r[13] + 4); c->r[2] = bus_rd32(c->r[13] + 8);
    c->r[3] = bus_rd32(c->r[13] + 12); c->r[12] = bus_rd32(c->r[13] + 16);
    uint32_t lr = bus_rd32(c->r[13] + 20); c->r[13] += 24;
    rt_cpsr_from_spsr(c);
    return lr - 4;
}
static int irq_pending(Cpu *c) {
    if (c->cpsr_ctl & 0x80) return 0;
    uint32_t ie, f; memcpy(&ie, io + 0x210, 4); memcpy(&f, io + 0x214, 4);
    return (io[0x208] & 1) && (ie & f);
}
static uint32_t last_line = 0;
static void time_tick(void) {
    for (int i = 0; i < n_replies; ) {
        if ((int32_t)(blocks_run - reply_due[i]) >= 0) {
            rt_fifo_push_to_arm9(reply_q[i]);
            memmove(reply_q + i, reply_q + i + 1, (size_t)(n_replies - i - 1) * 4); memmove(reply_due + i, reply_due + i + 1, (size_t)(n_replies - i - 1) * 4); n_replies--;
        } else i++;
    }
    uint32_t line = rt_line();
    if (line != last_line) {
        if (line == 192 && (io[4] & 0x08)) irq_raise(1u);            /* VBlank IRQ */
        if (line == 0) { /* frame boundary */ }
        last_line = line;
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
        if (pc == BIOS_IRQ_RET) { pc = irq_return(c); continue; }
        if ((blocks_run & 15) == 0) time_tick();
        if (halted) {
            /* BIOS halt: run the clock until an interrupt is delivered and (for IntrWait) its flag shows up */
            if (irq_pending(c)) {
                uint32_t h = irq_enter(c, pc);
                arm9_run(c, h, BIOS_IRQ_RET);
                pc = irq_return(c);                             /* resumes after the swi */
                if (wait_mask) { uint32_t f = bus_rd32(dtcm_base + 0x3FF8); if (f & wait_mask) { bus_wr32(dtcm_base + 0x3FF8, f & ~wait_mask); halted = 0; } }
                else halted = 0;
            } else { blocks_run += 40; time_tick(); }
            continue;
        }
        if (irq_pending(c)) { pc = irq_enter(c, pc); continue; }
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
        if (budget && blocks_run >= budget) { extern void rt_dump_state(void); rt_dump_state(); fatal_pc(c, pc, "block budget exhausted"); }
    }
}
