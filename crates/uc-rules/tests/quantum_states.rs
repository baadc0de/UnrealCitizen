//! WP-F6 PR 2's state machine (`docs/work-packages/WP-F6-quantum-leg.md` §4, §5, §6.6, §7.3, §12 "The state
//! machine"): every transition of §4.3 with the fields it sets, every refusal of §4.4 with its tagged receipt and the
//! state unchanged, the generic subject outcomes, the one-batch sequences, the settled incarnation, calibration's bands
//! and events at their emitting stage.
#[path = "support/plan_oracle.rs"]
mod plan_oracle;
#[path = "support/route.rs"]
mod route;

use route::*;
use uc_protocol::{PersistId, Tick};
use uc_rules::flight::Quat;
use uc_rules::quantum::{Action, Code as QC, Phase, Refusal};
use uc_rules::{Code, Fence, Incarnation, Op};

/// Create ship `id` (content `content`) in `frame` at `pos_mm`, oriented `q`, and give it pilot (7, 1), in one tick.
fn spawn(q: &mut Q, id: u64, content: u32, frame: u32, pos_mm: [i64; 3], orientation: [i32; 4]) {
    q.step(&[ship(id, content, frame, pos_mm, orientation), pilot(id, 1)]);
    assert!(q.outcomes.iter().all(applied), "{:?}", q.outcomes);
}
/// Spool and target `dest`, then run until the ship is Spooled and calibrated (or `limit` ticks).
fn prepare(q: &mut Q, id: u64, dest: u32, limit: u64) {
    let ops = [q.order(id, Action::Spool, 0), q.order(id, Action::Target, dest)];
    q.step(&ops);
    assert!(q.outcomes.iter().all(applied), "{:?}", q.outcomes);
    for _ in 0..limit {
        let s = q.q(id);
        if s.phase == Phase::Spooled && s.sample.requirement > 0 && s.calibration >= s.sample.requirement {
            return;
        }
        q.step(&[]);
    }
    panic!("ship {id} not ready: {:?}", q.q(id));
}
/// Apply one order now and expect the tagged refusal `r`, the ship's state unchanged.
#[track_caller]
fn refused(q: &mut Q, id: u64, action: Action, destination: u32, r: Refusal) {
    let before = (q.q(id), q.e(id).clone());
    let o = q.now(q.order(id, action, destination));
    assert_eq!(tagged(&o), Some(r as u64), "{action:?}: {o:?}");
    assert_eq!(o.result, (21 << 32) | r as u64);
    assert_eq!((q.q(id), q.e(id).clone()), before, "a refused order changes nothing");
    assert!(o.events.is_empty());
}
const Y90: [i32; 4] = [0, 759_250_125, 0, 759_250_125];

// ---- §4.2: the subject and the pilot ----

#[test]
fn generic_subjects_and_stale_pilots() {
    let mut q: Q = Q::route();
    spawn(&mut q, 1, GOLEM, STATION, [1_000_000, 0, 0], [0; 4]);
    q.step(&[Op::Create(uc_rules::Create {
        id: Some(PersistId(2)),
        kind: uc_rules::Kind::Body,
        frame: STATION,
        content: 0,
        pos_mm: [0; 3],
        vel_mm_s: [0; 3],
        orientation: [0; 4],
    })]);
    let order = |id: u64, generation: u64, pilot: u64, epoch: u64| Op::Quantum {
        ship: Incarnation { entity: PersistId(id), generation },
        pilot,
        epoch,
        action: Action::Spool,
        destination: 0,
    };
    // Never created, a body: DENIED with result 0.
    for o in [q.now(order(9, 1, 7, 1)), q.now(order(2, 1, 7, 1))] {
        assert_eq!((o.code, o.result), (Code::Denied, 0));
    }
    // A stale pilot tuple: STALE, result 0.
    for (p, e) in [(8, 1), (7, 2), (7, 0)] {
        let o = q.now(order(1, 1, p, e));
        assert_eq!((o.code, o.result), (Code::Stale, 0), "pilot ({p}, {e})");
    }
    // An older incarnation and a destroyed one: STALE, result 0.
    assert_eq!(q.now(order(1, 2, 7, 1)).code, Code::Stale);
    let f = q.fence(1);
    q.step(&[Op::Destroy(f)]);
    let o = q.now(order(1, 1, 7, 1));
    assert_eq!((o.code, o.result), (Code::Stale, 0));
}

// ---- §4.3: every transition ----

#[test]
fn spool_target_clear_and_unspool_set_their_fields() {
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
    assert!(q.q(1).is_created());
    // Spool: Spooling, spool counts this tick in stage 3q.
    q.step(&[q.order(1, Action::Spool, 0)]);
    assert_eq!((q.q(1).phase, q.q(1).spool), (Phase::Spooling, 1));
    refused(&mut q, 1, Action::Spool, 0, Refusal::WrongSpoolState);
    // Target at tick k: target = d + 1, target_tick = k; the same tick's stage 3q takes the sample (zero delay: a step).
    q.step(&[q.order(1, Action::Target, D_PLANET)]);
    let s = q.q(1);
    assert_eq!((s.target, s.target_tick, s.spool), (D_PLANET + 1, q.tick, 2));
    assert_eq!(s.sample.requirement, 5_000_000_000);
    assert_eq!(s.sample.cos_ppm, 1_000_000);
    assert_eq!(s.sample.flags, 1, "the delay elapsed (zero delay)");
    assert_eq!(s.calibration, 16_666_667, "the first step in the Target's own tick");
    // A retarget resets calibration (QT_CALIBRATION_LOST at stage 1) and the same tick's 3q steps again.
    let o = q.now(q.order(1, Action::Target, D_STATION));
    assert!(applied(&o));
    assert_eq!(o.events.iter().map(|e| e.code).collect::<Vec<_>>(), [QC::CalibrationLost]);
    assert_eq!(q.q(1).calibration, 0, "at the emitting stage");
    q.w.advance(Tick(q.tick + 1));
    q.tick += 1;
    // ClearTarget: no target, sample zero, calibration reset.
    let o = q.now(q.order(1, Action::ClearTarget, 0));
    assert_eq!(o.events.len(), 0, "station in its own arrival radius: the sample stalls nothing, but no progress either");
    let s = q.q(1);
    assert_eq!((s.target, s.target_tick, s.sample, s.calibration), (0, 0, Default::default(), 0));
    // Unspool: Idle, spool 0, target kept.
    q.step(&[q.order(1, Action::Target, D_PLANET)]);
    let o = q.now(q.order(1, Action::Unspool, 0));
    assert!(applied(&o));
    assert_eq!(o.events.iter().map(|e| e.code).collect::<Vec<_>>(), [QC::CalibrationLost]);
    let s = q.q(1);
    assert_eq!((s.phase, s.spool, s.target, s.calibration), (Phase::Idle, 0, D_PLANET + 1, 0));
    refused(&mut q, 1, Action::Unspool, 0, Refusal::WrongSpoolState);
    // In Idle with a target the sample is taken (for display) but nothing progresses.
    q.step(&[]);
    assert!(q.q(1).sample.requirement > 0 && q.q(1).calibration == 0);
    // Unknown destination.
    refused(&mut q, 1, Action::Target, 5, Refusal::UnknownDestination);
}

/// §5.1, §5.2, §7.3: the Golem spools 318 ticks; Target at 1 and Spool at 73 finish the spool and the calibration on
/// tick 390, the events `QT_SPOOLED` then `QT_CALIBRATED`, each with its effect at stage 3q.
#[test]
fn stage_3q_orders_spooled_before_calibrated() {
    let mut q: Q = Q::route();
    q.tick = 1;
    for op in [ship(1, GOLEM, STATION, [1_000_000, 0, 0], [0; 4]), pilot(1, 1)] {
        q.w.apply(&op, Tick(1));
    }
    assert!(applied(&q.w.apply(&q.order(1, Action::Target, D_PLANET), Tick(1))));
    q.w.advance(Tick(1));
    q.run(71);
    assert_eq!(q.tick, 72);
    q.step(&[q.order(1, Action::Spool, 0)]);
    assert_eq!(q.tick, 73);
    while q.tick < 389 {
        assert!(q.step(&[]).is_empty() || q.tick < 91);
    }
    let before = q.q(1);
    assert!(before.calibration < 5_000_000_000 && before.phase == Phase::Spooling);
    let events = q.step(&[]);
    assert_eq!(q.tick, 390);
    assert_eq!(events.iter().map(|e| e.code).collect::<Vec<_>>(), [QC::Spooled, QC::Calibrated]);
    let s = q.q(1);
    assert_eq!((s.phase, s.spool), (Phase::Spooled, 318));
    assert!(s.calibration >= s.sample.requirement);
}

/// §5.2: the bands, by a ship turned in place between ticks: progress at 0° and 5° (300 and 302 ticks), a stall
/// between 5° and 8°, a reset beyond 8° and at 120° (`QT_CALIBRATION_LOST`), no progress before the delay.
#[test]
fn calibration_bands() {
    let turn = |deg: f64| -> [i32; 4] {
        let h = deg.to_radians() / 2.0;
        Quat::normalise([0.0, 0.0, h.sin(), h.cos()]).unwrap().0
    };
    let ticks_to_calibrate = |deg: f64| {
        let mut q: Q = Q::route();
        spawn(&mut q, 1, GOLEM, STATION, [1_000_000, 0, 0], turn(deg));
        q.step(&[q.order(1, Action::Spool, 0), q.order(1, Action::Target, D_PLANET)]);
        let start = q.tick;
        // No progress while the delay is pending (90 ticks).
        q.run(89);
        assert_eq!(q.q(1).calibration, 0);
        let t = q.until(QC::Calibrated, 400);
        t - start - 89
    };
    assert_eq!(ticks_to_calibrate(0.0), 300);
    assert_eq!(ticks_to_calibrate(4.999), 302, "16,603,250 a tick near the process limit");
    // Stall and reset.
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
    q.step(&[q.order(1, Action::Spool, 0), q.order(1, Action::Target, D_PLANET)]);
    q.run(10);
    let progress = q.q(1).calibration;
    assert!(progress > 0);
    let set_turn = |q: &mut Q, deg: f64| q.edit(|d| d.entities.get_mut(&PersistId(1)).unwrap().orientation = Quat(turn(deg))).unwrap();
    set_turn(&mut q, 6.5);
    q.run(5);
    assert_eq!(q.q(1).calibration, progress, "stalled between 5° and 8°");
    set_turn(&mut q, 9.0);
    let events = q.step(&[]);
    assert_eq!(events.iter().map(|e| e.code).collect::<Vec<_>>(), [QC::CalibrationLost]);
    assert_eq!(q.q(1).calibration, 0, "reset beyond 8°");
    set_turn(&mut q, 120.0);
    assert!(q.step(&[]).is_empty(), "already 0: no event");
    assert_eq!(q.q(1).calibration, 0);
    // At 120° from positive progress (code review r5, finding 3): progress rebuilt at 0°, then one step at 120° is one
    // QT_CALIBRATION_LOST and zero progress (an obtuse angle never keeps or decrements it).
    set_turn(&mut q, 0.0);
    q.run(5);
    let progress = q.q(1).calibration;
    assert!(progress > 0 && progress < q.q(1).sample.requirement, "positive progress before the 120° step: {progress}");
    set_turn(&mut q, 120.0);
    let events = q.step(&[]);
    assert_eq!(events.iter().map(|e| e.code).collect::<Vec<_>>(), [QC::CalibrationLost], "one event at 120°");
    assert_eq!(q.q(1).calibration, 0, "reset at 120°");
    assert!(q.q(1).sample.cos_ppm < -400_000, "the sample is the obtuse angle: {}", q.q(1).sample.cos_ppm);
    assert!(q.step(&[]).is_empty() && q.q(1).calibration == 0, "no second event while it stays there");
}

/// §5.2, §12 "Calibration" (code review r5, finding 3): `QT_CALIBRATED` again after a rise of the requirement is made
/// up. The 1,000 km twin, aligned with the station's marker 200 km out along +X, calibrates to its finite-range
/// requirement (one `QT_CALIBRATED`); moved to 600 km along the same line (by a restore at the same tick, still
/// aligned) its requirement rises above its progress; it keeps progressing and emits exactly one new `QT_CALIBRATED`
/// on the tick it makes up the deficit, then none while it holds the requirement.
#[test]
fn calibrated_again_after_the_requirement_rises() {
    let mut q: Q = Q::route();
    let at = |km: i64| [STATION_X_MM + km * KM_MM, 0, 0];
    spawn(&mut q, 1, RANGE_1000_KM, STAR, at(200), FACING_MINUS_X);
    q.step(&[q.order(1, Action::Spool, 0), q.order(1, Action::Target, D_STATION)]);
    q.until(QC::Calibrated, 800);
    let near = q.q(1).sample.requirement;
    assert_eq!(q.q(1).calibration, near, "calibrated to the 200 km requirement");
    q.run(3);
    let calibrated = |q: &Q| q.events.iter().filter(|(_, e)| e.code == QC::Calibrated).count();
    assert_eq!(calibrated(&q), 1);
    assert_eq!(q.q(1).calibration, near, "held at the requirement, no further event");
    // Farther along the same line: the requirement rises.
    q.edit(|d| d.entities.get_mut(&PersistId(1)).unwrap().pos = exact_mm(at(600))).unwrap();
    let events = q.step(&[]);
    let far = q.q(1).sample.requirement;
    assert!(far > near && q.q(1).calibration < far, "the requirement rose: {near} → {far}");
    assert!(q.q(1).sample.cos_ppm == 1_000_000 && events.is_empty(), "still aligned, progressing: {events:?}");
    let deficit = far - near;
    let tick = q.until(QC::Calibrated, 800);
    assert_eq!(q.q(1).calibration, far);
    assert_eq!(calibrated(&q), 2, "exactly one new QT_CALIBRATED");
    q.run(5);
    assert_eq!(calibrated(&q), 2, "none while it holds the requirement");
    assert!(q.events.iter().all(|(_, e)| e.code != QC::CalibrationLost), "a rise is no loss");
    println!("requirement 200 km {near} → 600 km {far} (deficit {deficit}); calibrated again at tick {tick}");
}

// ---- §4.4: every refusal ----

#[test]
fn refusals_one_to_six_and_fifteen_to_nineteen() {
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
    refused(&mut q, 1, Action::Engage, 0, Refusal::NotSpooled);
    refused(&mut q, 1, Action::Abort, 0, Refusal::NotInTransit);
    refused(&mut q, 1, Action::Unspool, 0, Refusal::WrongSpoolState);
    q.step(&[q.order(1, Action::Spool, 0)]);
    refused(&mut q, 1, Action::Engage, 0, Refusal::NotSpooled);
    q.run(320);
    assert_eq!(q.q(1).phase, Phase::Spooled);
    refused(&mut q, 1, Action::Engage, 0, Refusal::NoTarget);
    refused(&mut q, 1, Action::Target, 9, Refusal::UnknownDestination);
    q.step(&[q.order(1, Action::Target, D_PLANET)]);
    refused(&mut q, 1, Action::Engage, 0, Refusal::NotCalibrated);
    q.until(QC::Calibrated, 400);
    let o = q.now(q.order(1, Action::Engage, 0));
    assert!(applied(&o));
    q.w.advance(Tick(q.tick + 1));
    q.tick += 1;
    for a in [Action::Spool, Action::Unspool, Action::Target, Action::ClearTarget, Action::Engage] {
        refused(&mut q, 1, a, if a == Action::Target { 1 } else { 0 }, Refusal::InTransit);
    }
    // Abort at index 1, then a second Abort: 19.
    let o = q.now(q.order(1, Action::Abort, 0));
    assert!(applied(&o));
    refused(&mut q, 1, Action::Abort, 0, Refusal::AlreadyAborted);
    q.w.advance(Tick(q.tick + 1));
    q.tick += 1;
    // N_eff = 2: the drop-out on the Abort's own tick; Cooldown, 4 for every order, 15 for Abort.
    assert_eq!(q.q(1).phase, Phase::Cooldown);
    for a in [Action::Spool, Action::Unspool, Action::Target, Action::ClearTarget, Action::Engage] {
        refused(&mut q, 1, a, 0, Refusal::InCooldown);
    }
    refused(&mut q, 1, Action::Abort, 0, Refusal::NotInTransit);
}

#[test]
fn refusal_sixteen_braking() {
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
    prepare(&mut q, 1, D_PLANET, 400);
    q.step(&[q.order(1, Action::Engage, 0)]);
    let leg = q.q(1).leg.unwrap();
    // Up to index h + c − 1 an Abort is accepted; at h + c the next tick brakes.
    while u64::from(q.q(1).leg.unwrap().index) < u64::from(leg.h + leg.c) {
        q.step(&[]);
    }
    refused(&mut q, 1, Action::Abort, 0, Refusal::Braking);
}

#[test]
fn refusals_with_geometry() {
    // 10: within the station's arrival radius (the fixture's spawn, 1 km from its marker).
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
    q.step(&[q.order(1, Action::Spool, 0), q.order(1, Action::Target, D_STATION)]);
    q.run(320);
    // Facing away from the marker (it is behind), the angle fails first; turned toward it the radius refuses.
    q.edit(|d| d.entities.get_mut(&PersistId(1)).unwrap().orientation = Quat(FACING_MINUS_X)).unwrap();
    q.until(QC::Calibrated, 400);
    refused(&mut q, 1, Action::Engage, 0, Refusal::AtDestination);
    // 11: the city, on its parent's surface, from the planet's frame and from the star frame.
    for (frame, pos) in [(PLANET, [0, 0, 1_050 * KM_MM]), (STAR, [PLANET_X_MM, 0, 1_050 * KM_MM])] {
        let mut q: Q = Q::route();
        spawn(&mut q, 1, ZERO_DELAY, frame, pos, [0; 4]);
        q.step(&[q.order(1, Action::Spool, 0), q.order(1, Action::Target, D_CITY)]);
        q.run(320);
        refused(&mut q, 1, Action::Engage, 0, Refusal::UnsupportedDestination);
    }
    // 12: from (0, 0, 1,050 km) in the planet's frame toward the moon (marker fixed in the planet): the path crosses
    // the planet's obstruction sphere.
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, PLANET, [0, 0, 1_050 * KM_MM], Y90);
    prepare(&mut q, 1, D_MOON, 400);
    refused(&mut q, 1, Action::Engage, 0, Refusal::Obstructed);
    // 11's fixed-marker test on its own: from the star frame the moon lies below the spinning planet and spins itself.
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, STAR, [PLANET_X_MM, 0, -3_000 * KM_MM], [0, -759_250_125, 0, 759_250_125]);
    prepare(&mut q, 1, D_MOON, 400);
    refused(&mut q, 1, Action::Engage, 0, Refusal::UnsupportedDestination);
    // 13: a start beyond §9's 2⁶¹ µm in the star frame.
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, STAR, [2_400_000_000_000_000, 0, 0], FACING_MINUS_X);
    prepare(&mut q, 1, D_PLANET, 400);
    refused(&mut q, 1, Action::Engage, 0, Refusal::RouteBounds);
    // 21: the 1,000 km drive toward the planet (1,289,043 km).
    let mut q: Q = Q::route();
    spawn(&mut q, 1, RANGE_1000_KM, STATION, [1_000_000, 0, 0], [0; 4]);
    prepare(&mut q, 1, D_PLANET, 800);
    assert_eq!(q.q(1).sample.requirement, 10_000_000_000, "max_ppm beyond the range");
    refused(&mut q, 1, Action::Engage, 0, Refusal::BeyondRange);
}

#[test]
fn refusals_seven_eight_nine_fourteen_eighteen_twenty() {
    // 8: from the hangar (an Interior frame).
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, HANGAR, [0, 0, 100_000], [0; 4]);
    prepare(&mut q, 1, D_PLANET, 400);
    refused(&mut q, 1, Action::Engage, 0, Refusal::Enclosed);
    // 9: carried by another ship.
    let mut q: Q = Q::route();
    spawn(&mut q, 1, GOLEM, STATION, [2_000_000, 0, 0], [0; 4]);
    let carrier = q.e(1).ship.as_ref().unwrap().frame;
    spawn(&mut q, 2, ZERO_DELAY, carrier, [0, 50_000, 0], [0; 4]);
    prepare(&mut q, 2, D_PLANET, 400);
    refused(&mut q, 2, Action::Engage, 0, Refusal::Docked);
    // 18: a calibrated ship turned to 6° is refused; back within 5° it departs, its progress kept.
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
    prepare(&mut q, 1, D_PLANET, 400);
    let turn = |deg: f64| {
        let h = deg.to_radians() / 2.0;
        Quat::normalise([0.0, 0.0, h.sin(), h.cos()]).unwrap()
    };
    let cal = q.q(1).calibration;
    q.edit(|d| d.entities.get_mut(&PersistId(1)).unwrap().orientation = turn(6.0)).unwrap();
    refused(&mut q, 1, Action::Engage, 0, Refusal::NotAligned);
    q.step(&[]);
    assert_eq!(q.q(1).calibration, cal, "the stall band keeps progress");
    q.edit(|d| d.entities.get_mut(&PersistId(1)).unwrap().orientation = turn(4.0)).unwrap();
    assert!(applied(&q.now(q.order(1, Action::Engage, 0))));
    // 14: the departure reframe refused by an exhausted epoch (both epochs, equal on restore).
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
    prepare(&mut q, 1, D_PLANET, 400);
    let own = q.e(1).ship.as_ref().unwrap().frame;
    q.edit(|d| {
        d.entities.get_mut(&PersistId(1)).unwrap().membership = u64::MAX;
        d.registry.frames.get_mut(&own).unwrap().epoch = u64::MAX;
    })
    .unwrap();
    refused(&mut q, 1, Action::Engage, 0, Refusal::Reframe);
    // 7: calibrated on the planet's obstruction sphere (on it: not strictly inside), then 1 mm inside.
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, PLANET, [-1_008_900_000, 0, 0], FACING_MINUS_X);
    prepare(&mut q, 1, D_STATION, 400);
    assert_eq!(q.q(1).sample.flags & 2, 0, "on the sphere: not inside");
    q.edit(|d| {
        let e = d.entities.get_mut(&PersistId(1)).unwrap();
        e.pos[0] += 3_600_000;
        e.vel = [0; 3];
    })
    .unwrap();
    refused(&mut q, 1, Action::Engage, 0, Refusal::WithinObstruction);
    // 20: a passenger whose upward walk leaves the admitted range at its carrier's link.
    let mut q: Q = Q::route();
    spawn(&mut q, 1, GOLEM, STAR, [9_200_000_000_000_000_000, 0, 0], [0; 4]);
    let carrier = q.e(1).ship.as_ref().unwrap().frame;
    spawn(&mut q, 2, ZERO_DELAY, carrier, [30_000_000_000_000_000, 0, 0], FACING_MINUS_X);
    q.step(&[q.order(2, Action::Spool, 0), q.order(2, Action::Target, D_PLANET)]);
    q.run(320);
    let s = q.q(2);
    assert_eq!((s.phase, s.sample.requirement, s.sample.cos_ppm, s.sample.flags), (Phase::Spooled, 0, 0, 1 | 4));
    assert_eq!(s.calibration, 0, "unavailable: progress unchanged");
    refused(&mut q, 2, Action::Engage, 0, Refusal::Unreachable);
    // The checkpoint there restores.
    let _ = q.round_trip();
}

// ---- §4.4's one-batch table, §6.6's settled incarnation ----

#[test]
fn one_batch_sequences() {
    let ready = || {
        let mut q: Q = Q::route();
        spawn(&mut q, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
        prepare(&mut q, 1, D_PLANET, 400);
        q
    };
    // Engage then Thrust, Engage then Reframe: DENIED (Transit); with the pre-departure fence, STALE.
    let mut q = ready();
    let f0 = q.fence(1);
    assert!(applied(&q.now(q.order(1, Action::Engage, 0))));
    assert_eq!(q.now(Op::Thrust(f0, [1, 0, 0])).code, Code::Stale);
    assert_eq!(q.now(Op::Reframe(f0, STATION)).code, Code::Stale);
    assert_eq!(q.now(Op::Destroy(f0)).code, Code::Stale);
    let f1 = q.fence(1);
    assert_eq!(q.now(Op::Thrust(f1, [1, 0, 0])).code, Code::Denied);
    assert_eq!(q.now(Op::Reframe(f1, STATION)).code, Code::Denied);
    refused(&mut q, 1, Action::Spool, 0, Refusal::InTransit);
    // Engage, Abort (index 0): QT_DEPARTED, QT_ABORTED, QT_DROPPED; settled at S with the exit velocity; Thrust and
    // Reframe DENIED, Target 4, Abort 15; stages 2–6 skip it.
    let mut q = ready();
    let mut events = vec![];
    for op in [q.order(1, Action::Engage, 0), q.order(1, Action::Abort, 0)] {
        let o = q.now(op);
        assert!(applied(&o), "{o:?}");
        events.extend(o.events.iter().map(|e| e.code));
    }
    assert_eq!(events, [QC::Departed, QC::Aborted, QC::Dropped]);
    let start = q.e(1).pos;
    let s = q.q(1);
    assert_eq!((s.phase, s.leg), (Phase::Cooldown, None));
    assert_eq!(s.cooldown_end, q.tick + 1 + 1, "T_abort from v₀ = 0 rounds to 0, at least 1");
    assert_eq!((q.e(1).frame, q.e(1).vel, q.e(1).angular), (STAR, [0; 3], [0; 3]));
    let f = q.fence(1);
    assert_eq!(q.now(Op::Thrust(f, [1, 0, 0])).code, Code::Denied);
    assert_eq!(q.now(Op::Reframe(f, STATION)).code, Code::Denied);
    refused(&mut q, 1, Action::Target, D_STATION, Refusal::InCooldown);
    refused(&mut q, 1, Action::Abort, 0, Refusal::NotInTransit);
    let c0 = q.w.counters();
    q.w.advance(Tick(q.tick + 1));
    q.tick += 1;
    let c1 = q.w.counters();
    assert_eq!(q.e(1).pos, start, "settled: not moved");
    assert_eq!((c1.samples, c1.walks, c1.crossings), (c0.samples, c0.walks, c0.crossings), "no stage 2 or 6");
    // Next tick: an ordinary ship in Cooldown, QT_READY at its end.
    let events = q.step(&[]);
    assert_eq!(events.iter().map(|e| e.code).collect::<Vec<_>>(), [QC::Ready]);
    // Engage, Abort, Destroy, Create of the same id: the new incarnation Idle, not settled, stepped.
    let mut q = ready();
    q.tick += 1;
    let t = Tick(q.tick);
    for op in [q.order(1, Action::Engage, 0), q.order(1, Action::Abort, 0)] {
        assert!(applied(&q.w.apply(&op, t)));
    }
    let f = q.fence(1);
    let d = q.w.apply(&Op::Destroy(f), t);
    assert!(applied(&d) && d.destroyed.is_some());
    assert!(applied(&q.w.apply(&ship(1, GOLEM, STATION, [5_000_000, 0, 0], [0; 4]), t)));
    let c0 = q.w.counters();
    q.w.advance(t);
    assert!(q.w.counters().samples > c0.samples, "the new incarnation is sampled");
    assert!(q.q(1).is_created());
    assert_eq!(q.e(1).generation, 2);
    // Spool then Engage (Spooling: 1); Target then Engage (progress 0: 3).
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
    assert!(applied(&q.now(q.order(1, Action::Spool, 0))));
    refused(&mut q, 1, Action::Engage, 0, Refusal::NotSpooled);
    let mut q = ready();
    assert!(applied(&q.now(q.order(1, Action::Target, D_PLANET))));
    refused(&mut q, 1, Action::Engage, 0, Refusal::NotCalibrated);
    // Thrust, Engage against Engage, Thrust: the first departs with the thrust's forward speed as v₀.
    let mut q = ready();
    let f = q.fence(1);
    assert!(applied(&q.now(Op::Thrust(f, [1_000, 0, 0]))));
    assert!(applied(&q.now(q.order(1, Action::Engage, 0))));
    assert_eq!(q.q(1).leg.unwrap().v0, 60_000_000);
    let mut q = ready();
    assert!(applied(&q.now(q.order(1, Action::Engage, 0))));
    let f = q.fence(1);
    assert_eq!(q.now(Op::Thrust(f, [1_000, 0, 0])).code, Code::Denied);
    assert_eq!(q.q(1).leg.unwrap().v0, 0);
}

/// §4.4: a pilot handoff during a leg (an unbound replay): the new pilot's Abort applies, the old pilot's is STALE.
#[test]
fn a_pilot_handoff_during_a_leg() {
    let mut q: Q = Q::route();
    spawn(&mut q, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
    prepare(&mut q, 1, D_PLANET, 400);
    q.step(&[q.order(1, Action::Engage, 0)]);
    q.run(10);
    q.step(&[Op::Pilot { ship: q.inc(1), actor: 8, epoch: 2 }]);
    assert_eq!(q.q(1).phase, Phase::Transit, "the leg keeps running");
    let old = q.now(q.order_by(1, 7, 1, Action::Abort, 0));
    assert_eq!((old.code, old.result), (Code::Stale, 0));
    let new = q.now(q.order_by(1, 8, 2, Action::Abort, 0));
    assert!(applied(&new));
    let _ = Fence { entity: PersistId(1), generation: 1, frame: 0, membership: 0 };
}

/// §5.2 "The geometry is the route's" (review r16, finding 1; review r17, finding 2), Astra's witness: a static child
/// frame of the star at zero translation with the quaternion (0, 0, 480191942, 960383884), the route-frame marker at
/// (6 × 10¹¹, 8 × 10¹¹, 0) m, the ship 1 m along local +X from the marker carried down into the child frame and facing
/// local −X. Measured in the route frame its `cos_ppm` is about −10⁶ (beyond the warning angle: progress never
/// advances); a ship restored Spooled with full progress at that pose is refused 18 at Engage; and with a 1,000 m range
/// the sampled requirement is the route-frame separation's, 8,720,290,298 (not the down-carried 1 m's 5,005,000,000).
#[test]
fn the_sample_is_measured_in_the_route_frame() {
    let mut w = world_section();
    unbind_environments(&mut w);
    let mut rot = w.frames[1].clone();
    rot.path.push(uc_pack::world::Segment::container("rot".to_string()));
    rot.parent = Some(1);
    rot.orientation = [0, 0, 480_191_942, 960_383_884];
    rot.kind = uc_pack::world::FrameKind::Station;
    rot.grid = None;
    let mut far = rot.clone();
    far.path = w.frames[1].path.clone();
    far.path.push(uc_pack::world::Segment::container("far".to_string()));
    far.orientation = [0, 0, 0, 1 << 30];
    far.translation_um = [600_000_000_000_000_000, 800_000_000_000_000_000, 0];
    w.frames.push(rot);
    w.frames.push(far);
    let mut d = w.destinations[0].clone();
    d.frame = 10;
    d.arrival_radius_um = 100_000;
    d.obstruction_radius_um = 0;
    d.record_guid = "far-guid".into();
    w.destinations.push(d);
    let mut ranged = quantum();
    ranged.jump_range = uc_pack::flight::ext::Signed(1_000f32.to_bits());
    let ships = vec![route_ships().remove(1), (flight(), ranged)];
    let (rot, far, dest) = (10u32, 11u32, 5u32);
    for (content, expect) in [(0u32, None), (1, Some(8_720_290_298u64))] {
        let mut q: Q = Q::on(content_of(ships.clone(), w.clone()).unwrap());
        let marker = q.w.carry_position(far, [0; 3], rot, 0).unwrap();
        let place = [marker[0] + 3_600_000_000, marker[1], marker[2]];
        spawn(&mut q, 1, content, rot, [(place[0] / S_PER_MM) as i64, (place[1] / S_PER_MM) as i64, (place[2] / S_PER_MM) as i64], FACING_MINUS_X);
        q.edit(|d| d.entities.get_mut(&PersistId(1)).unwrap().pos = place).unwrap();
        q.step(&[q.order(1, Action::Spool, 0), q.order(1, Action::Target, dest)]);
        q.run(400);
        let s = q.q(1);
        println!("content {content}: cos_ppm {} requirement {} calibration {}", s.sample.cos_ppm, s.sample.requirement, s.calibration);
        assert!(s.sample.cos_ppm < -999_000, "facing away from the route in F");
        assert_eq!(s.calibration, 0, "beyond the warning angle: never advancing");
        if let Some(r) = expect {
            assert_eq!(s.sample.requirement, r, "the route-frame separation, 744.058 m");
        } else {
            // Restored Spooled with full progress and a stored in-band sample: Engage recomputes in F and refuses 18.
            q.edit(|d| {
                let qs = &mut d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().quantum;
                qs.sample.cos_ppm = 1_000_000;
                qs.calibration = qs.sample.requirement;
            })
            .unwrap();
            refused(&mut q, 1, Action::Engage, 0, Refusal::NotAligned);
        }
    }
}

// ---- §12 "No event is counted without its effect": QT_DEPARTED at its emitting stage ----

/// §12's event-to-effect table, `QT_DEPARTED` (stage 1): asserted right after the Engage's own `World::apply`, before the
/// batch's later commands and before `World::advance`: Transit at `index` 0, the ship in `F` at `S` with zero angular
/// velocity and a zero actuation summary (both non-zero before: a demand on the tick before rolled it and thrust it
/// forward), its epochs +1 when its frame was not `F` and unchanged when it was, and the leg's identity and plan (the
/// independent oracle's). Then the batch goes on: a Thrust with the current fence is `DENIED`.
#[test]
fn qt_departed_is_asserted_at_its_emitting_stage() {
    use uc_rules::flight::{Actuation, Demand, Mode};
    let golem = plan_oracle::GOLEM;
    // (frame, position, orientation, destination, route frame).
    let cases = [
        (STATION, [1_000_000i64, 0, 0], [0; 4], D_PLANET, STAR),
        (PLANET, [1_500 * KM_MM, 0, 0], FACING_MINUS_X, D_PLANET, PLANET),
    ];
    for (frame, pos, orientation, dest, route) in cases {
        let mut q: Q = Q::route();
        spawn(&mut q, 1, ZERO_DELAY, frame, pos, orientation);
        prepare(&mut q, 1, dest, 400);
        // The tick before: a roll (about body +X, so the aim is kept) and a forward demand, held one tick.
        let demand = Demand { linear: [20_000, 0, 0], angular: [200_000, 0, 0], mode: Mode::Scm };
        q.step(&[Op::Demand { ship: q.inc(1), pilot: 7, epoch: 1, demand, hold: 1 }]);
        assert!(applied(&q.outcomes[0]), "{:?}", q.outcomes[0]);
        let before = q.e(1).clone();
        assert_ne!(before.angular, [0; 3], "turning before the Engage");
        assert_ne!(before.ship.as_ref().unwrap().actuation, Actuation::default(), "actuating before the Engage");
        let own = before.ship.as_ref().unwrap().frame;
        let frame_epoch = q.w.registry().frames[&own].epoch;
        // S: the ship's position carried into F at q(k − 1) (the same frame: unchanged).
        let s = q.w.carry_position(before.frame, before.pos, route, q.tick).unwrap();
        // Stage 1 of tick k: the Engage alone, then the assertions.
        let k = q.tick + 1;
        let o = q.w.apply(&q.order(1, Action::Engage, 0), Tick(k));
        assert!(applied(&o), "{o:?}");
        assert_eq!(o.events.iter().map(|e| e.code).collect::<Vec<_>>(), [QC::Departed]);
        let e = q.e(1).clone();
        let st = q.q(1);
        let leg = st.leg.expect("a leg");
        assert_eq!((st.phase, leg.index, leg.cut, leg.w, leg.wb, leg.rem), (Phase::Transit, 0, 0, 0, 0, [0; 3]));
        assert_eq!((e.frame, leg.route_frame), (route, route), "the ship in F");
        assert_eq!((e.pos, leg.start), (s, s), "at S");
        assert_eq!(e.angular, [0; 3], "zero angular velocity");
        assert_eq!(e.ship.as_ref().unwrap().actuation, Actuation::default(), "a zero actuation summary");
        let moved = u64::from(before.frame != route);
        assert_eq!(e.membership, before.membership + moved, "membership +1 exactly when the frame was not F");
        assert_eq!(q.w.registry().frames[&own].epoch, frame_epoch + moved, "the ship frame's epoch with it");
        assert_eq!((st.target, st.calibration, st.spool, st.sample, st.cooldown_end), (0, 0, 0, Default::default(), 0));
        // The leg's identity.
        assert_eq!((leg.destination, leg.departure_tick), (dest, k));
        assert_eq!((leg.origin_frame, leg.origin_pos, leg.origin_q), (before.frame, before.pos, before.orientation));
        let v0 = before.orientation.matrix().rotate_t(before.vel.map(i128::from))[0].clamp(0, golem.ev());
        assert!(v0 > 0, "the demand moved it forward");
        assert_eq!(i128::from(leg.v0), v0);
        // The plan: the oracle's, for the route the leg stores.
        assert_eq!(leg.delta[1..], [0, 0], "an axial route");
        assert_eq!(leg.length, uc_rules::quantum::geometry::route_length(&leg.delta), "L of Δ (§6.1, shifted)");
        let oracle = golem.plan(v0, leg.length, false).unwrap();
        assert_eq!(
            (i128::from(leg.n1), i128::from(leg.n2), i128::from(leg.h), i128::from(leg.c), leg.t),
            (oracle.n1, oracle.n2, oracle.h, oracle.c, oracle.t)
        );
        // The rest of the batch, then stages 2–6.
        let f = q.fence(1);
        assert_eq!(q.w.apply(&Op::Thrust(f, [1, 0, 0]), Tick(k)).code, Code::Denied);
        q.w.advance(Tick(k));
        q.tick = k;
        assert_eq!(q.q(1).leg.unwrap().index, 1, "stage 4q's first move");
    }
}

// ---- §6.3, §14 "`v₀`'s reading and clamp": both boundaries at Engage ----

/// §6.3 and §14's `v₀` cases (code review r6, finding 1): Engage reads `v₀` as the body-forward velocity clamped to
/// `[0, E_v]`. A zero-delay Golem in the station frame, aligned with the planet's destination and calibrated, is given
/// a body-forward velocity of −1 v-unit and of `E_v + 1` by a restore (§12 "Placement"); each departs with the stored
/// `v₀` 0 and `E_v`, its plan the oracle's for that `v₀`, then steps and restores (a checkpoint's validator refuses any
/// `v₀` outside `[0, E_v]`), and the restored leg steps as the original does.
#[test]
fn engage_clamps_v0_at_both_boundaries() {
    let golem = plan_oracle::GOLEM;
    let e_v = golem.ev();
    for (forward, stored) in [(-1i128, 0i128), (e_v + 1, e_v)] {
        let mut q: Q = Q::route();
        spawn(&mut q, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
        prepare(&mut q, 1, D_PLANET, 400);
        // The identity orientation: body +X is the frame's +X, toward the planet.
        q.edit(|d| d.entities.get_mut(&PersistId(1)).unwrap().vel = [forward as i64, 0, 0]).unwrap();
        let e = q.e(1).clone();
        assert_eq!(e.orientation.matrix().rotate_t(e.vel.map(i128::from))[0], forward, "the body-forward velocity");
        q.step(&[q.order(1, Action::Engage, 0)]);
        assert!(applied(&q.outcomes[0]), "forward {forward}: {:?}", q.outcomes[0]);
        let leg = q.q(1).leg.expect("departed");
        assert_eq!(i128::from(leg.v0), stored, "forward {forward}: v₀ clamped");
        let oracle = golem.plan(stored, leg.length, false).unwrap();
        assert_eq!(
            (i128::from(leg.n1), i128::from(leg.n2), i128::from(leg.h), i128::from(leg.c), leg.t),
            (oracle.n1, oracle.n2, oracle.h, oracle.c, oracle.t),
            "forward {forward}: the plan from the clamped v₀"
        );
        q.run(2);
        let mut restored = q.round_trip();
        assert_eq!(restored.q(1), q.q(1), "forward {forward}: the leg restores");
        q.run(3);
        restored.run(3);
        assert_eq!((restored.e(1).pos, restored.q(1)), (q.e(1).pos, q.q(1)), "forward {forward}: the restored leg steps alike");
        println!("forward {forward} v-units: v₀ {} (E_v {e_v}), N {}", leg.v0, u64::from(leg.h) * 2 + u64::from(leg.c));
    }
}

// ---- §5.2, §12 "A failed carry": the walk's range at every link ----

/// §12, paired with the failed carry (review r13, finding 1; review r17, finding 3): the ship 10¹² m off the spin axis
/// in the spinning planet's frame (its position fits; F5's exit step is refused, so it stays), the station's marker
/// walked up to the star: the positions-only walk gives an available sample (calibration runs), where
/// `World::carry_position`'s motion carry refuses the point; once aligned and calibrated its Engage is refused **14** by
/// the departure reframe's own check, not 20.
#[test]
fn an_in_range_ship_the_motion_carry_refuses_is_refused_fourteen() {
    let mut q: Q = Q::route();
    let far = 1_000_000_000_000_000i64; // 10¹² m in mm
    spawn(&mut q, 1, ZERO_DELAY, PLANET, [far, 0, 0], FACING_MINUS_X);
    prepare(&mut q, 1, D_STATION, 400);
    let s = q.q(1);
    assert_eq!(s.sample.flags & 4, 0, "an available sample");
    assert!(s.sample.requirement > 0 && s.calibration >= s.sample.requirement);
    assert_eq!(q.e(1).frame, PLANET, "F5's exit was refused: it stayed in the planet's frame");
    assert_eq!(q.e(1).pos, exact_mm([far, 0, 0]));
    assert_eq!(q.w.carry_position(PLANET, q.e(1).pos, STAR, q.tick), None, "the motion carry refuses the point");
    refused(&mut q, 1, Action::Engage, 0, Refusal::Reframe);
}

/// §5.2 and §12 "the intermediate range" (review r14, finding 4): a ship in a carrier inside a second carrier with
/// opposing translations, its position one s-unit beyond F4's `MAX` at the first ancestor (the inner carrier's
/// parent frame) and back in range at the route frame: the sample is unavailable (bits 0 and 2: the delay elapsed, no
/// requirement or cosine), its progress preserved, no event, published bit 6, Engage refused 20, and a checkpoint there
/// restores; with the inner carrier moved back, the next tick samples again and progress resumes.
#[test]
fn the_intermediate_range_makes_the_sample_unavailable() {
    use uc_rules::position::MAX;
    let mut q: Q = Q::route();
    // The outer carrier C1 in the star frame, the inner C2 at C1's origin, the passenger P in C2's frame: every link's
    // point in range; P at −10¹⁵ m in the star frame, facing the planet (+X).
    spawn(&mut q, 1, GOLEM, STAR, [-6_000_000_000_000_000_000, 0, 0], [0; 4]);
    let c1 = q.e(1).ship.as_ref().unwrap().frame;
    spawn(&mut q, 2, GOLEM, c1, [0; 3], [0; 4]);
    let c2 = q.e(2).ship.as_ref().unwrap().frame;
    spawn(&mut q, 3, ZERO_DELAY, c2, [5_000_000_000_000_000_000, 0, 0], [0; 4]);
    q.step(&[q.order(3, Action::Spool, 0)]);
    q.run(300);
    q.step(&[q.order(3, Action::Target, D_PLANET)]);
    q.run(20);
    let before = q.q(3);
    assert_eq!(before.phase, Phase::Spooled);
    assert!(before.calibration > 0 && before.calibration < before.sample.requirement, "partial progress");
    // Opposing translations: C2 at MAX + 1 − p₃ in C1 (P one s-unit beyond MAX there), C1 still at −6 × 10¹⁵ m, so P
    // is back in range in the star frame.
    let p3 = q.e(3).pos;
    q.edit(|d| d.entities.get_mut(&PersistId(2)).unwrap().pos = [MAX + 1 - p3[0], 0, 0]).unwrap();
    let in_c1 = q.e(2).pos[0] + p3[0];
    assert_eq!(in_c1, MAX + 1, "one s-unit beyond the range at the first ancestor");
    assert!(uc_rules::position::in_range([q.e(1).pos[0] + in_c1, 0, 0]), "in range at the route frame");
    let events = q.step(&[]);
    assert!(events.is_empty(), "no event");
    let s = q.q(3);
    assert_eq!((s.sample.requirement, s.sample.cos_ppm, s.sample.flags), (0, 0, 1 | 4), "unavailable");
    assert_eq!(s.calibration, before.calibration, "its progress preserved");
    let view = q.w.quantum_view(q.e(3)).unwrap();
    assert_eq!((view.flags & (1 << 6), view.calibration_ppm), (1 << 6, 0), "published bit 6");
    refused(&mut q, 3, Action::Engage, 0, Refusal::Unreachable);
    let restored = q.round_trip();
    assert_eq!(restored.w.state_hash(), q.w.state_hash(), "the checkpoint there restores");
    // Back in range: the next tick samples again and the progress resumes.
    q.edit(|d| d.entities.get_mut(&PersistId(2)).unwrap().pos = [0; 3]).unwrap();
    q.step(&[]);
    let s = q.q(3);
    assert_eq!(s.sample.flags & 4, 0);
    assert!(s.sample.requirement > 0 && s.calibration > before.calibration, "{s:?}");
}

/// §5.2 "The geometry is the route's" completed at Engage and on restore (review r16, finding 1; review r17, finding 2;
/// code review r4, finding 4), on Astra's rotated chain with the 1,000 m drive and the ship **facing the route** in `F`
/// (its orientation in the rotated frame composed so that body +X points from its route-frame position to the marker):
/// its sample's requirement is the route-frame separation's 8,720,290,298 and calibration runs to it. A copy restored
/// Spooled with progress 8,700,000,000 (between the down-carried 5,005,000,000 and that) is refused **3** at Engage; at
/// full progress it departs. Its Transit checkpoint restated as departing at 614 is refused and at 615 = `k_dep` (1 +
/// max(318, 90 + ⌈8,720,290,298 ÷ 16,666,667⌉)) accepted, where the down-carried distance would give 392. And §8.2's
/// positive historical case (code review r4, finding 5): an `origin_pos` other than the real one that the rotated link
/// carries to the same `start` restores, and the leg goes on as before.
#[test]
fn the_route_frame_requirement_at_engage_and_on_restore() {
    let mut w = world_section();
    unbind_environments(&mut w);
    let mut rot = w.frames[1].clone();
    rot.path.push(uc_pack::world::Segment::container("rot".to_string()));
    (rot.parent, rot.orientation, rot.kind, rot.grid) = (Some(1), [0, 0, 480_191_942, 960_383_884], uc_pack::world::FrameKind::Station, None);
    let mut far = rot.clone();
    far.path = w.frames[1].path.clone();
    far.path.push(uc_pack::world::Segment::container("far".to_string()));
    (far.orientation, far.translation_um) = ([0, 0, 0, 1 << 30], [600_000_000_000_000_000, 800_000_000_000_000_000, 0]);
    w.frames.push(rot);
    w.frames.push(far);
    let mut d = w.destinations[0].clone();
    (d.frame, d.arrival_radius_um, d.obstruction_radius_um, d.record_guid) = (10, 100_000, 0, "far-guid".into());
    w.destinations.push(d);
    let mut ranged = quantum();
    ranged.jump_range = uc_pack::flight::ext::Signed(1_000f32.to_bits());
    let content = content_of(vec![(flight(), ranged)], w).unwrap();
    let (rot, far, dest) = (10u32, 11u32, 5u32);
    let mut q: Q = Q::on(content.clone());
    let marker = q.w.carry_position(far, [0; 3], rot, 0).unwrap();
    // 1 m along local +X from the marker, nudged by a few s-units to a point that has a neighbour the rotated link carries
    // to the same route-frame position (for §8.2's positive historical case below; a 53.13° link rounds most neighbours
    // apart).
    let neighbours = [[1i128, 0, 0], [-1, 0, 0], [0, 1, 0], [0, -1, 0], [1, 1, 0], [1, -1, 0], [-1, 1, 0], [-1, -1, 0]];
    let place = (0..400i128)
        .map(|i| [marker[0] + 3_600_000_000 + i % 20, marker[1] + i / 20, marker[2]])
        .find(|p| {
            let c = q.w.carry_position(rot, *p, STAR, 0);
            neighbours.iter().any(|n| q.w.carry_position(rot, std::array::from_fn(|i| p[i] + n[i]), STAR, 0) == c)
        })
        .expect("a placement with a neighbour of the same carried position");
    // Facing the route in F: the shortest arc from +X to the route-frame direction, composed under the link.
    let p_f = q.w.carry_position(rot, place, STAR, 0).unwrap();
    let m_f = q.w.carry_position(far, [0; 3], STAR, 0).unwrap();
    let u: [f64; 3] = std::array::from_fn(|i| (m_f[i] - p_f[i]) as f64);
    let n = (u[0] * u[0] + u[1] * u[1] + u[2] * u[2]).sqrt();
    let u = u.map(|c| c / n);
    let q_f = Quat::normalise([0.0, -u[2], u[1], 1.0 + u[0]]).unwrap();
    let link = Quat::from_raw([0, 0, 480_191_942, 960_383_884]).unwrap();
    let facing = link.conjugate().compose(q_f);
    spawn(&mut q, 1, 0, rot, [(place[0] / S_PER_MM) as i64, (place[1] / S_PER_MM) as i64, (place[2] / S_PER_MM) as i64], facing.0);
    q.edit(|d| d.entities.get_mut(&PersistId(1)).unwrap().pos = place).unwrap();
    q.step(&[q.order(1, Action::Spool, 0), q.order(1, Action::Target, dest)]);
    let calibrated = q.until(QC::Calibrated, 800);
    let s = q.q(1);
    println!("facing the route: cos_ppm {} requirement {} calibrated at {calibrated}", s.sample.cos_ppm, s.sample.requirement);
    assert_eq!(s.sample.requirement, 8_720_290_298, "the route-frame separation's requirement");
    assert!(s.sample.cos_ppm > 999_000);
    while q.q(1).phase != Phase::Spooled {
        q.step(&[]);
    }
    // Refused 3 at 8,700,000,000.
    let mut short = q.round_trip();
    short.edit(|d| d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().quantum.calibration = 8_700_000_000).unwrap();
    refused(&mut short, 1, Action::Engage, 0, Refusal::NotCalibrated);
    // Full progress: departs.
    q.step(&[q.order(1, Action::Engage, 0)]);
    assert!(applied(&q.outcomes[0]), "{:?}", q.outcomes[0]);
    let leg = q.q(1).leg.unwrap();
    assert_eq!(leg.index, 1, "a 744 m leg: restated at its first index");
    let index = u64::from(q.q(1).leg.unwrap().index);
    let restated = |departure: u64| {
        let mut d = uc_rules::encoding::decode(&q.w.encode()).unwrap();
        d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().quantum.leg.as_mut().unwrap().departure_tick = departure;
        let bytes = uc_rules::encoding::encode(&d.registry, d.entities.iter());
        uc_rules::World::<uc_rules::Reference>::restore(content.clone(), q.w.seed(), &bytes, departure + index - 1).map_err(|e| e.0.to_string())
    };
    let err = restated(614).err().expect("614 refused");
    assert!(err.contains("before its spool and calibration"), "{err}");
    restated(615).expect("615 = k_dep accepted");
    println!("the real departure at {}; restated at 614 refused, at 615 accepted", leg.departure_tick);
    // A different origin_pos the rotated link carries to the same start.
    let same: Vec<[i128; 3]> = (-3i128..=3)
        .flat_map(|x| (-3i128..=3).flat_map(move |y| (-3i128..=3).map(move |z| [x, y, z])))
        .filter(|o| *o != [0; 3])
        .map(|o| std::array::from_fn(|i| leg.origin_pos[i] + o[i]))
        .filter(|p| q.w.carry_position(rot, *p, STAR, leg.departure_tick - 1) == Some(leg.start))
        .collect();
    let restores = same.iter().find_map(|p| {
        let mut d = uc_rules::encoding::decode(&q.w.encode()).unwrap();
        d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().quantum.leg.as_mut().unwrap().origin_pos = *p;
        let bytes = uc_rules::encoding::encode(&d.registry, d.entities.iter());
        uc_rules::World::<uc_rules::Reference>::restore(content.clone(), q.w.seed(), &bytes, q.tick).ok().map(|w| (*p, w))
    });
    let (other, mut w2) = restores.expect("an origin_pos that rounds to the same start restores");
    println!("{} other origin positions carry to the same start; restored with {other:?}", same.len());
    assert_ne!(other, leg.origin_pos);
    let mut k = q.tick;
    for _ in 0..3 {
        k += 1;
        q.step(&[]);
        w2.advance(Tick(k));
        let (a, b) = (&w2.entities()[&PersistId(1)], q.e(1));
        assert_eq!((a.frame, a.pos, a.vel), (b.frame, b.pos, b.vel), "the leg goes on as before");
    }
}

/// WP-F7 §3.3 rule 3: a rotated frame at the system's origin lies about 10¹⁶ mm from the route's environments, far beyond
/// the static carry charge's Phase 1 bound (about 190 km from a rotated link's child origin). These two cases test the
/// quantum sample, not contact: the environment sections stay in the bundle, but no frame binds them and the landing
/// areas that name them go.
fn unbind_environments(w: &mut uc_pack::world::World) {
    for f in &mut w.frames {
        f.environment = None;
    }
    w.landing_areas.clear();
}
