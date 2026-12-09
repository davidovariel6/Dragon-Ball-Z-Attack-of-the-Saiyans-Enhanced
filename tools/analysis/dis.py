"""Disassemble ARM code from arm9.bin. Usage: python -I dis.py extracted/arm9.bin <addr> [count]"""
import sys, struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM
d = open(sys.argv[1], "rb").read(); a = int(sys.argv[2], 16); n = int(sys.argv[3]) if len(sys.argv) > 3 else 60
md = Cs(CS_ARCH_ARM, CS_MODE_ARM)
for i in md.disasm(d[a - 0x02000000 : a - 0x02000000 + n * 4], a):
    extra = ""
    if i.mnemonic.startswith("ldr") and "[pc" in i.op_str:
        try:
            off = int(i.op_str.split("#")[1].rstrip("]"), 0) if "#" in i.op_str else 0
            v = struct.unpack("<I", d[i.address + 8 + off - 0x02000000 :][:4])[0]; extra = f"   ; ={v:#x}"
        except Exception: pass
    print(f"{i.address:#x}: {i.mnemonic} {i.op_str}{extra}")
