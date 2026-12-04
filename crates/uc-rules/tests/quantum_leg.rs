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

/// Code review r2, finding 1 (§11; §12 "No spatial work, bounded work"): a late ramp cut on review r2's falling profile
/// (`D` 83,334 mm/s, `E` 0, `A₁` 600, `A₂` 1 mm/s², 500 km: `h` 16,639) at `index` 16,000 (`N_eff` 32,000). Every tick
/// from the cut to the drop-out, stage 6's drop-out included, stays within one constant operation bound: the drop-out's
/// `u_abort = d(16,000)` comes from the retained `w = Wc(cut − 1)` in constant time, never by re-summing the ramp; and
/// it equals the plan's `abort_speed` (the cooldown it gives is the reference's).
#[test]
fn a_late_ramp_cut_drops_out_in_constant_work() {
    let (mut f, mut qd) = (flight(), quantum());
    qd.normal.calibration_delay_us = 0;
    (qd.normal.drive_speed_mm_s, qd.normal.engage_speed_mm_s, qd.normal.stage_one_accel_mm_s2, qd.normal.stage_two_accel_mm_s2) =
        (83_334, 0, 600, 1);
    let p = &mut f.quantum.params;
    (p.drive_speed_mm_s, p.engage_speed_mm_s, p.stage_one_accel_mm_s2, p.stage_two_accel_mm_s2, p.calibration_delay_us) =
        (83_334, 0, 600, 1, 0);
    let content = content_of(vec![(f, qd)], world_section()).unwrap();
    let mut q: Q = Q::on(content.clone());
    let start = STATION_X_MM - 24 * KM_MM - 500 * KM_MM;
    q.step(&[ship(1, 0, STAR, [start, 0, 0], [0; 4]), pilot(1, 1)]);
    q.step(&[q.order(1, Action::Spool, 0), q.order(1, Action::Target, D_STATION)]);
    q.until(QC::Calibrated, 400);
    while q.q(1).phase != Phase::Spooled {
        q.step(&[]);
    }
    q.step(&[q.order(1, Action::Engage, 0)]);
    let leg = q.q(1).leg.expect("departed");
    assert_eq!((leg.h, leg.c), (16_639, 337_830));
    while q.q(1).leg.unwrap().index < 16_000 {
        q.step(&[]);
    }
    let drive = content.quantum(0).unwrap().normal;
    let plan = uc_rules::quantum::plan::Plan::new(&drive.law(), 0, leg.length).unwrap();
    let t_abort = drive.abort_cooldown(plan.abort_speed(16_000));
    q.step(&[q.order(1, Action::Abort, 0)]);
    assert_eq!(q.q(1).leg.unwrap().cut, 16_001);
    let (mut speeds, mut divisions) = (0, 0);
    loop {
        let c0 = q.w.counters();
        let events = q.step(&[]);
        let c1 = q.w.counters();
        speeds = speeds.max(c1.speeds - c0.speeds);
        divisions = divisions.max(c1.divisions - c0.divisions);
        if q.q(1).phase != Phase::Transit {
            assert_eq!(events.iter().map(|e| e.code).collect::<Vec<_>>(), [QC::Dropped]);
            break;
        }
    }
    println!("braking to the drop-out: at most {speeds} closed-form speeds and {divisions} 256-bit divisions a tick");
    assert!(speeds <= 3 && divisions <= 6, "a constant bound per tick, stage 6 included: {speeds} speeds, {divisions} divisions");
    assert_eq!(q.tick, leg.departure_tick + 32_000 - 1, "N_eff = 32,000");
    assert_eq!(q.q(1).cooldown_end, q.tick + t_abort, "T_abort from d(16,000)");
}

/// Ships at the 10 Gm start in the star frame, piloted, spooled and targeted at the planet (the zero-delay twin), and
/// the tick they are ready.
fn fleet(q: &mut Q, first: u64, n: u64) {
    let mut ops = vec![];
    for i in 0..n {
        let id = first + i;
        ops.push(ship(id, ZERO_DELAY, STAR, [PLANET_X_MM + 10_001_050 * KM_MM, 0, i as i64 * 1_000], FACING_MINUS_X));
        ops.push(uc_rules::Op::Pilot { ship: uc_rules::Incarnation { entity: PersistId(id), generation: 1 }, actor: 7, epoch: 1 });
        ops.push(uc_rules::Op::Quantum {
            ship: uc_rules::Incarnation { entity: PersistId(id), generation: 1 },
            pilot: 7,
            epoch: 1,
            action: Action::Spool,
            destination: 0,
        });
        ops.push(uc_rules::Op::Quantum {
            ship: uc_rules::Incarnation { entity: PersistId(id), generation: 1 },
            pilot: 7,
            epoch: 1,
            action: Action::Target,
            destination: D_PLANET,
        });
    }
    q.step(&ops);
}

/// §12 "No spatial work, bounded work": a session with 0 and with 1,000 ships in transit records the same spatial work for
/// every other entity (a body and a calibrating ship), tick for tick.
#[test]
fn ships_in_transit_add_no_spatial_work_for_others() {
    let others = |transit: u64| {
        let mut q: Q = Q::route();
        q.step(&[ship(1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]), pilot(1, 1)]);
        fleet(&mut q, 100, transit);
        q.step(&[q.order(1, Action::Spool, 0), q.order(1, Action::Target, D_PLANET)]);
        q.run(330 - q.tick);
        let engage: Vec<_> = (100..100 + transit).map(|id| q.order(id, Action::Engage, 0)).collect();
        q.step(&engage);
        let c0 = q.w.counters();
        q.run(50);
        let c1 = q.w.counters();
        (c1.samples - c0.samples, c1.walks - c0.walks, c1.links - c0.links, c1.carries - c0.carries, c1.contains - c0.contains, c1.crossings - c0.crossings)
    };
    let (none, thousand) = (others(0), others(1_000));
    println!("spatial work over 50 ticks for the others: {none:?} (0 in transit), {thousand:?} (1,000 in transit)");
    assert_eq!(none, thousand);
}

/// §7.3 and §14 "No environment in transit" (code review r6, finding 2): the public `World::environment` query. A
/// zero-delay Golem 1,070 km from the planet's centre in its frame is inside the 1,080 km atmosphere (the ordinary
/// sample has air); once in Transit on the same-frame leg to the planet's destination (`A` at 1,050 km, every point of
/// the leg inside the atmosphere), the query answers the vacuum (`Environment::default()`) on every Transit tick and
/// costs no environment sample, gravity walk, link, carry or containment test (the counters unchanged by the query);
/// after the arrival the ordinary sample returns.
#[test]
fn the_environment_query_answers_the_vacuum_in_transit() {
    use uc_rules::flight::Environment;
    let mut q: Q = Q::route();
    q.step(&[ship(1, ZERO_DELAY, PLANET, [1_070 * KM_MM, 0, 0], FACING_MINUS_X), pilot(1, 1)]);
    q.step(&[q.order(1, Action::Spool, 0), q.order(1, Action::Target, D_PLANET)]);
    q.until(QC::Calibrated, 400);
    while q.q(1).phase != Phase::Spooled {
        q.step(&[]);
    }
    let c0 = q.w.counters();
    let ordinary = q.w.environment(PersistId(1), q.tick).unwrap();
    let c1 = q.w.counters();
    println!("the ordinary sample 1,070 km out: {ordinary:?}");
    assert_ne!(ordinary, Environment::default(), "the ordinary sample is not the vacuum");
    assert!(ordinary.in_atmosphere && ordinary.density > 0, "inside the 1,080 km atmosphere");
    assert!(c1.samples > c0.samples && c1.walks > c0.walks, "the ordinary query samples and walks: {c0:?} → {c1:?}");
    q.step(&[q.order(1, Action::Engage, 0)]);
    assert!(applied(&q.outcomes[0]), "{:?}", q.outcomes[0]);
    let mut ticks = 0;
    while q.q(1).phase == Phase::Transit {
        let before = q.w.counters();
        let env = q.w.environment(PersistId(1), q.tick).unwrap();
        let after = q.w.counters();
        assert_eq!(env, Environment::default(), "the vacuum in Transit at tick {}", q.tick);
        assert_eq!(after, before, "no spatial work for the query at tick {}", q.tick);
        ticks += 1;
        q.step(&[]);
    }
    assert!(ticks > 1, "queried on {ticks} transit ticks");
    // After the arrival the ordinary sample returns.
    assert_ne!(q.w.environment(PersistId(1), q.tick).unwrap(), Environment::default());
    println!("the vacuum on {ticks} transit ticks with no counter change");
}

/// §12 "Cost" (§2.4 of the PU design), a measurement: µs per entity-tick with 1,000 ships in transit (10 Gm legs) and
/// 1,000 calibrating, and the Engage pass alone. Run in release:
/// `cargo test --release -p uc-rules --test quantum_leg -- --ignored --nocapture quantum_cost`.
#[test]
#[ignore]
fn quantum_cost() {
    let mut q: Q = Q::route();
    fleet(&mut q, 1, 1_000);
    fleet(&mut q, 10_001, 1_000);
    q.run(330 - q.tick);
    let engage: Vec<_> = (1..=1_000).map(|id| q.order(id, Action::Engage, 0)).collect();
    q.tick += 1;
    let t = std::time::Instant::now();
    for op in &engage {
        assert!(applied(&q.w.apply(op, uc_protocol::Tick(q.tick))));
    }
    let engage_us = t.elapsed().as_secs_f64() * 1e6 / 1_000.0;
    q.w.advance(uc_protocol::Tick(q.tick));
    let ticks = 1_000u64;
    let c0 = q.w.counters();
    let start = std::time::Instant::now();
    let mut samples = vec![];
    for _ in 0..ticks {
        let t = std::time::Instant::now();
        q.step(&[]);
        samples.push(t.elapsed().as_secs_f64() * 1e6 / 2_000.0);
    }
    let per = start.elapsed().as_secs_f64() * 1e6 / (ticks as f64 * 2_000.0);
    samples.sort_by(|a, b| a.partial_cmp(b).unwrap());
    let p99 = samples[(samples.len() * 99) / 100];
    let c1 = q.w.counters();
    assert!((1..=1_000).all(|id| q.q(id).phase == Phase::Transit));
    println!(
        "UCRULES_QUANTUM_COST transit=1000 calibrating=1000 ticks={ticks} us_per_entity_tick={per:.4} p99={p99:.4} engage_us={engage_us:.2} \
         divisions_per_transit_tick={:.3} speeds_per_transit_tick={:.3}",
        (c1.divisions - c0.divisions) as f64 / (ticks as f64 * 1_000.0),
        (c1.speeds - c0.speeds) as f64 / (ticks as f64 * 1_000.0)
    );
}
