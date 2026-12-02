//! WP-F6 PR 2 at the rules level (`docs/work-packages/WP-F6-quantum-leg.md` §12 "PR 2"): the route fixture's leg from
//! the station to the planet, F0's exit check at the rules level (departure at 391 = `k_min`, arrival at 1,548, one
//! arrival crossing, one `QT_ARRIVED`, no per-cell work in transit), the plan against an independent oracle, and the
//! timeline's events at their emitting stages.
#[path = "support/plan_oracle.rs"]
mod plan_oracle;
#[path = "support/route.rs"]
mod route;

use plan_oracle::{GOLEM as GOLEM_DRIVE, arrival_error};
use route::*;
use uc_protocol::PersistId;
use uc_rules::quantum::{Action, Code as QC, Phase};

/// The fixture's spawn: the Golem in the station frame at (+1,000 m, 0, 0), identity (body +X toward the planet), at
/// rest, piloted; Spool and Target (the planet) at tick 1.
#[allow(dead_code)]
fn spawn(q: &mut Q) {
    q.step(&[ship(1, GOLEM, STATION, [1_000_000, 0, 0], [0; 4]), pilot(1, 1)]);
}

/// The analytic arrival point in the star frame and the route length (Appendix B): `A` on the planet's −X side at the
/// arrival radius, `L` = 1,287,993,655 m.
fn fixture_geometry() -> (i128, i128) {
    let a_x = i128::from(PLANET_X_MM - 1_050 * KM_MM) * S_PER_MM;
    let s_x = i128::from(STATION_X_MM + 1_000_000) * S_PER_MM;
    (a_x, a_x - s_x)
}

#[test]
fn the_route_fixtures_leg_departs_at_k_min_and_arrives_at_1548() {
    // One batch at tick 1: the create, the pilot, Spool and Target (the planet).
    let mut q: Q = Q::route();
    let create = ship(1, GOLEM, STATION, [1_000_000, 0, 0], [0; 4]);
    q.tick += 1;
    for op in [create, pilot(1, 1)] {
        assert!(applied(&q.w.apply(&op, uc_protocol::Tick(1))));
    }
    let spool = q.order(1, Action::Spool, 0);
    let target = q.order(1, Action::Target, D_PLANET);
    for op in [spool, target] {
        let o = q.w.apply(&op, uc_protocol::Tick(1));
        assert!(applied(&o), "{o:?}");
    }
    q.w.advance(uc_protocol::Tick(1));
    let d = q.w.content().quantum(GOLEM).unwrap().normal;
    println!("Golem ticks: {:?}", d.ticks);
    assert_eq!((d.ticks.spool, d.ticks.delay, d.ticks.cool, d.ticks.step_max, d.ticks.n_cal), (318, 90, 864, 16_666_667, 300));
    assert_eq!(d.ticks.k_min, 391);
    let spooled = q.until(QC::Spooled, 400);
    assert_eq!(spooled, 318);
    assert_eq!(q.q(1).phase, Phase::Spooled);
    let calibrated = q.until(QC::Calibrated, 400);
    assert_eq!(calibrated, 390, "calibration during the spool: 90 delay ticks, then 300 steps");
    assert!(q.q(1).calibration >= q.q(1).sample.requirement);
    // Engage at 391 = k_min.
    let engage = q.order(1, Action::Engage, 0);
    let membership = q.e(1).membership;
    let events = q.step(&[engage]);
    assert_eq!(q.tick, 391);
    assert!(applied(&q.outcomes[0]), "{:?}", q.outcomes[0]);
    assert_eq!(events.iter().map(|e| e.code).collect::<Vec<_>>(), [QC::Departed]);
    let leg = q.q(1).leg.unwrap();
    println!("leg: {leg:?}");
    assert_eq!((leg.n1, leg.n2, leg.h, leg.c), (1, 757, 579, 0));
    assert_eq!(leg.t, 4_644_740_959_273_069_142);
    let (a_x, l) = fixture_geometry();
    assert_eq!(leg.length, l);
    assert_eq!(l, 1_287_993_655_000 * S_PER_MM);
    assert_eq!(leg.route_frame, STAR);
    assert_eq!(q.e(1).frame, STAR);
    assert_eq!(q.e(1).membership, membership + 1, "the departure reframe into the star frame");
    // The oracle: the plan, its first move and the peak.
    let oracle = GOLEM_DRIVE.plan(0, l, true).unwrap();
    assert_eq!((oracle.n1, oracle.n2, oracle.h, oracle.c, oracle.n, oracle.t), (1, 757, 579, 0, 1_158, leg.t));
    assert_eq!(oracle.d(1), 89_845_687_386);
    assert_eq!(oracle.peak(), 9_052_729_902_881_880);
    // The first tick moved d(1) along +X.
    let s_x = i128::from(STATION_X_MM + 1_000_000) * S_PER_MM;
    assert_eq!(q.e(1).pos, [s_x + oracle.d(1), 0, 0]);
    // Transit: every tick moves Z(index) exactly, with no spatial work.
    let before = q.w.counters();
    let mut arrived = 0;
    while q.q(1).phase == Phase::Transit {
        let last = q.tick + 1 == 391 + 1_158 - 1;
        let index = u64::from(q.q(1).leg.unwrap().index);
        let c0 = q.w.counters();
        let events = q.step(&[]);
        let c1 = q.w.counters();
        if !last {
            assert_eq!(q.e(1).pos, [s_x + oracle.z[index as usize + 1], 0, 0], "tick {}", q.tick);
            assert_eq!(
                (c1.samples, c1.walks, c1.links, c1.carries, c1.contains, c1.crossings),
                (c0.samples, c0.walks, c0.links, c0.carries, c0.contains, c0.crossings),
                "no spatial work in transit (tick {})",
                q.tick
            );
            assert!(c1.divisions - c0.divisions <= 3 && c1.speeds - c0.speeds <= 2 && c1.progress - c0.progress == 1);
            assert!(events.is_empty());
        } else {
            arrived = q.tick;
            assert_eq!(events.iter().map(|e| e.code).collect::<Vec<_>>(), [QC::Arrived]);
        }
    }
    println!("counters before transit {before:?}, after {:?}", q.w.counters());
    assert_eq!(arrived, 1_548);
    // The arrival: in the planet's frame, one membership increment, at A carried into the planet at q(1548).
    let e = q.e(1);
    assert_eq!(e.frame, PLANET);
    assert_eq!(e.membership, membership + 2);
    assert_eq!(e.angular, [0; 3]);
    let a = [a_x, 0, 0];
    let carried = q.w.carry_position(STAR, a, PLANET, 1_548).unwrap();
    let err = (0..3).map(|i| ((e.pos[i] - carried[i]) as f64).powi(2)).sum::<f64>().sqrt();
    println!("arrival position {:?} in the planet's frame, {err} s-units from the carried analytic point", e.pos);
    assert!(err <= 10.0 + 3_600.0 * 5.0, "within ε_A plus the link bound");
    assert_eq!(q.q(1).phase, Phase::Cooldown);
    assert_eq!(q.q(1).cooldown_end, 1_548 + 864);
    assert_eq!(q.events.iter().filter(|(_, e)| e.code == QC::Arrived).count(), 1);
    assert_eq!(q.events.iter().filter(|(_, e)| e.code == QC::Dropped).count(), 0);
    // The arrival point's own construction against the oracle.
    let m = [i128::from(PLANET_X_MM) * S_PER_MM, 0, 0];
    let d = [s_x - m[0], 0, 0];
    assert!(arrival_error(a, m, d, 1_050_000_000_000 * 3_600) < 1.0);
    // Cooldown, then Ready and Idle with every field 0.
    let ready = q.until(QC::Ready, 900);
    assert_eq!(ready, 1_548 + 864);
    assert!(q.q(1).is_created() || (q.q(1).phase == Phase::Idle && q.q(1).leg.is_none() && q.q(1).cooldown_end == 0));
    let _ = PersistId(1);
}
