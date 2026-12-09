"""String xrefs + function-start survey for arm9.bin (ARM mode only). Usage: python -I xrefs.py extracted/arm9.bin [substring ...]"""
import struct, re, sys
BASE = 0x02000000
d = open(sys.argv[1], "rb").read()
STATIC = 0x9F7A0
words = struct.unpack("<%dI" % (len(d) // 4), d[: len(d) // 4 * 4])
def u32(a): return words[(a - BASE) >> 2]
# ARM function starts: push {..,lr}
starts = [BASE + i * 4 for i, w in enumerate(words) if (w & 0xFFFF4000) == 0xE92D4000 and i * 4 < STATIC]
print("ARM push-lr starts:", len(starts))
def func_of(a):
    lo, hi = 0, len(starts)
    while lo < hi:
        m = (lo + hi) // 2
        if starts[m] <= a: lo = m + 1
        else: hi = m
    return starts[lo - 1] if lo else None
# pc-relative literal loads: cond=E, ldr rd,[pc,#+imm12]
xr = {}
for i, w in enumerate(words):
    if (w & 0xFFFF0000) == 0xE59F0000 or (w & 0xFFEF0000) == 0xE59F0000:
        if (w & 0x0F7F0000) == 0x051F0000 or (w & 0x0FFF0000) == 0x059F0000:
            a = BASE + i * 4
            t = a + 8 + (w & 0xFFF)
            if BASE <= t < BASE + len(d) - 3:
                xr.setdefault(u32(t), []).append(a)
for pat in sys.argv[2:]:
    for m in re.finditer(re.escape(pat.encode()), d):
        s = BASE + m.start()
        # walk back to string start
        b = m.start()
        while b > 0 and 32 <= d[b - 1] < 127: b -= 1
        s = BASE + b
        end = d.index(b"\0", b)
        print(f"{s:#x} {d[b:end].decode("latin1")!r}")
        for a in xr.get(s, []):
            f = func_of(a)
            print(f"   ref at {a:#x} in func {f:#x}" if f else f"   ref at {a:#x}")
