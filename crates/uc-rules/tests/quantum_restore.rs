//! WP-F6 PR 2's restore (`docs/work-packages/WP-F6-quantum-leg.md` §8.2, §12 "Restore"): round trips at every phase
//! restore-equal to the uninterrupted run (state hash at `K`, then every tick's events and hash), and the
//! malformed-checkpoint set by the policy's classes: ill-formed and derived fields refused, historical inputs range-
//! or consistency-checked only, and the kept reachability checks (`k_min`, `k_dep`, the early cooldown, the spool and
//! calibration bounds, the created state at pilot epoch 0, equal epochs, the latch's hold and authority).
#[path = "support/route.rs"]
mod route;
#[path = "support/sim.rs"]
mod sim;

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
/// Restore-equal (§8.2, for `n` ticks) against the **original** world (code review r2, finding 3): `q` itself is the
/// uninterrupted run and goes on as the reference (it advances `n` ticks); only the other side is restored from its
/// bytes. At `K` every entity, the registry, every quantum view and the state hash equal the original's; then each
/// tick's commands' outcomes, events, entities and hash.
#[track_caller]
fn restore_equal(q: &mut Q, n: u64, ops: impl Fn(&Q, u64) -> Vec<Op>) {
    let mut r = q.round_trip();
    let views = |w: &Q| w.w.entities().values().map(|e| w.w.quantum_view(e)).collect::<Vec<_>>();
    assert_eq!(r.w.entities(), q.w.entities(), "entities at K = {}", q.tick);
    assert_eq!(r.w.registry().frames, q.w.registry().frames, "frames at K");
    assert_eq!(views(&r), views(q), "quantum views at K");
    assert_eq!(r.w.state_hash(), q.w.state_hash());
    for _ in 0..n {
        let (oq, or) = (ops(q, q.tick + 1), ops(&r, r.tick + 1));
        let (eq, er) = (q.step(&oq), r.step(&or));
        assert_eq!(er, eq, "events at {}", q.tick);
        assert_eq!(r.outcomes, q.outcomes, "outcomes at {}", q.tick);
        assert_eq!(r.w.entities(), q.w.entities(), "entities at {}", q.tick);
        assert_eq!(r.w.state_hash(), q.w.state_hash(), "tick {}", q.tick);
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
    // The original timeline is the reference; each check advances it, so the instants are absolute ticks.
    let mut q = fixture();
    let none = |_: &Q, _: u64| vec![];
    // Spooling, before the delay; Spooling while calibrating.
    for until in [50, 200] {
        q.run(until - q.tick);
        restore_equal(&mut q, 3, none);
    }
    // Spooled and calibrated at 390, the Engage at 391 on both sides.
    q.run(390 - q.tick);
    assert_eq!(q.q(1).phase, Phase::Spooled);
    restore_equal(&mut q, 1, |w, k| if k == 391 { vec![w.order(1, Action::Engage, 0)] } else { vec![] });
    assert_eq!((q.tick, q.q(1).leg.unwrap().departure_tick), (391, 391));
    // Transit: the departure tick, k₀ + 1, the ramp's end, the first braking tick, the last tick − 1 (whose next tick
    // is the arrival).
    for (at, n) in [(391, 1), (392, 3), (391 + 578, 1), (391 + 579, 3), (391 + 1_156, 1)] {
        q.run(at - q.tick);
        restore_equal(&mut q, n, none);
    }
    // The arrival tick and the cooldown's last tick (whose next is QT_READY).
    assert_eq!((q.tick, q.q(1).phase), (1_548, Phase::Cooldown));
    restore_equal(&mut q, 3, none);
    q.run(2_411 - q.tick);
    restore_equal(&mut q, 2, none);
    assert!(q.events.iter().any(|(t, e)| *t == 2_412 && e.code == QC::Ready));
}

#[test]
fn aborts_round_trip_at_their_instants() {
    // The fixture's leg cut at 300: the tick before, the Abort's own tick (index = cut), the tick after, the last
    // braking tick.
    let mut q = fixture();
    q.run(389);
    q.step(&[q.order(1, Action::Engage, 0)]);
    q.run(299);
    // The tick before the Abort (index 300), stepping through the Abort's own tick 691 on both sides.
    assert_eq!((q.tick, q.q(1).leg.unwrap().index), (690, 300));
    restore_equal(&mut q, 1, |a, k| if k == 691 { vec![a.order(1, Action::Abort, 0)] } else { vec![] });
    let leg = q.q(1).leg.unwrap();
    assert_eq!((leg.cut, leg.index), (301, 301));
    // The Abort's own tick, the tick after, the last braking tick (index 599; its next tick drops out).
    restore_equal(&mut q, 1, |_, _| vec![]);
    restore_equal(&mut q, 2, |_, _| vec![]);
    q.run(989 - q.tick);
    assert_eq!(q.q(1).leg.unwrap().index, 599);
    restore_equal(&mut q, 1, |_, _| vec![]);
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
        restore_equal(&mut q, 2, |_, _| vec![]);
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
    // A historical input in range restores: v0 = 1 (n₁ = 1 and v(1) = E_v either way, so the plan is unchanged). The
    // restored world is kept and stepped (code review r4, finding 5): closed under stepping, its next checkpoint
    // restores, and it arrives with the exit velocity v₀ = 1 gives, `round_half_away(1 · Δ ÷ L)` rotated into the planet
    // at q(k) (the historical speed survives the restore).
    let mut v1 = kept(&q, k, |d| leg(d).v0 = 1);
    assert_eq!(v1.q(1).leg.unwrap().v0, 1);
    v1.step(&[]);
    let again = v1.round_trip();
    assert_eq!((again.w.entities(), again.w.state_hash()), (v1.w.entities(), v1.w.state_hash()), "its next checkpoint restores");
    let leg1 = v1.q(1).leg.unwrap();
    let exit: [i64; 3] = leg1.delta.map(|d| uc_rules::flight::num::div_half_away(d, leg1.length) as i64);
    assert_eq!(exit, [1, 0, 0]);
    let arrival = v1.until(QC::Arrived, 1_200);
    assert_eq!((arrival, v1.e(1).frame), (1_548, PLANET));
    assert_eq!(v1.e(1).vel, sim::oracle_rotate_t(v1.w.content_orientation(PLANET, arrival).unwrap(), exit), "the exit velocity of v₀ = 1");
    q.run(1_548 - q.tick);
    assert_eq!(q.e(1).vel, [0; 3], "beside the real v₀ = 0 leg's");
    assert_eq!(q.e(1).pos, v1.e(1).pos, "the same plan, the same arrival point");
}

/// The current state re-encoded with an edit and restored at `k`, kept as a world to step (code review r4, finding 5).
#[track_caller]
fn kept(q: &Q, k: u64, edit: impl FnOnce(&mut Decoded)) -> Q {
    let mut d = uc_rules::encoding::decode(&q.w.encode()).unwrap();
    edit(&mut d);
    let bytes = uc_rules::encoding::encode(&d.registry, d.entities.iter());
    let w = uc_rules::World::restore(q.w.content().clone(), q.w.seed(), &bytes, k).unwrap_or_else(|e| panic!("restores: {}", e.0));
    Q { w, tick: k, events: vec![], outcomes: vec![] }
}

/// §8.2 the latch's hold, at the leg's end (code review r4, finding 6): at the fixture's last Transit publication
/// (`K` = 1,547, the next tick the arrival) a **non-zero** demand latched by the occupied pilot `(7, 1)` with a remaining
/// hold of 600 ticks restores and 601 is refused. Kept and stepped: the arrival tick's actuation is zero (Transit obeys
/// no demand); on the first ordinary tick (1,549, Cooldown) the ship obeys the latch; on `K + 599` still, at expiry
/// (`K + 600`) no longer; and after a handoff to pilot `(8, 2)` on 1,549 the old pilot's latch is not obeyed.
#[test]
fn a_restored_demand_across_the_arrival() {
    use uc_rules::flight::{Actuation, Mode};
    let mut q = fixture();
    q.run(389);
    q.step(&[q.order(1, Action::Engage, 0)]);
    let k = 1_547;
    q.run(k - q.tick);
    assert_eq!(q.q(1).leg.unwrap().index, 1_157, "the last Transit publication");
    let demand = Demand { linear: [300_000, 0, 0], angular: [0; 3], mode: Mode::Scm };
    let latch = |hold: u64| Some(Latched { pilot: 7, epoch: 1, demand, expires: k + hold });
    let ship = |d: &mut Decoded| d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().demand = latch(601);
    refused(with(&q, k, ship), "a hold of 601 at the last Transit publication");
    let mut w = kept(&q, k, |d| d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().demand = latch(600));
    let actuation = |w: &Q| w.e(1).ship.as_ref().unwrap().actuation;
    assert_eq!(w.step(&[]).iter().map(|e| e.code).collect::<Vec<_>>(), [QC::Arrived]);
    assert_eq!(actuation(&w), Actuation::default(), "the arrival tick obeys no demand");
    let at_arrival = w.round_trip();
    w.step(&[]);
    let a = actuation(&w);
    assert_eq!((w.tick, w.q(1).phase), (1_549, Phase::Cooldown));
    assert!(a.demanded[0] == 300_000 && a.applied[0] != 0, "the first ordinary tick obeys the latch: {a:?}");
    w.run(k + 599 - w.tick);
    assert_eq!(actuation(&w).demanded[0], 300_000, "the last tick of the hold");
    w.step(&[]);
    assert_eq!(w.tick, k + 600);
    assert_eq!(actuation(&w).demanded, [0; 6], "expired");
    // The handoff on the first ordinary tick: the old pilot's latch is not obeyed.
    let mut h = at_arrival;
    h.step(&[Op::Pilot { ship: h.inc(1), actor: 8, epoch: 2 }]);
    assert!(applied(&h.outcomes[0]));
    assert_eq!(actuation(&h).demanded, [0; 6], "the old pilot's latch after the handoff");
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
    // That forged Cooldown, kept and stepped (code review r4, finding 5): its next checkpoint restores, and it cools
    // until 1,256, where QT_READY returns it to Idle with every field 0.
    let mut forged = kept(&q, 392, |d| qs(d).cooldown_end = 392 + 864);
    forged.step(&[]);
    let again = forged.round_trip();
    assert_eq!((again.w.entities(), again.w.state_hash()), (forged.w.entities(), forged.w.state_hash()));
    assert_eq!(forged.until(QC::Ready, 900), 392 + 864);
    assert!(forged.q(1).is_created() || (forged.q(1).phase == Phase::Idle && forged.q(1).cooldown_end == 0));
    refused(with(&q, 392, |d| qs(d).cooldown_end = 392 + 865), "beyond T_cool");
    refused(with(&q, 390, |d| qs(d).cooldown_end = 391), "a Cooldown before k_min");
    // The index-0 drop-out's settled tick restores and replays equally.
    restore_equal(&mut q, 2, |_, _| vec![]);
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
    // The surface case on its own (code review r4, finding 7): the Golem's drive, whose range reaches any destination,
    // in a bundle whose only destination is the city (`on_parent_surface`): the same forged Cooldown refused; in a
    // bundle whose only destination is the station (not on a surface), accepted.
    for (only, surface) in [(3usize, true), (0, false)] {
        let mut w = world_section();
        w.destinations = vec![w.destinations[only].clone()];
        assert_eq!(w.destinations[0].on_parent_surface.as_ref().is_some_and(|s| s.value), surface);
        let mut q: Q = Q::on(content_of(vec![(flight(), quantum())], w).unwrap());
        spawn(&mut q, 1, 0, STATION, [1_000_000, 0, 0], [0; 4]);
        q.run(500);
        let r = with(&q, q.tick, |d| {
            let s = qs(d);
            s.phase = Phase::Cooldown;
            s.cooldown_end = q.tick + 10;
        });
        if surface {
            refused(r, "a Cooldown whose only destination is on its parent's surface");
        } else {
            r.expect("the non-surface control restores");
        }
    }
}

/// §8.2 "the departure from its own geometry" (review r8, finding 1): the 1,000 km twin with the station's marker exactly
/// 1,000 km away needs `R_dep = max_ppm`, so `k_dep` = 1 + max(318, 90 + 600) = 691: its real departure at 691 restores,
/// the same leg restated as departing at 391 is refused.
#[test]
fn a_finite_range_leg_departs_no_earlier_than_k_dep() {
    let mut q: Q = Q::route();
    spawn(&mut q, 1, RANGE_1000_KM, STAR, [STATION_X_MM + 1_000 * KM_MM, 0, 0], FACING_MINUS_X);
    q.step(&[q.order(1, Action::Spool, 0), q.order(1, Action::Target, D_STATION)]);
    let calibrated = q.until(QC::Calibrated, 800);
    assert_eq!(q.q(1).sample.requirement, 10_000_000_000);
    assert_eq!(calibrated, 2 + 90 + 600 - 1, "90 delay ticks, then 600 steps");
    q.step(&[q.order(1, Action::Engage, 0)]);
    let dep = q.q(1).leg.expect("departed").departure_tick;
    assert_eq!(dep, 692);
    q.run(3);
    with(&q, q.tick, |_| {}).unwrap();
    let index = u64::from(q.q(1).leg.unwrap().index);
    refused(with(&q, 391 + index - 1, |d| leg(d).departure_tick = 391), "a finite-range leg departing at 391");
    with(&q, 691 + index - 1, |d| leg(d).departure_tick = 691).unwrap();
}

/// §8.2's early cooldowns on review r8's slow drive (`D` = 2 mm/s, `E` = 0, `A₁ = A₂` = 1 mm/s², 14.4 s): at `k_min + 1`
/// and `+ 2` 7 ticks admitted and 8 refused, at `+ 2` 14 refused, at `+ 3` 14 admitted, `T_cool` only from `k_min + 63`;
/// and the flat drive (`D = E` = 1 mm/s) with `T_cool` admitted at `k_min`.
#[test]
fn early_cooldowns_of_a_slow_and_a_flat_drive() {
    let drive = |d: i64, e: i64| {
        let mut f = flight();
        let mut q = quantum();
        for p in [&mut q.normal] {
            (p.drive_speed_mm_s, p.engage_speed_mm_s, p.stage_one_accel_mm_s2, p.stage_two_accel_mm_s2) = (d, e, 1, 1);
        }
        f.quantum.params.drive_speed_mm_s = d;
        (f, q)
    };
    for (name, d, e, cases) in [
        ("slow", 2, 0, vec![(1u64, 7u64, true), (1, 8, false), (2, 7, true), (2, 14, false), (3, 14, true), (62, 864, false), (63, 864, true)]),
        ("flat", 1, 1, vec![(0, 864, true), (0, 865, false)]),
    ] {
        let c = content_of(vec![drive(d, e)], world_section()).unwrap();
        let t = c.quantum(0).unwrap().normal.ticks;
        println!("{name}: k_min {} N_min {} top_E {} T_cool {}", t.k_min, t.n_min, t.top_e, t.cool);
        let mut q: Q = Q::on(c);
        spawn(&mut q, 1, 0, STATION, [1_000_000, 0, 0], [0; 4]);
        q.run(t.k_min + 70 - q.tick);
        for (e, remaining, ok) in cases {
            let k = t.k_min + e;
            let r = with(&q, k, |d| {
                let s = qs(d);
                s.phase = Phase::Cooldown;
                s.cooldown_end = k + remaining;
            });
            assert_eq!(r.is_ok(), ok, "{name} at k_min + {e}: {remaining} remaining ({r:?})");
        }
    }
}

/// §8.2 "What the stored sample decides" on review r7's drive (`rate` 60 per s, `min = max` = 1, `θ_p` = 60°, so
/// `c_process` = 500,000 and the step there 500,000): on the first eligible tick with the sample at `c_process`,
/// 500,000 restores and 1,000,000 is refused.
#[test]
fn the_first_eligible_step_is_bounded_by_its_own_step() {
    let mut q = quantum();
    q.normal.calibration_rate = uc_pack::flight::ext::Signed(60f32.to_bits());
    q.normal.min_calibration_requirement = uc_pack::flight::ext::Signed(1f32.to_bits());
    q.normal.max_calibration_requirement = uc_pack::flight::ext::Signed(1f32.to_bits());
    q.normal.calibration_process_angle_limit = uc_pack::flight::ext::Signed(60f32.to_bits());
    q.normal.calibration_warning_angle_limit = uc_pack::flight::ext::Signed(60f32.to_bits());
    q.normal.calibration_delay_us = 0;
    let c = content_of(vec![(flight(), q)], world_section()).unwrap();
    assert_eq!(c.quantum(0).unwrap().normal.c_process, 500_000);
    let mut s: Q = Q::on(c);
    spawn(&mut s, 1, 0, STATION, [1_000_000, 0, 0], [0; 4]);
    s.step(&[s.order(1, Action::Spool, 0)]);
    s.run(400);
    // Spooled; a Target this tick is its first eligible tick (zero delay): forge the sample at c_process.
    s.step(&[s.order(1, Action::Target, D_PLANET)]);
    let k = s.tick;
    let at = |cal: u64| {
        with(&s, k, |d| {
            let q = qs(d);
            q.sample.cos_ppm = 500_000;
            q.sample.requirement = 1_000_000;
            q.calibration = cal;
        })
    };
    at(500_000).unwrap();
    refused(at(1_000_000), "the full requirement on the first eligible tick");
}
