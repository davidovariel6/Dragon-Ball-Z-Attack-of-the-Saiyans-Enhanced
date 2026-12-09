//! armlift: lifts the ARM9 static image to C, one function per basic block.
//! usage: armlift <arm9.bin> <outdir>      generate C into outdir (build/gen)
//!        armlift --one <hexword> [hexaddr]  print the C for a single instruction
mod lift;
use std::{collections::{BTreeMap, BTreeSet}, fmt::Write as _, fs, process::exit};

const BASE: u32 = 0x0200_0000;
const STATIC_SIZE: u32 = 0x9F7A0;
/// code regions: (runtime base address, size, offset in arm9.bin)
const REGIONS: [(u32, u32, u32); 2] = [(BASE, STATIC_SIZE, 0), (0x01FF_8000, 0x3A60, STATIC_SIZE)];
fn region(a: u32) -> Option<(u32, u32, u32)> { REGIONS.iter().copied().find(|&(b, s, _)| a >= b && a < b + s) }
const BLOCKS_PER_FILE: usize = 1500;

fn word(d: &[u8], a: u32) -> u32 {
    let (b, _, off) = region(a).expect("address outside code regions");
    let o = (a - b + off) as usize;
    u32::from_le_bytes(d[o..o + 4].try_into().unwrap())
}
fn in_code(a: u32) -> bool { region(a).is_some() && a & 3 == 0 }

fn main() {
    let a: Vec<String> = std::env::args().collect();
    if a.len() >= 3 && a[1] == "--one" {
        let w = u32::from_str_radix(a[2].trim_start_matches("0x"), 16).unwrap();
        let addr = a.get(3).map(|s| u32::from_str_radix(s.trim_start_matches("0x"), 16).unwrap()).unwrap_or(0x0200_1000);
        let l = lift::lift(addr, w);
        print!("{}", l.code);
        println!("/* ends={} bad={} targets={:x?} */", l.ends, l.bad, l.targets);
        return;
    }
    if a.len() < 3 { eprintln!("usage: armlift <arm9.bin> <outdir>"); exit(2); }
    let d = fs::read(&a[1]).expect("read arm9");
    let out = &a[2];
    fs::create_dir_all(out).unwrap();

    // ---- discovery ----
    let mut insns: BTreeMap<u32, lift::Lifted> = BTreeMap::new();
    let mut leaders: BTreeSet<u32> = BTreeSet::new();
    let mut work: Vec<u32> = vec![BASE + 0x800];
    leaders.insert(BASE + 0x800);
    for &(b, sz, _) in &REGIONS {
        let mut a0 = b;
        while a0 < b + sz {
            let w = word(&d, a0);
            if (w & 0xFFFF_4000) == 0xE92D_4000 { work.push(a0); leaders.insert(a0); }
            a0 += 4;
        }
    }
    let mut thumb_targets: BTreeSet<u32> = BTreeSet::new();
    let mut pass = 0;
    let code_limit: u32 = std::env::var("ARMLIFT_CODE_LIMIT").ok().and_then(|v| u32::from_str_radix(v.trim_start_matches("0x"), 16).ok()).unwrap_or(0x0209_3000);
    loop {
        while let Some(mut ad) = work.pop() {
            while in_code(ad) && !insns.contains_key(&ad) {
                let w = word(&d, ad);
                let l = lift::lift(ad, w);
                let (ends, nl, tg) = (l.ends, l.next_is_leader, l.targets.clone());
                // switch tables: add<cc> pc, pc, rX, lsl #2 followed by a run of branches
                if (w & 0x0FFF_F000) == 0x008F_F000 || (w & 0x0FFF_F000) == 0x028F_F000 {
                    // the code after a computed jump (jump tables, unrolled loops such as libgcc division) is only reachable through it
                    if in_code(ad + 4) { leaders.insert(ad + 4); work.push(ad + 4); }
                    let mut t = ad + 8;
                    while in_code(t) && (word(&d, t) & 0x0F00_0000) == 0x0A00_0000 && t < ad + 8 + 4 * 512 {
                        leaders.insert(t); work.push(t); t += 4;
                    }
                }
                insns.insert(ad, l);
                for t in tg {
                    if t & 1 == 1 { thumb_targets.insert(t & !1); } else if in_code(t) { leaders.insert(t); work.push(t); }
                }
                if nl { leaders.insert(ad + 4); work.push(ad + 4); }
                if ends { break; }
                ad += 4;
            }
        }
        // data pointers into discovered code become leaders (function tables, vtables, switch tables)
        let mut added = 0;
        let mut ps: Vec<u32> = vec![];
        for &(b, sz, _) in &REGIONS { let mut x = b; while x < b + sz { ps.push(x); x += 4; } }
        for p in ps {
            if !insns.contains_key(&p) {
                let v = word(&d, p);
                let t = v & !1;
                if v & 2 == 0 && in_code(t) && v & 1 == 0 && insns.contains_key(&t) && leaders.insert(t) { added += 1; }
                else if v & 2 == 0 && in_code(t) && v & 1 == 0 && !insns.contains_key(&t) {
                    // pointer to undiscovered code: accept only if it looks like a function start
                    let w = word(&d, t);
                    // function-pointer tables (ctor lists, vtables): accept targets inside the code area that begin like a function
                    let looks = (w & 0xFFFF_4000) == 0xE92D_4000 || w == 0xE12F_FF1E || (w & 0xFFFF_F000) == 0xE59F_C000 || (w & 0xFFFF_0000) == 0xE59F_0000;
                    let prev_ok = t == BASE || !insns.contains_key(&(t - 4)) || insns[&(t - 4)].ends;
                    if t < code_limit && (looks || (prev_ok && w != 0 && (w >> 28) < 0xF && (w >> 25) & 7 != 6 && (w >> 25) & 7 != 7)) {
                        leaders.insert(t); work.push(t); added += 1;
                    }
                }
            }
        }
        pass += 1;
        if added == 0 || pass > 4 || work.is_empty() && added == 0 { break; }
        if work.is_empty() { break; }
    }
    let bad = insns.values().filter(|l| l.bad).count();
    eprintln!("discovered {} instructions, {} leaders, {} undecodable, {} thumb targets {:x?}", insns.len(), leaders.len(), bad, thumb_targets.len(), thumb_targets);

    // ---- emission ----
    let mut blocks: Vec<u32> = leaders.iter().copied().filter(|l| insns.contains_key(l)).collect();
    blocks.sort();
    let mut decls = String::from("#pragma once\n#include \"arm_rt.h\"\n");
    let mut table = String::from("#include \"blocks.h\"\nconst ArmBlock arm9_table[] = {\n");
    let mut itcm = String::from("#include \"blocks.h\"\nconst ArmBlock itcm_table[] = {\n");
    for (fi, chunk) in blocks.chunks(BLOCKS_PER_FILE).enumerate() {
        let mut f = String::from("#include \"arm_rt.h\"\n#include \"blocks.h\"\n");
        for &start in chunk {
            writeln!(decls, "uint32_t B_{start:08X}(Cpu *c);").unwrap();
            // body first, so mid-block entry labels can be listed in the prologue
            let mut body = String::new();
            let mut addrs: Vec<u32> = vec![];
            let mut ad = start;
            loop {
                let l = match insns.get(&ad) { Some(l) => l, None => { writeln!(body, "  return 0x{ad:08X}u; /* undiscovered */").unwrap(); break; } };
                addrs.push(ad);
                writeln!(body, "L_{ad:08X}: /* {:08X} */", word(&d, ad)).unwrap();
                body.push_str(&l.code);
                if l.ends { break; }
                ad += 4;
                if leaders.contains(&ad) || !insns.contains_key(&ad) { writeln!(body, "  return 0x{ad:08X}u;").unwrap(); break; }
            }
            for &x in &addrs {
                if x >= BASE { writeln!(table, "  [0x{:X}] = B_{start:08X},", (x - BASE) >> 2).unwrap(); }
                else { writeln!(itcm, "  [0x{:X}] = B_{start:08X},", (x - 0x01FF_8000) >> 2).unwrap(); }
            }
            writeln!(f, "uint32_t B_{start:08X}(Cpu *c) {{\n  uint32_t *R = c->r;").unwrap();
            if addrs.len() > 1 {
                writeln!(f, "  if (c->pc_in != 0x{start:08X}u) switch (c->pc_in) {{").unwrap();
                for &x in &addrs[1..] { writeln!(f, "    case 0x{x:08X}u: goto L_{x:08X};").unwrap(); }
                writeln!(f, "    default: break;\n  }}").unwrap();
            }
            f.push_str(&body);
            f.push_str("}\n");
        }
        fs::write(format!("{out}/arm9_{fi:03}.c"), f).unwrap();
    }
    table.push_str("};\n");
    itcm.push_str("};\n");
    writeln!(decls, "extern const ArmBlock arm9_table[];\n#define ARM9_TABLE_SIZE 0x{:X}u\nextern const ArmBlock itcm_table[];\n#define ITCM_TABLE_SIZE 0x{:X}u", STATIC_SIZE >> 2, 0x3A60u32 >> 2).unwrap();
    fs::write(format!("{out}/itcm_table.c"), itcm).unwrap();
    fs::write(format!("{out}/blocks.h"), decls).unwrap();
    fs::write(format!("{out}/arm9_table.c"), table).unwrap();
    eprintln!("wrote {} blocks in {} files to {out}", blocks.len(), blocks.chunks(BLOCKS_PER_FILE).count());
}
