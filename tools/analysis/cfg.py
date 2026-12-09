"""Recursive-descent code discovery on arm9.bin (static image + ITCM not included).
Usage: python -I cfg.py extracted/arm9.bin   -> prints coverage stats, Thumb entries, indirect branches, SWI numbers."""
import sys, struct, collections
from capstone import *
from capstone.arm import *
B = 0x02000000; END = B + 0x9F7A0
d = open(sys.argv[1], "rb").read()
A = Cs(CS_ARCH_ARM, CS_MODE_ARM); A.detail = True
T = Cs(CS_ARCH_ARM, CS_MODE_THUMB); T.detail = True
def inimg(a): return B <= a < END
seen = {}                      # addr -> (mode, size)
work = [(B + 0x800, 0)]        # (addr, thumb)
funcs = {B + 0x800: 0}; indirect = []; swis = collections.Counter(); thumb_entries = set(); unknown_bx = []
# seed with ARM push {..lr} starts (function entries)
for i in range(0, 0x9F7A0, 4):
    w = struct.unpack_from("<I", d, i)[0]
    if (w & 0xFFFF4000) == 0xE92D4000: work.append((B + i, 0)); funcs[B + i] = 0
while work:
    a, th = work.pop()
    while inimg(a) and a not in seen:
        off = a - B
        ins = list((T if th else A).disasm(d[off:off + 4], a, 1))
        if not ins: break
        i = ins[0]; seen[a] = (th, i.size)
        g = set(i.groups); op = i.operands
        nxt = a + i.size
        if i.id == ARM_INS_SVC: swis[op[0].imm & 0xFFFFFF if not th else op[0].imm] += 1
        branch = None
        if ARM_GRP_JUMP in g or i.id in (ARM_INS_BL, ARM_INS_BLX, ARM_INS_B, ARM_INS_BX):
            if op and op[0].type == ARM_OP_IMM:
                branch = op[0].imm
                to_th = th if i.id in (ARM_INS_BL, ARM_INS_B) else (1 - th)
                if inimg(branch): work.append((branch, to_th)); (thumb_entries.add(branch) if to_th else None)
            elif op and op[0].type == ARM_OP_REG:
                if not (op[0].reg == ARM_REG_LR): indirect.append((a, i.mnemonic, i.op_str))
        elif i.id in (ARM_INS_LDR, ARM_INS_ADD, ARM_INS_MOV, ARM_INS_POP, ARM_INS_LDM) and op and op[0].type == ARM_OP_REG and op[0].reg == ARM_REG_PC:
            indirect.append((a, i.mnemonic, i.op_str))
            if i.id == ARM_INS_POP or i.id == ARM_INS_LDM: pass
        uncond = i.cc in (ARM_CC_AL, ARM_CC_INVALID)
        ends = (i.id in (ARM_INS_B, ARM_INS_BX) and uncond) or (op and op[0].type == ARM_OP_REG and op[0].reg == ARM_REG_PC and uncond and i.id in (ARM_INS_LDR, ARM_INS_MOV, ARM_INS_ADD, ARM_INS_POP, ARM_INS_LDM))
        if i.id == ARM_INS_POP and any(o.type == ARM_OP_REG and o.reg == ARM_REG_PC for o in op) and uncond: ends = True
        if ends: break
        a = nxt
n_arm = sum(1 for v in seen.values() if v[0] == 0); n_th = len(seen) - n_arm
print(f"reachable instructions: ARM {n_arm}, Thumb {n_th}; covered bytes {sum(v[1] for v in seen.values()):#x} of {END-B:#x}")
print("thumb entry points:", len(thumb_entries), [hex(x) for x in sorted(thumb_entries)[:10]])
kinds = collections.Counter((m, ) for _, m, _ in indirect)
print("indirect transfers:", len(indirect), dict(kinds))
print("SWI numbers:", dict(swis))
