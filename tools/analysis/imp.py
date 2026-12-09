"""dIMP decoder (reverse-engineered from ARM9 0x0200A85C/0x0200A6C0). Usage: python -I imp.py extracted/arm9.bin in.imp out.png
Tables are read from the user's own arm9.bin, nothing from the ROM is stored in the repo."""
import sys, struct
from PIL import Image

def sb(b): return b - 256 if b > 127 else b

def tables(arm9, width):
    g = lambda a, n: arm9[a - 0x02000000 : a - 0x02000000 + n]
    t = [sb(x) for x in g(0x209B14C, 32)]
    t1, t2 = g(0x209B16C, 32), g(0x209B18C, 8)
    t += [sb(t2[i >> 5]) * width + sb(t1[i & 31]) for i in range(32, 256)]
    for i, p in enumerate(g(0x209B196, 14)):
        t[i + 2], t[p] = t[p], t[i + 2]
    return t

def unpack(arm9, src, total, width):
    t = tables(arm9, width)
    out = bytearray([src[0]]); p = 1
    while len(out) < total:
        c = src[p]; p += 1
        if c < 0x10:
            out += src[p:p + c + 1]; p += c + 1
        elif c == 0x10:
            n = src[p] + 3; p += 1
            out += bytes([out[-1]]) * n
        elif c < 0x20:
            pass
        else:
            if c < 0x80: off, n, lit = t[c & 15], (c >> 4) + 1, 0
            else:
                off, n, lit = t[src[p]], (c & 15) + 3, (c >> 4) & 7; p += 1
            for _ in range(n): out.append(out[len(out) + off])
            out += src[p:p + lit]; p += lit
    return bytes(out[:total]), p

PAL_COUNT = None
def decode(arm9, d):
    assert d[:4] == b"dIMP"
    mode, pal, w, h = d[4], d[5], d[6], d[7]
    k = 2 if mode == 0 else 8
    W, H = w * k, h * k
    n = struct.unpack("<8H", arm9[0x2092D7C - 0x02000000:][:16])[pal]
    colors = struct.unpack("<%dH" % n, d[8:8 + 2 * n])
    px, used = unpack(arm9, d[8 + 2 * n:], W * H, W)
    return W, H, colors, px, used, len(d) - 8 - 2 * n

if __name__ == "__main__":
    arm9 = open(sys.argv[1], "rb").read(); d = open(sys.argv[2], "rb").read()
    W, H, colors, px, used, avail = decode(arm9, d)
    print(W, H, len(colors), "consumed", used, "of", avail)
    img = Image.new("P", (W, H)); img.putdata(list(px))
    pal = []
    for c in colors: pal += [(c & 31) * 255 // 31, ((c >> 5) & 31) * 255 // 31, ((c >> 10) & 31) * 255 // 31]
    img.putpalette(pal + [0] * (768 - len(pal))); img.save(sys.argv[3])
