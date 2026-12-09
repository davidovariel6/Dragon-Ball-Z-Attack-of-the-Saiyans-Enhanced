//! armlift: lifts the ARM9 static image to C, one function per basic block.
//! usage: armlift <arm9.bin> <outdir>      generate C into outdir (build/gen)
//!        armlift --one <hexword> [hexaddr]  print the C for a single instruction
mod lift;
use std::{collections::{BTreeMap, BTreeSet}, fmt::Write as _, fs, process::exit};

const BASE: u32 = 0x0200_0000;
const STATIC_SIZE: u32 = 0x9F7A0;
const BLOCKS_PER_FILE: usize = 1500;

fn word(d: &[u8], a: u32) -> u32 {
    let o = (a - BASE) as usize;
    u32::from_le_bytes(d[o..o + 4].try_into().unwrap())
}
fn in_code(a: u32) -> bool { a >= BASE && a < BASE + STATIC_SIZE && a & 3 == 0 }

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
    let mut a0 = BASE;
    while a0 < BASE + STATIC_SIZE {
        let w = word(&d, a0);
        if (w & 0xFFFF_4000) == 0xE92D_4000 { work.push(a0); leaders.insert(a0); }
        a0 += 4;
    }
    let mut thumb_targets: BTreeSet<u32> = BTreeSet::new();
    let mut pass = 0;
    loop {
        while let Some(mut ad) = work.pop() {
            while in_code(ad) && !insns.contains_key(&ad) {
                let w = word(&d, ad);
                let l = lift::lift(ad, w);
                let (ends, nl, tg) = (l.ends, l.next_is_leader, l.targets.clone());
                // switch tables: add<cc> pc, pc, rX, lsl #2 followed by a run of branches
                if (w & 0x0FFF_F000) == 0x008F_F000 || (w & 0x0FFF_F000) == 0x028F_F000 {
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
        let mut p = BASE;
        while p < BASE + STATIC_SIZE {
            if !insns.contains_key(&p) {
                let v = word(&d, p);
                let t = v & !1;
                if v & 2 == 0 && in_code(t) && v & 1 == 0 && insns.contains_key(&t) && leaders.insert(t) { added += 1; }
                else if v & 2 == 0 && in_code(t) && v & 1 == 0 && !insns.contains_key(&t) {
                    // pointer to undiscovered code: accept only if it looks like a function start
                    let w = word(&d, t);
                    if (w & 0xFFFF_4000) == 0xE92D_4000 || (w & 0xFE00_0000) == 0xE200_0000 && false {
                        leaders.insert(t); work.push(t); added += 1;
                    }
                }
            }
            p += 4;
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
    for (fi, chunk) in blocks.chunks(BLOCKS_PER_FILE).enumerate() {
        let mut f = String::from("#include \"arm_rt.h\"\n#include \"blocks.h\"\n");
        for &start in chunk {
            writeln!(decls, "uint32_t B_{start:08X}(Cpu *c);").unwrap();
            writeln!(table, "  [0x{:X}] = B_{start:08X},", (start - BASE) >> 2).unwrap();
            writeln!(f, "uint32_t B_{start:08X}(Cpu *c) {{\n  uint32_t *R = c->r;").unwrap();
            let mut ad = start;
            loop {
                let l = match insns.get(&ad) { Some(l) => l, None => { writeln!(f, "  return 0x{ad:08X}u; /* undiscovered */").unwrap(); break; } };
                writeln!(f, "  /* {ad:08X}: {:08X} */", word(&d, ad)).unwrap();
                f.push_str(&l.code);
                if l.ends { break; }
                ad += 4;
                if leaders.contains(&ad) || !insns.contains_key(&ad) { writeln!(f, "  return 0x{ad:08X}u;").unwrap(); break; }
            }
            f.push_str("}\n");
        }
        fs::write(format!("{out}/arm9_{fi:03}.c"), f).unwrap();
    }
    table.push_str("};\n");
    writeln!(decls, "extern const ArmBlock arm9_table[];\n#define ARM9_TABLE_SIZE 0x{:X}u", STATIC_SIZE >> 2).unwrap();
    fs::write(format!("{out}/blocks.h"), decls).unwrap();
    fs::write(format!("{out}/arm9_table.c"), table).unwrap();
    eprintln!("wrote {} blocks in {} files to {out}", blocks.len(), blocks.chunks(BLOCKS_PER_FILE).count());
}
