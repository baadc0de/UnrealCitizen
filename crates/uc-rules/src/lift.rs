//! WP-F8 §6.3: the lift's leg plan (F8-13) and its ground contact (F8-17), both exact integer arithmetic.
//!
//! - **The leg plan** (WP-P5 Q1): integrate the speed as a function of distance from each end, then sample the
//!   closed form at 60 Hz. The carriage and its riders use the resulting integer offsets.
//! - **The ground contact's box cast** (finding r39-a1): in the ship's frame, the carriage box rebased on its lower
//!   corner, the leg along one pack axis, each candidate triangle carried in by F4's integer carry; the separating-axis
//!   test over the three box normals, the triangle's normal and the nine edge–axis products, entries and exits exact
//!   rationals compared by cross-multiplication in [`I384`]. A start overlap (flush included) is never counted; a hit
//!   counts only with `n̂ · d̂ ≤ −0.1`, decided exactly (`a · d < 0` and `100 (a · e_k)² ≥ |a|²`).

use crate::position::{PER_MM, PER_UM};
use uc_core::executor::TICK_HZ;

const UNITS_PER_METRE: f64 = (1_000 * PER_MM) as f64;
const TICKS_PER_SECOND: f64 = TICK_HZ as f64;

struct Ramp {
    base: f64,
    slope: f64,
    travel: f64,
    time: f64,
}

impl Ramp {
    fn new(segment: f64, speed: f64, ease: f64, available: f64) -> Self {
        let length = ease.max(0.1).min(segment);
        let base = 0.01 * segment;
        let slope = (speed - base) / length;
        let travel = length.min(available);
        // Integrate 1 / (base + slope * distance). log1p and expm1 also resolve short ramps.
        let time = if slope == 0.0 { travel / base } else { libm::log1p(slope * travel / base) / slope };
        Self { base, slope, travel, time }
    }

    fn position(&self, t: f64) -> f64 {
        let x = if self.slope == 0.0 { self.base * t } else { self.base * libm::expm1(self.slope * t) / self.slope };
        x.min(self.travel)
    }
}

/// The lift's elapsed-time curve. A fixed number of operations gives any sample, including after restore.
pub(crate) struct Plan {
    length: i128,
    up: Ramp,
    down: Ramp,
    cruise_end: f64,
    cruise_origin: i128,
    cruise_step: i128,
}

impl Plan {
    /// A positive leg between two offsets, with the path nodes in s-units and the pack's speed and easing.
    pub(crate) fn new(from: i64, to: i64, stops: &[i64], v: u32, e: u32) -> Self {
        let travel = i128::from(to) - i128::from(from);
        let length = travel.abs();
        let mut first = length;
        let mut last = length;
        for &stop in stops {
            let from_start = (i128::from(stop) - i128::from(from)) * travel.signum();
            let from_end = length - from_start;
            if from_start > 0 && from_end > 0 {
                first = first.min(from_start);
                last = last.min(from_end);
            }
        }
        let distance = length as f64 / UNITS_PER_METRE;
        let speed = f64::from(v) / 1_000_000.0;
        let ease = f64::from(e) / 1_000_000.0;
        // StarCitizen.exe 4.10.201.48085 sub_143e5cfa0, sub_143e68b30 and sub_143e76860.
        // Start and end use their adjacent segments. On an overlap the start ramp runs first.
        let up = Ramp::new(first as f64 / UNITS_PER_METRE, speed, ease, distance);
        let remaining = distance - up.travel;
        let down = Ramp::new(last as f64 / UNITS_PER_METRE, speed, ease, remaining);
        let cruise_end = up.time + (remaining - down.travel) / speed;
        // During cruise, adding an exact lattice step keeps the transport at or below its speed bound.
        let cruise_origin = if up.slope == 0.0 { 0 } else { libm::floor((up.travel - speed * up.time) * UNITS_PER_METRE) as i128 };
        let cruise_step = PER_UM / i128::from(TICK_HZ) * i128::from(v);
        Self { length, up, down, cruise_end, cruise_origin, cruise_step }
    }

    fn duration(&self) -> f64 {
        self.cruise_end + self.down.time
    }

    /// First tick at or after the exact stop.
    pub fn ticks(&self) -> u32 {
        libm::ceil(self.duration() * TICKS_PER_SECOND) as u32
    }

    /// Offset in s-units, rounded toward the start of the leg.
    pub fn s(&self, tick: u64) -> i128 {
        let t = tick as f64 / TICKS_PER_SECOND;
        if tick == 0 {
            return 0;
        }
        if tick >= u64::from(self.ticks()) {
            return self.length;
        }
        let cruise = self.cruise_origin + i128::from(tick) * self.cruise_step;
        if t < self.up.time {
            if self.up.slope == 0.0 {
                return i128::from(tick) * self.cruise_step;
            }
            let x = (self.up.position(t) * UNITS_PER_METRE) as i128;
            // Preserve the tangent bound across rounding at the cruise join.
            if self.up.slope > 0.0 { x.max(cruise) } else { x }
        } else if t < self.cruise_end || self.down.slope == 0.0 {
            cruise
        } else {
            let x = self.length - libm::ceil(self.down.position(self.duration() - t) * UNITS_PER_METRE) as i128;
            if self.down.slope > 0.0 { x.min(cruise) } else { x }
        }
    }
}

/// Bound an arrival's final step after its leg endpoints have been replaced by the stationary row.
/// A ramp can occupy the whole last segment, and its base speed is 1/100 of that segment per second.
pub(crate) fn final_step_bound(v: u32, span: i64) -> i128 {
    let base_step = (span as u64).div_ceil(100 * u64::from(TICK_HZ));
    (PER_UM / i128::from(TICK_HZ) * i128::from(v)).max(i128::from(base_step))
}

/// A signed 384-bit integer, two's complement in six little-endian 64-bit limbs (the box cast's widths, §6.3).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct I384([u64; 6]);
#[allow(clippy::should_implement_trait)]
impl I384 {
    pub const ZERO: I384 = I384([0; 6]);
    pub fn from_i128(v: i128) -> I384 {
        let lo = v as u128;
        let fill = if v < 0 { u64::MAX } else { 0 };
        I384([lo as u64, (lo >> 64) as u64, fill, fill, fill, fill])
    }
    pub fn negative(self) -> bool {
        self.0[5] >> 63 == 1
    }
    pub fn neg(self) -> I384 {
        let mut out = [0u64; 6];
        let mut carry = 1u128;
        for (o, l) in out.iter_mut().zip(self.0) {
            let s = u128::from(!l) + carry;
            *o = s as u64;
            carry = s >> 64;
        }
        I384(out)
    }
    pub fn add(self, o: I384) -> I384 {
        let mut out = [0u64; 6];
        let mut carry = 0u128;
        for k in 0..6 {
            let s = u128::from(self.0[k]) + u128::from(o.0[k]) + carry;
            out[k] = s as u64;
            carry = s >> 64;
        }
        I384(out)
    }
    pub fn sub(self, o: I384) -> I384 {
        self.add(o.neg())
    }
    fn magnitude(self) -> [u64; 6] {
        if self.negative() { self.neg().0 } else { self.0 }
    }
    /// The product, truncated to 384 bits (the cast's operands keep it below 2³⁰⁰).
    pub fn mul(self, o: I384) -> I384 {
        let (a, b) = (self.magnitude(), o.magnitude());
        let mut out = [0u64; 6];
        for i in 0..6 {
            let mut carry = 0u128;
            for j in 0..6 - i {
                let t = u128::from(out[i + j]) + u128::from(a[i]) * u128::from(b[j]) + carry;
                out[i + j] = t as u64;
                carry = t >> 64;
            }
        }
        let p = I384(out);
        if self.negative() != o.negative() { p.neg() } else { p }
    }
    pub fn signum(self) -> i32 {
        if self.negative() {
            -1
        } else if self.0 == [0; 6] {
            0
        } else {
            1
        }
    }
    /// The value as binary64 (the walker geometry's exact fallback, `walk::geom`): limbs summed from the most
    /// significant, each step rounded; a relative error of a few ulps, deterministic.
    pub fn to_f64(self) -> f64 {
        let m = self.magnitude();
        let v = m.iter().rev().fold(0.0f64, |acc, &l| acc * 18_446_744_073_709_551_616.0 + l as f64);
        if self.negative() { -v } else { v }
    }
}
impl PartialOrd for I384 {
    fn partial_cmp(&self, other: &Self) -> Option<std::cmp::Ordering> {
        Some(self.cmp(other))
    }
}
impl Ord for I384 {
    fn cmp(&self, other: &Self) -> std::cmp::Ordering {
        match (self.negative(), other.negative()) {
            (true, false) => std::cmp::Ordering::Less,
            (false, true) => std::cmp::Ordering::Greater,
            _ => self.0.iter().rev().cmp(other.0.iter().rev()),
        }
    }
}

/// An exact fraction `num ÷ den` with `den > 0`.
#[derive(Clone, Copy, Debug)]
struct Frac {
    num: I384,
    den: I384,
}
impl Frac {
    fn cmp(&self, o: &Frac) -> std::cmp::Ordering {
        self.num.mul(o.den).cmp(&o.num.mul(self.den))
    }
}

fn cross(a: [i128; 3], b: [i128; 3]) -> [i128; 3] {
    [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
}
fn diff(a: [i128; 3], b: [i128; 3]) -> [i128; 3] {
    [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
}
/// A dot product of an axis (components up to 2¹⁰³) with a point, a width or the leg (up to 2⁵¹), exact.
fn dot_wide(a: [i128; 3], b: [i128; 3]) -> I384 {
    (0..3).fold(I384::ZERO, |s, k| s.add(I384::from_i128(a[k]).mul(I384::from_i128(b[k]))))
}

/// One counted hit of the box cast: its entry fraction `t = num ÷ den`.
#[derive(Clone, Copy, Debug)]
pub struct BoxHit {
    pub num: I384,
    pub den: I384,
}

/// The box cast of one triangle (§6.3 (i)–(iv)): the box spans `[0, w]` per axis (rebased on its lower corner), the
/// triangle's vertices are rebased likewise, the leg is `l` s-units along pack axis `k`. `None` for a start overlap, a
/// miss, or a hit the filter rejects.
pub fn box_cast(w: [i128; 3], tri: [[i128; 3]; 3], k: usize, l: i128) -> Option<BoxHit> {
    let n = cross(diff(tri[1], tri[0]), diff(tri[2], tri[0]));
    if n == [0; 3] {
        return None;
    }
    let mut axes: Vec<[i128; 3]> = vec![[1, 0, 0], [0, 1, 0], [0, 0, 1], n];
    for e in [diff(tri[1], tri[0]), diff(tri[2], tri[1]), diff(tri[0], tri[2])] {
        for m in 0..3 {
            let mut u = [0; 3];
            u[m] = 1;
            let c = cross(e, u);
            if c != [0; 3] {
                axes.push(c);
            }
        }
    }
    let mut d = [0i128; 3];
    d[k] = l;
    // Latest entry and earliest exit, as fractions; `None` entry is −∞, `None` exit +∞.
    let mut entry: Option<(Frac, usize)> = None;
    let mut ties: Vec<usize> = Vec::new();
    let mut exit: Option<Frac> = None;
    let mut start_overlap = true;
    for (ai, a) in axes.iter().enumerate() {
        let p: Vec<I384> = tri.iter().map(|v| dot_wide(*a, *v)).collect();
        let tmin = *p.iter().min().unwrap();
        let tmax = *p.iter().max().unwrap();
        // The box's interval and the speed in I384 (review of PR #107, Kimi finding 1: `a_m w_m` reaches about 2¹⁴⁸ and
        // `a · d` 2¹⁴¹ at the admitted widths).
        let aw: Vec<I384> = (0..3).map(|m| I384::from_i128(a[m]).mul(I384::from_i128(w[m]))).collect();
        let bmin = aw.iter().fold(I384::ZERO, |s, p| if p.negative() { s.add(*p) } else { s });
        let bmax = aw.iter().fold(I384::ZERO, |s, p| if p.negative() { s } else { s.add(*p) });
        if !(bmax >= tmin && bmin <= tmax) {
            start_overlap = false;
        }
        let s = dot_wide(*a, d);
        let (lo_gap, hi_gap) = if s.signum() == 0 {
            if bmax >= tmin && bmin <= tmax {
                continue;
            }
            return None;
        } else if !s.negative() {
            (tmin.sub(bmax), tmax.sub(bmin))
        } else {
            (tmax.sub(bmin), tmin.sub(bmax))
        };
        let den = if s.negative() { s.neg() } else { s };
        let sign = |g: I384| if s.negative() { g.neg() } else { g };
        let en = Frac { num: sign(lo_gap), den };
        let ex = Frac { num: sign(hi_gap), den };
        match &entry {
            None => {
                entry = Some((en, ai));
                ties = vec![ai];
            }
            Some((cur, _)) => match en.cmp(cur) {
                std::cmp::Ordering::Greater => {
                    entry = Some((en, ai));
                    ties = vec![ai];
                }
                std::cmp::Ordering::Equal => ties.push(ai),
                std::cmp::Ordering::Less => {}
            },
        }
        if exit.as_ref().is_none_or(|x| ex.cmp(x) == std::cmp::Ordering::Less) {
            exit = Some(ex);
        }
    }
    if start_overlap {
        return None;
    }
    let (t_e, _) = entry?;
    let one = Frac { num: I384::from_i128(1), den: I384::from_i128(1) };
    let zero = Frac { num: I384::ZERO, den: I384::from_i128(1) };
    if t_e.cmp(&zero) == std::cmp::Ordering::Less
        || t_e.cmp(&one) == std::cmp::Ordering::Greater
        || exit.is_some_and(|x| t_e.cmp(&x) == std::cmp::Ordering::Greater)
    {
        return None;
    }
    // (iv): the triangle's normal when among the tied axes, else the first tied axis in the fixed order.
    let winner = if ties.contains(&3) { 3 } else { ties[0] };
    let a = axes[winner];
    let s = dot_wide(a, d);
    let a = if s.signum() > 0 { a.map(|c| -c) } else { a };
    let s = dot_wide(a, d);
    if s.signum() >= 0 {
        return None;
    }
    let ak = I384::from_i128(a[k]);
    let norm = (0..3).fold(I384::ZERO, |acc, m| acc.add(I384::from_i128(a[m]).mul(I384::from_i128(a[m]))));
    if I384::from_i128(100).mul(ak.mul(ak)) < norm {
        return None;
    }
    Some(BoxHit { num: t_e.num, den: t_e.den })
}

/// Whether hit `a` comes before hit `b` (exact).
pub fn earlier(a: &BoxHit, b: &BoxHit) -> bool {
    a.num.mul(b.den) < b.num.mul(a.den)
}

/// The contact travel `c = ⌊t · L_a⌋` s-units (F8-17), exact: the least integer search on `q · den ≤ num · L_a`.
pub fn contact_travel(hit: &BoxHit, l_a: i128) -> i128 {
    let target = hit.num.mul(I384::from_i128(l_a));
    let (mut lo, mut hi) = (0i128, l_a);
    while lo < hi {
        let mid = lo + (hi - lo + 1) / 2;
        if I384::from_i128(mid).mul(hit.den) <= target {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    lo
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_c2_legs() {
        let (v, e) = (3_500_000, 5_100_000);
        let stops = [0, 24_390_000_000, 50_940_000_000];
        for (from, to, seconds, ticks, after_one_second) in [
            (stops[1], stops[2], 10.327629387, 620, 0.105143196853),
            (stops[0], stops[1], 10.126117751, 608, 0.096652331718),
            (stops[0], stops[2], 12.735412624, 765, 0.096652331718),
            (stops[2], stops[0], 12.735412624, 765, 0.105143196853),
            (stops[1], 2_912_400_000, 9.562518447, 574, 0.085186177752),
        ] {
            let p = Plan::new(from, to, &stops, v, e);
            assert_eq!(p.ticks(), ticks);
            assert!((p.duration() - seconds).abs() < 1e-8);
            assert!((p.s(60) as f64 / UNITS_PER_METRE - after_one_second).abs() < 1e-9);
        }
    }

    #[test]
    fn the_reclaimer_leg() {
        let p = Plan::new(0, 47_728_800_000, &[], 3_500_000, 5_000_000);
        assert_eq!(p.ticks(), 640);
        assert!((p.duration() - 10.651450388).abs() < 1e-8);
        assert!((p.s(60) as f64 / UNITS_PER_METRE - 0.189190890243).abs() < 1e-9);
    }

    #[test]
    fn the_plan_is_monotone_and_stops_exactly() {
        for &(l, v, e) in &[
            (26_550_000_000, 3_500_000, 5_100_000),
            (1, 500_000, 25_000),
            (230_400_000_000, 10_000_000, 10_000_000),
            (230_400_000_000, 500_000, 100_000), // base speed greater than the authored speed
            (180_000_000_000, 500_000, 100_000), // equal speeds
            (350_000_000, 500_000, 0), // the client's easing floor
        ] {
            let p = Plan::new(0, l, &[], v, e);
            let n = u64::from(p.ticks());
            assert_eq!(p.s(0), 0);
            assert_eq!(p.s(n), i128::from(l));
            assert_eq!(p.s(n + 1), i128::from(l));
            let step_max = final_step_bound(v, l);
            for j in 1..=n {
                let step = p.s(j) - p.s(j - 1);
                assert!((0..=step_max).contains(&step), "leg {l} tick {j}: step {step}, max {step_max}");
            }
        }
    }

    #[test]
    fn i384_arithmetic() {
        let a = I384::from_i128(-(1i128 << 100));
        let b = I384::from_i128(1i128 << 120);
        let p = a.mul(b);
        assert!(p.negative());
        assert_eq!(p.neg().mul(I384::from_i128(1)), I384::from_i128(1i128 << 100).mul(b));
        assert!(a < b && p < a);
        assert_eq!(a.add(a.neg()), I384::ZERO);
    }

    /// A box descending onto a floor below it: hit at the gap's fraction; a flush start is a start overlap; a wall
    /// the box grazes (its normal across the leg) is filtered out.
    #[test]
    fn the_box_cast() {
        let w = [1_000, 1_000, 1_000];
        let floor = [[-5_000, -5_000, -100], [5_000, -5_000, -100], [0, 5_000, -100]];
        let hit = box_cast(w, floor, 2, -1_000).expect("a floor below");
        assert_eq!(contact_travel(&hit, 1_000), 100);
        let flush = [[-5_000, -5_000, 0], [5_000, -5_000, 0], [0, 5_000, 0]];
        assert!(box_cast(w, flush, 2, -1_000).is_none());
        let wall = [[1_010, -5_000, -5_000], [1_010, 5_000, -5_000], [1_010, 0, 5_000]];
        assert!(box_cast(w, wall, 2, -1_000).is_none());
        assert!(box_cast(w, floor, 2, -50).is_none());
    }

    /// Review of PR #107 (Kimi, finding 1): the box's projections `a_m w_m` and the speed `a · d` exceed 128 bits at the
    /// admitted widths (the brief's `< 2¹⁴¹` speed and `< 2¹⁵⁶` gaps). The oracle is scale invariance: a cast scaled by
    /// 2³⁸ (box, triangle and leg) meets the triangle at the same fraction — the scaled floor's normal is about 2⁹⁸, its
    /// box projection about 2¹⁴⁸ and its speed about 2¹⁴⁶ — over random small casts, the hits and misses unchanged.
    #[test]
    fn the_box_cast_past_128_bits() {
        let mut seed = 0x5e_ed0f_b0c5_u64;
        let mut next = |m: i128| {
            seed ^= seed << 13;
            seed ^= seed >> 7;
            seed ^= seed << 17;
            (seed % (2 * m as u64 + 1)) as i128 - m
        };
        let k = 38;
        let (mut hits, mut wide) = (0, 0);
        for _ in 0..6_000 {
            let w = [1 + next(500).abs(), 1 + next(500).abs(), 1 + next(500).abs()];
            let base = next(1_500);
            let tri: [[i128; 3]; 3] = std::array::from_fn(|_| [next(2_000), next(2_000), base + next(300)]);
            let axis = (next(1).unsigned_abs() as usize + 2) % 3;
            let l = next(2_000);
            if l == 0 {
                continue;
            }
            let small = box_cast(w, tri, axis, l);
            let big = box_cast(w.map(|v| v << k), tri.map(|p| p.map(|v| v << k)), axis, l << k);
            assert_eq!(small.is_some(), big.is_some(), "{w:?} {tri:?} axis {axis} leg {l}");
            if let (Some(s), Some(b)) = (small, big) {
                assert!(!earlier(&s, &b) && !earlier(&b, &s), "the same fraction: {w:?} {tri:?} axis {axis} leg {l}");
                hits += 1;
                let n = cross(diff(tri[1], tri[0]), diff(tri[2], tri[0])).map(|c| c << (2 * k));
                if n.iter().zip(w).any(|(c, wm)| (c.unsigned_abs() as f64) * ((wm << k) as f64) > 2f64.powi(127)) {
                    wide += 1;
                }
            }
        }
        assert!(hits > 100 && wide > 100, "hits {hits}, past 128 bits {wide}");
    }
}
