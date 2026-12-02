//! The plan (WP-F6 §6.4): the client's travel envelope with its breakpoints on whole ticks, the shortest whole-tick leg
//! of that law that covers the route, scaled down to the route's length, and its effective form after an Abort (§6.6).
//! Every value is an exact integer: speeds in v-units (1/60 µm/s, one s-unit a tick), distances in s-units.
//! - The ramp's speeds `v(i)` in closed form from `i` alone (rows F6-2 to F6-4): stage one `v₀ + i a₁` clamped to `E_v`
//!   at `n₁`; stage two `E_v + round_half_away(K G(j) ÷ H)` over `n₂` ticks, one 256-bit [`mul_div`] each.
//! - The law's leg `W`, its cumulative `Wc` and total `T` (row F6-5): ramp `h` ticks, cruise `c` ticks at `D_v`, the
//!   ramp mirrored.
//! - Positions `Z(n) = ⌊L Wc(n) ÷ T⌋`, mirrored in the second half, one 256-bit [`mul_div`] each.
use crate::flight::num::{Rounding, div_half_away, mul_div};

/// v-units per mm/s and µm/s² per mm/s².
pub const V_PER_MM_S: i128 = 60_000;
pub const A_PER_MM_S2: i128 = 1_000;

/// Operation counts of a leg's step (§12 "No spatial work, bounded work"): closed-form speeds, 256-bit divisions and
/// progress steps. Never part of the state.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Ops {
    pub speeds: u64,
    pub divisions: u64,
    pub progress: u64,
}

/// A profile's law in lattice units (§6.4 "Units").
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Law {
    pub d_mm: i128,
    pub e_mm: i128,
    pub a1_mm: i128,
    pub a2_mm: i128,
    /// `D_v`, `E_v`: v-units; `a₁`: v-units a tick.
    pub d_v: i128,
    pub e_v: i128,
    pub a1: i128,
}
impl Law {
    pub fn new(d_mm: i64, e_mm: i64, a1_mm: i64, a2_mm: i64) -> Law {
        let (d_mm, e_mm, a1_mm, a2_mm) = (i128::from(d_mm), i128::from(e_mm), i128::from(a1_mm), i128::from(a2_mm));
        Law { d_mm, e_mm, a1_mm, a2_mm, d_v: V_PER_MM_S * d_mm, e_v: V_PER_MM_S * e_mm, a1: A_PER_MM_S2 * a1_mm }
    }
    /// `n₁ = ⌈(E_v − v₀) ÷ a₁⌉`, 0 when `v₀ = E_v` (row F6-2).
    pub fn n1(&self, v0: i128) -> u64 {
        let gap = (self.e_v - v0).max(0);
        ((gap + self.a1 - 1) / self.a1) as u64
    }
    /// `n₂ = max(1, round_half_away(120 (D − E) ÷ (A₁ + A₂)))` (row F6-3).
    pub fn n2(&self) -> u64 {
        div_half_away(120 * (self.d_mm - self.e_mm), self.a1_mm + self.a2_mm).max(1) as u64
    }
    /// The ramp from `v₀` (with the stored `n₁`, `n₂`).
    pub fn ramp(&self, v0: i128, n1: u64, n2: u64) -> Ramp {
        let n2i = i128::from(n2 as i64);
        Ramp {
            law: *self,
            v0,
            n1,
            n2,
            k: (self.d_v - self.e_v) as u128,
            h_den: (n2i * n2i * (self.a1_mm + self.a2_mm)) as u128,
        }
    }
    pub fn ramp_from(&self, v0: i128) -> Ramp {
        self.ramp(v0, self.n1(v0), self.n2())
    }
}

/// A ramp's closed form (§6.4 "Speeds in closed form").
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Ramp {
    pub law: Law,
    pub v0: i128,
    pub n1: u64,
    pub n2: u64,
    /// `K = D_v − E_v` and `H = n₂² (A₁ + A₂)`.
    k: u128,
    h_den: u128,
}
impl Ramp {
    pub fn top(&self) -> u64 {
        self.n1 + self.n2
    }
    /// `G(j) = 2 A₁ n₂ j + (A₂ − A₁) j²`, non-negative on `0 … n₂`.
    fn g(&self, j: u64) -> u128 {
        let (j, n2) = (i128::from(j as i64), i128::from(self.n2 as i64));
        (2 * self.law.a1_mm * n2 * j + (self.law.a2_mm - self.law.a1_mm) * j * j) as u128
    }
    /// `v(i)`, `0 ≤ i ≤ top`; `v(0) = v₀`. Past the top, `D_v` (the cruise; restore's `v_E`, §8.2).
    pub fn speed(&self, i: u64, ops: &mut Ops) -> i128 {
        ops.speeds += 1;
        if i == 0 {
            self.v0
        } else if i < self.n1 {
            self.v0 + i128::from(i as i64) * self.law.a1
        } else if i <= self.top() {
            let j = i - self.n1;
            if j == 0 {
                return self.law.e_v;
            }
            ops.divisions += 1;
            self.law.e_v + mul_div(self.k, self.g(j), self.h_den, Rounding::HalfAway) as i128
        } else {
            self.law.d_v
        }
    }
    /// `P(i) = Σ_{1 ≤ t ≤ i} v(t)`, one pass.
    pub fn distance(&self, i: u64) -> i128 {
        let mut ops = Ops::default();
        (1..=i).map(|t| self.speed(t, &mut ops)).sum()
    }
}

/// Why a plan is refused (refusal 13, §9).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum PlanError {
    /// `N = 2h + c ≥ 2³²`.
    TooLong,
}

/// The law's leg for a route (§6.4): `(n₁, n₂, h, c, T)` and the route length `L`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Plan {
    pub ramp: Ramp,
    pub h: u32,
    pub c: u32,
    /// `T = Wc(N) = 2 P(h) + c D_v`.
    pub t: i128,
    pub length: i128,
    /// `P(h)`, the ramp's distance (so `Wc(h)`).
    pub ramp_distance: i128,
}
impl Plan {
    /// The shortest whole-tick leg of the law that reaches `L` (§6.4 "The law's leg"), from `v₀`. `L ≥ 1`.
    pub fn new(law: &Law, v0: i128, length: i128) -> Result<Plan, PlanError> {
        Self::with_ramp(law.ramp_from(v0), length)
    }
    pub fn with_ramp(ramp: Ramp, length: i128) -> Result<Plan, PlanError> {
        let mut ops = Ops::default();
        let top = ramp.top();
        let mut p = 0i128;
        for i in 1..=top {
            p += ramp.speed(i, &mut ops);
            if 2 * p >= length {
                return Ok(Plan { ramp, h: i as u32, c: 0, t: 2 * p, length, ramp_distance: p });
            }
        }
        // The cruise: `c = ⌈(L − 2 P(top)) ÷ D_v⌉ ≥ 1`, in `u128` before any narrowing.
        let rest = (length - 2 * p) as u128;
        let d = ramp.law.d_v as u128;
        let c = rest.div_ceil(d);
        let n = 2 * u128::from(top) + c;
        if n >= 1 << 32 {
            return Err(PlanError::TooLong);
        }
        Ok(Plan { ramp, h: top as u32, c: c as u32, t: 2 * p + (c as i128) * ramp.law.d_v, length, ramp_distance: p })
    }
    /// `N = 2h + c`, in `u64`.
    pub fn n(&self) -> u64 {
        2 * u64::from(self.h) + u64::from(self.c)
    }
    /// `W(n)`, `1 ≤ n ≤ N` (closed form).
    pub fn w(&self, n: u64, ops: &mut Ops) -> i128 {
        let (h, c) = (u64::from(self.h), u64::from(self.c));
        if n <= h {
            self.ramp.speed(n, ops)
        } else if n <= h + c {
            self.ramp.law.d_v
        } else {
            self.ramp.speed((self.n() - n) + 1, ops)
        }
    }
    /// `Wc(n)` (one pass over at most `h` ramp ticks; the cruise in closed form).
    pub fn wc(&self, n: u64) -> i128 {
        let (h, c) = (u64::from(self.h), u64::from(self.c));
        if n <= h {
            self.ramp.distance(n)
        } else if n <= h + c {
            self.ramp_distance + i128::from((n - h) as i64) * self.ramp.law.d_v
        } else {
            self.t - self.ramp.distance(self.n() - n)
        }
    }
    /// `Z(n)` from `Wc(n)` (row F6-5): `⌊L Wc ÷ T⌋` when `2n ≤ N`, else `L − ⌊L (T − Wc) ÷ T⌋`.
    pub fn z(&self, n: u64, wc: i128, ops: &mut Ops) -> i128 {
        ops.divisions += 1;
        let (l, t) = (self.length as u128, self.t as u128);
        if 2 * n <= self.n() {
            mul_div(l, wc as u128, t, Rounding::Floor) as i128
        } else {
            self.length - mul_div(l, (self.t - wc) as u128, t, Rounding::Floor) as i128
        }
    }
    /// `d(n) = Z(n) − Z(n − 1)`, `1 ≤ n ≤ N` (a pass; tests and restore).
    pub fn d(&self, n: u64) -> i128 {
        let mut ops = Ops::default();
        let wc = self.wc(n);
        self.z(n, wc, &mut ops) - self.z(n - 1, wc - self.w(n, &mut ops), &mut ops)
    }
    /// The largest speed of the law at its turn: `v(h)` (ramp) or `D_v` (cruise): `W_max`.
    pub fn w_max(&self) -> i128 {
        if self.c == 0 { self.ramp.speed(u64::from(self.h), &mut Ops::default()) } else { self.ramp.law.d_v }
    }
    /// `N_eff` for a cut `i = cut − 1` (§6.6): `2i` within the ramp, `i + h` in the cruise; `N` without a cut.
    pub fn n_eff(&self, cut: u32) -> u64 {
        match cut {
            0 => self.n(),
            cut => {
                let i = u64::from(cut - 1);
                if i <= u64::from(self.h) { 2 * i } else { i + u64::from(self.h) }
            }
        }
    }
    /// The ramp index whose distance the unwinding cursor `wb` holds at `index` after a cut at `i` (§6.6): `min(i, h)`
    /// at `index = i`, falling by one each braking tick, 0 at `N_eff`.
    pub fn unwound(&self, cut: u32, index: u64) -> u64 {
        let i = u64::from(cut - 1);
        let h = u64::from(self.h);
        if i <= h { 2 * i - index } else { h + i - index }
    }
    /// The distance moved along the route at `index`, `Z(index)` without a cut, `Z(i) + Z(min(i, h)) − Z(r)` with one
    /// (`r` the unwound index, §6.6), from the stored `w` and `wb`.
    pub fn travelled(&self, cut: u32, index: u64, w: i128, wb: i128, ops: &mut Ops) -> i128 {
        if cut == 0 {
            return self.z(index, w, ops);
        }
        let i = u64::from(cut - 1);
        let top = i.min(u64::from(self.h));
        let r = self.unwound(cut, index);
        let wtop = if top == i { w } else { self.ramp_distance };
        self.z(i, w, ops) + self.z(top, wtop, ops) - self.z(r, wb, ops)
    }
    /// One tick of the effective plan from `index` (§6.5 step 1, §6.6): the displacement `u` and the new `(w, wb)`.
    pub fn advance(&self, cut: u32, index: u64, w: i128, wb: i128, ops: &mut Ops) -> (i128, i128, i128) {
        if cut == 0 {
            let n = index + 1;
            let w2 = w + self.w(n, ops);
            let u = self.z(n, w2, ops) - self.z(index, w, ops);
            (u, w2, wb)
        } else {
            let r = self.unwound(cut, index);
            let wb2 = wb - self.ramp.speed(r, ops);
            let u = self.z(r, wb, ops) - self.z(r - 1, wb2, ops);
            (u, w, wb2)
        }
    }
    /// The effective displacement of the tick just moved (tick `index ≥ 1`), from the stored `w` and `wb` (§8.1
    /// `speed_mm_s`, §8.2's velocity check).
    pub fn last(&self, cut: u32, index: u64, w: i128, wb: i128, ops: &mut Ops) -> i128 {
        if cut == 0 || index < u64::from(cut) {
            let wp = w - self.w(index, ops);
            self.z(index, w, ops) - self.z(index - 1, wp, ops)
        } else {
            let r = self.unwound(cut, index) + 1;
            let wb_prev = wb + self.ramp.speed(r, ops);
            self.z(r, wb_prev, ops) - self.z(r - 1, wb, ops)
        }
    }
    /// The segment of the tick just moved (§8.1 `phase`): stage one 1, stage two 2, cruise 3, braking 4.
    pub fn phase(&self, cut: u32, index: u64) -> u32 {
        let (h, c) = (u64::from(self.h), u64::from(self.c));
        if cut != 0 && index >= u64::from(cut) {
            4
        } else if index <= h {
            if index <= self.ramp.n1 { 1 } else { 2 }
        } else if index <= h + c {
            3
        } else {
            4
        }
    }
    /// `(w, wb)` at `index` for a leg with this cut (§8.2 "Transit, progress": recomputed by one pass).
    pub fn cursors(&self, cut: u32, index: u64) -> (i128, i128) {
        if cut == 0 {
            return (self.wc(index), 0);
        }
        let i = u64::from(cut - 1);
        (self.wc(i), self.ramp.distance(self.unwound(cut, index)))
    }
    /// `u_abort` for a cut at `i ≥ 1` from the stored `w = Wc(i)`, which a cut leg keeps (§6.6): `d(i) = Z(i) − Z(i − 1)`
    /// with `Wc(i − 1) = w − W(i)`, one closed-form speed and two 256-bit divisions; `v₀` at `i = 0`.
    pub fn abort_speed_from(&self, i: u64, w: i128, ops: &mut Ops) -> i128 {
        if i == 0 { self.ramp.v0 } else { self.last(0, i, w, 0, ops) }
    }
    /// `u_abort` for a cut at `i` (§5.3, §6.6): `d(i)`, and `v₀` at `i = 0`; a pass over the ramp (tests, restore).
    pub fn abort_speed(&self, i: u64) -> i128 {
        if i == 0 { self.ramp.v0 } else { self.d(i) }
    }
}

/// `a_max` (§6.4): the largest ramp acceleration at the leg's turn that exists, over `i ∈ {h − 1, h, h + 1}` with
/// `1 ≤ i ≤ top`.
pub fn a_max(plan: &Plan) -> i128 {
    let mut ops = Ops::default();
    let top = plan.ramp.top() as i64;
    let h = i64::from(plan.h);
    [h - 1, h, h + 1]
        .into_iter()
        .filter(|&i| 1 <= i && i <= top)
        .map(|i| plan.ramp.speed(i as u64, &mut ops) - plan.ramp.speed(i as u64 - 1, &mut ops))
        .max()
        .expect("n₂ ≥ 1, so the set is never empty")
}
