//! WP-F4 §3 trusted pilot input through the C ABI: in a session bound to a registrar, callers never submit UC_PILOT and
//! a demand names the session's own actor; the host submits the registrar's FlightControl transitions itself (a claim,
//! a release), a renewal keeps the epoch and submits nothing, and the latched demand follows the pilot.
use std::ptr;
use ucsim::*;

struct Read {
    events: Vec<UcEvent>,
    actuations: Vec<UcActuation>,
    #[allow(dead_code)]
    quantums: Vec<UcQuantum>,
    motions: Vec<UcMotion>,
    receipts: Vec<UcReceipt>,
}

unsafe fn read(s: *mut UcSession) -> Read {
    let mut frames = vec![UcFrame::default(); 8];
    let mut entities = vec![UcEntityView::default(); 8];
    let mut receipts = vec![UcReceipt::default(); 32];
    let mut events = vec![UcEvent::default(); 32];
    let mut tombstones = vec![UcTombstone::default(); 8];
    let mut motions = vec![UcMotion::default(); 8];
    let mut actuations = vec![UcActuation::default(); 8];
    let mut quantums = vec![UcQuantum::default(); 8];
    let mut b = UcBuffers::empty();
    b.frames = frames.as_mut_ptr();
    b.frame_capacity = 8;
    b.entities = entities.as_mut_ptr();
    b.entity_capacity = 8;
    b.receipts = receipts.as_mut_ptr();
    b.receipt_capacity = 32;
    b.events = events.as_mut_ptr();
    b.event_capacity = 32;
    b.tombstones = tombstones.as_mut_ptr();
    b.tombstone_capacity = 8;
    b.motions = motions.as_mut_ptr();
    b.motion_capacity = 8;
    b.actuations = actuations.as_mut_ptr();
    b.actuation_capacity = 8;
    b.quantums = quantums.as_mut_ptr();
    b.quantum_capacity = 8;
    let mut h = UcPublication::default();
    assert_eq!(unsafe { uc_read(s, &UcCursor::default(), &b, &mut h) }, UC_OK);
    actuations.truncate(h.actuation_count as usize);
    motions.truncate(h.motion_count as usize);
    receipts.truncate(h.receipt_count as usize);
    events.truncate(h.event_count as usize);
    quantums.truncate(h.quantum_count as usize);
    Read {
        events,
        actuations,
        quantums,
        motions,
        receipts,
    }
}

fn command(kind: u32, lane: u64, seq: u64, tick: u64) -> UcCommand {
    let mut c = UcCommand::new(kind, lane);
    c.header.source_seq = seq;
    c.header.request_id = seq;
    c.header.target_tick = tick;
    c
}

#[test]
fn a_bound_session_takes_its_pilot_from_the_registrar() {
    unsafe {
        let seat = UcSeatSpec {
            seat: 17,
            ship: 4,
            pilot: 1,
            ..Default::default()
        };
        let mut token = 0;
        assert_eq!(uc_registrar_create(0, &seat, 1, &mut token), UC_OK);
        let config = UcConfig {
            registrar: token,
            actor: 1,
            ..UcConfig::toy()
        };
        let mut s = ptr::null_mut();
        assert_eq!(uc_create(&config, &mut s), UC_OK);
        let submit = |c: UcCommand| {
            let mut a = UcAdmission::default();
            assert_eq!(uc_submit(s, &c, 1, &mut a), UC_OK);
            a.code
        };
        let grant = |operation: u32, id: u64, epoch: u64| {
            let c = UcGrantCommand {
                request_id: id,
                operation,
                kind: UC_SEAT,
                resource: 17,
                epoch,
                ..Default::default()
            };
            let mut a = UcGrantAdmission::default();
            assert_eq!(uc_grant_submit(s, &c, &mut a), UC_OK);
        };
        // Ship 4 in the session (FlightControl(4) names it).
        let mut create = command(UC_CREATE, 4, 1, 1);
        create.payload.raw = create_words(UC_KIND_SHIP, 0, 0, [0; 3], [0; 3]);
        assert_eq!(submit(create), UC_ACCEPTED);
        assert_eq!(uc_step(s, 1), UC_OK);
        // A caller's UC_PILOT is refused in a bound session.
        let mut forged = command(UC_PILOT, 4, 2, 3);
        forged.header.generation = 1;
        forged.payload.pilot = UcPilot {
            actor: 1,
            flight_epoch: 9,
        };
        assert_eq!(submit(forged), UC_BAD_COMMAND);
        // The registrar grants the pilot seat: the host submits the pilot, applied at the next ticks.
        grant(UC_CLAIM, 1, 0);
        assert_eq!(uc_step(s, 3), UC_OK);
        let r = read(s);
        assert_eq!((r.actuations[0].entity, r.actuations[0].pilot), (4, 1));
        // A demand from the session's actor at the registrar's epoch applies; one naming another actor is refused.
        let d = UcDemand {
            pilot: 1,
            flight_epoch: 1,
            linear: [1_000_000, 0, 0],
            mode: UC_MODE_SCM,
            hold_ticks: UC_HOLD_MAX,
            ..Default::default()
        };
        let mut other = command(UC_DEMAND, 4, 3, 6);
        other.header.generation = 1;
        other.payload.demand = UcDemand { pilot: 2, ..d };
        assert_eq!(submit(other), UC_BAD_COMMAND);
        let mut mine = command(UC_DEMAND, 4, 4, 6);
        mine.header.generation = 1;
        mine.payload.demand = d;
        assert_eq!(submit(mine), UC_ACCEPTED);
        assert_eq!(uc_step(s, 3), UC_OK);
        let v = read(s).motions[0].vel_v[0];
        assert!(v > 0);
        // A renewal keeps the epoch: no pilot transition, the demand continues.
        grant(UC_RENEW, 2, 1);
        assert_eq!(uc_step(s, 3), UC_OK);
        let r = read(s);
        assert!(r.motions[0].vel_v[0] > v);
        assert_eq!(r.actuations[0].pilot, 1);
        // A release clears the pilot even with the caller queue full (review r1): the demand stops and the ship brakes.
        for lane in 1000..1000 + u64::from(UC_QUEUE_CAPACITY) {
            assert_eq!(submit(command(UC_THRUST, lane, 1, 100_000)), UC_ACCEPTED);
        }
        assert_eq!(submit(command(UC_THRUST, 999, 1, 100_000)), UC_FULL);
        grant(UC_RELEASE, 3, 1);
        assert_eq!(uc_step(s, 2), UC_OK);
        let r = read(s);
        assert_eq!(r.actuations[0].pilot, 0);
        assert!(r.actuations[0].applied[0] < 0, "{:?}", r.actuations[0]);
        // System commands leave no receipts.
        assert!(r.receipts.iter().all(|x| x.request_id != 0));
        assert_eq!(uc_destroy(s), UC_OK);
        assert_eq!(uc_registrar_destroy(token), UC_OK);
    }
}

/// Review r1: a re-created ship never adopts the lease its destroyed predecessor's pilot still holds; it takes only
/// transitions newer than that lease.
#[test]
fn a_recreated_ship_does_not_inherit_its_predecessors_pilot() {
    unsafe {
        let seat = UcSeatSpec {
            seat: 17,
            ship: 4,
            pilot: 1,
            ..Default::default()
        };
        let mut token = 0;
        assert_eq!(uc_registrar_create(0, &seat, 1, &mut token), UC_OK);
        let config = UcConfig {
            registrar: token,
            actor: 1,
            ..UcConfig::toy()
        };
        let mut s = ptr::null_mut();
        assert_eq!(uc_create(&config, &mut s), UC_OK);
        let submit = |c: UcCommand| {
            let mut a = UcAdmission::default();
            assert_eq!(uc_submit(s, &c, 1, &mut a), UC_OK);
            a.code
        };
        let grant = |operation: u32, id: u64, epoch: u64| {
            let c = UcGrantCommand {
                request_id: id,
                operation,
                kind: UC_SEAT,
                resource: 17,
                epoch,
                ..Default::default()
            };
            let mut a = UcGrantAdmission::default();
            assert_eq!(uc_grant_submit(s, &c, &mut a), UC_OK);
        };
        let ship = |seq: u64, tick: u64| {
            let mut c = command(UC_CREATE, 4, seq, tick);
            c.payload.raw = create_words(UC_KIND_SHIP, 0, 0, [0; 3], [0; 3]);
            c
        };
        assert_eq!(submit(ship(1, 1)), UC_ACCEPTED);
        assert_eq!(uc_step(s, 1), UC_OK);
        grant(UC_CLAIM, 1, 0);
        assert_eq!(uc_step(s, 3), UC_OK);
        assert_eq!(read(s).actuations[0].pilot, 1);
        // Destroy it while the pilot still holds FlightControl, then create the id again.
        let mut destroy = command(UC_DESTROY, 4, 2, 5);
        destroy.header.generation = 1;
        destroy.header.frame_epoch = 1;
        assert_eq!(submit(destroy), UC_ACCEPTED);
        assert_eq!(uc_step(s, 1), UC_OK);
        assert_eq!(submit(ship(3, 6)), UC_ACCEPTED);
        assert_eq!(uc_step(s, 4), UC_OK);
        let r = read(s);
        assert_eq!(r.actuations.len(), 1);
        assert_eq!((r.actuations[0].generation, r.actuations[0].pilot), (2, 0));
        // The old pilot's release (newer than the floor) clears; a new grant reaches the new incarnation.
        grant(UC_RELEASE, 2, 1);
        assert_eq!(uc_step(s, 3), UC_OK);
        assert_eq!(read(s).actuations[0].pilot, 0);
        grant(UC_CLAIM, 3, 2);
        assert_eq!(uc_step(s, 3), UC_OK);
        assert_eq!((read(s).actuations[0].generation, read(s).actuations[0].pilot), (2, 1));
        assert_eq!(uc_destroy(s), UC_OK);
        assert_eq!(uc_registrar_destroy(token), UC_OK);
    }
}

/// Review r2: a registrar transition takes its place in log order. A demand admitted before the release reaches the
/// host applies, and the release then stops it in the same tick's stage 1; a demand admitted after it is stale.
#[test]
fn a_registrar_transition_keeps_log_order_with_caller_commands() {
    unsafe {
        let seat = UcSeatSpec {
            seat: 17,
            ship: 4,
            pilot: 1,
            ..Default::default()
        };
        let mut token = 0;
        assert_eq!(uc_registrar_create(0, &seat, 1, &mut token), UC_OK);
        let config = UcConfig {
            registrar: token,
            actor: 1,
            ..UcConfig::toy()
        };
        let mut s = ptr::null_mut();
        assert_eq!(uc_create(&config, &mut s), UC_OK);
        let submit = |c: UcCommand| {
            let mut a = UcAdmission::default();
            assert_eq!(uc_submit(s, &c, 1, &mut a), UC_OK);
            a.code
        };
        let grant = |operation: u32, id: u64, epoch: u64| {
            let c = UcGrantCommand {
                request_id: id,
                operation,
                kind: UC_SEAT,
                resource: 17,
                epoch,
                ..Default::default()
            };
            let mut a = UcGrantAdmission::default();
            assert_eq!(uc_grant_submit(s, &c, &mut a), UC_OK);
        };
        let tick = |s: *mut UcSession| {
            let mut st = UcStatus::default();
            assert_eq!(uc_status(s, &mut st), UC_OK);
            st.tick
        };
        let demand = |seq: u64, target: u64, epoch: u64| {
            let mut c = command(UC_DEMAND, 4, seq, target);
            c.header.generation = 1;
            c.payload.demand = UcDemand {
                pilot: 1,
                flight_epoch: epoch,
                linear: [1_000_000, 0, 0],
                mode: UC_MODE_SCM,
                hold_ticks: 1,
                ..Default::default()
            };
            c
        };
        // The receipt for request `seq` on lane 4, read after each single step.
        let outcome = |seq: u64, steps: u32| {
            for _ in 0..steps {
                assert_eq!(uc_step(s, 1), UC_OK);
                if let Some(r) = read(s).receipts.iter().find(|r| r.lane == 4 && r.request_id == seq) {
                    return r.code;
                }
            }
            panic!("no receipt for {seq}");
        };
        let mut create = command(UC_CREATE, 4, 1, 1);
        create.payload.raw = create_words(UC_KIND_SHIP, 0, 0, [0; 3], [0; 3]);
        assert_eq!(submit(create), UC_ACCEPTED);
        assert_eq!(uc_step(s, 1), UC_OK);
        grant(UC_CLAIM, 1, 0);
        assert_eq!(uc_step(s, 3), UC_OK);
        assert_eq!(read(s).actuations[0].pilot, 1);
        // Demand first: admitted for the next two ticks, then the release; the registrar decides the release at the
        // next step and the host queues the transition after the demand already admitted for the tick after that.
        let t = tick(s);
        assert_eq!(submit(demand(2, t + 2, 1)), UC_ACCEPTED);
        grant(UC_RELEASE, 2, 1);
        assert_eq!(uc_step(s, 1), UC_OK);
        assert_eq!(outcome(2, 1), UC_APPLIED);
        let r = read(s);
        assert_eq!(r.actuations[0].pilot, 0, "the release follows the demand in the same tick");
        // The release's event: the ship, no submitting actor, no request.
        let system: Vec<_> = r.events.iter().filter(|e| e.request_id == 0).map(|e| (e.entity, e.actor, e.code)).collect();
        assert_eq!(system, [(4, 0, UC_APPLIED)]);
        assert!(r.actuations[0].applied[0] <= 0, "the stopped demand does not fly: {:?}", r.actuations[0]);
        // Release first: a grant, then its release decided before the demand is admitted for that tick.
        grant(UC_CLAIM, 3, 2);
        assert_eq!(uc_step(s, 3), UC_OK);
        assert_eq!(read(s).actuations[0].pilot, 1);
        grant(UC_RELEASE, 4, 3);
        assert_eq!(uc_step(s, 1), UC_OK);
        let t = tick(s);
        assert_eq!(submit(demand(3, t + 1, 3)), UC_ACCEPTED);
        assert_eq!(outcome(3, 1), UC_STALE);
        assert_eq!(uc_destroy(s), UC_OK);
        assert_eq!(uc_registrar_destroy(token), UC_OK);
    }
}
