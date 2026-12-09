//! ndsx: local NDS ROM reader. Never uploads or copies the ROM anywhere;
//! extraction goes to `extracted/` which is git-ignored.
use std::{env, fs, path::{Component, Path, PathBuf}, process::exit};

fn u32le(d: &[u8], o: usize) -> u32 { u32::from_le_bytes(d[o..o + 4].try_into().unwrap()) }
fn u16le(d: &[u8], o: usize) -> u16 { u16::from_le_bytes(d[o..o + 2].try_into().unwrap()) }
fn slice(d: &[u8], off: u32, len: u32) -> &[u8] {
    let (o, l) = (off as usize, len as usize);
    d.get(o..o + l).unwrap_or_else(|| { eprintln!("out of range: {o:#x}+{l:#x}"); exit(1) })
}

fn walk(rom: &[u8], fnt: &[u8], fat: &[u8], dir_id: u16, path: &Path, out: &mut u32) {
    let e = (dir_id as usize & 0xFFF) * 8;
    let mut p = u32le(fnt, e) as usize;
    let mut file_id = u16le(fnt, e + 4) as usize;
    loop {
        let t = fnt[p];
        p += 1;
        if t == 0 { break; }
        let len = (t & 0x7F) as usize;
        let name = String::from_utf8_lossy(&fnt[p..p + len]).into_owned();
        p += len;
        // Names come from the ROM (untrusted): reject anything that could escape `path`.
        let comps: Vec<_> = Path::new(&name).components().collect();
        if name.is_empty()
            || name.contains(['/', '\\', '\0', ':'])
            || comps.len() != 1
            || !matches!(comps[0], Component::Normal(_))
        {
            eprintln!("unsafe file name in ROM: {name:?}");
            exit(1);
        }
        let target = path.join(&name);
        if t & 0x80 != 0 {
            let sub = u16le(fnt, p);
            p += 2;
            fs::create_dir_all(&target).unwrap();
            walk(rom, fnt, fat, sub, &target, out);
        } else {
            let (s, en) = (u32le(fat, file_id * 8), u32le(fat, file_id * 8 + 4));
            fs::write(&target, slice(rom, s, en - s)).unwrap();
            file_id += 1;
            *out += 1;
        }
    }
}

fn main() {
    let a: Vec<String> = env::args().collect();
    if a.len() < 2 {
        eprintln!("usage: ndsx <rom.nds> [outdir]   (default outdir: extracted/)");
        exit(2);
    }
    let rom = fs::read(&a[1]).expect("cannot read ROM");
    if rom.len() < 0x200 { eprintln!("not an NDS ROM"); exit(1); }
    let title = String::from_utf8_lossy(&rom[0..12]).trim_end_matches('\0').to_string();
    let code = String::from_utf8_lossy(&rom[12..16]);
    let (a9o, a9e, a9l, a9s) = (u32le(&rom, 0x20), u32le(&rom, 0x24), u32le(&rom, 0x28), u32le(&rom, 0x2C));
    let (a7o, a7e, a7l, a7s) = (u32le(&rom, 0x30), u32le(&rom, 0x34), u32le(&rom, 0x38), u32le(&rom, 0x3C));
    println!("title {title}  code {code}  size {:#x}", rom.len());
    println!("ARM9 off {a9o:#x} entry {a9e:#x} load {a9l:#x} size {a9s:#x}");
    println!("ARM7 off {a7o:#x} entry {a7e:#x} load {a7l:#x} size {a7s:#x}");
    let out = PathBuf::from(a.get(2).map(String::as_str).unwrap_or("extracted"));
    fs::create_dir_all(out.join("data")).unwrap();
    fs::write(out.join("arm9.bin"), slice(&rom, a9o, a9s)).unwrap();
    fs::write(out.join("arm7.bin"), slice(&rom, a7o, a7s)).unwrap();
    fs::write(out.join("header.bin"), &rom[..0x200]).unwrap();
    let fnt = slice(&rom, u32le(&rom, 0x40), u32le(&rom, 0x44));
    let fat = slice(&rom, u32le(&rom, 0x48), u32le(&rom, 0x4C));
    let mut n = 0;
    walk(&rom, fnt, fat, 0xF000, &out.join("data"), &mut n);
    println!("extracted {n} files to {}", out.display());
    let bn = u32le(&rom, 0x68) as usize;                                   // banner: 32x32 4bpp icon at +0x20, BGR555 palette at +0x220
    if bn != 0 && bn + 0x240 <= rom.len() { fs::write(out.join("icon.ico"), banner_icon(&rom[bn..bn + 0x240])).unwrap(); println!("wrote icon.ico (the game's title icon)"); }
}

/// The DS banner icon as a Windows .ico (32x32 and a 4x enlarged 128x128 copy, 32-bit BMP entries; palette index 0 is transparent).
fn banner_icon(b: &[u8]) -> Vec<u8> {
    let mut px = [[0u32; 32]; 32];
    for y in 0..32 { for x in 0..32 {
        let tile = (y / 8) * 4 + x / 8; let off = 0x20 + tile * 32 + (y % 8) * 4 + (x % 8) / 2;
        let idx = if x % 2 == 0 { b[off] & 15 } else { b[off] >> 4 } as usize;
        if idx == 0 { continue; }
        let c = u16::from_le_bytes([b[0x220 + idx * 2], b[0x221 + idx * 2]]) as u32;
        let (r, g, bl) = ((c & 31) * 255 / 31, ((c >> 5) & 31) * 255 / 31, ((c >> 10) & 31) * 255 / 31);
        px[y][x] = 0xFF00_0000 | (r << 16) | (g << 8) | bl;
    } }
    let entry = |size: usize| -> Vec<u8> {
        let k = size / 32; let mut d = Vec::new();
        for v in [40u32, size as u32, size as u32 * 2] { d.extend(v.to_le_bytes()); }
        d.extend(1u16.to_le_bytes()); d.extend(32u16.to_le_bytes()); d.extend([0u8; 24]);
        for y in (0..size).rev() { for x in 0..size { d.extend(px[y / k][x / k].to_le_bytes()); } }
        d.extend(vec![0u8; size * ((size + 31) / 32 * 4)]);               // AND mask: all zero, alpha channel decides
        d
    };
    let (e1, e2) = (entry(32), entry(128));
    let mut o = vec![0, 0, 1, 0, 2, 0];
    let base = 6 + 32;
    for (i, (e, sz)) in [(&e1, 32u8), (&e2, 0u8)].iter().enumerate() {
        let off = base + if i == 0 { 0 } else { e1.len() };
        o.extend([*sz, *sz, 0, 0, 1, 0, 32, 0]); o.extend((e.len() as u32).to_le_bytes()); o.extend((off as u32).to_le_bytes());
    }
    o.extend(e1); o.extend(e2); o
}
