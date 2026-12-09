"""Decode dIMG / dIMP / dMAP assets to PNG. Usage: python -I assets.py extracted/arm9.bin <file-or-dir> <outdir>
Needs pillow. Output goes wherever you point it (use extracted/png, which is git-ignored)."""
import os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import imp as dimp
from PIL import Image

def rgb555(words):
    pal = []
    for c in words: pal += [(c & 31) * 255 // 31, ((c >> 5) & 31) * 255 // 31, ((c >> 10) & 31) * 255 // 31]
    return pal + [0] * (768 - len(pal))

def to_png(w, h, px, colors, path):
    im = Image.new("P", (w, h)); im.putdata(list(px)); im.putpalette(rgb555(colors)); im.save(path)

def dimg(d):
    """dIMG: mode 0 = 256 colours, 8bpp, (2w x 2h) px; mode 3 = 16 colours, 4bpp linear, (4w x 2h) px (low nibble first)."""
    mode, w, h = d[5], d[6], d[7]
    if mode == 0:
        W, H = w * 2, h * 2
        return W, H, struct.unpack("<256H", d[8:520]), d[520:520 + W * H]
    if mode == 3:
        W, H = w * 4, h * 2
        raw = d[40:40 + W * H // 2]
        px = bytearray(W * H)
        px[0::2] = bytes(b & 15 for b in raw); px[1::2] = bytes(b >> 4 for b in raw)
        return W, H, struct.unpack("<16H", d[8:40]), bytes(px)
    raise ValueError(f"unknown dIMG mode {mode}")

def dmap(arm9, d):
    """dMAP: u8 w, u8 h in 8px units at +6/+7, u32 end-of-image at +8, u32 extra-header size at +12,
    then the extra header, 256-colour palette, dIMP-style packed 8bpp image. Trailing bytes after the
    image (usually 384/1528/...) are not decoded yet (likely attributes/collision)."""
    W, H = d[6] * 8, d[7] * 8
    s = 16 + struct.unpack("<I", d[12:16])[0]
    colors = struct.unpack("<256H", d[s:s + 512])
    px, _ = dimp.unpack(arm9, d[s + 512:], W * H, W)
    return W, H, colors, px

def convert(arm9, src, out):
    d = open(src, "rb").read(); m = d[:4]
    if m == b"dIMG": W, H, c, px = dimg(d)
    elif m == b"dMAP": W, H, c, px = dmap(arm9, d)
    elif m == b"dIMP": W, H, c, px, _, _ = dimp.decode(arm9, d)
    else: return False
    to_png(W, H, px, c, out); return True

if __name__ == "__main__":
    arm9 = open(sys.argv[1], "rb").read(); src, out = sys.argv[2], sys.argv[3]
    os.makedirs(out, exist_ok=True); n = 0
    files = [src] if os.path.isfile(src) else [os.path.join(r, f) for r, _, fs in os.walk(src) for f in fs]
    for f in files:
        name = os.path.relpath(f, src if os.path.isdir(src) else os.path.dirname(src)).replace(os.sep, "__")
        try: n += convert(arm9, f, os.path.join(out, name + ".png"))
        except Exception as e: print("FAIL", f, e)
    print("converted", n)
