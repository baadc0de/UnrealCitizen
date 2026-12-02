//! The reference model's aerodynamics (WP-F5 §5.3–5.4): the client's whole-ship lift and drag law over the flight
//! controller's `AerodynamicsParams`, from flight schema 2 (`StarCitizen.exe 4.10.201.48085 sub_1447ebed0`; parameter
//! layout `sub_1447fc6a0`; the dynamic pressure `sub_1447e7630`; the airflow frame `sub_1447b2cf0`). The implementation
//! is our own. It sits behind the seam: only the reference model calls it, and a later model replaces it (D21).
//! - **Admission** (§5.3, row F5-9): the U leaves' `f32` bits become ppm, half away from the exact value, once per
//!   asset; every coefficient and multiplier in `[0, 10¹⁰]` ppm, `liftInducedDragReductionFactor` in `[1, 10¹⁰]`; each
//!   curve non-empty, whole triples, at most 63 points, in its domain, knots strictly increasing and every segment
//!   monotone in x (exact integers). A refusal names the ship and the curve's path.
//! - **The law** in the body frame, pack axes (x forward, y right, z up): `q = ½ρ|u|²`, `α = −atan2(u_z, u_x)`,
//!   `β = −atan2(u_y, u_x)`, normalised by π/2 and clamped for the curves; `C_L = cos α cos β · baseLift + sign(α̂)
//!   P(|α̂|) · maxPitchLift + Y(|β̂|) · maxYawLift`; lift `C_L q · liftMultiplier` along +Z; drag
//!   `[baseDrag q + L² ÷ (k² q) + P_d · maxPitchDrag q + Y_d · maxYawDrag q]₊ · dragMultiplier` against the airflow.
//! - **Declared parts** (§5.3, register rows): lift along local +Z; the Bézier evaluator and curve admission; the
//!   induced-drag guard by cancellation, `(C_L · liftMultiplier)² q ÷ k²`; the drag bracket clamped at 0; the gear
//!   retracted (no gear term); the root part mass; `stallSpeedModifier` and every other carried field unused.
//! - **One evaluation order** (§5.4, row F5-8): the airflow rounded half away to mm/s and capped at 2²⁴ mm/s (F5-7);
//!   binary64 in exactly the written expressions; each term rounded on its own and converted saturating; the drag
//!   clamped against the lattice airflow per body axis; the exact sum; saturation at ±2⁴⁰ µm/s².
//! - **The curve evaluator** (§5.3 part 2, row F5-11): the ends and every knot by binary64 comparison; strictly between
//!   two knots, a bisection on the segment's x whose every step is decided by the exact sign of `x(t) − x` in 256-bit
//!   integers from the admitted ppm controls, the dyadic midpoint and the query's own bits; an exact zero returns at
//!   once, else 50 steps; then `B_y` in binary64 at the chosen dyadic parameter.
use super::envelope::cap;
use super::num::{I256, div_half_away};
use crate::position::V_PER_MM_S;
use uc_pack::flight::Flight;
use uc_pack::flight::ext::{Curve as PackCurve, NonNeg};

/// The largest coefficient or multiplier, ppm (§5.3 "Coefficient admission": 10,000).
pub const COEFFICIENT_MAX_PPM: i64 = 10_000_000_000;
/// A curve point's x and y domains, ppm (§5.3 "Curve admission").
pub const CURVE_X_MAX_PPM: i64 = 2_000_000;
pub const CURVE_Y_MAX_PPM: i64 = 10_000_000;
/// The airspeed cap (row F5-7), mm/s: 16.8 km/s.
pub const AIRSPEED_CAP_MM_S: i64 = 1 << 24;
/// The output bound per component (row F5-8), µm/s².
pub const ACCEL_MAX: i128 = 1 << 40;
/// The bisection's steps (§5.4): a 2⁻⁵⁰ bracket.
pub const BISECTION_STEPS: u32 = 50;

/// A U leaf's `f32` bits in ppm, half away from the exact value (row F5-9). The product of an `f32` and 10⁶ is exact in
/// binary64 (at most 38 significant bits), so `libm::round` rounds the exact value once; beyond `i64` it saturates,
/// which every range refuses.
pub fn ppm_of_bits(bits: u32) -> i64 {
    libm::round(f64::from(f32::from_bits(bits)) * 1_000_000.0) as i64
}
/// A ppm integer in binary64: `c as f64 ÷ 10⁶`, a division (never a multiplication by a reciprocal).
fn real(ppm: i64) -> f64 {
    ppm as f64 / 1_000_000.0
}

/// An admitted curve: its points as ppm `(x, y)`, in `(in-handle, knot, out-handle)` triples.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Curve {
    pub points: Vec<[i64; 2]>,
}

impl Curve {
    /// §5.3's curve admission, in exact integers on the ppm points. `what` names the curve in a refusal.
    pub fn admit(c: &PackCurve, what: &str) -> Result<Curve, String> {
        let points: Vec<[i64; 2]> = c.points.0.iter().map(|p| [ppm_of_bits(p[0].0), ppm_of_bits(p[1].0)]).collect();
        let n = points.len();
        if n == 0 || n % 3 != 0 || n > uc_pack::flight::ext::CURVE_POINTS_MAX {
            return Err(format!("curve {what} has {n} points: it needs whole (in, knot, out) triples, 3 to 63"));
        }
        // `unsigned_abs`: a saturated i64::MIN (the most negative f32s) has no i64 absolute value (code review r1).
        let outside = |v: i64, max: i64| v.unsigned_abs() > max.unsigned_abs();
        if let Some(p) = points.iter().find(|p| outside(p[0], CURVE_X_MAX_PPM) || outside(p[1], CURVE_Y_MAX_PPM)) {
            return Err(format!("curve {what} has the point ({}, {}) ppm outside x ±2×10⁶, y ±10⁷", p[0], p[1]));
        }
        let curve = Curve { points };
        for k in 0..curve.knots() - 1 {
            let [p0, p1, p2, p3] = curve.segment_x(k);
            if p3 <= p0 {
                return Err(format!("curve {what}: knot {} does not lie after knot {k} in x", k + 1));
            }
            // x'(s) = 3 (a (1 − s)² + 2 b s (1 − s) + c s²) ≥ 0 on [0, 1] exactly when a ≥ 0, c ≥ 0, and b ≥ 0 or
            // b² ≤ a c.
            let (a, b, c) = (i128::from(p1 - p0), i128::from(p2 - p1), i128::from(p3 - p2));
            if a < 0 || c < 0 || (b < 0 && b * b > a * c) {
                return Err(format!("curve {what}: segment {k} is not monotone in x (a {a}, b {b}, c {c} ppm)"));
            }
        }
        Ok(curve)
    }

    pub fn knots(&self) -> usize {
        self.points.len() / 3
    }
    fn knot(&self, k: usize) -> [i64; 2] {
        self.points[3 * k + 1]
    }
    /// Segment `k`'s control x values: knot `k`, its out-handle, knot `k + 1`'s in-handle, knot `k + 1`.
    pub fn segment_x(&self, k: usize) -> [i64; 4] {
        [3 * k + 1, 3 * k + 2, 3 * k + 3, 3 * k + 4].map(|i| self.points[i][0])
    }
    fn segment_y(&self, k: usize) -> [f64; 4] {
        [3 * k + 1, 3 * k + 2, 3 * k + 3, 3 * k + 4].map(|i| real(self.points[i][1]))
    }

    /// The curve at `x` (§5.3 part 2, §5.4): at or beyond an end, that end's knot y; equal to a knot's x (binary64), that
    /// knot's y; otherwise the exact bisection inside the one segment strictly containing `x`.
    pub fn eval(&self, x: f64) -> f64 {
        let n = self.knots();
        let kx = |k: usize| real(self.knot(k)[0]);
        let ky = |k: usize| real(self.knot(k)[1]);
        if x <= kx(0) {
            return ky(0);
        }
        if x >= kx(n - 1) {
            return ky(n - 1);
        }
        if let Some(k) = (0..n).find(|&k| x == kx(k)) {
            return ky(k);
        }
        let k = (0..n - 1).find(|&k| kx(k) < x && x < kx(k + 1)).expect("x lies strictly between two knots");
        let (lo, hi, steps) = bisect(self.segment_x(k), x);
        bezier_y(self.segment_y(k), dyadic(lo, hi, steps))
    }
}

/// The parameter a bisection ends at, `(lo + hi) ÷ 2^(steps + 1)` after `steps` steps, or the midpoint it stopped at.
/// Exact in binary64: below 2⁵² over a power of two.
fn dyadic(lo: u64, hi: u64, steps: u32) -> f64 {
    (lo + hi) as f64 / (1u64 << (steps + 1)) as f64
}

/// The exact-sign bisection of §5.4 on a segment with control x values `p` (ppm) for the query `x` (binary64, in
/// `[0, 1]`). Returns `(lo, hi, steps)`, the parameter being `(lo + hi) ÷ 2^(steps + 1)`: after 50 steps the final
/// bracket's midpoint; an exact zero at a tested midpoint `j ÷ 2ⁱ` returns
/// `(j, j, i)`, which names that midpoint. Public for the tests' parameter checks.
pub fn bisect(p: [i64; 4], x: f64) -> (u64, u64, u32) {
    debug_assert!((0.0..=1.0).contains(&x));
    // x = M · 2^E exactly, M the integer significand.
    let bits = x.to_bits();
    let exp = ((bits >> 52) & 0x7ff) as i32;
    let frac = bits & ((1 << 52) - 1);
    let (m_x, e_x) = if exp == 0 { (frac, -1074) } else { (frac | 1 << 52, exp - 1075) };
    let term = |a: u64, b: u64, coef: u64, ctrl: i64| -> I256 {
        // a² · b · coef · |ctrl| with the sign of ctrl (a, b ≤ 2⁵⁰).
        let mag = I256::from_u128(u128::from(a) * u128::from(a)).mul_u64(b).mul_u64(coef).mul_u64(ctrl.unsigned_abs());
        if ctrl < 0 { mag.neg() } else { mag }
    };
    let (mut lo, mut hi) = (0u64, 1u64);
    for i in 1..=BISECTION_STEPS {
        lo <<= 1;
        hi <<= 1;
        let j = (lo + hi) / 2;
        let m = (1u64 << i) - j;
        // N = m³ P₀ + 3 m² j P₁ + 3 m j² P₂ + j³ P₃, so x(t) = N ÷ (10⁶ · 2³ⁱ); |N| < 2¹⁷¹.
        let n = term(m, m, 1, p[0]).add(term(m, j, 3, p[1])).add(term(j, m, 3, p[2])).add(term(j, j, 1, p[3]));
        let c = 3 * i as i32 + e_x;
        let mx = u128::from(m_x) * 1_000_000;
        let sign = if c >= 0 {
            n.sub(I256::from_u128(mx).shl(c as u32)).signum()
        } else if c >= -75 {
            n.shl((-c) as u32).sub(I256::from_u128(mx)).signum()
        } else if n != I256::ZERO {
            n.signum()
        } else {
            -i32::from(m_x != 0)
        };
        match sign {
            0 => return (j, j, i),
            s if s < 0 => lo = j,
            _ => hi = j,
        }
    }
    (lo, hi, BISECTION_STEPS)
}

/// `B_y(t)` in binary64 (§5.4): with `n = 1 − t`, `((b₀ y₀ + b₁ y₁) + b₂ y₂) + b₃ y₃`, `b₀ = n n n`,
/// `b₁ = 3 (n n t)`, `b₂ = 3 (n t t)`, `b₃ = t t t`, left to right.
pub fn bezier_y(y: [f64; 4], t: f64) -> f64 {
    let n = 1.0 - t;
    let b0 = n * n * n;
    let b1 = 3.0 * (n * n * t);
    let b2 = 3.0 * (n * t * t);
    let b3 = t * t * t;
    ((b0 * y[0] + b1 * y[1]) + b2 * y[2]) + b3 * y[3]
}

/// The reference model's aerodynamic parameters, admitted once per asset (§5.3): ppm coefficients, the five curves and
/// the root part mass.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Aero {
    pub base_lift: i64,
    pub base_drag: i64,
    pub max_pitch_lift: i64,
    pub max_yaw_lift: i64,
    pub max_pitch_drag: i64,
    pub max_yaw_drag: i64,
    /// Admitted and carried; the gear is retracted (§5.3 part 4), so the law never reads it.
    pub landing_gear_drag: i64,
    /// `liftInducedDragReductionFactor`.
    pub induced_factor: i64,
    pub lift_multiplier: i64,
    pub drag_multiplier: i64,
    pub pitch_lift: Curve,
    pub inverted_pitch_lift: Curve,
    pub yaw_lift: Curve,
    pub pitch_drag: Curve,
    pub yaw_drag: Curve,
    /// The root part mass (§5.3 part 5).
    pub mass_g: i64,
}

impl Aero {
    /// Admit a ship's aerodynamics from its flight section, which must be of schema 2 (§5.2). Every refusal names the
    /// ship and the field.
    pub fn admit(f: &Flight) -> Result<Aero, String> {
        let ship = &f.hull;
        let ext = f.ext.as_ref().ok_or_else(|| format!("ship {ship}: its flight section is not of schema 2"))?;
        let a = &ext.ifcs.atmospheric_flight.aerodynamics;
        const AP: &str = "atmosphericFlightParams.aerodynamicsParams";
        let ranged = |what: &str, v: i64, lo: i64| -> Result<i64, String> {
            if (lo..=COEFFICIENT_MAX_PPM).contains(&v) {
                Ok(v)
            } else {
                Err(format!("ship {ship}: {what} is {v} ppm, outside [{lo}, 10¹⁰]"))
            }
        };
        let coefficient = |what: &str, bits: NonNeg| ranged(&format!("{AP}.{what}"), ppm_of_bits(bits.0), 0);
        let curve = |what: &str, c: &PackCurve| Curve::admit(c, &format!("{AP}.{what}")).map_err(|e| format!("ship {ship}: {e}"));
        Ok(Aero {
            base_lift: ranged(&format!("{AP}.baseLiftCoefficient"), f.aero.base_lift_ppm, 0)?,
            base_drag: ranged(&format!("{AP}.baseDragCoefficient"), f.aero.base_drag_ppm, 0)?,
            max_pitch_lift: coefficient("maxPitchLiftCoefficient", a.max_pitch_lift_coefficient)?,
            max_yaw_lift: coefficient("maxYawLiftCoefficient", a.max_yaw_lift_coefficient)?,
            max_pitch_drag: coefficient("maxPitchDragCoefficient", a.max_pitch_drag_coefficient)?,
            max_yaw_drag: coefficient("maxYawDragCoefficient", a.max_yaw_drag_coefficient)?,
            landing_gear_drag: coefficient("landingGearDragCoefficient", a.landing_gear_drag_coefficient)?,
            induced_factor: ranged(
                &format!("{AP}.liftInducedDragReductionFactor"),
                ppm_of_bits(a.lift_induced_drag_reduction_factor.0),
                1,
            )?,
            lift_multiplier: ranged("liftMultiplier", f.aero.lift_multiplier_ppm, 0)?,
            drag_multiplier: ranged("dragMultiplier", f.aero.drag_multiplier_ppm, 0)?,
            pitch_lift: curve("pitchLiftCoefficient", &a.pitch_lift_coefficient)?,
            inverted_pitch_lift: curve("invertedPitchLiftCoefficient", &a.inverted_pitch_lift_coefficient)?,
            yaw_lift: curve("yawLiftCoefficient", &a.yaw_lift_coefficient)?,
            pitch_drag: curve("pitchDragCoefficient", &a.pitch_drag_coefficient)?,
            yaw_drag: curve("yawDragCoefficient", &a.yaw_drag_coefficient)?,
            mass_g: if f.mass_g > 0 { f.mass_g } else { return Err(format!("ship {ship}: its mass is not positive")) },
        })
    }

    /// The aerodynamic acceleration in the body frame, µm/s² (v-units per tick), for the lattice airflow `u` (the
    /// body-frame velocity minus the wind, v-units, row 6) in air of `density_mg` mg/m³ (§5.4's one order, row F5-8).
    /// Exactly zero at zero density and at zero airspeed after rounding to mm/s.
    pub fn acceleration(&self, u: [i128; 3], density_mg: i64) -> [i64; 3] {
        if density_mg <= 0 {
            return [0; 3];
        }
        // 1. The airflow in mm/s, half away, then F4's never-overshooting cap (row F5-7). |u| < 2⁶⁶ v-units here.
        let mm = cap(u.map(|c| div_half_away(c, i128::from(V_PER_MM_S)) as i64), AIRSPEED_CAP_MM_S);
        if mm == [0; 3] {
            return [0; 3];
        }
        // 2.–6. binary64, each expression as written, left to right.
        let m = self.mass_g as f64 / 1_000.0;
        let rho = density_mg as f64 / 1_000_000.0;
        let [ux, uy, uz] = mm.map(|c| c as f64 / 1_000.0);
        let s2 = (ux * ux + uy * uy) + uz * uz;
        let q = (0.5 * rho) * s2;
        let s = libm::sqrt(s2);
        let uh = [ux / s, uy / s, uz / s];
        let alpha = -libm::atan2(uz, ux);
        let beta = -libm::atan2(uy, ux);
        let ah = (alpha / core::f64::consts::FRAC_PI_2).clamp(-1.0, 1.0);
        let bh = (beta / core::f64::consts::FRAC_PI_2).clamp(-1.0, 1.0);
        let p = if ah >= 0.0 { &self.pitch_lift } else { &self.inverted_pitch_lift }.eval(ah.abs());
        let y = self.yaw_lift.eval(bh.abs());
        let pd = self.pitch_drag.eval(ah.abs());
        let yd = self.yaw_drag.eval(bh.abs());
        let sigma = if ah > 0.0 {
            1.0
        } else if ah < 0.0 {
            -1.0
        } else {
            0.0
        };
        let (base_lift, base_drag) = (real(self.base_lift), real(self.base_drag));
        let (max_pitch_lift, max_yaw_lift) = (real(self.max_pitch_lift), real(self.max_yaw_lift));
        let (max_pitch_drag, max_yaw_drag) = (real(self.max_pitch_drag), real(self.max_yaw_drag));
        let (lift_multiplier, drag_multiplier, k) =
            (real(self.lift_multiplier), real(self.drag_multiplier), real(self.induced_factor));
        let cl = ((libm::cos(alpha) * libm::cos(beta)) * base_lift + (sigma * p) * max_pitch_lift) + y * max_yaw_lift;
        let lift = (cl * q) * lift_multiplier;
        let clm = cl * lift_multiplier;
        let induced = ((clm * clm) * q) / (k * k);
        let raw = ((base_drag * q + induced) + (pd * max_pitch_drag) * q) + (yd * max_yaw_drag) * q;
        let bracket = if raw < 0.0 { 0.0 } else { raw };
        let drag = bracket * drag_multiplier;
        let lift_z = (lift / m) * 1_000_000.0;
        let delta = uh.map(|c| -(((drag / m) * 1_000_000.0) * c));
        // 7. Each term rounded on its own, converted saturating (no NaN can occur, §5.3).
        let lift_z = libm::round(lift_z) as i128;
        let delta = delta.map(|d| libm::round(d) as i128);
        // 8. The drag clamped against the lattice airflow, signed; 9. the exact sum; 10. the saturation.
        let clamped: [i128; 3] = std::array::from_fn(|i| match u[i] {
            v if v > 0 => delta[i].clamp(-v, 0),
            v if v < 0 => delta[i].clamp(0, -v),
            _ => 0,
        });
        let sum = [clamped[0], clamped[1], clamped[2] + lift_z];
        sum.map(|v| v.clamp(-ACCEL_MAX, ACCEL_MAX) as i64)
    }
}
