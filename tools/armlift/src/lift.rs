//! ARMv5TE (ARM mode) instruction -> C statement lifter.
//! Generated code uses the runtime macros from src/core/arm_rt.h:
//!   R[n] registers, c->n/z/cf/vf/q flags, RD8/16/32 and WR8/16/32 memory access.
//! A block function returns the next pc (bit0 set = Thumb state).

pub struct Lifted {
    pub code: String,
    /// true if control never reaches the next instruction (unconditional pc write)
    pub ends: bool,
    /// statically known branch targets
    pub targets: Vec<u32>,
    /// instruction after a call/conditional transfer must be treated as reachable
    pub next_is_leader: bool,
    /// true if the word could not be decoded
    pub bad: bool,
}

fn cond_expr(cc: u32) -> Option<&'static str> {
    Some(match cc {
        0 => "c->z",
        1 => "!c->z",
        2 => "c->cf",
        3 => "!c->cf",
        4 => "c->n",
        5 => "!c->n",
        6 => "c->vf",
        7 => "!c->vf",
        8 => "(c->cf && !c->z)",
        9 => "(!c->cf || c->z)",
        10 => "(c->n == c->vf)",
        11 => "(c->n != c->vf)",
        12 => "(!c->z && c->n == c->vf)",
        13 => "(c->z || c->n != c->vf)",
        14 => return None,
        _ => return None,
    })
}

fn rr(r: u32, addr: u32) -> String {
    if r == 15 { format!("0x{:08X}u", addr.wrapping_add(8)) } else { format!("R[{r}]") }
}

struct B {
    s: String,
    ends: bool,
    targets: Vec<u32>,
    next_leader: bool,
    bad: bool,
}

impl B {
    fn l(&mut self, t: impl AsRef<str>) { self.s.push_str(t.as_ref()); self.s.push('\n'); }
}

/// Barrel shifter with an immediate shift amount. Returns (value expr, carry expr or None=unchanged).
fn shift_imm(rm: String, ty: u32, amt: u32) -> (String, String) {
    match (ty, amt) {
        (0, 0) => (rm, "c->cf".into()),
        (0, n) => (format!("({rm} << {n})"), format!("(({rm} >> {}) & 1)", 32 - n)),
        (1, 0) => ("0u".into(), format!("({rm} >> 31)")),
        (1, n) => (format!("({rm} >> {n})"), format!("(({rm} >> {}) & 1)", n - 1)),
        (2, 0) => (format!("((uint32_t)((int32_t){rm} >> 31))"), format!("({rm} >> 31)")),
        (2, n) => (format!("((uint32_t)((int32_t){rm} >> {n}))"), format!("(({rm} >> {}) & 1)", n - 1)),
        (3, 0) => (format!("((c->cf << 31) | ({rm} >> 1))"), format!("({rm} & 1)")),
        (_, n) => (format!("(({rm} >> {n}) | ({rm} << {}))", 32 - n), format!("(({rm} >> {}) & 1)", n - 1)),
    }
}

fn rotr_imm(v: u32, r: u32) -> u32 { v.rotate_right(r) }

pub fn lift(addr: u32, w: u32) -> Lifted {
    let mut b = B { s: String::new(), ends: false, targets: vec![], next_leader: false, bad: false };
    let cc = w >> 28;
    let next = addr.wrapping_add(4);

    // unconditional space (cond = 0xF)
    if cc == 0xF {
        if (w & 0xFE00_0000) == 0xFA00_0000 {
            // BLX immediate -> Thumb
            let off = (((w & 0x00FF_FFFF) << 8) as i32 >> 6) as u32 | ((w >> 23) & 2);
            let t = addr.wrapping_add(8).wrapping_add(off);
            b.l(format!("R[14] = 0x{next:08X}u; return 0x{:08X}u;", t | 1));
            b.targets.push(t | 1);
            b.ends = true;
            b.next_leader = true;
        } else if (w & 0xFD70_F000) == 0xF550_F000 {
            b.l("/* pld */");
        } else {
            b.bad = true;
            b.l(format!("rt_undefined(c, 0x{addr:08X}u, 0x{w:08X}u);"));
        }
        return fin(b);
    }

    let cond = cond_expr(cc);
    let mut body = B { s: String::new(), ends: false, targets: vec![], next_leader: false, bad: false };
    lift_body(&mut body, addr, w);
    b.targets = body.targets;
    b.bad = body.bad;
    b.next_leader = body.next_leader;
    match cond {
        None => {
            b.s = body.s;
            b.ends = body.ends;
        }
        Some(cx) => {
            b.s = format!("if ({cx}) {{\n{}}}\n", body.s);
            b.ends = false;
        }
    }
    fin(b)
}

fn fin(b: B) -> Lifted {
    Lifted { code: b.s, ends: b.ends, targets: b.targets, next_is_leader: b.next_leader, bad: b.bad }
}

fn lift_body(b: &mut B, addr: u32, w: u32) {
    let next = addr.wrapping_add(4);
    let top = (w >> 25) & 7;
    match top {
        0b101 => {
            // B / BL
            let off = (((w & 0x00FF_FFFF) << 8) as i32 >> 6) as u32;
            let t = addr.wrapping_add(8).wrapping_add(off);
            if w & (1 << 24) != 0 { b.l(format!("R[14] = 0x{next:08X}u;")); b.next_leader = true; }
            b.l(format!("return 0x{t:08X}u;"));
            b.targets.push(t);
            b.ends = true;
        }
        0b100 => ldm_stm(b, addr, w),
        0b010 | 0b011 => {
            if top == 0b011 && (w & 0x10) != 0 {
                b.bad = true;
                b.l(format!("rt_undefined(c, 0x{addr:08X}u, 0x{w:08X}u);"));
            } else { ldr_str(b, addr, w) }
        }
        0b110 => { b.bad = true; b.l(format!("rt_undefined(c, 0x{addr:08X}u, 0x{w:08X}u); /* coprocessor transfer */")); }
        0b111 => {
            if w & (1 << 24) != 0 {
                b.l(format!("R[14] = 0x{next:08X}u; rt_swi(c, 0x{:06X}u);", w & 0xFFFFFF));
            } else if w & 0x10 != 0 {
                let cp = (w >> 8) & 15;
                let rd = (w >> 12) & 15;
                let (op1, crn, crm, op2) = ((w >> 21) & 7, (w >> 16) & 15, w & 15, (w >> 5) & 7);
                if w & (1 << 20) != 0 {
                    if rd == 15 {
                        b.l(format!("rt_mrc15_flags(c, {cp}, {op1}, {crn}, {crm}, {op2});"));
                    } else {
                        b.l(format!("R[{rd}] = rt_mrc(c, {cp}, {op1}, {crn}, {crm}, {op2});"));
                    }
                } else {
                    b.l(format!("rt_mcr(c, {cp}, {op1}, {crn}, {crm}, {op2}, {});", rr(rd, addr)));
                }
            } else {
                b.bad = true;
                b.l(format!("rt_undefined(c, 0x{addr:08X}u, 0x{w:08X}u); /* cdp */"));
            }
        }
        0b001 => {
            if (w & 0x0190_0000) == 0x0100_0000 {
                if (w & 0x0FB0_F000) == 0x0320_F000 {
                    let v = (w & 0xFF).rotate_right(((w >> 8) & 15) * 2);
                    let spsr = w & (1 << 22) != 0;
                    b.l(format!("{}(c, 0x{v:08X}u, {});", if spsr { "rt_spsr_set" } else { "rt_cpsr_set" }, (w >> 16) & 15));
                } else {
                    b.bad = true;
                    b.l(format!("rt_undefined(c, 0x{addr:08X}u, 0x{w:08X}u);"));
                }
            } else { data_proc(b, addr, w) }
        }
        _ => {
            // 0b000: multiplies, extra loads/stores, misc, data processing
            let bit7 = w & 0x80 != 0;
            let bit4 = w & 0x10 != 0;
            if bit7 && bit4 {
                // multiply / swap / halfword transfer
                let sh = (w >> 5) & 3;
                if sh == 0 {
                    if (w & 0x0FC0_00F0) == 0x0000_0090 { mul(b, addr, w) }
                    else if (w & 0x0F80_00F0) == 0x0080_0090 { mull(b, addr, w) }
                    else if (w & 0x0FB0_0FF0) == 0x0100_0090 { swp(b, addr, w) }
                    else { b.bad = true; b.l(format!("rt_undefined(c, 0x{addr:08X}u, 0x{w:08X}u);")); }
                } else { half_xfer(b, addr, w) }
            } else if (w & 0x0190_0000) == 0x0100_0000 {
                // opcodes TST/TEQ/CMP/CMN without S => miscellaneous instructions
                misc(b, addr, w)
            } else { data_proc(b, addr, w) }
        }
    }
}

fn misc(b: &mut B, addr: u32, w: u32) {
    let next = addr.wrapping_add(4);
    let rd = (w >> 12) & 15;
    let rm = w & 15;
    if (w & 0x0FFF_FFF0) == 0x012F_FF10 {
        // BX
        b.l(format!("return {};", rr(rm, addr)));
        b.ends = true;
    } else if (w & 0x0FFF_FFF0) == 0x012F_FF30 {
        // BLX register
        b.l(format!("{{ uint32_t t = {}; R[14] = 0x{next:08X}u; return t; }}", rr(rm, addr)));
        b.ends = true;
        b.next_leader = true;
    } else if (w & 0x0FFF_0FF0) == 0x016F_0F10 {
        b.l(format!("R[{rd}] = rt_clz({});", rr(rm, addr)));
    } else if (w & 0x0F90_0FF0) == 0x0100_0050 {
        // QADD / QSUB / QDADD / QDSUB : Rd = Rm op Rn
        let rn = (w >> 16) & 15;
        let op = (w >> 21) & 3;
        let (m, n) = (rr(rm, addr), rr(rn, addr));
        let f = match op { 0 => "rt_qadd", 1 => "rt_qsub", 2 => "rt_qdadd", _ => "rt_qdsub" };
        b.l(format!("R[{rd}] = {f}(c, {m}, {n});"));
    } else if (w & 0x0F90_0090) == 0x0100_0080 {
        dsp_mul(b, addr, w)
    } else if (w & 0x0FBF_0FFF) == 0x010F_0000 {
        let spsr = w & (1 << 22) != 0;
        b.l(format!("R[{rd}] = {};", if spsr { "rt_spsr_get(c)" } else { "rt_cpsr_get(c)" }));
    } else if (w & 0x0FB0_FFF0) == 0x0120_F000 {
        let spsr = w & (1 << 22) != 0;
        let mask = (w >> 16) & 15;
        let v = rr(rm, addr);
        b.l(format!("{}(c, {v}, {mask});", if spsr { "rt_spsr_set" } else { "rt_cpsr_set" }));
    } else if (w & 0x0FF0_00F0) == 0x0120_0070 {
        b.bad = true;
        b.l(format!("rt_undefined(c, 0x{addr:08X}u, 0x{w:08X}u); /* bkpt */"));
    } else {
        b.bad = true;
        b.l(format!("rt_undefined(c, 0x{addr:08X}u, 0x{w:08X}u);"));
    }
}

fn dsp_mul(b: &mut B, addr: u32, w: u32) {
    let op = (w >> 21) & 3;
    let rd = (w >> 16) & 15;
    let rn = (w >> 12) & 15;
    let rs = (w >> 8) & 15;
    let rm = w & 15;
    let x = (w >> 5) & 1;
    let y = (w >> 6) & 1;
    let half = |r: u32, hi: u32| {
        let v = rr(r, addr);
        if hi != 0 { format!("((int32_t)({v}) >> 16)") } else { format!("((int32_t)(int16_t)({v}))") }
    };
    match op {
        0 => b.l(format!("R[{rd}] = rt_add_q(c, (uint32_t)({} * {}), {});", half(rm, x), half(rs, y), rr(rn, addr))),
        1 => {
            let prod = format!("(uint32_t)(((int64_t)(int32_t){} * {}) >> 16)", rr(rm, addr), half(rs, y));
            if x == 0 { b.l(format!("R[{rd}] = rt_add_q(c, {prod}, {});", rr(rn, addr))) }
            else { b.l(format!("R[{rd}] = {prod};")) }
        }
        2 => {
            let (lo, hi) = (rn, rd);
            b.l(format!(
                "{{ int64_t p = (int64_t){} * {}; uint64_t a = ((uint64_t)R[{hi}] << 32) | R[{lo}]; a += (uint64_t)p; R[{lo}] = (uint32_t)a; R[{hi}] = (uint32_t)(a >> 32); }}",
                half(rm, x), half(rs, y)
            ));
        }
        _ => b.l(format!("R[{rd}] = (uint32_t)({} * {});", half(rm, x), half(rs, y))),
    }
}

fn mul(b: &mut B, addr: u32, w: u32) {
    let rd = (w >> 16) & 15;
    let rn = (w >> 12) & 15;
    let rs = (w >> 8) & 15;
    let rm = w & 15;
    let acc = w & (1 << 21) != 0;
    let s = w & (1 << 20) != 0;
    let e = if acc { format!("{} * {} + {}", rr(rm, addr), rr(rs, addr), rr(rn, addr)) } else { format!("{} * {}", rr(rm, addr), rr(rs, addr)) };
    b.l(format!("R[{rd}] = {e};"));
    if s { b.l(format!("c->n = R[{rd}] >> 31; c->z = R[{rd}] == 0;")); }
}

fn mull(b: &mut B, addr: u32, w: u32) {
    let hi = (w >> 16) & 15;
    let lo = (w >> 12) & 15;
    let rs = (w >> 8) & 15;
    let rm = w & 15;
    let signed = w & (1 << 22) != 0;
    let acc = w & (1 << 21) != 0;
    let s = w & (1 << 20) != 0;
    let (m, n) = (rr(rm, addr), rr(rs, addr));
    let prod = if signed { format!("(uint64_t)((int64_t)(int32_t){m} * (int64_t)(int32_t){n})") } else { format!("(uint64_t){m} * (uint64_t){n}") };
    let accs = if acc { format!("p += ((uint64_t)R[{hi}] << 32) | R[{lo}];") } else { String::new() };
    b.l(format!("{{ uint64_t p = {prod}; {accs} R[{lo}] = (uint32_t)p; R[{hi}] = (uint32_t)(p >> 32); {} }}",
        if s { format!("c->n = R[{hi}] >> 31; c->z = (R[{hi}] | R[{lo}]) == 0;") } else { String::new() }));
}

fn swp(b: &mut B, addr: u32, w: u32) {
    let rn = (w >> 16) & 15;
    let rd = (w >> 12) & 15;
    let rm = w & 15;
    let byte = w & (1 << 22) != 0;
    if byte {
        b.l(format!("{{ uint32_t a = {}; uint32_t t = RD8(a); WR8(a, (uint8_t){}); R[{rd}] = t; }}", rr(rn, addr), rr(rm, addr)));
    } else {
        b.l(format!("{{ uint32_t a = {}; uint32_t t = rt_rd32_rot(c, a); WR32(a & ~3u, {}); R[{rd}] = t; }}", rr(rn, addr), rr(rm, addr)));
    }
}

fn ldr_str(b: &mut B, addr: u32, w: u32) {
    let reg_off = w & (1 << 25) != 0;
    let p = w & (1 << 24) != 0;
    let u = w & (1 << 23) != 0;
    let byte = w & (1 << 22) != 0;
    let wb = w & (1 << 21) != 0;
    let load = w & (1 << 20) != 0;
    let rn = (w >> 16) & 15;
    let rd = (w >> 12) & 15;
    let sign = if u { "+" } else { "-" };
    let off = if !reg_off {
        format!("{}u", w & 0xFFF)
    } else {
        let rm = rr(w & 15, addr);
        shift_imm(rm, (w >> 5) & 3, (w >> 7) & 31).0
    };
    let base = rr(rn, addr);
    let mut s = String::from("{ ");
    s += &format!("uint32_t base = {base}; uint32_t off = {off}; uint32_t ea = base {sign} off; ");
    let a = if p { "ea" } else { "base" };
    if load {
        if byte { s += &format!("uint32_t v = RD8({a}); "); } else { s += &format!("uint32_t v = rt_rd32_rot(c, {a}); "); }
    } else {
        let v = if rd == 15 { format!("0x{:08X}u", addr.wrapping_add(8)) } else { format!("R[{rd}]") };
        if byte { s += &format!("WR8({a}, (uint8_t){v}); "); } else { s += &format!("WR32({a} & ~3u, {v}); "); }
    }
    let wbk = !p || wb;
    if wbk && rn != 15 { s += &format!("R[{rn}] = ea; "); }
    if load {
        if rd == 15 {
            s += "return v; }";
            b.l(s);
            b.ends = true;
            return;
        }
        s += &format!("R[{rd}] = v; ");
    }
    s += "}";
    b.l(s);
}

fn half_xfer(b: &mut B, addr: u32, w: u32) {
    let p = w & (1 << 24) != 0;
    let u = w & (1 << 23) != 0;
    let imm = w & (1 << 22) != 0;
    let wb = w & (1 << 21) != 0;
    let load = w & (1 << 20) != 0;
    let rn = (w >> 16) & 15;
    let rd = (w >> 12) & 15;
    let sh = (w >> 5) & 3;
    let sign = if u { "+" } else { "-" };
    let off = if imm { format!("{}u", ((w >> 4) & 0xF0) | (w & 0xF)) } else { rr(w & 15, addr) };
    let mut s = format!("{{ uint32_t base = {}; uint32_t ea = base {sign} {off}; ", rr(rn, addr));
    let a = if p { "ea" } else { "base" };
    match (load, sh) {
        (true, 1) => s += &format!("uint32_t v = RD16({a}); "),
        (true, 2) => s += &format!("uint32_t v = (uint32_t)(int32_t)(int8_t)RD8({a}); "),
        (true, 3) => s += &format!("uint32_t v = (uint32_t)(int32_t)(int16_t)RD16({a}); "),
        (false, 1) => s += &format!("WR16({a}, (uint16_t){}); ", if rd == 15 { format!("0x{:08X}u", addr + 8) } else { format!("R[{rd}]") }),
        (false, 2) => {
            // LDRD
            s += &format!("R[{rd}] = RD32({a} & ~3u); R[{}] = RD32(({a} & ~3u) + 4); ", rd + 1);
        }
        (false, 3) => {
            // STRD
            s += &format!("WR32({a} & ~3u, R[{rd}]); WR32(({a} & ~3u) + 4, R[{}]); ", rd + 1);
        }
        _ => {
            b.bad = true;
            b.l(format!("rt_undefined(c, 0x{addr:08X}u, 0x{w:08X}u);"));
            return;
        }
    }
    if (!p || wb) && rn != 15 { s += &format!("R[{rn}] = ea; "); }
    if load { s += &format!("R[{rd}] = v; "); }
    s += "}";
    b.l(s);
}

fn ldm_stm(b: &mut B, addr: u32, w: u32) {
    let p = w & (1 << 24) != 0;
    let u = w & (1 << 23) != 0;
    let sbit = w & (1 << 22) != 0;
    let wb = w & (1 << 21) != 0;
    let load = w & (1 << 20) != 0;
    let rn = (w >> 16) & 15;
    let list = w & 0xFFFF;
    let n = list.count_ones();
    let mut s = String::from("{ ");
    let base = rr(rn, addr);
    s += &format!("uint32_t base = {base}; ");
    let start = match (u, p) {
        (true, false) => "base".to_string(),
        (true, true) => "base + 4".to_string(),
        (false, false) => format!("base - {} + 4", 4 * n),
        (false, true) => format!("base - {}", 4 * n),
    };
    s += &format!("uint32_t a = {start}; ");
    let newbase = if u { format!("base + {}", 4 * n) } else { format!("base - {}", 4 * n) };
    let mut pc_loaded = false;
    // user-bank transfer (S bit without pc in the list) is not modelled
    let user_bank = sbit && !(load && list & 0x8000 != 0);
    if list == 0 {
        s += "/* empty list */ ";
    }
    if !load && wb && rn != 15 && (list & ((1 << rn) - 1)) != 0 && list & (1 << rn) != 0 {
        // stored base is the updated one when the base is not the first register; rare, keep ARM9 semantics
    }
    for r in 0..16 {
        if list & (1 << r) == 0 { continue; }
        if load {
            if r == 15 { s += "uint32_t pcv = RD32(a); a += 4; "; pc_loaded = true; }
            else if user_bank { s += &format!("*rt_user_reg(c, {r}) = RD32(a); a += 4; "); }
            else { s += &format!("R[{r}] = RD32(a); a += 4; "); }
        } else {
            let v = if r == 15 { format!("0x{:08X}u", addr.wrapping_add(8)) } else if user_bank { format!("(*rt_user_reg(c, {r}))") } else { format!("R[{r}]") };
            s += &format!("WR32(a, {v}); a += 4; ");
        }
    }
    if wb && rn != 15 && !(load && list & (1 << rn) != 0) { s += &format!("R[{rn}] = {newbase}; "); }
    if pc_loaded {
        if sbit { s += "rt_cpsr_from_spsr(c); "; }
        s += "return pcv; }";
        b.l(s);
        b.ends = true;
    } else {
        s += "}";
        b.l(s);
    }
}

fn data_proc(b: &mut B, addr: u32, w: u32) {
    let imm = w & (1 << 25) != 0;
    let op = (w >> 21) & 15;
    let s = w & (1 << 20) != 0;
    let rn = (w >> 16) & 15;
    let rd = (w >> 12) & 15;
    let logical = matches!(op, 0 | 1 | 8 | 9 | 12 | 13 | 14 | 15);

    // operand 2 and shifter carry
    let (op2, carry): (String, String);
    if imm {
        let rot = ((w >> 8) & 15) * 2;
        let v = rotr_imm(w & 0xFF, rot);
        op2 = format!("0x{v:08X}u");
        carry = if rot == 0 { "c->cf".into() } else { format!("{}", v >> 31) };
    } else {
        let rm = rr(w & 15, addr);
        let ty = (w >> 5) & 3;
        if w & 0x10 == 0 {
            let (v, cy) = shift_imm(rm, ty, (w >> 7) & 31);
            op2 = v;
            carry = cy;
        } else {
            let rs = (w >> 8) & 15;
            // register-specified shift: use helper functions (pc reads as +12 in this form, ignored)
            let rmv = if (w & 15) == 15 { format!("0x{:08X}u", addr.wrapping_add(12)) } else { rm };
            op2 = format!("rt_shv({ty}, {rmv}, R[{rs}] & 0xFFu, c->cf)");
            carry = format!("rt_shc({ty}, {rmv}, R[{rs}] & 0xFFu, c->cf)");
        }
    }
    let a = if rn == 15 && !imm && w & 0x10 != 0 { format!("0x{:08X}u", addr.wrapping_add(12)) } else { rr(rn, addr) };

    let mut code = String::from("{ ");
    code += &format!("uint32_t a = {a}; uint32_t b = {op2}; ");
    if s && logical { code += &format!("uint32_t sc = {carry}; "); }
    code += "uint32_t r; ";
    let flags_logic = "c->n = r >> 31; c->z = r == 0; c->cf = sc; ";
    let writes = !(8..=11).contains(&op);
    match op {
        0 | 8 => { code += "r = a & b; "; if s { code += flags_logic; } }
        1 | 9 => { code += "r = a ^ b; "; if s { code += flags_logic; } }
        2 | 10 => { code += if s { "SUB_F(r, a, b, 1u); " } else { "r = a - b; " }; }
        3 => { code += if s { "SUB_F(r, b, a, 1u); " } else { "r = b - a; " }; }
        4 | 11 => { code += if s { "ADD_F(r, a, b, 0u); " } else { "r = a + b; " }; }
        5 => { code += if s { "ADD_F(r, a, b, c->cf);" } else { "r = a + b + c->cf; " }; }
        6 => { code += if s { "SUB_F(r, a, b, c->cf);" } else { "r = a - b - 1u + c->cf; " }; }
        7 => { code += if s { "SUB_F(r, b, a, c->cf);" } else { "r = b - a - 1u + c->cf; " }; }
        12 => { code += "r = a | b; "; if s { code += flags_logic; } }
        13 => { code += "r = b; "; if s { code += flags_logic; } }
        14 => { code += "r = a & ~b; "; if s { code += flags_logic; } }
        _ => { code += "r = ~b; "; if s { code += flags_logic; } }
    }
    // CMP/CMN/TST/TEQ without S are handled earlier as misc instructions; with S they set flags above
    if writes {
        if rd == 15 {
            if s { code += "rt_cpsr_from_spsr(c); "; }
            code += "return r; }";
            b.l(code);
            b.ends = true;
            return;
        }
        code += &format!("R[{rd}] = r; ");
    }
    code += "}";
    b.l(code);
}
