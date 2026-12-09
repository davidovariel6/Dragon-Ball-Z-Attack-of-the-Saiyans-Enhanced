"""Differential test: lifted C (armlift --one) vs Unicorn ARM926 on random instruction words and states.
Usage: python -I tests/difftest.py [count] [seed]     (needs unicorn, clang; run after `cargo build --release -p armlift`)"""
import ctypes, os, random, subprocess, sys, tempfile
from unicorn import *
from unicorn.arm_const import *
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIFT = os.path.join(ROOT, "target", "release", "armlift" + (".exe" if os.name == "nt" else ""))
BASE, SIZE, PC0 = 0x02000000, 0x40000, 0x02001000
N = int(sys.argv[1]) if len(sys.argv) > 1 else 3000
rng = random.Random(int(sys.argv[2]) if len(sys.argv) > 2 else 1)

def skip(w):
    cc = w >> 28
    if cc == 0xF: return True
    top = (w >> 25) & 7
    if top in (0b110,): return True                     # coprocessor transfers
    if top == 0b111 and (w >> 24) & 1: return True      # swi
    if top == 0b111: return True                        # mcr/mrc/cdp
    if (w & 0x0FB0_0000) in (0x0100_0000, 0x0120_0000) and ((w & 0x0FBF0FFF) == 0x010F0000 or (w & 0x0FB0FFF0) == 0x0120F000 or (w & 0x0FB0F000) == 0x0320F000): return True  # mrs/msr
    if (w & 0x0FB0F000) == 0x0320F000: return True  # msr immediate
    if (w & 0x0E000000) == 0x08000000 and (w & (1 << 22)): return True  # ldm/stm with S bit
    return False

def fix(w):
    # Unicorn models unaligned accesses like ARMv6+; ARM9 (our target) forces alignment / rotates. Avoid unaligned EAs.
    top = (w >> 25) & 7
    if top == 0b010 and not (w >> 22) & 1: w &= ~3                       # ldr/str imm offset, word
    if top == 0b010 or top == 0b011:
        rn = (w >> 16) & 15
        if rn == 15 and (((w >> 21) & 1) or not ((w >> 24) & 1)): return None  # unpredictable
        if top == 0b011 and not (w >> 22) & 1: return None                      # register offset word access
    if top == 0b000 and (w & 0x90) == 0x90 and (w >> 5) & 3:
        sh = (w >> 5) & 3; L = (w >> 20) & 1; rn = (w >> 16) & 15; rd = (w >> 12) & 15
        if not (w >> 22) & 1: return None                                     # register offset halfword forms
        if sh == 1 or (L and sh == 3): w &= ~1                                # halfword: even offset
        if (sh == 2 and not L) or (sh == 3 and not L):                        # ldrd / strd
            w &= ~3
            if rd & 1 or rd == 14 or rn == 15: return None
        if rn == 15 and (((w >> 21) & 1) or not ((w >> 24) & 1)): return None
    if top == 0b000 and (w & 0x90) == 0x10 and ((w & 15) == 15 or ((w >> 16) & 15) == 15 or ((w >> 8) & 15) == 15): return None  # pc as operand with register shift
    if (w & 0x0F900090) == 0x01000080 and (((w >> 16) & 15) == 15 or ((w >> 12) & 15) == 15 or ((w >> 8) & 15) == 15 or (w & 15) == 15): return None  # DSP mul with pc operands
    if (w & 0x0F8000F0) == 0x00800090 and any(((w >> k) & 15) == 15 for k in (0, 8, 12, 16)): return None   # long mul with pc
    if (w & 0x0FC000F0) == 0x00000090 and any(((w >> k) & 15) == 15 for k in (0, 8, 12, 16)): return None   # mul with pc
    if top in (0b000, 0b001) and (w & 0x90) != 0x90 and (w >> 20) & 1 and (w >> 12) & 15 == 15 and ((w >> 21) & 15) not in (8, 9, 10, 11): return None  # S + Rd=pc (exception return)
    return w

words = []
while len(words) < N:
    w = rng.getrandbits(32)
    if rng.random() < 0.7: w = (w & 0x0FFFFFFF) | (rng.choice([0xE, 0xE, 0xE, 0x0, 0x1, 0x2, 0x3, 0xA, 0xB, 0xC, 0xD, 8, 9, 4, 5, 6, 7]) << 28)
    if skip(w): continue
    w = fix(w)
    if w is None or skip(w): continue
    words.append(w)

# --- generate C ---
src = ['#include "arm_rt.h"', "static uint8_t *mem;",
       "#define M(a) (mem + ((a) - 0x02000000u))",
       "#define OK(a) ((a) >= 0x02000000u && (a) < 0x02040000u)",
       "uint32_t bus_rd32(uint32_t a){return OK(a)?*(uint32_t*)M(a):0;}",
       "uint32_t bus_rd16(uint32_t a){return OK(a)?*(uint16_t*)M(a):0;}",
       "uint32_t bus_rd8(uint32_t a){return OK(a)?*M(a):0;}",
       "void bus_wr32(uint32_t a,uint32_t v){if(OK(a))*(uint32_t*)M(a)=v;}",
       "void bus_wr16(uint32_t a,uint32_t v){if(OK(a))*(uint16_t*)M(a)=(uint16_t)v;}",
       "void bus_wr8(uint32_t a,uint32_t v){if(OK(a))*M(a)=(uint8_t)v;}",
       "uint32_t rt_cpsr_get(Cpu*c){return 0;} void rt_cpsr_set(Cpu*c,uint32_t v,uint32_t m){} uint32_t rt_spsr_get(Cpu*c){return 0;}",
       "void rt_spsr_set(Cpu*c,uint32_t v,uint32_t m){} void rt_cpsr_from_spsr(Cpu*c){} uint32_t *rt_user_reg(Cpu*c,int r){return &c->r[r];}",
       "uint32_t rt_mrc(Cpu*c,int a,int b,int d,int e,int f){return 0;} void rt_mrc15_flags(Cpu*c,int a,int b,int d,int e,int f){}",
       "void rt_mcr(Cpu*c,int a,int b,int d,int e,int f,uint32_t v){} void rt_swi(Cpu*c,uint32_t n){} void rt_undefined(Cpu*c,uint32_t a,uint32_t w){c->user=(void*)1;}"]
for i, w in enumerate(words):
    out = subprocess.run([LIFT, "--one", f"{w:08x}", f"{PC0:08x}"], capture_output=True, text=True).stdout
    body = out.rsplit("/* ends=", 1)[0]
    ends = "ends=true" in out
    src.append(f"uint32_t T{i}(Cpu *c){{ uint32_t *R = c->r;\n{body}{'' if ends else f' return 0x{PC0+4:08X}u;'}\n}}")
src.append("typedef uint32_t (*F)(Cpu*); static F tab[] = {" + ",".join(f"T{i}" for i in range(len(words))) + "};")
src.append("__declspec(dllexport) void setmem(uint8_t *m){mem=m;} __declspec(dllexport) uint32_t run(int i, Cpu *c){return tab[i](c);}")
tmp = tempfile.mkdtemp(); cfile = os.path.join(tmp, "t.c"); dll = os.path.join(tmp, "t.dll" if os.name == "nt" else "t.so")
open(cfile, "w").write("\n".join(src))
r = subprocess.run(["clang", "-O1", "-shared", "-w", "-I", os.path.join(ROOT, "runtime"), cfile, "-o", dll], capture_output=True, text=True)
if r.returncode: print(r.stderr[:3000]); sys.exit(1)
lib = ctypes.CDLL(dll)
class Cpu(ctypes.Structure):
    _fields_ = [("r", ctypes.c_uint32 * 16), ("n", ctypes.c_uint8), ("z", ctypes.c_uint8), ("cf", ctypes.c_uint8), ("vf", ctypes.c_uint8), ("q", ctypes.c_uint8),
                ("cpsr_ctl", ctypes.c_uint32), ("spsr", ctypes.c_uint32), ("user", ctypes.c_void_p)]
lib.run.restype = ctypes.c_uint32

REGS = [UC_ARM_REG_R0 + i for i in range(13)] + [UC_ARM_REG_SP, UC_ARM_REG_LR]
bad = fails = tested = skipped = 0
for i, w in enumerate(words):
    mem = bytearray(rng.getrandbits(8) for _ in range(256)) * (SIZE // 256)
    regs = [(BASE + 0x8000 + (rng.getrandbits(12) << 2)) if rng.random() < 0.5 else rng.choice([0, 1, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 31, 32, 33, 255, rng.getrandbits(32)]) for _ in range(15)]
    fl = [rng.getrandbits(1) for _ in range(5)]  # n z c v q
    uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    try: uc.ctl_set_cpu_model(UC_CPU_ARM_ARM926)
    except Exception: pass
    mem[PC0 - BASE:PC0 - BASE + 4] = w.to_bytes(4, "little")
    uc.mem_map(BASE, SIZE); uc.mem_write(BASE, bytes(mem))
    uc.reg_write(UC_ARM_REG_CPSR, (fl[0] << 31) | (fl[1] << 30) | (fl[2] << 29) | (fl[3] << 28) | (fl[4] << 27) | 0x1F)  # system mode first (banking)
    for rg, v in zip(REGS, regs): uc.reg_write(rg, v)
    try:
        uc.emu_start(PC0, PC0 + 4, count=1)
    except UcError:
        skipped += 1; continue
    upc = uc.reg_read(UC_ARM_REG_PC)
    cpsr = uc.reg_read(UC_ARM_REG_CPSR)
    c = Cpu(); 
    for k in range(15): c.r[k] = regs[k]
    c.r[15] = PC0 + 8
    c.n, c.z, c.cf, c.vf, c.q = fl
    buf = (ctypes.c_uint8 * SIZE).from_buffer_copy(bytes(mem)); lib.setmem(buf)
    npc = lib.run(i, ctypes.byref(c))
    if c.user: bad += 1; continue
    tested += 1
    exp = [uc.reg_read(rg) for rg in REGS]
    got = [c.r[k] for k in range(15)]
    eflags = [(cpsr >> 31) & 1, (cpsr >> 30) & 1, (cpsr >> 29) & 1, (cpsr >> 28) & 1, (cpsr >> 27) & 1]
    gflags = [c.n, c.z, c.cf, c.vf, c.q]
    emem = bytes(uc.mem_read(BASE, SIZE))
    ok = exp == got and eflags == gflags and emem == bytes(buf) and (npc & ~1) == (upc & ~1)
    if not ok:
        fails += 1
        if fails <= 15:
            print(f"MISMATCH {w:08X}: regs {'ok' if exp==got else [ (k,hex(a),hex(b)) for k,(a,b) in enumerate(zip(exp,got)) if a!=b]} flags exp {eflags} got {gflags} pc exp {upc:08X} got {npc:08X} mem {'ok' if emem==bytes(buf) else 'DIFF'}")
print(f"tested {tested}, mismatches {fails}, undefined-in-lifter {bad}, unicorn-faulted/skipped {skipped}")
