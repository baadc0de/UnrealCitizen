//! WP-F4 §5 exit checks through the session's publications: the data match on the synthetic section and the docking
//! creep against its exact oracle, each measured from `UcEntityView` and `UcMotion` as a client reads them (the rules-level
//! versions in `uc-rules/tests/flight.rs` check the same against the world directly).
#[path = "../../uc-rules/tests/support/data_match.rs"]
mod data_match;
#[path = "support/flight_session.rs"]
mod flight_session;

use flight_session::{Driver, exact};
use uc_rules::flight::{Quat, envelope::Envelope};
use ucsim::*;

fn synthetic() -> uc_pack::flight::Flight {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).unwrap()
}

/// `v ÷ d` rounded half away from zero, written independently of the library.
fn half_away(v: i64, d: i64) -> i64 {
    let q = (2 * i128::from(v.unsigned_abs()) + i128::from(d)) / (2 * i128::from(d));
    (if v < 0 { -q } else { q }) as i64
}

#[test]
fn half_away_rounding_of_published_velocities() {
    assert_eq!([30_000, -30_000, 29_999, -29_999, 89_999, -90_000].map(|v| half_away(v, 60_000)), [1, -1, 0, 0, 1, -2]);
    // The library publishes exactly this rounding, ties included.
    for v in [30_000i64, -30_000, 29_999, -29_999, 90_000, -90_000, 5_400_000] {
        assert_eq!(uc_rules::position::velocity_mm_s([v, 0, 0])[0], half_away(v, 60_000), "{v}");
    }
}

#[test]
fn data_match_through_the_session() {
    let rows = data_match::run(&synthetic(), &mut || {
        let mut d = Driver::new(None, [0; 4]);
        Box::new(move |dm: data_match::Demand| {
            let (view, m) = d.tick(dm.linear, dm.angular, dm.mode);
            // The published view agrees with the exact motion.
            for i in 0..3 {
                assert_eq!(view.vel_mm_s[i], half_away(m.vel_v[i], 60_000));
                assert_eq!(view.sub_mm[i], m.s_um3600[i] / 60_000);
            }
            data_match::Sample {
                vel: m.vel_v,
                ang: m.ang_w,
            }
        })
    });
    for r in &rows {
        println!("{r}");
        assert_eq!(r.verdict, data_match::Verdict::Pass, "{r}");
    }
}

/// The docking creep of WP-F4 §5 through the session: the exact position read from the publication (`pos_mm` and
/// `s_um3600`) against the exact oracle in body coordinates (`b' = b + clamp(t − b)`, `p = R B`), within the predicted
/// budget, and the published millimetre within one of the oracle's.
#[test]
fn docking_creep_through_the_session() {
    let p = Envelope::decode(&synthetic()).unwrap();
    let axis = |a: [f64; 3], deg: f64| {
        let h = (deg as f64).to_radians() / 2.0;
        Quat::normalise([a[0] * h.sin(), a[1] * h.sin(), a[2] * h.sin(), h.cos()]).unwrap()
    };
    let q = axis([0.0, 0.0, 1.0], 30.0).compose(axis([1.0, 0.0, 0.0], 45.0));
    let mut d = Driver::new(None, q.0);
    let start = exact(&d.read().0, &d.read().1);
    let speeds = [1i64, 7, 30].map(|mm| mm * 60_000);
    let (ticks, reverse) = (36_000u64, 1_200u64);
    let (m, n) = (q.numerators(), q.norm2());
    let (mut b, mut big_b) = ([0i128; 3], [0i128; 3]);
    let eps = 3.0 * 2f64.powi(-31);
    let vmax = speeds.iter().map(|v| (v * v) as f64).sum::<f64>().sqrt();
    let a_max = p.accel_pos[0].iter().chain(&p.accel_neg[0]).copied().max().unwrap() as f64;
    let (mut budget, mut worst) = (0f64, 0f64);
    for k in 0..ticks {
        let sign = if (k / reverse) % 2 == 0 { 1 } else { -1 };
        let t = speeds.map(|v| sign * v);
        let (view, motion) = d.tick(t, [0; 3], UC_MODE_PRECISION);
        for i in 0..3 {
            let c = (i128::from(t[i]) - b[i]).clamp(-i128::from(p.accel_neg[0][i]), i128::from(p.accel_pos[0][i]));
            b[i] += c;
            big_b[i] += b[i];
        }
        budget += 3f64.sqrt() * (1.5 + eps * vmax);
        if k % reverse == 0 {
            budget += 4.0 * (3f64.sqrt() / 2.0 + eps * a_max) + 2.0 * 3f64.sqrt();
        }
        let pos = exact(&view, &motion);
        let err = (0..3)
            .map(|i| {
                let mb: i128 = (0..3).map(|j| m[i][j] * big_b[j]).sum();
                let e = ((pos[i] - start[i]) * n - mb) as f64 / n as f64;
                e * e
            })
            .sum::<f64>()
            .sqrt();
        worst = worst.max(err);
        assert!(err <= budget, "tick {k}: {err} s-units over {budget}");
        if k % 600 == 599 || k == ticks - 1 {
            // The published millimetre against the oracle's.
            for i in 0..3 {
                let o: f64 = (0..3).map(|j| m[i][j] as f64 * big_b[j] as f64).sum::<f64>() / n as f64;
                let want = ((start[i] as f64 + o) / 3_600_000.0).floor() as i64;
                assert!((view.pos_mm[i] - want).abs() <= 1, "tick {k} axis {i}: {} vs {want}", view.pos_mm[i]);
            }
        }
    }
    println!("UCSIM_CREEP worst_s_units={worst:.1} budget_s_units={budget:.1} worst_mm={:.5}", worst / 3.6e6);
}
