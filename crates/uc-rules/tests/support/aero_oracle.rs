//! Independent oracles for WP-F5's aerodynamics (§8 PR 2), shared by the always-on synthetic tests in uc-rules and the
//! archive-gated runs on the real ships (`scviewer-core/tests/aero_live.rs`):
//! - [`Coeffs`]: a flight section's U leaves in ppm by an integer reading of the `f32` bits (row F5-9 reimplemented);
//! - [`curve`]: §5.3's evaluator with every interior comparison an exact `BigInt` rational comparison from the ppm
//!   controls (the knot comparisons and `B_y` in binary64, as F5-8 specifies), and [`root`], a deeper exact bisection;
//! - [`accel`]: the per-step witness oracle, independent code performing §5.4's binary64 steps 2–6 in the same order and
//!   then steps 7–10;
//! - [`Fixed`]: 256-bit fixed point for the unquantised free-fall trajectory (`exp`, `ln` and `sqrt` by series and
//!   Newton), which measures the lattice's accumulated error against a predicted budget.
#![allow(dead_code)]
use num_bigint::BigInt;
use num_traits::{One, Signed, ToPrimitive, Zero};
use uc_pack::flight::Flight;

/// `x` as an exact rational `(numerator, denominator)`, the denominator a power of two.
pub fn exact_f64(x: f64) -> (BigInt, BigInt) {
    let bits = x.to_bits();
    let neg = bits >> 63 == 1;
    let exp = ((bits >> 52) & 0x7ff) as i64;
    let frac = bits & ((1 << 52) - 1);
    let (m, e) = if exp == 0 { (frac, -1074) } else { (frac | 1 << 52, exp - 1075) };
    let m = BigInt::from(m) * if neg { -1 } else { 1 };
    if e >= 0 { (m << e as usize, BigInt::one()) } else { (m, BigInt::one() << (-e) as usize) }
}

/// An `f32`'s bits in ppm, half away from the exact value, by integers (row F5-9).
pub fn ppm(bits: u32) -> i64 {
    let (n, d) = exact_f64(f64::from(f32::from_bits(bits)));
    let n: BigInt = n * BigInt::from(1_000_000);
    let q: BigInt = (n.abs() * 2 + &d) / (d * 2); // half away on the magnitude
    let q = q.to_i64().unwrap();
    if n.is_negative() { -q } else { q }
}

/// The reference model's coefficients, in ppm, and its curves' ppm points.
#[derive(Clone, Debug)]
pub struct Coeffs {
    pub base_lift: i64,
    pub base_drag: i64,
    pub max_pitch_lift: i64,
    pub max_yaw_lift: i64,
    pub max_pitch_drag: i64,
    pub max_yaw_drag: i64,
    pub k: i64,
    pub lift_mult: i64,
    pub drag_mult: i64,
    pub pitch_lift: Vec<[i64; 2]>,
    pub inverted_pitch_lift: Vec<[i64; 2]>,
    pub yaw_lift: Vec<[i64; 2]>,
    pub pitch_drag: Vec<[i64; 2]>,
    pub yaw_drag: Vec<[i64; 2]>,
    pub mass_g: i64,
}
impl Coeffs {
    pub fn of(f: &Flight) -> Coeffs {
        let a = &f.ext.as_ref().expect("schema 2").ifcs.atmospheric_flight.aerodynamics;
        let pts = |c: &uc_pack::flight::ext::Curve| c.points.0.iter().map(|p| [ppm(p[0].0), ppm(p[1].0)]).collect();
        Coeffs {
            base_lift: f.aero.base_lift_ppm,
            base_drag: f.aero.base_drag_ppm,
            max_pitch_lift: ppm(a.max_pitch_lift_coefficient.0),
            max_yaw_lift: ppm(a.max_yaw_lift_coefficient.0),
            max_pitch_drag: ppm(a.max_pitch_drag_coefficient.0),
            max_yaw_drag: ppm(a.max_yaw_drag_coefficient.0),
            k: ppm(a.lift_induced_drag_reduction_factor.0),
            lift_mult: f.aero.lift_multiplier_ppm,
            drag_mult: f.aero.drag_multiplier_ppm,
            pitch_lift: pts(&a.pitch_lift_coefficient),
            inverted_pitch_lift: pts(&a.inverted_pitch_lift_coefficient),
            yaw_lift: pts(&a.yaw_lift_coefficient),
            pitch_drag: pts(&a.pitch_drag_coefficient),
            yaw_drag: pts(&a.yaw_drag_coefficient),
            mass_g: f.mass_g,
        }
    }
}

fn f(ppm: i64) -> f64 {
    ppm as f64 / 1_000_000.0
}

/// `x(t) − x` for a segment's ppm controls at the rational `t = j ÷ 2ⁱ`, as an exact sign.
fn sign_at(p: [i64; 4], j: &BigInt, i: usize, x: f64) -> i32 {
    let den_t = BigInt::one() << i;
    let m = &den_t - j;
    let three = BigInt::from(3);
    let n = &m * &m * &m * p[0] + &three * &m * &m * j * p[1] + &three * &m * j * j * p[2] + j * j * j * p[3];
    // x(t) = n ÷ (10⁶ · 2³ⁱ); x = xn ÷ xd.
    let (xn, xd) = exact_f64(x);
    let lhs = n * &xd;
    let rhs = xn * BigInt::from(1_000_000) * (BigInt::one() << (3 * i));
    match lhs.cmp(&rhs) {
        std::cmp::Ordering::Less => -1,
        std::cmp::Ordering::Equal => 0,
        std::cmp::Ordering::Greater => 1,
    }
}

/// The parameter §5.4's bisection names for `x` on a segment with ppm x controls `p`, as `(j, i)` meaning `j ÷ 2ⁱ`:
/// `steps` exact steps, returning at an exact zero; else the final bracket's midpoint.
pub fn parameter(p: [i64; 4], x: f64, steps: usize) -> (BigInt, usize) {
    let (mut lo, mut hi) = (BigInt::zero(), BigInt::one());
    for i in 1..=steps {
        lo <<= 1;
        hi <<= 1;
        let j: BigInt = (&lo + &hi) >> 1;
        match sign_at(p, &j, i, x) {
            0 => return (j, i),
            s if s < 0 => lo = j,
            _ => hi = j,
        }
    }
    (lo + hi, steps + 1)
}

/// A deeper exact bisection: the root's bracket `[lo, lo + 1] ÷ 2^steps` (or the exact dyadic root).
pub fn root(p: [i64; 4], x: f64, steps: usize) -> (BigInt, usize) {
    parameter(p, x, steps)
}

/// `B_y(t)` in binary64, as §5.4 writes it.
pub fn by(y: [f64; 4], t: f64) -> f64 {
    let n = 1.0 - t;
    let (b0, b1, b2, b3) = (n * n * n, 3.0 * (n * n * t), 3.0 * (n * t * t), t * t * t);
    ((b0 * y[0] + b1 * y[1]) + b2 * y[2]) + b3 * y[3]
}

/// §5.3's curve at `x` from its ppm points.
pub fn curve(points: &[[i64; 2]], x: f64) -> f64 {
    let knots: Vec<[i64; 2]> = points.iter().skip(1).step_by(3).copied().collect();
    let last = knots.len() - 1;
    if x <= f(knots[0][0]) {
        return f(knots[0][1]);
    }
    if x >= f(knots[last][0]) {
        return f(knots[last][1]);
    }
    for k in &knots {
        if x == f(k[0]) {
            return f(k[1]);
        }
    }
    let s = (0..last).find(|&s| f(knots[s][0]) < x && x < f(knots[s + 1][0])).unwrap();
    let ctrl: Vec<[i64; 2]> = points[3 * s + 1..3 * s + 5].to_vec();
    let (j, i) = parameter([ctrl[0][0], ctrl[1][0], ctrl[2][0], ctrl[3][0]], x, 50);
    let t = j.to_f64().unwrap() / 2f64.powi(i as i32);
    by([f(ctrl[0][1]), f(ctrl[1][1]), f(ctrl[2][1]), f(ctrl[3][1])], t)
}

/// The per-step oracle (§5.4): the body-frame acceleration, µm/s², for the lattice airflow `u` (v-units) in air of
/// `density` mg/m³.
pub fn accel(c: &Coeffs, u: [i128; 3], density: i64) -> [i64; 3] {
    if density == 0 {
        return [0; 3];
    }
    // Step 1: mm/s half away, then the cap: L = ⌈√Σ⌉; beyond 2²⁴ each component × 2²⁴ ÷ L, truncated.
    let half_away = |v: i128| {
        let q = (v.abs() + 30_000) / 60_000;
        if v < 0 { -q } else { q }
    };
    let mut mm = u.map(half_away);
    let sq: u128 = mm.iter().map(|v| (v * v) as u128).sum();
    let mut l = sq.isqrt();
    if l * l < sq {
        l += 1;
    }
    if l > 1 << 24 {
        mm = mm.map(|v| v * (1 << 24) / l as i128);
    }
    if mm == [0; 3] {
        return [0; 3];
    }
    let mass = c.mass_g as f64 / 1_000.0;
    let rho = density as f64 / 1_000_000.0;
    let [x, y, z] = mm.map(|v| v as f64 / 1_000.0);
    let s2 = (x * x + y * y) + z * z;
    let q = (0.5 * rho) * s2;
    let s = libm::sqrt(s2);
    let unit = [x / s, y / s, z / s];
    let alpha = -libm::atan2(z, x);
    let beta = -libm::atan2(y, x);
    let an = (alpha / core::f64::consts::FRAC_PI_2).clamp(-1.0, 1.0);
    let bn = (beta / core::f64::consts::FRAC_PI_2).clamp(-1.0, 1.0);
    let p = curve(if an >= 0.0 { &c.pitch_lift } else { &c.inverted_pitch_lift }, an.abs());
    let yl = curve(&c.yaw_lift, bn.abs());
    let pd = curve(&c.pitch_drag, an.abs());
    let yd = curve(&c.yaw_drag, bn.abs());
    let sigma = if an > 0.0 { 1.0 } else if an < 0.0 { -1.0 } else { 0.0 };
    let cl = ((libm::cos(alpha) * libm::cos(beta)) * f(c.base_lift) + (sigma * p) * f(c.max_pitch_lift)) + yl * f(c.max_yaw_lift);
    let lift = (cl * q) * f(c.lift_mult);
    let clm = cl * f(c.lift_mult);
    let induced = ((clm * clm) * q) / (f(c.k) * f(c.k));
    let bracket = ((f(c.base_drag) * q + induced) + (pd * f(c.max_pitch_drag)) * q) + (yd * f(c.max_yaw_drag)) * q;
    let bracket = if bracket > 0.0 { bracket } else { 0.0 };
    let drag = bracket * f(c.drag_mult);
    let lz = libm::round((lift / mass) * 1_000_000.0) as i128;
    let d = unit.map(|v| libm::round(-(((drag / mass) * 1_000_000.0) * v)) as i128);
    let mut out = [0i128; 3];
    for i in 0..3 {
        out[i] = if u[i] > 0 {
            d[i].max(-u[i]).min(0)
        } else if u[i] < 0 {
            d[i].min(-u[i]).max(0)
        } else {
            0
        };
    }
    out[2] += lz;
    out.map(|v| v.clamp(-(1 << 40), 1 << 40) as i64)
}

/// A real number in fixed point with 256 fractional bits (the free-fall oracle's arithmetic).
#[derive(Clone, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub struct Fixed(pub BigInt);
pub const BITS: usize = 256;
impl Fixed {
    pub fn int(v: i64) -> Fixed {
        Fixed(BigInt::from(v) << BITS)
    }
    pub fn ratio(n: i128, d: i128) -> Fixed {
        Fixed((BigInt::from(n) << BITS) / BigInt::from(d))
    }
    pub fn from_f64(x: f64) -> Fixed {
        let (n, d) = exact_f64(x);
        Fixed((n << BITS) / d)
    }
    pub fn add(&self, o: &Fixed) -> Fixed {
        Fixed(&self.0 + &o.0)
    }
    pub fn sub(&self, o: &Fixed) -> Fixed {
        Fixed(&self.0 - &o.0)
    }
    pub fn mul(&self, o: &Fixed) -> Fixed {
        Fixed((&self.0 * &o.0) >> BITS)
    }
    pub fn div(&self, o: &Fixed) -> Fixed {
        Fixed((&self.0 << BITS) / &o.0)
    }
    pub fn neg(&self) -> Fixed {
        Fixed(-&self.0)
    }
    pub fn to_f64(&self) -> f64 {
        // Through 2⁻⁶⁴ steps: exact enough for reports and budgets.
        (&self.0 >> (BITS - 64)).to_f64().unwrap() / 2f64.powi(64)
    }
    /// `eˣ` by halving the argument until it is small, the Taylor series, then squaring back.
    pub fn exp(&self) -> Fixed {
        let one = Fixed::int(1);
        let mut halvings = 0;
        let mut r = self.clone();
        while r.0.abs() > (BigInt::one() << (BITS - 8)) {
            r = Fixed(r.0 >> 1);
            halvings += 1;
        }
        let mut term = one.clone();
        let mut sum = one.clone();
        for n in 1..80 {
            term = term.mul(&r).div(&Fixed::int(n));
            if term.0.is_zero() {
                break;
            }
            sum = sum.add(&term);
        }
        for _ in 0..halvings {
            sum = sum.mul(&sum);
        }
        sum
    }
    /// `ln x` by Newton's iteration on `exp`.
    pub fn ln(&self) -> Fixed {
        let mut y = Fixed::from_f64(self.to_f64().ln());
        for _ in 0..8 {
            let e = y.exp();
            y = y.add(&Fixed::int(2).mul(&self.sub(&e)).div(&self.add(&e)));
        }
        y
    }
    pub fn sqrt(&self) -> Fixed {
        Fixed((&self.0 << BITS).sqrt())
    }
}
