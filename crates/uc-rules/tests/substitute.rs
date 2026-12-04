//! WP-F5 §5.5: the substitute model's density damping, each case through the shared integrator
//! (`flight::integrate_velocity`, which `Rules::step` applies): still-air hover, hover in moving air, the tilted
//! compensation (ample thrust, a tight box, the cycle), identity orientation, 45° yaw, one axis capped, a controller
//! change that reverses the airflow, the maximum density at the `i64` extremes, and zero density.
use uc_rules::flight::{
    Demand, Environment, FlightModel, Kinematics, Linear, Mode, Params, Quat, Substitute, integrate_velocity,
    substitute::{DAMPING_MAX, Tracker, damping},
};

fn fixture() -> uc_pack::flight::Flight {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).unwrap()
}
/// The fixture's parameters with every linear limit set to `limit` µm/s² (an ample box) unless changed.
fn params(limit: i64) -> Params {
    let mut p = Params::decode(&fixture()).unwrap();
    p.envelope.accel_pos = [[limit; 3]; 2];
    p.envelope.accel_neg = [[limit; 3]; 2];
    p
}
fn kin(q: Quat, v: [i64; 3]) -> Kinematics {
    Kinematics { position: [0; 3], orientation: q, matrix: q.matrix(), velocity: v, angular: [0; 3] }
}
fn raw(axis: [f64; 3], deg: f64) -> Quat {
    let h = deg.to_radians() / 2.0;
    Quat::normalise([axis[0] * h.sin(), axis[1] * h.sin(), axis[2] * h.sin(), h.cos()]).unwrap()
}
/// One step and the integrator: the step's linear result and the new parent velocity.
fn tick(p: &Params, s: &Tracker, q: Quat, v: [i64; 3], d: &Demand, env: &Environment) -> (Linear, [i64; 3], Tracker) {
    let step = <Substitute as FlightModel>::step(p, s, &kin(q, v), d, env);
    (step.linear, integrate_velocity(v, &q.matrix(), step.linear, env.gravity), step.state)
}
const DATUM: i64 = 983_072;
const DENSITY_MAX: i64 = 352_977_447_066;

#[test]
fn a_ship_hovering_in_still_air_holds() {
    let p = params(1 << 30);
    let env = Environment { gravity: [0, 0, -9_810_000], in_atmosphere: true, density: DATUM, wind: [0; 3] };
    let (mut s, mut v) = (Tracker::default(), [0; 3]);
    for t in 0..600 {
        let (linear, nv, ns) = tick(&p, &s, Quat::IDENTITY, v, &Demand::ZERO, &env);
        assert_eq!(linear, Linear::Hold, "tick {t}");
        (v, s) = (nv, ns);
        assert_eq!(v, [0; 3]);
    }
}

#[test]
fn hover_in_moving_air_damps_without_descending() {
    let p = params(1 << 30);
    // At rest in a carrier's frame, a wind of 10 m/s along X: the airflow in body axes is −6 × 10⁸ v-units on X.
    let env = Environment { gravity: [0, 0, -9_810_000], in_atmosphere: true, density: DATUM, wind: [600_000_000, 0, 0] };
    let (linear, v, _) = tick(&p, &Tracker::default(), Quat::IDENTITY, [0; 3], &Demand::ZERO, &env);
    let Linear::Change(dv) = linear else { panic!("moving air is not hidden by a hold") };
    let d = damping(DATUM, [-600_000_000, 0, 0]);
    assert_eq!(dv, [d[0] as i64, 0, 9_810_000], "k + d: the hold's compensation and the impulse");
    assert_eq!(v[2], 0, "no descent: at identity the compensation's residual is zero");
    let after = v[0] - 600_000_000;
    assert!(after < 0 && after > -600_000_000, "the body X airflow moves toward zero without passing it: {after}");
}

/// Review r6–r8: grid gravity 2³⁰ (1, −1, 1) µm/s², the stored quaternion (472644316, 472644316, 0, 840319110), a parent
/// wind of (2, 0, 0) v-units, and a density high enough for the damping's clamp to bind.
#[test]
fn the_tilted_compensation_its_residual_and_its_cycle() {
    let g = [1 << 30, -(1 << 30), 1 << 30];
    let q = Quat([472_644_316, 472_644_316, 0, 840_319_110]);
    assert!(q.is_canonical());
    let env = Environment { gravity: g, in_atmosphere: true, density: 1 << 31, wind: [2, 0, 0] };
    let m = q.matrix();
    let gb = m.rotate_t(g.map(i128::from));
    // The standalone residual R k + g, k = −g_b clamped (here unclamped): (−1, 1, −3).
    let k = gb.map(|c| -c);
    let rk = m.rotate(k);
    let residual: [i128; 3] = std::array::from_fn(|i| rk[i] + i128::from(g[i]));
    assert_eq!(residual, [-1, 1, -3]);
    let eps = 3.0 * 2f64.powi(-31);
    let gn = (3.0f64).sqrt() * 2f64.powi(30);
    let bound = (1.0 + eps) * (eps * gn + 3f64.sqrt() / 2.0) + eps * gn + 3f64.sqrt() / 2.0;
    let norm = |r: [i128; 3]| r.iter().map(|&c| (c as f64).powi(2)).sum::<f64>().sqrt();
    assert!(norm(residual) <= bound, "{} > {bound}", norm(residual));
    assert!((bound - 7.0).abs() < 0.1, "about 7.0 at this grid gravity: {bound}");
    // Ample thrust: d = (1, 1, 1) and the integrated change R(k + d) + g is (0, 2, −2).
    let p = params(1 << 39);
    let (linear, v, s) = tick(&p, &Tracker::default(), q, [0; 3], &Demand::ZERO, &env);
    let Linear::Change(dv) = linear else { panic!() };
    let d: [i64; 3] = std::array::from_fn(|i| dv[i] - k[i] as i64);
    assert_eq!(d, [1, 1, 1]);
    assert_eq!(v, [0, 2, -2]);
    // The combined rotation differs from the parts rotated apart by at most a v-unit per component (√3 Euclidean).
    let rd = m.rotate(d.map(i128::from));
    assert_eq!(rd, [2, 0, 0]);
    let apart: [i128; 3] = std::array::from_fn(|i| residual[i] + rd[i]);
    let gap: [i128; 3] = std::array::from_fn(|i| i128::from(v[i]) - apart[i]);
    assert_eq!(gap, [-1, 1, 1], "the case reaches the bound on every component");
    // A tight box: the positive X limit at 498,251,239 passes the exact hold test and clips the request by one.
    let mut tight = params(1 << 39);
    tight.envelope.accel_pos[0][0] = 498_251_239;
    assert_eq!(k[0], 498_251_240, "the request");
    let (linear, _, _) = tick(&tight, &Tracker::default(), q, [0; 3], &Demand::ZERO, &env);
    let Linear::Change(dv) = linear else { panic!() };
    assert_eq!(dv[0] - 1, 498_251_239, "k clipped to the box, then d");
    let kt = [498_251_239, k[1], k[2]];
    let rkt = m.rotate(kt);
    let tight_residual: [i128; 3] = std::array::from_fn(|i| rkt[i] + i128::from(g[i]));
    assert!(norm(tight_residual) <= bound, "{tight_residual:?}");
    // The cycle: after the moving-air step, zero density and fixed gravity; counting that step as tick 1, the parent
    // velocity is (−3, 3, −4) on tick 5 and (−3, 3, −5) on tick 6, then alternates on every tick to 24.
    let calm = Environment { density: 0, wind: [0; 3], ..env };
    let (mut v, mut s) = (v, s);
    let mut seen = vec![v];
    for _ in 2..=24 {
        let (_, nv, ns) = tick(&p, &s, q, v, &Demand::ZERO, &calm);
        (v, s) = (nv, ns);
        seen.push(v);
    }
    for t in 5..=24 {
        let want = if t % 2 == 1 { [-3, 3, -4] } else { [-3, 3, -5] };
        assert_eq!(seen[t - 1], want, "tick {t}: {seen:?}");
    }
}

#[test]
fn identity_orientation_stops_the_airflow_at_zero() {
    let p = params(1 << 30);
    let env = Environment { gravity: [0; 3], in_atmosphere: true, density: DENSITY_MAX, wind: [0; 3] };
    let (linear, v, _) = tick(&p, &Tracker::default(), Quat::IDENTITY, [10, 0, 0], &Demand::ZERO, &env);
    // The tracker's c = −5; the impulse on w = 10 − 5 = 5 is about −1,643, clamped to −5; combined −10.
    assert_eq!(damping(DENSITY_MAX, [5, 0, 0])[0], -5);
    assert_eq!(-(DENSITY_MAX as i128 * 5) / (1 << 30), -1_643);
    assert_eq!(linear, Linear::Change([-10, 0, 0]));
    assert_eq!(v, [0; 3]);
}

#[test]
fn at_45_degrees_of_yaw_the_body_axes_stop_and_the_parent_axis_does_not() {
    let p = params(1 << 30);
    let env = Environment { gravity: [0; 3], in_atmosphere: true, density: DENSITY_MAX, wind: [0; 3] };
    let q = raw([0.0, 0.0, 1.0], 45.0);
    assert_eq!(q.matrix().rotate_t([5, 0, 0]), [4, -4, 0]);
    let (linear, v, _) = tick(&p, &Tracker::default(), q, [5, 0, 0], &Demand::ZERO, &env);
    assert_eq!(linear, Linear::Change([-4, 4, 0]));
    assert_eq!(v, [-1, 0, 0]);
}

#[test]
fn one_axis_capped_keeps_its_sign_while_the_other_stops() {
    let p = params(1 << 40);
    let env = Environment { gravity: [0; 3], in_atmosphere: true, density: DENSITY_MAX, wind: [0; 3] };
    let q = raw([0.0, 0.0, 1.0], 30.0);
    let m = q.matrix();
    // A parent velocity whose body airflow is about (10¹⁵, 1,000, 0).
    let parent = m.rotate([1_000_000_000_000_000, 1_000, 0]).map(|c| c as i64);
    let u = m.rotate_t(parent.map(i128::from));
    let (linear, v, _) = tick(&p, &Tracker::default(), q, parent, &Demand::ZERO, &env);
    let Linear::Change(dv) = linear else { panic!() };
    // Body X: the tracker's change at its box, then the impulse at its 2⁴⁰ cap; the airflow keeps its sign.
    assert_eq!(i128::from(dv[0]), -(1i128 << 40) - DAMPING_MAX);
    assert!(u[0] + i128::from(dv[0]) > 0);
    // Body Y: damped exactly to zero.
    assert_eq!(u[1] + i128::from(dv[1]), 0);
    println!("one axis capped at 30° yaw: parent velocity {parent:?} → {v:?}");
}

#[test]
fn a_controller_reversal_is_damped_to_zero_and_never_past_it() {
    let p = params(1 << 30);
    let env = Environment { gravity: [0; 3], in_atmosphere: true, density: DENSITY_MAX, wind: [0; 3] };
    // Moving backward at 100 v-units while demanding full SCM forward: the tracker reverses the airflow; the damping
    // opposes the new direction and stops at zero.
    let demand = Demand { linear: [1_000_000, 0, 0], angular: [0; 3], mode: Mode::Scm };
    let (linear, _, _) = tick(&p, &Tracker::default(), Quat::IDENTITY, [-100, 0, 0], &demand, &env);
    let Linear::Change(dv) = linear else { panic!() };
    let c = (1i64 << 30).min(p.envelope.scm_speed / 2 + 50);
    let w = -100 + c;
    assert!(w > 0, "the controller reversed the airflow");
    assert_eq!(dv[0], c - w, "the impulse is clamped to the reversed airflow: it ends at exactly zero");
}

#[test]
fn the_maximum_density_at_the_i64_extremes_caps_the_impulse() {
    let p = params(1 << 40);
    let env = Environment { gravity: [0; 3], in_atmosphere: true, density: DENSITY_MAX, wind: [0; 3] };
    for v in [[i64::MAX; 3], [i64::MIN + 1; 3], [i64::MAX, i64::MIN + 1, i64::MAX]] {
        let (linear, _, _) = tick(&p, &Tracker::default(), Quat::IDENTITY, v, &Demand::ZERO, &env);
        let Linear::Change(dv) = linear else { panic!() };
        for i in 0..3 {
            let c = -(1i128 << 40) * i128::from(v[i].signum());
            assert_eq!(i128::from(dv[i]), c - DAMPING_MAX * i128::from(v[i].signum()), "{v:?}");
        }
    }
    let w = [i128::from(i64::MAX) * 4, -(i128::from(i64::MAX) * 4), 0];
    assert_eq!(damping(1 << 40, w), [-DAMPING_MAX, DAMPING_MAX, 0]);
}

#[test]
fn zero_density_is_f4s_substitute() {
    let p = params(500_000);
    let env = Environment { gravity: [0, 0, -9_810_000], in_atmosphere: false, density: 0, wind: [0; 3] };
    let demand = Demand { linear: [400_000, -200_000, 0], angular: [0; 3], mode: Mode::Scm };
    let (mut s, mut v) = (Tracker::default(), [0; 3]);
    for _ in 0..120 {
        let step = <Substitute as FlightModel>::step(&p, &s, &kin(Quat::IDENTITY, v), &demand, &env);
        // F4's rule: hold within the deadband, else half the error less gravity, in the box.
        let t = p.envelope.target(&demand);
        let e: [i64; 3] = std::array::from_fn(|i| t[i] - v[i]);
        let want = if e.iter().all(|x| x.abs() <= 1) {
            Linear::Hold
        } else {
            Linear::Change(std::array::from_fn(|i| {
                let half = uc_rules::flight::num::div_half_away(e[i].into(), 2) - i128::from(env.gravity[i]);
                half.clamp(-500_000, 500_000) as i64
            }))
        };
        assert_eq!(step.linear, want);
        v = integrate_velocity(v, &Quat::IDENTITY.matrix(), step.linear, env.gravity);
        s = step.state;
    }
}
