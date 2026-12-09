/* Minimal Thumb interpreter shared by both CPUs (BIOS SWI wrappers and matrix initialisers only). */
#pragma once
static inline uint32_t thumb_exec(Cpu *c, uint32_t pc) {
    uint32_t *R = c->r;
    for (;;) {
        uint32_t a = pc & ~1u; uint16_t w = (uint16_t)bus_rd16(a); pc = a + 2;
        if ((w & 0xFF00) == 0xDF00) { rt_swi(c, (uint32_t)(w & 0xFF) << 16); continue; }
        if ((w & 0xFF87) == 0x4700) return R[(w >> 3) & 15];
        if ((w & 0xF800) == 0xC000) { uint32_t rn = (w >> 8) & 7, ad = R[rn]; for (int i = 0; i < 8; i++) if (w & (1u << i)) { bus_wr32(ad, R[i]); ad += 4; } R[rn] = ad; continue; }
        if ((w & 0xF800) == 0x2000) { uint32_t rd = (w >> 8) & 7; R[rd] = w & 0xFF; c->n = 0; c->z = (w & 0xFF) == 0; continue; }
        if ((w & 0xF800) == 0x0000) { uint32_t sh = (w >> 6) & 31, rm = (w >> 3) & 7, rd = w & 7, v = R[rm]; if (sh) { c->cf = (v >> (32 - sh)) & 1; v <<= sh; } R[rd] = v; c->n = v >> 31; c->z = v == 0; continue; }
        if ((w & 0xFFC0) == 0x4240) { uint32_t rd = w & 7, rn = (w >> 3) & 7, r; SUB_F(r, 0u, R[rn], 1u); R[rd] = r; continue; }
        if ((w & 0xF800) == 0x6000) { bus_wr32(R[(w >> 3) & 7] + (((w >> 6) & 31) << 2), R[w & 7]); continue; }
        if ((w & 0xF800) == 0x3000) { uint32_t rd = (w >> 8) & 7, r; ADD_F(r, R[rd], (uint32_t)(w & 0xFF), 0u); R[rd] = r; continue; }
        fprintf(stderr, "[thumb] unsupported opcode %04X at %08X\n", w, a); exit(7);
    }
}

