//! An independent oracle of WP-F6 §6.4's plan, written from the brief's formulas in arbitrary-precision integers
//! (`num-bigint`), sharing no code with `uc_rules::quantum`: the ramp's speeds, the law's leg `(n₁, n₂, h, c, N, T)`,
//! every position `Z(n)` and displacement `d(n)`, the emitted peak, and the effective plan after a cut (§6.6).
#![allow(dead_code)]
use num_bigint::BigInt;
use num_traits::{Signed, ToPrimitive, Zero};

fn big(v: i128) -> BigInt {
    BigInt::from(v)
}
/// `n ÷ d` rounded half away from zero, `d > 0`.
fn half_away(n: &BigInt, d: &BigInt) -> BigInt {
    let q = n.abs() / d;
    let r = n.abs() % d;
    let q = if r.clone() * 2 >= *d { q + 1 } else { q };
    if n.is_negative() { -q } else { q }
}
fn floor_div(n: &BigInt, d: &BigInt) -> BigInt {
    let q = n / d;
    if (n % d != BigInt::zero()) && (n.is_negative() != d.is_negative()) { q - 1 } else { q }
}

/// A drive profile in mm/s and mm/s².
#[derive(Clone, Copy, Debug)]
pub struct Drive {
    pub d: i128,
    pub e: i128,
    pub a1: i128,
    pub a2: i128,
}
pub const GOLEM: Drive = Drive { d: 219_200_000_000, e: 1_500_000, a1: 10_246_910_000, a2: 24_495_000_000 };

/// The oracle's plan.
#[derive(Clone, Debug)]
pub struct OraclePlan {
    pub n1: i128,
    pub n2: i128,
    pub h: i128,
    pub c: i128,
    pub n: i128,
    pub t: i128,
    pub l: i128,
    pub v0: i128,
    /// `v(0) … v(top)`.
    pub v: Vec<i128>,
    /// `Z(0) … Z(N)`.
    pub z: Vec<i128>,
}
impl Drive {
    pub fn dv(&self) -> i128 {
        60_000 * self.d
    }
    pub fn ev(&self) -> i128 {
        60_000 * self.e
    }
    /// §6.4's speeds `v(0) … v(top)`.
    pub fn speeds(&self, v0: i128) -> (i128, i128, Vec<i128>) {
        let (dv, ev, a1v) = (self.dv(), self.ev(), 1_000 * self.a1);
        let n1 = if v0 >= ev { 0 } else { (ev - v0 + a1v - 1) / a1v };
        let n2 = half_away(&big(120 * (self.d - self.e)), &big(self.a1 + self.a2)).to_i128().unwrap().max(1);
        let mut v = vec![v0];
        for i in 1..n1 {
            v.push(v0 + i * a1v);
        }
        if n1 > 0 {
            v.push(ev);
        }
        let k = big(dv - ev);
        let hden = big(n2 * n2 * (self.a1 + self.a2));
        for j in 1..=n2 {
            let g = big(2 * self.a1 * n2 * j + (self.a2 - self.a1) * j * j);
            v.push(ev + half_away(&(k.clone() * g), &hden).to_i128().unwrap());
        }
        (n1, n2, v)
    }
    /// The plan for a route of `l` s-units from `v0`: `None` when `N ≥ 2³²`. Positions only when `N` is small enough
    /// to list (`emit`).
    pub fn plan(&self, v0: i128, l: i128, emit: bool) -> Option<OraclePlan> {
        let (n1, n2, v) = self.speeds(v0);
        let top = n1 + n2;
        let mut p = 0i128;
        let mut h = 0;
        for i in 1..=top {
            p += v[i as usize];
            if 2 * p >= l {
                h = i;
                break;
            }
        }
        let (h, c, ph) = if h > 0 {
            (h, 0, p)
        } else {
            let c = (l - 2 * p + self.dv() - 1) / self.dv();
            (top, c, p)
        };
        let n = 2 * h + c;
        if n >= 1 << 32 {
            return None;
        }
        let t = 2 * ph + c * self.dv();
        let mut plan = OraclePlan { n1, n2, h, c, n, t, l, v0, v, z: vec![] };
        if emit {
            let mut wc = 0i128;
            plan.z.push(0);
            for k in 1..=n {
                wc += plan.w(k);
                plan.z.push(plan.z_of(k, wc));
            }
        }
        Some(plan)
    }
}
impl OraclePlan {
    pub fn dv(&self) -> i128 {
        if self.c > 0 { 0 } else { 0 }
    }
    /// `W(k)`.
    pub fn w(&self, k: i128) -> i128 {
        if k <= self.h {
            self.v[k as usize]
        } else if k <= self.h + self.c {
            // The cruise speed is the ramp's top, D_v.
            *self.v.last().unwrap()
        } else {
            self.v[(self.n + 1 - k) as usize]
        }
    }
    /// `Wc(k)` by summation.
    pub fn wc(&self, k: i128) -> i128 {
        (1..=k).map(|i| self.w(i)).sum()
    }
    /// `Z(k)` from `Wc(k)`.
    pub fn z_of(&self, k: i128, wc: i128) -> i128 {
        let (l, t) = (big(self.l), big(self.t));
        if 2 * k <= self.n {
            floor_div(&(l * big(wc)), &t).to_i128().unwrap()
        } else {
            self.l - floor_div(&(l * big(self.t - wc)), &t).to_i128().unwrap()
        }
    }
    pub fn d(&self, k: i128) -> i128 {
        self.z[k as usize] - self.z[k as usize - 1]
    }
    /// The emitted peak.
    pub fn peak(&self) -> i128 {
        (1..=self.n).map(|k| self.d(k)).max().unwrap()
    }
    /// After an Abort at `i` (§6.6): the effective displacements of ticks `i + 1 … N_eff` and `N_eff`.
    pub fn braking(&self, i: i128) -> (Vec<i128>, i128) {
        let top = i.min(self.h);
        let moves: Vec<i128> = (1..=top).rev().map(|j| self.d(j)).collect();
        (moves, i + top)
    }
    /// The drop-out distance along the route after an Abort at `i`.
    pub fn dropped_at(&self, i: i128) -> i128 {
        self.z[i as usize] + self.z[i.min(self.h) as usize]
    }
}

/// The arrival point's error `|A − A*|` (§6.1), `A* = M + R d ÷ |d|`: with `v = A − M`, `|v − R d ÷ |d||² = |v|² + R² −
/// 2R (v · d) ÷ |d|`, the root `|d|` taken to 100 fractional bits in big integers (an error far below one s-unit).
pub fn arrival_error(a: [i128; 3], m: [i128; 3], d: [i128; 3], r: i128) -> f64 {
    let v: Vec<BigInt> = (0..3).map(|i| big(a[i] - m[i])).collect();
    let dd: BigInt = d.iter().map(|x| big(*x) * big(*x)).sum();
    let vv: BigInt = v.iter().map(|x| x * x).sum();
    let vd: BigInt = (0..3).map(|i| v[i].clone() * big(d[i])).sum();
    let root = (dd << 200u32).sqrt(); // |d| · 2¹⁰⁰
    let cross = (big(2 * r) * vd << 100u32) / root;
    let e2 = vv + big(r) * big(r) - cross;
    e2.to_f64().unwrap().max(0.0).sqrt()
}
