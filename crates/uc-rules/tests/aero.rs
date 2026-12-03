//! WP-F5 PR 2's aerodynamics at the model level (`docs/work-packages/WP-F5-gravity-atmosphere.md` §8 "PR 2"): the drag
//! and lift cases against the independent per-step oracle (`support/aero_oracle.rs`), bit for bit; the curve evaluator
//! and its exact bisection; curve and coefficient admission. The cases that need the integrator, the density law, the
//! free fall and terminal speed are in `atmosphere.rs`; the substitute's damping in `substitute.rs`.
#[path = "support/aero_oracle.rs"]
mod oracle;

use num_bigint::BigInt;
use num_traits::ToPrimitive;
use oracle::Coeffs;
use std::sync::Arc;
use uc_pack::flight::ext::{List, NonNeg, Signed};
use uc_pack::{Body, Bundle, Pack, Section};
use uc_rules::flight::aero::{self, Aero, Curve};
use uc_rules::flight::{Demand, Environment, FlightModel, Kinematics, Linear, Params, Quat, Reference};
use uc_rules::{Content, Requirements};

const MM: i128 = 60_000;

/// A synthetic aerodynamic model in ppm, built as both the rules' `Aero` and the oracle's `Coeffs`.
#[derive(Clone)]
struct Spec {
    base_lift: i64,
    base_drag: i64,
    max_pitch_lift: i64,
    max_yaw_lift: i64,
    max_pitch_drag: i64,
    max_yaw_drag: i64,
    k: i64,
    lift_mult: i64,
    drag_mult: i64,
    pitch_lift: Vec<[i64; 2]>,
    inverted_pitch_lift: Vec<[i64; 2]>,
    yaw_lift: Vec<[i64; 2]>,
    pitch_drag: Vec<[i64; 2]>,
    yaw_drag: Vec<[i64; 2]>,
    mass_g: i64,
}
/// A single triple: a constant curve.
fn constant(y: i64) -> Vec<[i64; 2]> {
    vec![[-100_000, y], [0, y], [100_000, y]]
}
/// Everything zero but `k = 1` (the smallest admitted) and a 1 kg mass: each witness sets what it needs.
fn zero() -> Spec {
    Spec {
        base_lift: 0,
        base_drag: 0,
        max_pitch_lift: 0,
        max_yaw_lift: 0,
        max_pitch_drag: 0,
        max_yaw_drag: 0,
        k: 1_000_000,
        lift_mult: 1_000_000,
        drag_mult: 1_000_000,
        pitch_lift: constant(0),
        inverted_pitch_lift: constant(0),
        yaw_lift: constant(0),
        pitch_drag: constant(0),
        yaw_drag: constant(0),
        mass_g: 1_000,
    }
}
impl Spec {
    fn rules(&self) -> Aero {
        let c = |p: &Vec<[i64; 2]>| Curve { points: p.clone() };
        Aero {
            base_lift: self.base_lift,
            base_drag: self.base_drag,
            max_pitch_lift: self.max_pitch_lift,
            max_yaw_lift: self.max_yaw_lift,
            max_pitch_drag: self.max_pitch_drag,
            max_yaw_drag: self.max_yaw_drag,
            landing_gear_drag: 0,
            induced_factor: self.k,
            lift_multiplier: self.lift_mult,
            drag_multiplier: self.drag_mult,
            pitch_lift: c(&self.pitch_lift),
            inverted_pitch_lift: c(&self.inverted_pitch_lift),
            yaw_lift: c(&self.yaw_lift),
            pitch_drag: c(&self.pitch_drag),
            yaw_drag: c(&self.yaw_drag),
            mass_g: self.mass_g,
        }
    }
    fn oracle(&self) -> Coeffs {
        Coeffs {
            base_lift: self.base_lift,
            base_drag: self.base_drag,
            max_pitch_lift: self.max_pitch_lift,
            max_yaw_lift: self.max_yaw_lift,
            max_pitch_drag: self.max_pitch_drag,
            max_yaw_drag: self.max_yaw_drag,
            k: self.k,
            lift_mult: self.lift_mult,
            drag_mult: self.drag_mult,
            pitch_lift: self.pitch_lift.clone(),
            inverted_pitch_lift: self.inverted_pitch_lift.clone(),
            yaw_lift: self.yaw_lift.clone(),
            pitch_drag: self.pitch_drag.clone(),
            yaw_drag: self.yaw_drag.clone(),
            mass_g: self.mass_g,
        }
    }
    /// The rules' result, asserted equal to the oracle's, bit for bit.
    fn accel(&self, u: [i128; 3], density: i64) -> [i64; 3] {
        let got = self.rules().acceleration(u, density);
        assert_eq!(got, oracle::accel(&self.oracle(), u, density), "F5-8 and the oracle, u = {u:?}, ρ = {density}");
        got
    }
}

fn fixture() -> uc_pack::flight::Flight {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).unwrap()
}
/// The synthetic Golem-like ship (the uc-pack fixture), admitted by the rules.
fn golem_like() -> (Aero, Coeffs) {
    let f = fixture();
    (Aero::admit(&f).unwrap(), Coeffs::of(&f))
}
/// An airflow of `speed_mm_s` along body angles: `α` positive nose up (air from below), `β` positive (air from the left).
fn airflow(speed_mm_s: f64, alpha_deg: f64, beta_deg: f64) -> [i128; 3] {
    let (a, b) = (alpha_deg.to_radians(), beta_deg.to_radians());
    let v = speed_mm_s * MM as f64;
    [v * a.cos() * b.cos(), -v * b.sin(), -v * a.sin() * b.cos()].map(|c| c.round() as i128)
}
const DATUM_MG: i64 = 983_072;
const ONE_KG: i64 = 1_000_000;

#[test]
fn level_pitched_slipping_and_backward_flight_match_the_oracle() {
    let (rules, coeffs) = golem_like();
    let check = |u: [i128; 3]| {
        let got = rules.acceleration(u, DATUM_MG);
        assert_eq!(got, oracle::accel(&coeffs, u, DATUM_MG), "u = {u:?}");
        got
    };
    // Level forward at 100 m/s: base lift 8 lifts, drag opposes +X.
    let level = check(airflow(100_000.0, 0.0, 0.0));
    assert!(level[2] > 0 && level[0] < 0 && level[1] == 0, "{level:?}");
    // 10° nose up and down (the inverted curve below zero), 10° sideslip either way.
    let up = check(airflow(100_000.0, 10.0, 0.0));
    let down = check(airflow(100_000.0, -10.0, 0.0));
    assert_ne!(up, down);
    let left = check(airflow(100_000.0, 0.0, 10.0));
    let right = check(airflow(100_000.0, 0.0, -10.0));
    assert_eq!(left[0], right[0]);
    assert_eq!(left[1], -right[1]);
    // Backward: both angles clamped to −1 (α = β = −π).
    let back = check([-6_000_000_000, 0, 0]);
    assert!(back[0] > 0, "drag opposes the backward airflow: {back:?}");
    // A spread of directions and speeds.
    for (s, a, b) in [(5.0, 45.0, 30.0), (1_000.0, -80.0, 5.0), (250_000.0, 170.0, -120.0), (30.0, 0.0, 90.0)] {
        check(airflow(s, a, b));
    }
}

#[test]
fn each_curve_between_its_knots_at_its_ends_and_beyond() {
    let f = fixture();
    let a = &f.ext.unwrap().ifcs.atmospheric_flight.aerodynamics;
    for c in [&a.pitch_lift_coefficient, &a.inverted_pitch_lift_coefficient, &a.yaw_lift_coefficient, &a.pitch_drag_coefficient, &a.yaw_drag_coefficient] {
        let rules = Curve::admit(c, "test").unwrap();
        let knots: Vec<f64> = rules.points.iter().skip(1).step_by(3).map(|p| p[0] as f64 / 1e6).collect();
        let mut xs = vec![0.0, 1.0];
        for w in knots.windows(2) {
            xs.extend([w[0], w[1], (w[0] + w[1]) / 2.0, w[0] + (w[1] - w[0]) * 0.1, w[1] - (w[1] - w[0]) * 0.01]);
        }
        for x in xs.into_iter().filter(|x| (0.0..=1.0).contains(x)) {
            assert_eq!(rules.eval(x).to_bits(), oracle::curve(&rules.points, x).to_bits(), "x = {x}");
        }
    }
    // Beyond the ends: the end knots' y; a single triple is a constant.
    let c = Curve { points: vec![[-50_000, 7], [100_000, 250_000], [300_000, 9], [400_000, 1], [600_000, -125_000], [700_000, 3]] };
    assert_eq!(c.eval(0.0), 0.25);
    assert_eq!(c.eval(0.1), 0.25);
    assert_eq!(c.eval(0.6), -0.125);
    assert_eq!(c.eval(1.0), -0.125);
    let one = Curve { points: constant(-3_500_000) };
    for x in [0.0, 0.3, 1.0] {
        assert_eq!(one.eval(x), -3.5);
    }
}

#[test]
fn zero_density_or_zero_airspeed_gives_exactly_zero() {
    let (rules, _) = golem_like();
    assert_eq!(rules.acceleration(airflow(100_000.0, 10.0, 5.0), 0), [0; 3]);
    assert_eq!(rules.acceleration([0; 3], DATUM_MG), [0; 3]);
    // Below half a mm/s on every axis the airspeed rounds to zero.
    assert_eq!(rules.acceleration([29_999, -29_999, 29_999], DATUM_MG), [0; 3]);
    // Through the model: in vacuum the step is F4's (a hold at rest).
    let p = Params::decode(&fixture()).unwrap();
    let k = Kinematics { position: [0; 3], orientation: Quat::IDENTITY, matrix: Quat::IDENTITY.matrix(), velocity: [0; 3], angular: [0; 3] };
    let s = <Reference as FlightModel>::step(&p, &(), &k, &Demand::ZERO, &Environment::default());
    assert_eq!(s.linear, Linear::Hold);
}

#[test]
fn the_airspeed_cap_and_the_non_reversal_clamp() {
    let (rules, coeffs) = golem_like();
    // Above 2²⁴ mm/s the force is the cap's: the same lift and drag as at the cap, the drag clamp never binding.
    let cap = (1i128 << 24) * MM;
    let at_cap = rules.acceleration([cap, 0, 0], DATUM_MG);
    assert_eq!(at_cap, oracle::accel(&coeffs, [cap, 0, 0], DATUM_MG));
    assert_eq!(rules.acceleration([4 * cap, 0, 0], DATUM_MG), at_cap);
    // A light ship: the drag change is clamped to the lattice airflow, signed, never past zero.
    let mut light = zero();
    light.base_drag = aero::COEFFICIENT_MAX_PPM;
    light.mass_g = 1;
    for u in [[60_000, -90_000, 31_000], [-45_000_000, 7, 0]] {
        let a = light.accel(u, ONE_KG);
        for i in 0..3 {
            assert!(i128::from(a[i]) * u[i].signum() <= 0 && i128::from(a[i]).abs() <= u[i].abs(), "{a:?} {u:?}");
        }
        assert_eq!(a[0], -u[0] as i64, "stopped exactly on X");
    }
}

/// §5.4's evaluation-order witness: drag −0.6 and lift +1.2 v-units on Z before rounding give −1 + 1 = 0, not +1.
#[test]
fn lift_and_drag_are_rounded_on_their_own_before_the_sum() {
    let mut s = zero();
    s.base_lift = 1_697_056; // 1.2 ÷ cos 45°
    s.base_drag = 848_528; // 0.6 ÷ cos 45°
    s.k = 10_000_000_000; // induced drag negligible
    let u = [MM, 0, MM]; // 1 mm/s forward and 1 mm/s up: |α| = 45°, q = 10⁻⁶ Pa at 1 kg/m³; drag opposes +Z
    let (lift, drag_z) = {
        let q = 0.5 * 1.0 * 2e-6;
        let c = std::f64::consts::FRAC_1_SQRT_2;
        (c * 1.697056 * q * 1e6, -(0.848528 * q + (c * 1.697056).powi(2) * q / 1e8) * 1e6 * c)
    };
    assert!((lift - 1.2).abs() < 1e-3 && (drag_z - (-0.6)).abs() < 1e-3, "{lift} {drag_z}");
    assert_eq!(s.accel(u, ONE_KG)[2], 0);
}

#[test]
fn near_zero_dynamic_pressure_is_finite_and_rounds_to_zero() {
    let (rules, coeffs) = golem_like();
    // 1 mm/s at the top's density (Hurston: 109 mg/m³).
    for u in [[MM, 0, 0], [0, 0, -MM], [0, MM, 0]] {
        assert_eq!(rules.acceleration(u, 109), [0; 3]);
        assert_eq!(oracle::accel(&coeffs, u, 109), [0; 3]);
    }
}

#[test]
fn the_admitted_extremes_stay_finite_and_saturate() {
    let max = aero::COEFFICIENT_MAX_PPM;
    let mut s = zero();
    (s.base_lift, s.base_drag, s.max_pitch_lift, s.max_yaw_lift, s.max_pitch_drag, s.max_yaw_drag) = (max, max, max, max, max, max);
    (s.k, s.lift_mult, s.drag_mult, s.mass_g) = (max, max, max, 1);
    let rho = 352_977_447_066;
    let cap = (1i128 << 24) * MM;
    for y in [10_000_000, -10_000_000] {
        s.pitch_lift = constant(y);
        s.inverted_pitch_lift = constant(y);
        s.yaw_lift = constant(y);
        s.pitch_drag = constant(y.abs());
        s.yaw_drag = constant(y.abs());
        for u in [[cap, 0, 0], [0, 0, cap], [-cap, cap, -cap], [cap, -1, 1]] {
            let a = s.accel(u, rho);
            assert!(a.iter().all(|c| c.abs() <= 1 << 40), "{a:?}");
            if u == [cap, 0, 0] {
                assert_eq!(a[2].abs(), 1 << 40, "the lift saturates: {a:?}");
            }
        }
    }
    // A drag curve below zero gives no drag, never thrust: the bracket is clamped at 0.
    let mut dip = zero();
    dip.pitch_drag = constant(-10_000_000);
    dip.max_pitch_drag = 1_000_000;
    dip.mass_g = 1;
    for u in [[MM * 1_000, 0, 0], [MM * 1_000, 0, -MM * 500]] {
        let a = dip.accel(u, ONE_KG);
        assert_eq!(a[0], 0, "no drag along X");
    }
}

/// Review r7: an admitted 1 g ship at 100 m/s forward in 1 kg/m³, base lift and both multipliers at 10⁴ and the induced
/// factor at its 10⁻⁶ minimum. The drag term (about 5 × 10⁴⁴ µm/s²) converts saturating and is clamped to the lattice
/// airflow, which it stops at exactly 0.
#[test]
fn oversized_drag_converts_saturating_and_stops_at_zero() {
    let mut s = zero();
    (s.base_lift, s.lift_mult, s.drag_mult, s.k, s.mass_g) = (10_000_000_000, 10_000_000_000, 10_000_000_000, 1, 1);
    let u = [6_000_000_000, 0, 0];
    let a = s.accel(u, ONE_KG);
    assert_eq!(a[0], -6_000_000_000);
    // Through the model: zero thrust, so dv = a_b, and the body X airflow ends at 0.
    let mut f = fixture();
    f.thrusters.clear();
    f.ext.as_mut().unwrap().thrusters = List(vec![]);
    let mut p = Params::decode(&f).unwrap();
    p.aero = s.rules();
    let k = Kinematics { position: [0; 3], orientation: Quat::IDENTITY, matrix: Quat::IDENTITY.matrix(), velocity: [6_000_000_000, 0, 0], angular: [0; 3] };
    let env = Environment { density: ONE_KG, in_atmosphere: true, ..Default::default() };
    let Linear::Change(dv) = <Reference as FlightModel>::step(&p, &(), &k, &Demand::ZERO, &env).linear else { panic!() };
    assert_eq!(dv[0] + 6_000_000_000, 0);
}

/// Review r9: a 5 g ship moving straight up, lattice airflow 28,147,497,671,065,600 v-units, 1 kg/m³, C_L = 1, base drag 1,
/// unit multipliers and factor. Exact arithmetic makes lift equal the airflow and the clamp cancel it; binary64 gives a
/// lift of 28,147,497,671,065,596, so F5-8 gives −4, and the oracle −4 too.
#[test]
fn the_oracle_follows_binary64_rounding() {
    let mut s = zero();
    (s.base_drag, s.max_yaw_lift, s.yaw_lift, s.mass_g) = (1_000_000, 1_000_000, constant(1_000_000), 5);
    let u = [0, 0, 28_147_497_671_065_600];
    assert_eq!(s.accel(u, ONE_KG), [0, 0, -4]);
}

/// Review r10: a 1 kg ship forward at 9 mm/s in 1 kg/m³, unit base drag and multiplier: `9.0 ÷ 1,000.0` gives a drag of
/// 40.499999999999993 µm/s² (× 0.001 would give 40.500000000000007), so −40.
#[test]
fn the_unit_conversion_divides() {
    let mut s = zero();
    s.base_drag = 1_000_000;
    assert_eq!(s.accel([540_000, 0, 0], ONE_KG), [-40, 0, 0]);
    let drag = |u: f64| (((1.0 * ((0.5 * 1.0) * (u * u))) * 1.0) / 1.0) * 1_000_000.0;
    assert_eq!(drag(9.0 / 1_000.0), 40.499999999999993);
    assert_eq!(drag(9.0 * 0.001), 40.500000000000007);
}

/// Review r11: a ship of 2⁵³ + 1 g converts to 2⁵³ g (nearest, ties to even): the same result in F5-8 and the oracle.
#[test]
fn a_mass_above_2_53_grams_rounds_to_nearest() {
    let mut s = zero();
    (s.base_drag, s.base_lift, s.mass_g) = (1_000_000, 2_000_000, (1 << 53) + 1);
    assert_eq!((s.mass_g as f64) as i64, 1 << 53);
    let a = s.accel([6_000_000_000_000, 0, -900_000_000], ONE_KG);
    let mut t = s.clone();
    t.mass_g = 1 << 53;
    assert_eq!(a, t.accel([6_000_000_000_000, 0, -900_000_000], ONE_KG));
}

/// Review r9–r10: the 1,000 atm, 1 K extreme: a 1 g ship, airflow (2²⁴ − 1, 0, −1) mm/s, base lift, both maximum lift
/// coefficients and the lift multiplier at 10⁴, both lift curves at 10: C_L near 210,000 and a lift of 1.04322 × 10³²
/// µm/s², below 2¹⁰⁷, converted without saturation and summed exactly (then saturated to +2⁴⁰).
#[test]
fn the_largest_lift() {
    let mut s = zero();
    let max = aero::COEFFICIENT_MAX_PPM;
    (s.base_lift, s.max_pitch_lift, s.max_yaw_lift, s.lift_mult, s.mass_g) = (max, max, max, max, 1);
    (s.pitch_lift, s.yaw_lift) = (constant(10_000_000), constant(10_000_000));
    let rho = 352_977_447_066;
    let u = [((1i128 << 24) - 1) * MM, 0, -MM];
    let a = s.accel(u, rho);
    let q = 0.5 * (rho as f64 / 1e6) * (16_777_215f64 / 1e3).powi(2);
    let lift = (210_000.0 * q * 1e4) / 1e-3 * 1e6;
    assert!((lift / 1.04322e32 - 1.0).abs() < 1e-4 && lift < 2f64.powi(107), "{lift:e}");
    assert_eq!(a[2], 1 << 40);
}

/// Review r8: an admitted 1 kg ship moving up at 100 km/s in 1 kg/m³, C_L = 1, unit multipliers and factor: the capped
/// force's lift (+1.41 × 10¹⁴ v-units) and the clamped drag (−6 × 10¹²) sum exactly and saturate to +2⁴⁰, never −2⁴⁰.
#[test]
fn opposing_lift_and_drag_sum_before_saturating() {
    let mut s = zero();
    (s.base_drag, s.max_yaw_lift, s.yaw_lift) = (1_000_000, 1_000_000, constant(1_000_000));
    assert_eq!(s.accel([0, 0, 6_000_000_000_000], ONE_KG), [0, 0, 1 << 40]);
}

// ---- The curve evaluator: knots, exact zeros and the exact bisection (§5.3 part 2, §5.4) ----

/// `α̂ = 0.5` exactly: the airflow at 45° from below, `q = 1 Pa` at 1 kg/m³ (1 m/s on two axes).
const HALF: [i128; 3] = [1_000 * MM, 0, -1_000 * MM];
/// The unit-force fixture: `q` = 1 Pa, a 1 kg ship, unit pitch-lift coefficient and multiplier, every other force zero.
fn unit_pitch(points: Vec<[i64; 2]>) -> Spec {
    let mut s = zero();
    s.max_pitch_lift = 1_000_000;
    s.pitch_lift = points;
    s
}
fn segment(x: [i64; 4], y: [i64; 4]) -> Vec<[i64; 2]> {
    vec![[x[0] - 100_000, y[0]], [x[0], y[0]], [x[1], y[1]], [x[2], y[2]], [x[3], y[3]], [x[3] + 100_000, y[3]]]
}

#[test]
fn the_witness_fixture_puts_the_query_at_one_half() {
    let alpha = -libm::atan2(-1.0, 1.0);
    assert_eq!(alpha / core::f64::consts::FRAC_PI_2, 0.5);
}

/// Review r12: the segment (0, −1), (1, −1), (0, 1), (1, 1) at x = 0.5, where x(t) = 0.5 + 4(t − 0.5)³: the first
/// midpoint is an exact zero, y = 0, and the lift is 0 v-units.
#[test]
fn an_exact_zero_strictly_between_knots() {
    let x = [0, 1_000_000, 0, 1_000_000];
    let y = [-1_000_000, -1_000_000, 1_000_000, 1_000_000];
    assert_eq!(aero::bisect(x, 0.5), (1, 1, 1));
    let s = unit_pitch(segment(x, y));
    assert_eq!(s.rules().pitch_lift.eval(0.5), 0.0);
    assert_eq!(s.accel(HALF, ONE_KG), [0; 3]);
}

/// Review r11: a three-knot curve whose first segment has the controls (0, 0), (0.5, 1), (0.5, 1), (0.5, 0) and whose last
/// knot is at 1, at exactly 0.5: the knot's own y, 0, so the lift is 0 v-units.
#[test]
fn an_interior_knot_returns_its_own_y() {
    let points = vec![
        [-100_000, 0], [0, 0], [500_000, 1_000_000],
        [500_000, 1_000_000], [500_000, 0], [750_000, 0],
        [750_000, 0], [1_000_000, 0], [1_100_000, 0],
    ];
    let s = unit_pitch(points);
    assert!(Curve::admit(&pack_curve(&s.pitch_lift), "test").is_ok());
    assert_eq!(s.rules().pitch_lift.eval(0.5), 0.0);
    assert_eq!(s.accel(HALF, ONE_KG), [0; 3]);
}

/// Review r13: the segment (7/16, −1), (5/8, 0), (1/4, 1), (1, 2), with x(t) = 1/2 + (3t − 1)³/16 and y(t) = 3t − 1, has
/// its root at t = 1/3: the exact rule returns t = 0.3333333333333335 after 50 steps, y ≈ 4.4 × 10⁻¹⁶, and a lift of 0.
#[test]
fn a_root_at_a_non_dyadic_parameter() {
    let x = [437_500, 625_000, 250_000, 1_000_000];
    let y = [-1_000_000, 0, 1_000_000, 2_000_000];
    let (lo, hi, steps) = aero::bisect(x, 0.5);
    assert_eq!(steps, 50);
    let t = (lo + hi) as f64 / 2f64.powi(51);
    assert_eq!(t, 0.3333333333333335);
    let s = unit_pitch(segment(x, y));
    let v = s.rules().pitch_lift.eval(0.5);
    assert!(v.abs() < 5e-16 && v != 0.0, "{v:e}");
    assert_eq!(s.accel(HALF, ONE_KG), [0; 3]);
}

/// Review r13: the Golem's first `yawLift` segment (crossed handles; x controls 0, 0.195, 0.133, 0.221 as ppm) at exactly
/// x = 0.1875: the returned parameter lies within 2⁻⁵¹ of an exact rational oracle's root (120 exact steps).
#[test]
fn the_golems_crossed_yaw_lift_segment() {
    let x = [0, 195_000, 133_000, 221_000];
    let (lo, hi, steps) = aero::bisect(x, 0.1875);
    let (j, i) = oracle::root(x, 0.1875, 120);
    // |(lo + hi) ÷ 2^(steps+1) − j ÷ 2^i| ≤ 2⁻⁵¹, in integers at scale 2^i.
    let got = BigInt::from(lo + hi) << (i - (steps as usize + 1));
    let diff = (got - j).magnitude().clone();
    assert!(diff <= (num_bigint::BigUint::from(1u8) << (i - 51)), "off by {diff} at 2^-{i}");
    // The oracle's own evaluator returns the same parameter as the rules (both exact).
    assert!(same_parameter((lo, hi, steps), oracle::parameter(x, 0.1875, 50)));
}

/// The rules' `(lo, hi, steps)` (the parameter `(lo + hi) ÷ 2^(steps + 1)`) and the oracle's `j ÷ 2ⁱ` name the same number.
fn same_parameter((lo, hi, steps): (u64, u64, u32), (j, i): (BigInt, usize)) -> bool {
    BigInt::from(lo + hi) << i == j << (steps as usize + 1)
}

/// Review r12: the dyadic zero on the first step (the round-12 segment).
#[test]
fn an_exact_dyadic_zero_on_the_first_step() {
    assert_eq!(aero::bisect([0, 1_000_000, 0, 1_000_000], 0.5), (1, 1, 1));
}

/// Review r14: x controls (490000, 520000, 460000, 580000) ppm and y (−1, 0, 1, 2), query 0.5: the exact ppm curve has
/// its root at t = 1/3 and the lift is 0 v-units; converting the controls to binary64 first finds t ≈ 0.33333021035
/// and −9 v-units.
#[test]
fn comparisons_use_the_ppm_integers_not_their_binary64_conversions() {
    let x = [490_000, 520_000, 460_000, 580_000];
    let y = [-1_000_000, 0, 1_000_000, 2_000_000];
    let s = unit_pitch(segment(x, y));
    assert!(Curve::admit(&pack_curve(&s.pitch_lift), "test").is_ok());
    assert_eq!(s.accel(HALF, ONE_KG), [0; 3]);
    // The other interpretation, for contrast: the controls converted to binary64 first, then compared exactly (as
    // rationals) at each dyadic midpoint, 50 steps.
    let ctrl: Vec<(BigInt, BigInt)> = x.iter().map(|&c| oracle::exact_f64(c as f64 / 1e6)).collect();
    let den = ctrl.iter().map(|c| c.1.clone()).max().unwrap();
    let num: Vec<BigInt> = ctrl.iter().map(|(n, d)| n * (&den / d)).collect();
    let (mut lo, mut hi) = (BigInt::from(0), BigInt::from(1));
    for i in 1..=50usize {
        lo <<= 1;
        hi <<= 1;
        let j: BigInt = (&lo + &hi) >> 1;
        let m = (BigInt::from(1) << i) - &j;
        let xt = &m * &m * &m * &num[0] + 3 * &m * &m * &j * &num[1] + 3 * &m * &j * &j * &num[2] + &j * &j * &j * &num[3];
        // x(t) < 0.5 ⇔ 2 xt < den · 2³ⁱ.
        if xt * 2 < &den << (3 * i) { lo = j } else { hi = j }
    }
    let t = (lo + hi).to_f64().unwrap() / 2f64.powi(51);
    assert!((t - 0.33333021035).abs() < 1e-10, "{t}");
    let y_wrong = oracle::by(y.map(|c| c as f64 / 1e6), t);
    assert_eq!(libm::round(y_wrong * 1e6), -9.0);
}

/// Review r14: on the linear segment with x controls (0, ¼, ½, ¾), the query 3 · 2⁻⁵⁴ has its root at t = 2⁻⁵²; the
/// search returns t = 2⁻⁵¹, within its 2⁻⁵¹ bound.
#[test]
fn a_deep_dyadic_root_gets_the_final_midpoints_bound() {
    let x = 3.0 * 2f64.powi(-54);
    assert_eq!(aero::bisect([0, 250_000, 500_000, 750_000], x), (0, 1, 50));
    assert_eq!(oracle::root([0, 250_000, 500_000, 750_000], x, 60), (BigInt::from(1), 52));
}

/// The integer ranges: every control at ±2 × 10⁶ ppm, with x at 1, the smallest subnormal and 0 (the three cases of
/// `c = 3i + E`); the 256-bit computation agrees with the BigInt oracle step for step and never overflows.
#[test]
fn the_256_bit_sign_at_its_ranges() {
    let max = aero::CURVE_X_MAX_PPM;
    for x in [1.0, f64::from_bits(1), 0.0, 0.999_999_999_999, 2f64.powi(-25)] {
        for p in [[-max, -max, max, max], [max, max, max, max], [-max, -max, -max, -max], [-max, max, -max, max], [max, -max, max, -max]] {
            assert!(same_parameter(aero::bisect(p, x), oracle::parameter(p, x, 50)), "p {p:?} x {x:e}");
        }
    }
}

// ---- Curve and coefficient admission (§5.3) ----

/// f32 bits whose ppm (row F5-9) is exactly `ppm`.
fn bits_for(ppm: i64) -> u32 {
    let start = (ppm as f32 / 1e6).to_bits();
    for d in 0..64u32 {
        for b in [start.wrapping_add(d), start.wrapping_sub(d)] {
            if aero::ppm_of_bits(b) == ppm {
                return b;
            }
        }
    }
    panic!("no f32 is {ppm} ppm");
}
fn pack_curve(points: &[[i64; 2]]) -> uc_pack::flight::ext::Curve {
    uc_pack::flight::ext::Curve {
        use_lut: uc_pack::flight::ext::Flag(false),
        points: List(points.iter().map(|p| [Signed(bits_for(p[0])), Signed(bits_for(p[1]))]).collect()),
    }
}
fn admit(f: uc_pack::flight::Flight) -> Result<Arc<Content>, String> {
    let empty = Pack { frame: "golem".into(), objects: vec![], apertures: vec![], poses: vec![], supports: vec![] };
    let bundle = Bundle {
        sections: vec![
            Section::new("golem", Body::Vehicle(empty)),
            Section::new("golem", Body::Flight(f)),
            Section::new("golem", Body::Quantum(serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap())),
        ],
    };
    let c = Arc::new(Content::new(uc_rules::interior::with_inert_interiors(bundle), [1; 32], &Requirements::rules())?);
    uc_rules::Rules::<Reference>::new(&c)?;
    Ok(c)
}

#[test]
fn ppm_conversion_rounds_the_exact_f32_half_away() {
    for bits in [0u32, 0x8000_0000, 1.2f32.to_bits(), 0.003f32.to_bits(), (-0.0000005f32).to_bits(), 0.0000025f32.to_bits(), 10_000f32.to_bits()] {
        assert_eq!(aero::ppm_of_bits(bits), oracle::ppm(bits), "{}", f32::from_bits(bits));
    }
    // A tie: 2⁻⁷ is 7,812.5 ppm exactly, which rounds away from zero either way.
    assert_eq!(aero::ppm_of_bits(0.0078125f32.to_bits()), 7_813);
    assert_eq!(aero::ppm_of_bits((-0.0078125f32).to_bits()), -7_813);
    assert_eq!(oracle::ppm(0.0078125f32.to_bits()), 7_813);
}

#[test]
fn curves_and_coefficients_outside_the_contract_are_refused_by_name() {
    const PATH: &str = "atmosphericFlightParams.aerodynamicsParams.pitchLiftCoefficient";
    let with = |points: Vec<[i64; 2]>| {
        let mut f = fixture();
        f.hull = "golem".into();
        f.ext.as_mut().unwrap().ifcs.atmospheric_flight.aerodynamics.pitch_lift_coefficient = pack_curve(&points);
        admit(f)
    };
    let refused = |points: Vec<[i64; 2]>, why: &str| {
        let e = with(points).unwrap_err();
        assert!(e.contains("ship golem") && e.contains(PATH) && e.contains(why), "{e}");
    };
    refused(vec![], "0 points");
    refused((0..7).map(|i| [i * 100_000, 0]).collect(), "7 points");
    // 66 points: the codec refuses more than 63 first, naming the section and the path.
    let e = with((0..66).map(|i| [i * 10_000, 0]).collect()).unwrap_err();
    assert!(e.contains("golem") && e.contains(PATH) && e.contains("66 points"), "{e}");
    refused(segment([0, 100_000, 200_000, 0], [0; 4]), "knot 1 does not lie after knot 0");
    refused(segment([500_000, 600_000, 0, 0], [0; 4]), "knot 1 does not lie after knot 0");
    // b² = a c + 1 refused (a = 1, b = −2, c = 3 ppm); b² = a c admitted (a = 2, b = −2, c = 2).
    refused(segment([0, 1, -1, 2], [0; 4]), "segment 0 is not monotone");
    assert!(with(segment([0, 2, 0, 2], [0; 4])).is_ok());
    refused(segment([0, -1, 0, 1_000_000], [0; 4]), "segment 0 is not monotone");
    refused(segment([0, 1, 2, 3], [0, 0, 0, 10_000_001]), "outside x ±2×10⁶, y ±10⁷");
    refused(vec![[-2_000_001, 0], [0, 0], [10, 0]], "outside x ±2×10⁶, y ±10⁷");
    assert!(with(vec![[-2_000_000, -10_000_000], [0, 0], [2_000_000, 10_000_000]]).is_ok());
    // The most negative finite f32 saturates to i64::MIN ppm: refused as outside, never wrapped by an absolute value
    // (code review r1), on x and on y.
    let raw = |p: [[u32; 2]; 3]| {
        let mut f = fixture();
        f.hull = "golem".into();
        f.ext.as_mut().unwrap().ifcs.atmospheric_flight.aerodynamics.pitch_lift_coefficient = uc_pack::flight::ext::Curve {
            use_lut: uc_pack::flight::ext::Flag(false),
            points: List(p.iter().map(|q| [Signed(q[0]), Signed(q[1])]).collect()),
        };
        admit(f)
    };
    assert_eq!(aero::ppm_of_bits(f32::MIN.to_bits()), i64::MIN);
    let (lo, zero, ten) = (f32::MIN.to_bits(), bits_for(0), bits_for(10));
    for p in [[[lo, zero], [zero, zero], [ten, zero]], [[zero, lo], [ten, zero], [bits_for(20), zero]]] {
        let e = raw(p).unwrap_err();
        assert!(e.contains("ship golem") && e.contains(PATH) && e.contains("outside x ±2×10⁶, y ±10⁷"), "{e}");
    }
    // A single triple is admitted: a constant curve.
    assert!(with(constant(400_000)).is_ok());
    // Coefficients: one ppm above 10¹⁰ is refused; the induced-drag factor at zero is refused.
    let coefficient = |set: &dyn Fn(&mut uc_pack::flight::ext::Aerodynamics)| {
        let mut f = fixture();
        f.hull = "golem".into();
        set(&mut f.ext.as_mut().unwrap().ifcs.atmospheric_flight.aerodynamics);
        admit(f)
    };
    // No f32 lies one ppm above 10⁴: the next one above (10,000.000977) is refused, 10⁴ itself admitted. The S1
    // multiplier below is one ppm above exactly.
    let above = 10_000f32.to_bits() + 1;
    assert_eq!(aero::ppm_of_bits(above), 10_000_000_977);
    let e = coefficient(&|a| a.max_pitch_drag_coefficient = NonNeg(above)).unwrap_err();
    assert!(e.contains("ship golem") && e.contains("maxPitchDragCoefficient is 10000000977 ppm"), "{e}");
    assert!(coefficient(&|a| a.max_pitch_drag_coefficient = NonNeg(bits_for(10_000_000_000))).is_ok());
    let e = coefficient(&|a| a.lift_induced_drag_reduction_factor = NonNeg(0)).unwrap_err();
    assert!(e.contains("ship golem") && e.contains("liftInducedDragReductionFactor is 0 ppm"), "{e}");
    let mut f = fixture();
    f.hull = "golem".into();
    f.aero.drag_multiplier_ppm = 10_000_000_001;
    assert!(admit(f).unwrap_err().contains("dragMultiplier is 10000000001 ppm"));
}

#[test]
fn the_golem_like_fixture_is_admitted() {
    let (rules, coeffs) = golem_like();
    assert_eq!(rules.max_pitch_lift, 500_000_000);
    assert_eq!(rules.pitch_drag.points, coeffs.pitch_drag);
    assert_eq!(rules.induced_factor, 35_000_000);
}
