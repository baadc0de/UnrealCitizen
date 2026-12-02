//! WP-F6 PR 2's restore (`docs/work-packages/WP-F6-quantum-leg.md` §8.2, §12 "Restore"): round trips at every phase
//! restore-equal to the uninterrupted run (state hash at `K`, then every tick's events and hash), and the
//! malformed-checkpoint set by the policy's classes: ill-formed and derived fields refused, historical inputs range-
//! or consistency-checked only, and the kept reachability checks (`k_min`, `k_dep`, the early cooldown, the spool and
//! calibration bounds, the created state at pilot epoch 0, equal epochs, the latch's hold and authority).
#[path = "support/route.rs"]
mod route;

use route::*;
use uc_protocol::PersistId;
use uc_rules::encoding::Decoded;
use uc_rules::flight::{Demand, Quat};
use uc_rules::quantum::{Action, Code as QC, Phase};
use uc_rules::registry::Latched;
use uc_rules::Op;

fn spawn(q: &mut Q, id: u64, content: u32, frame: u32, pos_mm: [i64; 3], orientation: [i32; 4]) {
    q.step(&[ship(id, content, frame, pos_mm, orientation), pilot(id, 1)]);
}
/// The fixture's timeline: create, pilot, Spool and Target (the planet) all at tick 1.
fn fixture() -> Q {
    let mut q: Q = Q::route();
    q.tick = 1;
    for op in [ship(1, GOLEM, STATION, [1_000_000, 0, 0], [0; 4]), pilot(1, 1)] {
        q.w.apply(&op, uc_protocol::Tick(1));
    }
    for op in [q.order(1, Action::Spool, 0), q.order(1, Action::Target, D_PLANET)] {
        assert!(applied(&q.w.apply(&op, uc_protocol::Tick(1))));
    }
    q.w.advance(uc_protocol::Tick(1));
    q
}
/// Restore-equal (§8.2, the short form for `n` ticks): the restored world's state hash at `K`, then each next tick's
/// events and hash equal to the uninterrupted run's.
#[track_caller]
fn restore_equal(q: &Q, n: u64, ops: impl Fn(&Q, u64) -> Vec<Op>) {
    let mut a = Q { w: uc_rules::World::restore(q.w.content().clone(), q.w.seed(), &q.w.encode(), q.tick).unwrap(), tick: q.tick, events: vec![], outcomes: vec![] };
    let mut b = q.round_trip();
    assert_eq!(a.w.state_hash(), b.w.state_hash());
    for _ in 0..n {
        let (oa, ob) = (ops(&a, a.tick + 1), ops(&b, b.tick + 1));
        let (ea, eb) = (a.step(&oa), b.step(&ob));
        assert_eq!(ea, eb);
        assert_eq!(a.w.state_hash(), b.w.state_hash(), "tick {}", a.tick);
    }
}
/// The current state re-encoded with an edit, restored at `k`.
fn with(q: &Q, k: u64, edit: impl FnOnce(&mut Decoded)) -> Result<(), String> {
    let mut d = uc_rules::encoding::decode(&q.w.encode()).unwrap();
    edit(&mut d);
    let bytes = uc_rules::encoding::encode(&d.registry, d.entities.iter());
    uc_rules::World::<uc_rules::Reference>::restore(q.w.content().clone(), q.w.seed(), &bytes, k).map(|_| ()).map_err(|e| e.0.to_string())
}
fn qs(d: &mut Decoded) -> &mut uc_rules::quantum::QuantumState {
    &mut d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().quantum
}
fn leg(d: &mut Decoded) -> &mut uc_rules::quantum::Leg {
    qs(d).leg.as_mut().unwrap()
}
#[track_caller]
fn refused(r: Result<(), String>, what: &str) {
    match r {
        Err(e) => println!("refused ({what}): {e}"),
        Ok(()) => panic!("{what}: restored"),
    }
}

#[test]
fn round_trips_at_every_phase_are_restore_equal() {
    let mut q = fixture();
    let none = |_: &Q, _: u64| vec![];
    // Spooling, before the delay; Spooling while calibrating; Spooled and calibrated.
    for until in [50, 200, 390] {
        q.run(until - q.tick);
        restore_equal(&q, 3, none);
    }
    // Transit: the departure tick, k₀ + 1, the ramp's end, the first braking tick, the last tick − 1.
    q.step(&[q.order(1, Action::Engage, 0)]);
    assert_eq!(q.tick, 391);
    restore_equal(&q, 3, none);
    for at in [392, 391 + 578, 391 + 579, 391 + 1_156] {
        q.run(at - q.tick);
        restore_equal(&q, 3, none);
    }
    // The arrival tick and the cooldown.
    q.run(1);
    assert_eq!(q.tick, 1_548);
    assert_eq!(q.q(1).phase, Phase::Cooldown);
    restore_equal(&q, 3, none);
    q.run(863);
    restore_equal(&q, 2, none);
}

#[test]
fn aborts_round_trip_at_their_instants() {
    // The fixture's leg cut at 300: the tick before, the Abort's own tick (index = cut), the tick after, the last
    // braking tick.
    let mut q = fixture();
    q.run(389);
    q.step(&[q.order(1, Action::Engage, 0)]);
    q.run(299);
    restore_equal(&q, 2, |a, k| if k == a.tick + 1 && a.q(1).leg.is_some_and(|l| l.index == 300 && l.cut == 0) { vec![a.order(1, Action::Abort, 0)] } else { vec![] });
    q.step(&[q.order(1, Action::Abort, 0)]);
    let leg = q.q(1).leg.unwrap();
    assert_eq!((leg.cut, leg.index), (301, 301));
    restore_equal(&q, 2, |_, _| vec![]);
    q.run(1);
    restore_equal(&q, 2, |_, _| vec![]);
    q.run(599 - 302);
    assert_eq!(q.q(1).leg.unwrap().index, 599);
    restore_equal(&q, 3, |_, _| vec![]);
    q.run(1);
    assert_eq!(q.q(1).phase, Phase::Cooldown);
    assert!(q.events.iter().any(|(_, e)| e.code == QC::Dropped));
}

/// The 10 Gm cuts at 1,800 and 2,840, checkpointed at the Abort's own tick (after its first braking move): restored,
/// where round 4's midpoint test refused them.
#[test]
fn the_10_gm_cuts_restore() {
    let place = PLANET_X_MM + 10_001_050 * KM_MM;
    for cut_at in [1_800u32, 2_840] {
        let mut q: Q = Q::route();
        spawn(&mut q, 1, ZERO_DELAY, STAR, [place, 0, 0], FACING_MINUS_X);
        q.step(&[q.order(1, Action::Spool, 0), q.order(1, Action::Target, D_PLANET)]);
        q.until(QC::Calibrated, 400);
        q.run(320 - q.tick.min(320));
        q.step(&[q.order(1, Action::Engage, 0)]);
        let leg = q.q(1).leg.unwrap();
        assert_eq!((leg.h, leg.c, leg.length), (758, 2_083, 10_000_000_000_000 * S_PER_MM));
        q.run(u64::from(cut_at) - 1);
        assert!(applied(&q.now(q.order(1, Action::Abort, 0))));
        q.w.advance(uc_protocol::Tick(q.tick + 1));
        q.tick += 1;
        assert_eq!(q.q(1).leg.unwrap().cut, cut_at + 1);
        restore_equal(&q, 2, |_, _| vec![]);
        // At 2,841 the next tick would brake: refused 16.
        if cut_at == 2_840 {
            let mut r: Q = Q::route();
            spawn(&mut r, 1, ZERO_DELAY, STAR, [place, 0, 0], FACING_MINUS_X);
            r.step(&[r.order(1, Action::Spool, 0), r.order(1, Action::Target, D_PLANET)]);
            r.run(330);
            r.step(&[r.order(1, Action::Engage, 0)]);
            r.run(2_840);
            assert_eq!(tagged(&r.now(r.order(1, Action::Abort, 0))), Some(16));
        }
    }
}

#[test]
fn malformed_and_forged_states_are_refused() {
    let mut q = fixture();
    q.run(199);
    let k = q.tick;
    assert_eq!(k, 200);
    // The legal Spooling, calibrating state restores.
    with(&q, k, |_| {}).unwrap();
    refused(with(&q, k, |d| qs(d).spool = 0), "Spooling with spool 0");
    refused(with(&q, k, |d| qs(d).spool = 201), "spool above K");
    refused(with(&q, k, |d| qs(d).spool = 318), "spool at spool_ticks in Spooling");
    refused(with(&q, k, |d| qs(d).target = 6), "target beyond the destinations");
    refused(with(&q, k, |d| qs(d).target_tick = 0), "target_tick 0 with a target");
    refused(with(&q, k, |d| qs(d).target_tick = k + 1), "target_tick after K");
    refused(with(&q, k, |d| qs(d).calibration += 16_666_668), "calibration above n × step_max");
    refused(with(&q, k, |d| qs(d).sample.flags = 0), "the delay bit disagrees with K");
    refused(with(&q, k, |d| qs(d).sample.flags |= 8), "an unknown sample flag");
    refused(with(&q, k, |d| qs(d).sample.requirement = 4_999_999_999), "a requirement below min_ppm");
    refused(with(&q, k, |d| qs(d).cooldown_end = k + 1), "cooldown_end outside Cooldown");
    // An eligible sample beyond the warning angle with progress kept (it could re-align and Engage without calibrating).
    refused(with(&q, k, |d| qs(d).sample.cos_ppm = 900_000), "progress kept beyond the warning angle");
    // A legal stalled sample within P restores (its tick added nothing); above P refused.
    with(&q, k, |d| {
        qs(d).sample.cos_ppm = 993_000;
        qs(d).calibration -= 16_666_667;
    })
    .unwrap();
    refused(with(&q, k, |d| qs(d).sample.cos_ppm = 993_000), "a stalled sample above P");
    // Pilot epoch 0: the created state only, and no holder.
    refused(with(&q, k, |d| d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().pilot.epoch = 0), "a quantum state at pilot epoch 0");
    // Equal epochs on every live ship: a Spooled checkpoint at (1, 2).
    let own = q.e(1).ship.as_ref().unwrap().frame;
    refused(with(&q, k, |d| d.registry.frames.get_mut(&own).unwrap().epoch = 2), "unequal epochs");
    // The latch: a remaining hold of 600 restores and 601 is refused; a future epoch is refused.
    let latch = |expires: u64, epoch: u64| Latched { pilot: 7, epoch, demand: Demand::ZERO, expires };
    with(&q, k, |d| d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().demand = Some(latch(k + 600, 1))).unwrap();
    refused(with(&q, k, |d| d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().demand = Some(latch(k + 601, 1))), "a hold of 601");
    with(&q, k, |d| d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().demand = Some(latch(k - 5, 1))).unwrap();
    refused(with(&q, k, |d| d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().demand = Some(latch(k + 10, 2))), "a latch from a future epoch");
    // A pristine ship with the forged (holder A, epoch 0).
    let mut p: Q = Q::route();
    p.step(&[ship(1, GOLEM, STATION, [1_000_000, 0, 0], [0; 4])]);
    refused(with(&p, 1, |d| d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().pilot.holder = 7), "holder at epoch 0");

    // Spooled and calibrated at 390.
    q.run(190);
    let k = q.tick;
    assert_eq!((k, q.q(1).phase), (390, Phase::Spooled));
    with(&q, k, |_| {}).unwrap();
    refused(with(&q, 317, |_| {}), "Spooled at K < spool_ticks (and a target after K)");
    refused(with(&q, k, |d| qs(d).phase = Phase::Idle), "calibration in Idle");

    // Transit after the first move (391): the real departure at k_min admitted; the forged early departure refused.
    q.step(&[q.order(1, Action::Engage, 0)]);
    q.run(5);
    let k = q.tick;
    with(&q, k, |_| {}).unwrap();
    // The state at K restated as departing at 390 with an index one higher: the same state one tick earlier.
    refused(with(&q, k - 1, |d| leg(d).departure_tick = 390), "a forged early departure (390 < k_min)");
    refused(with(&q, k, |d| leg(d).departure_tick = 0), "departure_tick 0");
    refused(with(&q, k, |d| leg(d).departure_tick = k + 1), "departure_tick K + 1");
    refused(with(&q, k, |d| leg(d).cut = leg(d).index + 1), "a future cut");
    refused(with(&q, k, |d| leg(d).origin_q = Quat([0; 4])), "an all-zero origin_q");
    refused(with(&q, k, |d| leg(d).origin_q = Quat([0, 0, 0, 1 << 29])), "a non-canonical origin_q");
    refused(with(&q, k, |d| leg(d).origin_pos[0] = uc_rules::position::MAX + 1), "origin_pos beyond the range");
    refused(with(&q, k, |d| leg(d).start[0] = uc_rules::position::MAX + 1), "start beyond the range");
    refused(with(&q, k, |d| leg(d).origin_frame = 99), "origin_frame naming no frame");
    refused(with(&q, k, |d| leg(d).origin_frame = own), "origin_frame naming a ship frame");
    refused(with(&q, k, |d| leg(d).v0 = -1), "v0 −1");
    refused(with(&q, k, |d| leg(d).v0 = 90_000_000_001), "v0 E_v + 1");
    refused(with(&q, k, |d| leg(d).origin_pos[0] += 3_600_000), "an origin_pos that no longer carries to start");
    refused(with(&q, k, |d| leg(d).rem[0] = 1), "a remainder off the invariant");
    refused(with(&q, k, |d| leg(d).w += 1), "a cursor off its recomputation");
    refused(with(&q, k, |d| leg(d).h += 1), "a plan off its recomputation");
    refused(with(&q, k, |d| d.entities.get_mut(&PersistId(1)).unwrap().pos[0] += 1), "a position off the invariant");
    refused(with(&q, k, |d| d.entities.get_mut(&PersistId(1)).unwrap().vel[0] += 1), "a velocity off the tick's move");
    refused(with(&q, k, |d| d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().actuation.mode = 1), "actuation in Transit");
    // A station-to-star leg with both epochs at 1 (it never departed).
    let ship_frame = q.e(1).ship.as_ref().unwrap().frame;
    refused(
        with(&q, k, |d| {
            d.entities.get_mut(&PersistId(1)).unwrap().membership = 1;
            d.registry.frames.get_mut(&ship_frame).unwrap().epoch = 1;
        }),
        "a station-to-star leg at epochs 1",
    );
    // A historical input in range restores: v0 = 1 (n₁ = 1 and v(1) = E_v either way, so the plan is unchanged).
    with(&q, k, |d| leg(d).v0 = 1).unwrap();
}

/// §8.2's early-cooldown bound on the Golem: at `K = k_min = 391` only `T_abort(E_v)` = 1 tick can remain (392 restores,
/// 391 + 864 is refused), `T_cool` from 392; a Cooldown at `K < k_min` is refused.
#[test]
fn early_cooldowns_from_the_drives_own_speeds() {
    let mut q = fixture();
    q.run(389);
    q.step(&[q.order(1, Action::Engage, 0), q.order(1, Action::Abort, 0)]);
    assert_eq!((q.tick, q.q(1).phase, q.q(1).cooldown_end), (391, Phase::Cooldown, 392));
    with(&q, 391, |_| {}).unwrap();
    refused(with(&q, 391, |d| qs(d).cooldown_end = 391 + 864), "a full cooldown at k_min");
    with(&q, 392 - 1 + 1, |d| qs(d).cooldown_end = 392 + 864).unwrap();
    refused(with(&q, 392, |d| qs(d).cooldown_end = 392 + 865), "beyond T_cool");
    refused(with(&q, 390, |d| qs(d).cooldown_end = 391), "a Cooldown before k_min");
    // The index-0 drop-out's settled tick restores and replays equally.
    restore_equal(&q, 2, |_, _| vec![]);
}

/// §8.2 "Cooldown only when the drive can reach a destination": the 1 m-range drive whose only destination is a 24 km
/// station, and a bundle whose only destination is on its parent's surface.
#[test]
fn a_cooldown_no_leg_can_have_produced() {
    let mut w = world_section();
    w.destinations = vec![w.destinations[0].clone()];
    let mut short = quantum();
    short.jump_range = uc_pack::flight::ext::Signed(1f32.to_bits());
    let c = content_of(vec![(flight(), short)], w).unwrap();
    let mut q: Q = Q::on(c);
    spawn(&mut q, 1, 0, STATION, [1_000_000, 0, 0], [0; 4]);
    q.run(500);
    refused(
        with(&q, q.tick, |d| {
            let s = qs(d);
            s.phase = Phase::Cooldown;
            s.cooldown_end = q.tick + 10;
        }),
        "a Cooldown with no reachable destination",
    );
}
