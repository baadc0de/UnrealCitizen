//! WP-F9 PR 1 (§9, "ucsim / uc-rules"): incarnation handles through the C ABI and the strict fixture — authority by
//! attachment mode, re-creation, the pilot transitions read from the stored values, retirement and its delayed
//! callers, strict attachments and the legacy-to-strict switch, detach, `uc_admitted_counts`, the content queries and
//! §7's common rules for the seven slots.
use super::*;
use crate::fixtures::{open_strict_offline, stored_pilot_epoch, with_rules};
use std::ptr;
use uc_rules::grants::{Resource, ship_resource};

const X: u64 = 40;

pub(crate) struct Pub {
    pub entities: Vec<UcEntityView>,
    events: Vec<UcEvent>,
    actuations: Vec<UcActuation>,
    receipts: Vec<UcReceipt>,
    tick: u64,
}

/// The latest baseline (a zero cursor): its tick's receipts and events, and every actuation.
pub(crate) fn latest(s: *mut UcSession) -> Pub {
    let mut frames = vec![UcFrame::default(); 16];
    let mut entities = vec![UcEntityView::default(); 16];
    let mut receipts = vec![UcReceipt::default(); 64];
    let mut events = vec![UcEvent::default(); 64];
    let mut actuations = vec![UcActuation::default(); 16];
    let mut b = UcBuffers::empty();
    b.size = UC_BUFFERS_SIZE_V3_2;
    b.frames = frames.as_mut_ptr();
    b.frame_capacity = 16;
    b.entities = entities.as_mut_ptr();
    b.entity_capacity = 16;
    b.receipts = receipts.as_mut_ptr();
    b.receipt_capacity = 64;
    b.events = events.as_mut_ptr();
    b.event_capacity = 64;
    let mut tombstones = vec![UcTombstone::default(); 16];
    let mut motions = vec![UcMotion::default(); 16];
    b.tombstones = tombstones.as_mut_ptr();
    b.tombstone_capacity = 16;
    b.motions = motions.as_mut_ptr();
    b.motion_capacity = 16;
    b.actuations = actuations.as_mut_ptr();
    b.actuation_capacity = 16;
    let mut h = UcPublication { size: UC_PUBLICATION_SIZE_V3_2, ..Default::default() };
    assert_eq!(unsafe { uc_read(s, &UcCursor::default(), &b, &mut h) }, UC_OK);
    events.truncate(h.event_count as usize);
    actuations.truncate(h.actuation_count as usize);
    receipts.truncate(h.receipt_count as usize);
    entities.truncate(h.entity_count as usize);
    Pub { entities, events, actuations, receipts, tick: h.tick }
}

pub(crate) fn pilot_of(s: *mut UcSession, ship: u64) -> u64 {
    latest(s).actuations.iter().find(|a| a.entity == ship).map_or(0, |a| a.pilot)
}

/// One step, returning the publication of the new tick (its events and receipts are that tick's).
pub(crate) fn step(s: *mut UcSession) -> Pub {
    assert_eq!(unsafe { uc_step(s, 1) }, UC_OK);
    latest(s)
}

pub(crate) struct Client {
    pub s: *mut UcSession,
    pub actor: u64,
    seq: u64,
    grant_id: u64,
}
impl Client {
    pub fn strict(token: u64, actor: u64) -> Self {
        let s = open_strict_offline(token, actor, UcConfig::toy(), None).expect("the strict fixture opens");
        Self { s, actor, seq: 0, grant_id: 0 }
    }
    pub fn legacy(token: u64, actor: u64) -> Self {
        let cfg = UcConfig { registrar: token, actor, ..UcConfig::toy() };
        let mut s = ptr::null_mut();
        assert_eq!(unsafe { uc_create(&cfg, &mut s) }, UC_OK);
        Self { s, actor, seq: 0, grant_id: 0 }
    }
    fn tick(&self) -> u64 {
        let mut sc = UcSchedule::default();
        assert_eq!(unsafe { uc_schedule(self.s, &mut sc) }, UC_OK);
        sc.sealed_tick
    }
    pub fn submit(&mut self, kind: u32, lane: u64, generation: u64, words: [u64; 12], at: u64) -> u32 {
        self.seq += 1;
        let mut c = UcCommand::new(kind, lane);
        // A subject command carries the subject's frame fence (its frame and membership epoch).
        if matches!(kind, UC_THRUST | UC_DESTROY)
            && let Some(e) = latest(self.s).entities.iter().find(|e| e.entity == lane)
        {
            c.header.frame = e.frame;
            c.header.frame_epoch = e.membership_epoch;
        }
        c.header.source_seq = self.seq;
        c.header.request_id = self.seq;
        c.header.generation = generation;
        c.header.target_tick = at;
        c.payload = UcPayload { raw: words };
        let mut a = UcAdmission::default();
        assert_eq!(unsafe { uc_submit(self.s, &c, 1, &mut a) }, UC_OK);
        a.code
    }
    /// Create ship `id` (the toy vehicle) at the next tick and step to it; returns its generation.
    pub fn create_ship(&mut self, id: u64) -> u64 {
        let at = self.tick() + 1;
        assert_eq!(self.submit(UC_CREATE, id, 0, create_words(UC_KIND_SHIP, 0, 0, [0; 3], [0; 3]), at), UC_ACCEPTED);
        let p = step(self.s);
        let r = p.receipts.iter().find(|r| r.lane == id).expect("the create's receipt");
        assert_eq!(r.code, UC_APPLIED, "{r:?}");
        r.generation
    }
    pub fn destroy_at(&mut self, id: u64, generation: u64, at: u64) {
        assert_eq!(self.submit(UC_DESTROY, id, generation, [0; 12], at), UC_ACCEPTED);
    }
    pub fn register(&self, ship: u64, generation: u64, rows: &[UcShipResource]) -> Result<u64, u32> {
        let mut h = 0;
        match unsafe { uc_registrar_register(self.s, ship, generation, rows.as_ptr(), rows.len() as u32, &mut h) } {
            UC_OK => Ok(h),
            code => Err(code),
        }
    }
    pub fn retire(&self, ship: u64, generation: u64) -> u32 {
        unsafe { uc_registrar_retire(self.s, ship, generation) }
    }
    /// Submit a grant request with a fresh id; returns (code, request id).
    pub fn grant(&mut self, kind: u32, resource: u64, operation: u32, epoch: u64, value: i64) -> (u32, u64) {
        self.grant_id += 1;
        (self.grant_with(self.grant_id, kind, resource, operation, epoch, value), self.grant_id)
    }
    pub fn grant_with(&self, id: u64, kind: u32, resource: u64, operation: u32, epoch: u64, value: i64) -> u32 {
        let c = UcGrantCommand { request_id: id, operation, kind, resource, epoch, value, ..Default::default() };
        let mut a = UcGrantAdmission::default();
        match unsafe { uc_grant_submit(self.s, &c, &mut a) } {
            UC_OK => a.code,
            code => 100 + code,
        }
    }
    pub fn view(&self, kind: u32, resource: u64, request: u64) -> UcGrantView {
        let mut v = UcGrantView::default();
        assert_eq!(unsafe { uc_grant_read(self.s, kind, resource, self.actor, request, &mut v) }, UC_OK);
        v
    }
    pub fn lane_receipt(&self, lane: u64) -> UcReceipt {
        let mut r = UcReceipt::default();
        unsafe { uc_lane_receipt(self.s, lane, &mut r) };
        r
    }
    pub fn close(self) -> (u32, u32) {
        let stop = unsafe { uc_stop(self.s) };
        (stop, unsafe { uc_destroy(self.s) })
    }
}

pub(crate) fn seat(index: u32, pilot: bool) -> UcShipResource {
    UcShipResource { kind: UC_SHIP_SEAT, index, pilot: u32::from(pilot), ..Default::default() }
}
pub(crate) fn door(index: u32) -> UcShipResource {
    UcShipResource { kind: UC_SHIP_DOOR, index, ..Default::default() }
}
pub(crate) fn registrar() -> u64 {
    let mut token = 0;
    assert_eq!(unsafe { uc_registrar_create(1, ptr::null(), 0, &mut token) }, UC_OK);
    token
}
fn ship_flight(token: u64, h: u64) -> uc_rules::grants::Lease {
    with_rules(token, |g| g.lease(Resource::ShipFlight(h))).unwrap()
}
fn pilot_events(p: &Pub, ship: u64) -> Vec<u32> {
    p.events.iter().filter(|e| e.entity == ship && e.actor == 0 && e.request_id == 0 && e.code < 64).map(|e| e.code).collect()
}

/// §9 "Authority by mode": a legacy session holding FlightControl(X) at epoch 5 beside a strict session that creates X
/// and registers it 10 ticks later: no UC_PILOT for X before registration; then the strict pilot claim takes
/// ShipFlight(h) at epoch 1 and UC_PILOT (X, 1) applies at the next tick.
#[test]
fn a_strict_session_takes_no_pilot_from_another_sessions_flight_control() {
    let token = registrar();
    let spec = UcSeatSpec { seat: 17, ship: X, pilot: 1, ..Default::default() };
    assert_eq!(unsafe { uc_registrar_seats(token, &spec, 1) }, UC_OK);
    let mut legacy = Client::legacy(token, 1);
    legacy.create_ship(X);
    // Claim, release, claim, release, claim: FlightControl(X) at epoch 5, held by actor 1.
    for (op, epoch) in [(UC_CLAIM, 0), (UC_RELEASE, 1), (UC_CLAIM, 2), (UC_RELEASE, 3), (UC_CLAIM, 4)] {
        legacy.grant(UC_SEAT, 17, op, epoch, 0);
        step(legacy.s);
        step(legacy.s);
    }
    assert_eq!(with_rules(token, |g| g.lease(Resource::FlightControl(X))).unwrap().epoch, 5);
    assert_eq!(pilot_of(legacy.s, X), 1);

    let mut strict = Client::strict(token, 2);
    let g = strict.create_ship(X);
    for _ in 0..10 {
        let p = step(strict.s);
        assert!(pilot_events(&p, X).is_empty(), "no UC_PILOT before registration (tick {})", p.tick);
        assert_eq!(pilot_of(strict.s, X), 0);
    }
    let h = strict.register(X, g, &[seat(1, true)]).unwrap();
    assert_eq!(h, 1, "handles start at 1");
    let (code, _) = strict.grant(UC_SHIP_SEAT, ship_resource(h, 1), UC_CLAIM, 0, 0);
    assert_eq!(code, UC_ACCEPTED);
    step(strict.s); // decided at this tick; the transition is queued for the next
    assert_eq!(ship_flight(token, h).epoch, 1);
    let p = step(strict.s);
    assert_eq!(pilot_events(&p, X), [UC_APPLIED]);
    assert_eq!((pilot_of(strict.s, X), stored_pilot_epoch(unsafe { &*strict.s }, X, g)), (2, Some(1)));
    // The legacy session is unchanged.
    assert_eq!(pilot_of(legacy.s, X), 1);
    assert_eq!(strict.close(), (UC_OK, UC_OK));
    assert_eq!(legacy.close(), (UC_OK, UC_OK));
    assert_eq!(uc_registrar_destroy(token), UC_OK);
}

/// §9 "Re-creation" and "Pilot transitions, checked directly": three claim and release cycles on (X, 1), X destroyed
/// with a transition still queued and the seat still held, h₁ retired (the seat released, the pose walking), X
/// re-created at generation 2 and registered (h₂); the same actor's claim granted at once, ShipFlight(h₂) epoch 1,
/// UC_PILOT (X, 2) applied; the queued generation-1 transition executes STALE; a delayed claim on h₁'s seat denied.
#[test]
fn recreation_gives_a_new_handle_and_the_old_generation_transition_is_stale() {
    let token = registrar();
    let mut c = Client::strict(token, 2);
    let g1 = c.create_ship(X);
    let h1 = c.register(X, g1, &[seat(1, true), door(0)]).unwrap();
    let seat1 = ship_resource(h1, 1);
    // Claim, release, claim, release: each checked against the stored values and what the ABI publishes.
    let mut flight = 0;
    for round in 0..2 {
        let (_, claim) = c.grant(UC_SHIP_SEAT, seat1, UC_CLAIM, flight, 0);
        step(c.s);
        let v = c.view(UC_SHIP_SEAT, seat1, claim);
        flight += 1;
        assert_eq!((v.terminal, v.flight_ship, v.flight_epoch), (UC_GRANTED, X, flight), "round {round}");
        assert_eq!((v.seat, v.frame, v.movement), (seat1, X, UC_SEATED));
        assert_eq!(ship_flight(token, h1).epoch, flight);
        let p = step(c.s);
        assert_eq!(pilot_events(&p, X), [UC_APPLIED]);
        assert_eq!((pilot_of(c.s, X), stored_pilot_epoch(unsafe { &*c.s }, X, g1)), (2, Some(flight)));
        let (_, release) = c.grant(UC_SHIP_SEAT, seat1, UC_RELEASE, v.terminal_epoch, 0);
        step(c.s);
        assert_eq!(c.view(UC_SHIP_SEAT, seat1, release).terminal, UC_GRANTED);
        flight += 1;
        assert_eq!(ship_flight(token, h1).epoch, flight);
        let p = step(c.s);
        assert_eq!(pilot_events(&p, X), [UC_APPLIED]);
        assert_eq!((pilot_of(c.s, X), stored_pilot_epoch(unsafe { &*c.s }, X, g1)), (0, Some(flight)));
    }
    // The third claim, and X destroyed at the tick its transition is queued for: the destroy (admitted first) runs
    // before the system transition, which then executes STALE against the destroyed generation.
    let (_, third) = c.grant(UC_SHIP_SEAT, seat1, UC_CLAIM, flight, 0);
    let t = latest(c.s).tick;
    c.destroy_at(X, g1, t + 2);
    step(c.s);
    assert_eq!(c.view(UC_SHIP_SEAT, seat1, third).terminal, UC_GRANTED);
    assert_eq!(ship_flight(token, h1).epoch, 5);
    let p = step(c.s);
    assert!(p.receipts.iter().any(|r| r.lane == X && r.code == UC_APPLIED), "the destroy applied");
    // The system transition of generation 1 executed after the destroy: STALE (the destroy's own event carries its
    // lane as actor, so it is not among the system events).
    assert_eq!(pilot_events(&p, X), [UC_STALE], "the stale transition");
    let order: Vec<u32> = p.events.iter().filter(|e| e.entity == X).map(|e| e.code).collect();
    assert_eq!(order, [UC_APPLIED, UC_STALE], "the destroy first, then the transition");
    // Retirement: the incarnation is dead now; the held seat is released and the pose is walking again.
    let pose_before = c.view(UC_SHIP_SEAT, seat1, 0).pose_epoch;
    assert_eq!(c.retire(X, g1), UC_OK);
    let v = c.view(UC_SHIP_SEAT, seat1, 0);
    assert_eq!((v.movement, v.seat, v.pose_epoch, v.holder), (UC_WALKING, 0, pose_before + 1, 0));
    // Re-created at generation 2 with a new, larger handle; the same actor's claim is granted at once.
    let g2 = c.create_ship(X);
    assert_eq!(g2, g1 + 1);
    let h2 = c.register(X, g2, &[seat(1, true), door(0)]).unwrap();
    assert!(h2 > h1);
    let seat2 = ship_resource(h2, 1);
    let (_, claim2) = c.grant(UC_SHIP_SEAT, seat2, UC_CLAIM, 0, 0);
    step(c.s);
    let v = c.view(UC_SHIP_SEAT, seat2, claim2);
    assert_eq!((v.terminal, v.flight_ship, v.flight_epoch), (UC_GRANTED, X, 1));
    let p = step(c.s);
    assert_eq!(pilot_events(&p, X), [UC_APPLIED]);
    assert_eq!((pilot_of(c.s, X), stored_pilot_epoch(unsafe { &*c.s }, X, g2)), (2, Some(1)));
    // A delayed claim on h₁'s seat (a fresh request) is admitted and denied; its view shows the actor's current pose:
    // seated in (X, 2)'s seat.
    let (code, late) = c.grant(UC_SHIP_SEAT, seat1, UC_CLAIM, 0, 0);
    assert_eq!(code, UC_ACCEPTED);
    step(c.s);
    let v = c.view(UC_SHIP_SEAT, seat1, late);
    assert_eq!((v.terminal, v.holder, v.seat, v.movement), (UC_DENIED, 0, seat2, UC_SEATED));
    assert_eq!(c.close(), (UC_OK, UC_OK));
    assert_eq!(uc_registrar_destroy(token), UC_OK);
}

/// §9 "Retirement" (ownership first, live → UC_INVALID, twice a no-op, a claim admitted before and decided after it
/// denied) and "Delayed callers": an exact retry of a claim granted before the retirement returns its original
/// admission and GRANTED terminal, the view's target fields showing no row; the old seat's delayed release after the
/// same actor claimed (X, 2)'s seat is denied with the view seated in (X, 2)'s seat.
#[test]
fn retirement_checks_ownership_and_liveness_first_and_delayed_callers_see_their_original_terminal() {
    let token = registrar();
    let mut a = Client::strict(token, 2);
    let mut b = Client::strict(token, 3);
    let g = a.create_ship(X);
    b.create_ship(X);
    let ha = a.register(X, g, &[seat(1, true)]).unwrap();
    let hb = b.register(X, g, &[seat(1, true)]).unwrap();
    assert_ne!(ha, hb, "two attachments registering (X, 1) get different handles");
    // Live: refused; another attachment's incarnation is never touched (b's retire names b's own handle only).
    assert_eq!(a.retire(X, g), UC_INVALID);
    // Both pilot seats granted, each in its own session.
    let (_, ca) = a.grant(UC_SHIP_SEAT, ship_resource(ha, 1), UC_CLAIM, 0, 0);
    let (_, cb) = b.grant(UC_SHIP_SEAT, ship_resource(hb, 1), UC_CLAIM, 0, 0);
    step(a.s);
    step(b.s);
    assert_eq!(a.view(UC_SHIP_SEAT, ship_resource(ha, 1), ca).terminal, UC_GRANTED);
    assert_eq!(b.view(UC_SHIP_SEAT, ship_resource(hb, 1), cb).terminal, UC_GRANTED);
    // a's handle named by b: denied (a foreign handle).
    let (_, foreign) = b.grant(UC_SHIP_SEAT, ship_resource(ha, 1), UC_RELEASE, 1, 0);
    step(b.s);
    assert_eq!(b.view(UC_SHIP_SEAT, ship_resource(ha, 1), foreign).terminal, UC_DENIED);
    // Destroy X in a; a claim admitted before the retirement is decided after it: denied.
    let t = latest(a.s).tick;
    a.destroy_at(X, g, t + 1);
    step(a.s);
    let (_, release) = a.grant(UC_SHIP_SEAT, ship_resource(ha, 1), UC_RELEASE, 1, 0);
    assert_eq!(a.retire(X, g), UC_OK);
    assert_eq!(a.retire(X, g), UC_OK, "twice: a no-op");
    step(a.s);
    assert_eq!(a.view(UC_SHIP_SEAT, ship_resource(ha, 1), release).terminal, UC_DENIED);
    // The exact retry of the granted claim returns its original admission and terminal; the target shows no row.
    assert_eq!(a.grant_with(ca, UC_SHIP_SEAT, ship_resource(ha, 1), UC_CLAIM, 0, 0), UC_ACCEPTED);
    let v = a.view(UC_SHIP_SEAT, ship_resource(ha, 1), ca);
    assert_eq!((v.terminal, v.holder, v.epoch, v.value), (UC_GRANTED, 0, 0, 0));
    // b is untouched: its seat still held, its handle live.
    assert_eq!(with_rules(token, |r| r.lease(Resource::ShipSeat(ship_resource(hb, 1))).holder).unwrap(), 3);
    // (X, 2) in a, its seat claimed, then the old seat's delayed release: denied, the pose seated in the new seat.
    let g2 = a.create_ship(X);
    let h2 = a.register(X, g2, &[seat(1, true)]).unwrap();
    let (_, c2) = a.grant(UC_SHIP_SEAT, ship_resource(h2, 1), UC_CLAIM, 0, 0);
    step(a.s);
    let seated = a.view(UC_SHIP_SEAT, ship_resource(h2, 1), c2);
    assert_eq!(seated.terminal, UC_GRANTED);
    let (_, old) = a.grant(UC_SHIP_SEAT, ship_resource(ha, 1), UC_RELEASE, 1, 0);
    step(a.s);
    let v = a.view(UC_SHIP_SEAT, ship_resource(ha, 1), old);
    assert_eq!(v.terminal, UC_DENIED);
    assert_eq!((v.seat, v.movement, v.pose_epoch), (ship_resource(h2, 1), UC_SEATED, seated.pose_epoch));
    assert_eq!(a.close(), (UC_OK, UC_OK));
    assert_eq!(b.close(), (UC_OK, UC_OK));
    assert_eq!(uc_registrar_destroy(token), UC_OK);
}

/// §9 "Retirement": after the seat's lease expired, retirement finds nothing held.
#[test]
fn retirement_after_expiry_finds_nothing_held() {
    let token = registrar();
    let mut c = Client::strict(token, 2);
    let g = c.create_ship(X);
    let h = c.register(X, g, &[seat(1, true)]).unwrap();
    c.grant(UC_SHIP_SEAT, ship_resource(h, 1), UC_CLAIM, 0, 0);
    assert_eq!(unsafe { uc_step(c.s, uc_rules::grants::TTL_TICKS as u32 + 3) }, UC_OK);
    let v = c.view(UC_SHIP_SEAT, ship_resource(h, 1), 0);
    assert_eq!((v.holder, v.epoch, v.movement), (0, 2, UC_WALKING), "expired");
    let t = latest(c.s).tick;
    c.destroy_at(X, g, t + 1);
    step(c.s);
    assert_eq!(c.retire(X, g), UC_OK);
    assert_eq!(with_rules(token, |r| r.incarnation_counts()).unwrap(), Default::default());
    assert_eq!(c.close(), (UC_OK, UC_OK));
    assert_eq!(uc_registrar_destroy(token), UC_OK);
}

/// §9 "Strict attachment": UC_SEAT, UC_LIFT and UC_POSE refused at admission; the shared kinds unchanged; the switch
/// with a legacy seat held (released at the strict attach, the pose walking, the first strict claim granted at once).
#[test]
fn a_strict_attach_switches_the_actor_and_refuses_the_legacy_kinds() {
    let token = registrar();
    let spec = UcSeatSpec { seat: 17, ship: X, pilot: 1, ..Default::default() };
    assert_eq!(unsafe { uc_registrar_seats(token, &spec, 1) }, UC_OK);
    let mut legacy = Client::legacy(token, 1);
    legacy.create_ship(X);
    legacy.grant(UC_SEAT, 17, UC_CLAIM, 0, 0);
    legacy.grant(UC_LIFT, 5, UC_CLAIM, 0, 0);
    legacy.grant(UC_PAD, 6, UC_CLAIM, 0, 0);
    step(legacy.s);
    step(legacy.s);
    assert_eq!(pilot_of(legacy.s, X), 1);
    let seated = legacy.view(UC_SEAT, 17, 0);
    assert_eq!((seated.holder, seated.movement), (1, UC_SEATED));
    // The legacy session closes (its leases stay fenced, N5a), then the same actor attaches strict.
    assert_eq!(legacy.close(), (UC_OK, UC_OK));
    let mut c = Client::strict(token, 1);
    let v = c.view(UC_SEAT, 17, 0);
    assert_eq!((v.holder, v.movement, v.seat, v.pose_epoch), (0, UC_WALKING, 0, seated.pose_epoch + 1), "the switch");
    assert_eq!(with_rules(token, |g| g.lease(Resource::FlightControl(X)).holder).unwrap(), 0);
    assert_eq!(with_rules(token, |g| g.lease(Resource::Lift(5)).holder).unwrap(), 0);
    assert_eq!(with_rules(token, |g| g.lease(Resource::Pad(6)).holder).unwrap(), 1, "other legacy leases stay");
    // Legacy kinds refused at admission; shared kinds unchanged.
    assert_eq!(c.grant(UC_SEAT, 17, UC_CLAIM, 2, 0).0, 100 + UC_INVALID);
    assert_eq!(c.grant(UC_LIFT, 5, UC_CLAIM, 2, 0).0, 100 + UC_INVALID);
    assert_eq!(c.grant(UC_POSE, 1, UC_USE, v.pose_epoch, 5).0, 100 + UC_INVALID);
    let (door_code, door_claim) = c.grant(UC_DOOR, 9, UC_SET, 0, 1);
    let (garage_code, _) = c.grant(UC_GARAGE, 3, UC_CLAIM, 0, 0);
    assert_eq!((door_code, garage_code), (UC_ACCEPTED, UC_ACCEPTED));
    // The first strict claim is granted at once.
    let g = c.create_ship(X);
    let h = c.register(X, g, &[seat(1, true)]).unwrap();
    let (_, claim) = c.grant(UC_SHIP_SEAT, ship_resource(h, 1), UC_CLAIM, 0, 0);
    step(c.s);
    assert_eq!(c.view(UC_SHIP_SEAT, ship_resource(h, 1), claim).terminal, UC_GRANTED);
    assert_eq!(c.view(UC_DOOR, 9, door_claim).terminal, UC_GRANTED);
    assert_eq!(c.close(), (UC_OK, UC_OK));
    assert_eq!(uc_registrar_destroy(token), UC_OK);
}

/// §9 "Detach of a strict attachment with seats held and a pad held: seats released, the pad kept fenced; a poisoned
/// registrar → uc_stop returns UC_POISONED".
#[test]
fn detach_retires_a_strict_attachments_handles_and_a_poisoned_registrar_fails_the_stop() {
    let token = registrar();
    let mut c = Client::strict(token, 2);
    let g = c.create_ship(X);
    let h = c.register(X, g, &[seat(1, true), seat(2, false)]).unwrap();
    c.grant(UC_SHIP_SEAT, ship_resource(h, 1), UC_CLAIM, 0, 0);
    c.grant(UC_PAD, 6, UC_CLAIM, 0, 0);
    step(c.s);
    assert_eq!(with_rules(token, |r| r.pose(2).seat).unwrap(), ship_resource(h, 1));
    assert_eq!(c.close(), (UC_OK, UC_OK));
    let (pose, pad, counts) = with_rules(token, |r| (r.pose(2), r.lease(Resource::Pad(6)), r.incarnation_counts())).unwrap();
    assert_eq!((pose.seat, pose.mode()), (0, uc_rules::grants::Movement::Walking));
    assert_eq!(pad.holder, 2, "the pad stays fenced");
    assert_eq!(counts, Default::default(), "nothing of the handle remains");
    // A poisoned registrar: the stop reports it.
    let c = Client::strict(token, 2);
    crate::fixtures::poison(token).unwrap();
    assert_eq!(c.close(), (UC_POISONED, UC_POISONED), "the stop and the destroy's detach both report it (review r5 #5)");
}

/// Review r5 #5: a client panics inside the registrar while another client's close waits for the registrar's lock. The
/// close answers from the lock it acquires: the stop reports UC_POISONED and the destroy's detach (whose cleanup cannot be
/// trusted) reports it too; neither runs cleanup on the poisoned state.
#[test]
fn a_panic_while_a_close_waits_for_the_registrar_poisons_the_stop_and_the_destroy() {
    struct Handle(*mut UcSession);
    unsafe impl Send for Handle {}
    let token = registrar();
    let c = Client::strict(token, 3);
    let held = crate::fixtures::hold_then_poison(token).unwrap();
    let h = Handle(c.s);
    let closing = std::thread::spawn(move || {
        let h = h;
        let stop = unsafe { uc_stop(h.0) };
        (stop, unsafe { uc_destroy(h.0) })
    });
    std::thread::sleep(std::time::Duration::from_millis(200)); // the close is waiting for the lock
    drop(held); // the holder panics: the lock is poisoned under the waiting close
    assert_eq!(closing.join().unwrap(), (UC_POISONED, UC_POISONED));
}

/// §9 "admitted_counts": commands counted at admission (UC_LATE and UC_FULL refusals not counted, nor duplicates);
/// grants as first admissions only (an exact retry not counted), per attachment, across both modes; 0 unbound.
#[test]
fn admitted_counts_are_first_admissions_per_session_and_attachment() {
    let counts = |s| {
        let (mut c, mut g) = (0, 0);
        assert_eq!(unsafe { uc_admitted_counts(s, &mut c, &mut g) }, UC_OK);
        (c, g)
    };
    // Unbound.
    let mut s = ptr::null_mut();
    assert_eq!(unsafe { uc_create(&UcConfig::toy(), &mut s) }, UC_OK);
    let mut free = Client { s, actor: 0, seq: 0, grant_id: 0 };
    assert_eq!(free.submit(UC_THRUST, 7, 0, [0; 12], 1), UC_ACCEPTED);
    assert_eq!(free.submit(UC_THRUST, 7, 0, [0; 12], 1), UC_ACCEPTED, "two thrusts on one lane, one tick");
    step(free.s);
    assert_eq!(free.submit(UC_THRUST, 7, 0, [0; 12], 1), UC_LATE);
    assert_eq!(counts(free.s), (2, 0));
    for lane in 100..100 + u64::from(UC_QUEUE_CAPACITY) {
        assert_eq!(free.submit(UC_THRUST, lane, 0, [0; 12], 50), UC_ACCEPTED);
    }
    assert_eq!(free.submit(UC_THRUST, 99, 0, [0; 12], 50), UC_FULL);
    assert_eq!(counts(free.s), (2 + u64::from(UC_QUEUE_CAPACITY), 0));
    free.close();
    // Bound, both modes, one registrar.
    let token = registrar();
    let mut legacy = Client::legacy(token, 1);
    let mut strict = Client::strict(token, 2);
    let (_, id) = legacy.grant(UC_PAD, 6, UC_CLAIM, 0, 0);
    assert_eq!(legacy.grant_with(id, UC_PAD, 6, UC_CLAIM, 0, 0), UC_ACCEPTED, "an exact retry");
    strict.grant(UC_DOOR, 9, UC_SET, 0, 1);
    strict.grant(UC_DOOR, 9, UC_SET, 1, 0);
    assert_eq!(counts(legacy.s), (0, 1));
    assert_eq!(counts(strict.s), (0, 2));
    assert_eq!(legacy.close(), (UC_OK, UC_OK));
    assert_eq!(strict.close(), (UC_OK, UC_OK));
    // A new attachment of the same actor starts from zero.
    let strict = Client::strict(token, 2);
    assert_eq!(counts(strict.s), (0, 0));
    assert_eq!(strict.close(), (UC_OK, UC_OK));
    assert_eq!(uc_registrar_destroy(token), UC_OK);
}

/// §9 "Ordered toy commands": two UC_THRUST on one lane in one tick are both applied, the velocity their sum; the
/// test-seat commands apply in an unbound session and are refused UC_BAD_COMMAND by a bound one.
#[test]
fn ordered_toy_commands_are_never_coalesced() {
    let mut s = ptr::null_mut();
    assert_eq!(unsafe { uc_create(&UcConfig::toy(), &mut s) }, UC_OK);
    let mut c = Client { s, actor: 0, seq: 0, grant_id: 0 };
    let g = c.create_ship(X);
    let t = latest(c.s).tick;
    let mut w = [0u64; 12];
    w[0] = 1_000;
    assert_eq!(c.submit(UC_THRUST, X, g, w, t + 1), UC_ACCEPTED);
    assert_eq!(c.submit(UC_THRUST, X, g, w, t + 1), UC_ACCEPTED);
    let p = step(c.s);
    assert_eq!(p.receipts.iter().filter(|r| r.lane == X && r.code == UC_APPLIED).count(), 2);
    c.close();
    let token = registrar();
    let mut bound = Client::legacy(token, 1);
    let gb = bound.create_ship(X);
    let mut claim = [0u64; 12];
    claim[0] = X;
    claim[1] = gb;
    assert_eq!(bound.submit(UC_CLAIM, 1, 0, claim, 5), UC_BAD_COMMAND);
    assert_eq!(bound.close(), (UC_OK, UC_OK));
    assert_eq!(uc_registrar_destroy(token), UC_OK);
}

/// §7's common rules and §7.5 for registration and retirement: shapes UC_INVALID (257 rows, an index of 2²⁴, a
/// repeated row, a pilot door, a bad size or version or reserved field, a null array with a count), a dead or
/// above-u32::MAX generation, a second registration; a legacy-bound session UC_INVALID and an unbound one
/// UC_UNSUPPORTED; zero rows valid; 256 rows accepted; retire of an unknown or above-u32::MAX generation UC_OK; nothing
/// written on failure.
#[test]
fn registration_and_retirement_follow_the_common_rules() {
    let token = registrar();
    let mut c = Client::strict(token, 2);
    let g = c.create_ship(X);
    let many: Vec<UcShipResource> = (0..257).map(door).collect();
    let mut h = 77u64;
    let call = |rows: *const UcShipResource, n: u32, gen_: u64, out: *mut u64| unsafe {
        uc_registrar_register(c.s, X, gen_, rows, n, out)
    };
    assert_eq!(call(many.as_ptr(), 257, g, &mut h), UC_INVALID);
    assert_eq!(call(ptr::null(), 1, g, &mut h), UC_INVALID);
    assert_eq!(call(many.as_ptr(), 1, g, ptr::null_mut()), UC_INVALID);
    for bad in [
        UcShipResource { index: INDEX_LIMIT_FOR_TESTS, ..door(0) },
        UcShipResource { pilot: 1, ..door(0) },
        UcShipResource { pilot: 2, ..seat(1, false) },
        UcShipResource { size: 32, ..door(0) },
        UcShipResource { version: 2, ..door(0) },
        UcShipResource { reserved: 1, ..door(0) },
        UcShipResource { kind: UC_SEAT, ..door(0) },
    ] {
        assert_eq!(call(&bad, 1, g, &mut h), UC_INVALID, "{bad:?}");
    }
    assert_eq!(call([door(3), door(3)].as_ptr(), 2, g, &mut h), UC_INVALID, "a repeated row");
    assert_eq!(call(ptr::null(), 0, g + 1, &mut h), UC_INVALID, "a dead generation");
    assert_eq!(call(ptr::null(), 0, u64::from(u32::MAX) + 1 + g, &mut h), UC_INVALID, "above u32::MAX");
    assert_eq!(h, 77, "nothing written on failure");
    assert_eq!(call(many.as_ptr(), 256, g, &mut h), UC_OK, "256 rows");
    assert_eq!(call(ptr::null(), 0, g, &mut h), UC_INVALID, "one registration per incarnation");
    assert_eq!(c.retire(X, u64::from(u32::MAX) + 1), UC_OK, "no handle: a no-op");
    assert_eq!(c.retire(X + 1, 1), UC_OK);
    // Zero rows, on another ship.
    let g7 = c.create_ship(7);
    assert!(c.register(7, g7, &[]).is_ok());
    assert_eq!(with_rules(token, |r| r.incarnation_counts().rows).unwrap(), 256);
    // A legacy-bound session and an unbound one.
    let mut legacy = Client::legacy(token, 1);
    let gl = legacy.create_ship(X);
    assert_eq!(legacy.register(X, gl, &[]), Err(UC_INVALID));
    let mut s = ptr::null_mut();
    assert_eq!(unsafe { uc_create(&UcConfig::toy(), &mut s) }, UC_OK);
    let mut free = Client { s, actor: 0, seq: 0, grant_id: 0 };
    let gf = free.create_ship(X);
    assert_eq!(free.register(X, gf, &[]), Err(UC_UNSUPPORTED));
    assert_eq!(free.retire(X, gf), UC_UNSUPPORTED);
    free.close();
    assert_eq!(legacy.close(), (UC_OK, UC_OK));
    assert_eq!(c.close(), (UC_OK, UC_OK));
    assert_eq!(uc_registrar_destroy(token), UC_OK);
}
const INDEX_LIMIT_FOR_TESTS: u32 = uc_rules::grants::INDEX_LIMIT;

/// §7.5: the new game against a table without F9's slots, and an old client's prefix, on the new library; the
/// capabilities advertised (UC_CAP_LOG not) and the slot offsets.
#[test]
fn negotiation_advertises_f9s_two_bits_and_an_old_prefix_has_no_f9_slot() {
    unsafe {
        let mut api = std::mem::MaybeUninit::<UcApi>::zeroed();
        assert_eq!(uc_get_api(UC_ABI_VERSION, size_of::<UcApi>() as u32, api.as_mut_ptr()), UC_OK);
        let api = api.assume_init();
        assert_eq!(api.size as usize, size_of::<UcApi>());
        assert_eq!(api.capabilities & (UC_CAP_INCARNATION | UC_CAP_CONTENT), UC_CAP_INCARNATION | UC_CAP_CONTENT);
        assert_eq!(api.capabilities & (UC_CAP_LOG | UC_CAP_WALK_GRANTS), 0);
        // An old client's table ends at lane_receipt: the size reported covers no F9 slot.
        let old = std::mem::offset_of!(UcApi, create_strict_with_pack) as u32;
        let mut prefix = std::mem::MaybeUninit::<UcApi>::zeroed();
        assert_eq!(uc_get_api(UC_ABI_VERSION, old, prefix.as_mut_ptr()), UC_OK);
        assert_eq!(prefix.assume_init_ref().size, old);
    }
}

/// §7.5 "An old-prefix client beside a strict one", live: client A opens the bound bundle through uc_create_with_pack
/// and claims its legacy pilot seat (granted, FlightControl taken, UC_POSE accepted); client B opens the same bundle
/// through uc_create_strict_with_pack: A's seat, pose and flight control unchanged, A never refused a legacy kind, B's
/// legacy kinds refused. uc_create_strict_with_pack with registrar or actor zero, or offline, is UC_INVALID, handle null.
#[test]
fn an_old_prefix_client_keeps_its_legacy_seat_beside_a_strict_client() {
    unsafe {
        let pack = toy::encoded();
        let mut token = 0;
        let spec = UcSeatSpec { seat: 17, ship: X, pilot: 1, ..Default::default() };
        assert_eq!(uc_registrar_create(1, &spec, 1, &mut token), UC_OK);
        let live = UcConfig { mode: UC_LIVE, registrar: token, ..UcConfig::toy() };
        for bad in [
            UcConfig { actor: 0, ..live },
            UcConfig { registrar: 0, actor: 2, ..live },
            UcConfig { mode: UC_OFFLINE, actor: 2, ..live },
        ] {
            let mut out = ptr::dangling_mut::<UcSession>();
            assert_eq!(uc_create_strict_with_pack(&bad, pack.as_ptr(), pack.len() as u32, &mut out), UC_INVALID);
            assert!(out.is_null());
        }
        let mut a = ptr::null_mut();
        assert_eq!(uc_create_with_pack(&UcConfig { actor: 1, ..live }, pack.as_ptr(), pack.len() as u32, &mut a), UC_OK);
        let a = Client { s: a, actor: 1, seq: 0, grant_id: 0 };
        let claim = unbusy(&a, 1, UC_SEAT, 17, UC_CLAIM, 0, 0);
        assert_eq!(claim, UC_ACCEPTED);
        let deadline = std::time::Instant::now() + std::time::Duration::from_secs(5);
        while a.view(UC_SEAT, 17, 1).terminal == 0 {
            assert!(std::time::Instant::now() < deadline, "the claim is decided");
            std::thread::sleep(std::time::Duration::from_millis(5));
        }
        let held = a.view(UC_SEAT, 17, 1);
        assert_eq!((held.terminal, held.holder, held.flight_ship), (UC_GRANTED, 1, X));
        let mut b = ptr::null_mut();
        assert_eq!(uc_create_strict_with_pack(&UcConfig { actor: 2, ..live }, pack.as_ptr(), pack.len() as u32, &mut b), UC_OK);
        let b = Client { s: b, actor: 2, seq: 0, grant_id: 0 };
        let after = a.view(UC_SEAT, 17, 0);
        assert_eq!((after.holder, after.epoch, after.seat, after.pose_epoch), (1, held.epoch, 17, held.pose_epoch));
        assert_eq!(with_rules_live(token, X), 1, "A's flight control is unchanged by B's attach");
        assert_eq!(unbusy(&a, 2, UC_POSE, 1, UC_USE, after.pose_epoch, 3), UC_ACCEPTED, "A's legacy kinds stay admitted");
        assert_eq!(unbusy(&b, 1, UC_SEAT, 17, UC_CLAIM, 1, 0), 100 + UC_INVALID);
        assert_eq!(unbusy(&b, 2, UC_POSE, 2, UC_USE, 1, 3), 100 + UC_INVALID);
        assert_eq!(a.close(), (UC_OK, UC_OK));
        assert_eq!(b.close(), (UC_OK, UC_OK));
        assert_eq!(uc_registrar_destroy(token), UC_OK);
    }
}
/// A grant submission, asked again while the registrar's nonblocking lock is held (UC_BUSY: a client's scheduler is
/// inside it; live clients race their schedulers).
fn unbusy(c: &Client, id: u64, kind: u32, resource: u64, op: u32, epoch: u64, value: i64) -> u32 {
    let deadline = std::time::Instant::now() + std::time::Duration::from_secs(5);
    loop {
        let code = c.grant_with(id, kind, resource, op, epoch, value);
        if code != 100 + UC_BUSY || std::time::Instant::now() >= deadline {
            return code;
        }
        std::thread::yield_now();
    }
}
fn with_rules_live(token: u64, ship: u64) -> u64 {
    with_rules(token, |g| g.lease(Resource::FlightControl(ship)).holder).unwrap()
}

// --- Content queries (§7.2) -------------------------------------------------------------------------------------

fn pose(id: &str, kind: uc_pack::PoseKind) -> uc_pack::Pose {
    uc_pack::Pose {
        id: id.into(),
        kind,
        initial: uc_pack::Transform { origin: [0; 3], axes: [[1_000_000, 0, 0], [0, 1_000_000, 0], [0, 0, 1_000_000]] },
        motion: None,
        dimensions_mm: None,
    }
}

/// A bundle of the toy's sections plus `ships` (id, poses), with their flight and quantum sections, and `extra`.
fn bundle_with(ships: &[(&str, Vec<uc_pack::Pose>)], extra: Vec<uc_pack::Bundle>) -> Vec<u8> {
    use uc_pack::{Body, Bundle};
    let base = toy::bundle();
    let vehicle = base.sections.iter().find(|s| s.id == "vehicle" && s.body.kind() == uc_pack::Kind::Vehicle).unwrap();
    let mut parts = vec![base.clone()];
    for (id, poses) in ships {
        let Body::Vehicle(mut pack) = vehicle.body.clone() else { unreachable!() };
        pack.poses = poses.clone();
        let companions = base.sections.iter().filter(|s| s.id == "vehicle" && s.body.kind() != uc_pack::Kind::Vehicle);
        let mut b = Bundle::single(*id, Body::Vehicle(pack));
        for c in companions {
            b = Bundle::merge([b, Bundle::single(*id, c.body.clone())]).unwrap();
        }
        parts.push(b);
    }
    parts.extend(extra);
    // WP-F7 PR 1: every ship carries its landing section (and every section its interior).
    uc_rules::landing::with_inert_sections(Bundle::merge(parts).unwrap()).encode().unwrap()
}

fn open_pack(bytes: &[u8]) -> *mut UcSession {
    let digest = uc_pack::Bundle::decode(bytes).unwrap().1;
    let cfg = UcConfig { pack_digest: *digest.as_bytes(), ..UcConfig::toy() };
    let mut s = ptr::null_mut();
    assert_eq!(unsafe { uc_create_with_pack(&cfg, bytes.as_ptr(), bytes.len() as u32, &mut s) }, UC_OK);
    s
}

fn count(s: *mut UcSession, kind: u32) -> u32 {
    let mut n = 0;
    assert_eq!(unsafe { uc_content_count(s, kind, &mut n) }, UC_OK);
    n
}
fn item(s: *mut UcSession, kind: u32, index: u32) -> UcContentItem {
    let mut it = UcContentItem::default();
    assert_eq!(unsafe { uc_content_item(s, kind, index, &mut it) }, UC_OK);
    it
}
fn id(s: *mut UcSession, kind: u32, index: u32) -> String {
    let mut required = 0;
    let sizing = unsafe { uc_content_id(s, kind, index, ptr::null_mut(), 0, &mut required) };
    assert_eq!(sizing, if required == 0 { UC_OK } else { UC_TOO_SMALL });
    let mut bytes = vec![0u8; required as usize];
    let mut again = 0;
    assert_eq!(unsafe { uc_content_id(s, kind, index, bytes.as_mut_ptr(), required, &mut again) }, UC_OK);
    assert_eq!(again, required);
    String::from_utf8(bytes).unwrap()
}

/// §9 "Content queries": two vehicles whose seat indices overlap (query indices distinct, `local` and owners
/// correct); a vehicle whose pose array is [Frame, Seat (pilot role), Pad, Seat] (seat items with local 1 and 3, flags
/// bits 1 and 31 zero); an id longer than 4 KiB through a sizing call; the vehicle, environment and frame rows.
#[test]
fn content_queries_number_seats_by_their_complete_pose_index() {
    use uc_pack::PoseKind::*;
    let long = format!("interior/{}/seat_bone", "x".repeat(5000));
    let bytes = bundle_with(
        &[
            ("alpha", vec![pose("alpha", Frame), pose("seat_a/pilot", Seat), pose("pad", Pad), pose("seat_a/rear", Seat)]),
            ("beta", vec![pose("beta", Frame), pose(&long, Seat)]),
        ],
        vec![],
    );
    let s = open_pack(&bytes);
    assert_eq!(count(s, UC_CONTENT_VEHICLE), 3);
    assert_eq!((id(s, UC_CONTENT_VEHICLE, 0), id(s, UC_CONTENT_VEHICLE, 1), id(s, UC_CONTENT_VEHICLE, 2)), ("vehicle".into(), "alpha".into(), "beta".into()));
    assert_eq!(count(s, UC_CONTENT_SEAT), 3);
    let seats: Vec<_> = (0..3).map(|i| item(s, UC_CONTENT_SEAT, i)).collect();
    assert_eq!(seats.iter().map(|it| (it.index, it.owner, it.local, it.flags)).collect::<Vec<_>>(), [(0, 1, 1, 0), (1, 1, 3, 0), (2, 2, 1, 0)]);
    assert_eq!(id(s, UC_CONTENT_SEAT, 1), "seat_a/rear");
    let big = id(s, UC_CONTENT_SEAT, 2);
    assert!(big.len() > 4096 && big == long);
    // The sizing call: UC_TOO_SMALL writes only *required; a short buffer is untouched.
    let mut guard = [0xAAu8; 16];
    let mut required = 0;
    assert_eq!(unsafe { uc_content_id(s, UC_CONTENT_SEAT, 2, guard.as_mut_ptr(), 16, &mut required) }, UC_TOO_SMALL);
    assert_eq!((required as usize, guard), (long.len(), [0xAA; 16]));
    // The toy's environment is bound by content frame 1; the frame's parent is the root; no pads yet.
    assert_eq!(count(s, UC_CONTENT_ENVIRONMENT), 1);
    assert_eq!((item(s, UC_CONTENT_ENVIRONMENT, 0).frame, id(s, UC_CONTENT_ENVIRONMENT, 0)), (1, "platform".into()));
    let f = item(s, UC_CONTENT_FRAME, 0);
    assert_eq!((f.frame, f.owner, f.flags, f.orientation), (1, 0, 0, [0, 0, 0, 1 << 30]));
    let mut n = 77;
    assert_eq!(unsafe { uc_content_count(s, UC_CONTENT_PAD, &mut n) }, UC_UNSUPPORTED);
    assert_eq!(unsafe { uc_content_count(s, 8, &mut n) }, UC_INVALID);
    assert_eq!(n, 77);
    unsafe {
        uc_stop(s);
        uc_destroy(s);
    }
}

/// §9 "Content, an unbound environment": a world bundle with an extra environment section no frame references counts
/// it, with frame 0, and its ordinal and id are its section's; the world's bodies, destinations and frames are copied.
#[test]
fn an_environment_no_frame_binds_is_a_row_with_frame_zero() {
    use uc_pack::Bundle;
    let world = uc_pack::Bundle::decode(toy::world_encoded()).unwrap().0;
    let spare = world.sections.iter().find(|s| s.id == "platform" && s.body.kind() == uc_pack::Kind::Environment).unwrap();
    let mut sections = world.sections.clone();
    sections.retain(|s| s.body.kind() != uc_pack::Kind::Interior);
    let bundle = Bundle::merge([Bundle { sections }, Bundle::single("spare", spare.body.clone())]).unwrap();
    let bytes = uc_rules::interior::with_inert_interiors(bundle).encode().unwrap();
    let s = open_pack(&bytes);
    let n = count(s, UC_CONTENT_ENVIRONMENT);
    let spare_index = (0..n).find(|&i| id(s, UC_CONTENT_ENVIRONMENT, i) == "spare").expect("the spare environment");
    assert_eq!(item(s, UC_CONTENT_ENVIRONMENT, spare_index).frame, 0);
    let content = uc_rules::Content::new(
        uc_pack::Bundle::decode(&bytes).unwrap().0,
        *uc_pack::Bundle::decode(&bytes).unwrap().1.as_bytes(),
        &uc_rules::Requirements::rules(),
    )
    .unwrap();
    assert_eq!(content.environment_id(spare_index), Some("spare"));
    // Bodies, destinations and frames against uc_rules::Content.
    let bodies: Vec<_> = content.frames().iter().filter(|f| f.body.is_some()).collect();
    assert_eq!(count(s, UC_CONTENT_BODY) as usize, bodies.len());
    for (i, f) in bodies.iter().enumerate() {
        let it = item(s, UC_CONTENT_BODY, i as u32);
        let b = f.body.unwrap();
        assert_eq!((it.frame, it.value_mm), (f.id, [b.terrain_radius_um.div_euclid(1000), b.atmosphere_height_um.div_euclid(1000)]));
    }
    assert_eq!(count(s, UC_CONTENT_DESTINATION) as usize, content.destinations().len());
    for (i, d) in content.destinations().iter().enumerate() {
        let it = item(s, UC_CONTENT_DESTINATION, i as u32);
        assert_eq!((it.frame, it.flags & 1 == 1), (d.frame, d.on_parent_surface));
        assert_eq!(id(s, UC_CONTENT_DESTINATION, i as u32), d.record_guid);
    }
    assert_eq!(count(s, UC_CONTENT_FRAME) as usize, content.frames().len());
    for (i, f) in content.frames().iter().enumerate() {
        let it = item(s, UC_CONTENT_FRAME, i as u32);
        assert_eq!((it.frame, it.owner), (f.id, f.parent));
        assert_eq!(it.translation.map(UcI128::get), f.translation());
        assert_eq!(it.flags & UC_CONTENT_SPINS != 0, f.body.is_some_and(|b| b.period_ms != 0));
        if f.body.is_none_or(|b| b.period_ms == 0) {
            assert_eq!(it.orientation, f.orientation.0);
        }
    }
    unsafe {
        uc_stop(s);
        uc_destroy(s);
    }
}

/// Holistic review F9-1: a session's attach waits for a registrar another client holds (a step inside it) instead of
/// refusing the open with UC_BUSY.
#[test]
fn an_open_waits_for_a_held_registrar() {
    let token = registrar();
    let held = crate::registrar::hold(token).unwrap();
    let release = std::thread::spawn(move || {
        std::thread::sleep(std::time::Duration::from_millis(100));
        drop(held);
    });
    let cfg = UcConfig { registrar: token, actor: 1, ..UcConfig::toy() };
    let mut s = ptr::null_mut();
    assert_eq!(unsafe { uc_create(&cfg, &mut s) }, UC_OK);
    release.join().unwrap();
    unsafe {
        uc_stop(s);
        uc_destroy(s);
    }
}

/// Holistic review F9-7: a refused attach latches nothing; the registrar's clock mode stays free for the next client.
#[test]
fn a_refused_attach_leaves_the_clock_mode_unlatched() {
    let token = registrar();
    // The rules refuse actor 5's attach (attached there already, as only a fixture can arrange): a refused first
    // attach in live mode, then an offline client is admitted.
    with_rules(token, |g| g.attach(5, false)).unwrap().unwrap();
    let mut s = ptr::null_mut();
    let refused = UcConfig { registrar: token, actor: 5, mode: UC_LIVE, ..UcConfig::toy() };
    assert_ne!(unsafe { uc_create(&refused, &mut s) }, UC_OK);
    assert!(s.is_null());
    let offline = UcConfig { registrar: token, actor: 2, mode: UC_OFFLINE, ..UcConfig::toy() };
    assert_eq!(unsafe { uc_create(&offline, &mut s) }, UC_OK);
    unsafe {
        uc_stop(s);
        uc_destroy(s);
    }
}

/// Holistic review F9-8: the u64 outputs of `uc_admitted_counts` and `uc_registrar_register` are checked for alignment
/// (UC_INVALID, nothing written), as the record outputs are.
#[test]
fn misaligned_u64_outputs_are_refused() {
    let cfg = UcConfig::toy();
    let mut s = ptr::null_mut();
    assert_eq!(unsafe { uc_create(&cfg, &mut s) }, UC_OK);
    let mut words = [0u64; 3];
    let base = words.as_mut_ptr().cast::<u8>();
    let odd = unsafe { base.add(1) }.cast::<u64>();
    let ok = unsafe { base.add(16) }.cast::<u64>();
    assert_eq!(unsafe { uc_admitted_counts(s, odd, ok) }, UC_INVALID);
    assert_eq!(unsafe { uc_admitted_counts(s, ok, odd) }, UC_INVALID);
    assert_eq!(unsafe { uc_registrar_register(s, X, 1, ptr::null(), 0, odd) }, UC_INVALID);
    assert_eq!(words, [0; 3]);
    assert_eq!(unsafe { uc_admitted_counts(s, words.as_mut_ptr(), ok) }, UC_OK);
    unsafe {
        uc_stop(s);
        uc_destroy(s);
    }
}

/// Holistic review F9-2: the content is immutable, so its queries never compete with a step. With the host lock held
/// (a step in progress), every content query still answers `UC_OK` with the same values.
#[test]
fn content_queries_answer_while_a_step_holds_the_host() {
    use uc_pack::PoseKind::*;
    let bytes = bundle_with(&[("alpha", vec![pose("alpha", Frame), pose("seat_a/pilot", Seat)])], vec![]);
    let s = open_pack(&bytes);
    let before = (count(s, UC_CONTENT_SEAT), item(s, UC_CONTENT_SEAT, 0), id(s, UC_CONTENT_SEAT, 0), item(s, UC_CONTENT_FRAME, 0));
    {
        let _step = unsafe { (&(*s).shared).host.lock().unwrap() };
        assert_eq!(
            (count(s, UC_CONTENT_SEAT), item(s, UC_CONTENT_SEAT, 0), id(s, UC_CONTENT_SEAT, 0), item(s, UC_CONTENT_FRAME, 0)),
            before
        );
    }
    unsafe {
        uc_stop(s);
        uc_destroy(s);
    }
}

/// §7.5: an oversized UcContentItem (the prefix written, the tail zeroed, size set), an undersized one (UC_INVALID),
/// out of range (UC_INVALID), guard bytes around the output on every outcome, and null outputs.
#[test]
fn content_items_follow_the_output_prefix_rule() {
    let s = open_pack(toy::encoded());
    #[repr(C, align(8))]
    struct Big([u8; 160]);
    let mut big = Big([0xCD; 160]);
    unsafe { big.0.as_mut_ptr().cast::<u32>().write(152) };
    unsafe { big.0.as_mut_ptr().add(4).cast::<u32>().write(UC_ABI_VERSION) };
    assert_eq!(unsafe { uc_content_item(s, UC_CONTENT_FRAME, 0, big.0.as_mut_ptr().cast()) }, UC_OK);
    assert_eq!(unsafe { big.0.as_ptr().cast::<u32>().read() }, UC_CONTENT_ITEM_SIZE_V3_0);
    assert!(big.0[120..152].iter().all(|&b| b == 0), "the tail zeroed");
    assert!(big.0[152..].iter().all(|&b| b == 0xCD), "nothing beyond the caller's size");
    let mut small = Big([0xCD; 160]);
    unsafe { small.0.as_mut_ptr().cast::<u32>().write(112) };
    assert_eq!(unsafe { uc_content_item(s, UC_CONTENT_FRAME, 0, small.0.as_mut_ptr().cast()) }, UC_INVALID);
    assert!(small.0[4..].iter().all(|&b| b == 0xCD), "nothing written");
    let mut it = UcContentItem { local: 77, ..Default::default() };
    assert_eq!(unsafe { uc_content_item(s, UC_CONTENT_FRAME, 9, &mut it) }, UC_INVALID);
    assert_eq!(unsafe { uc_content_item(s, UC_CONTENT_FRAME, 0, ptr::null_mut()) }, UC_INVALID);
    assert_eq!(it.local, 77);
    assert_eq!(unsafe { uc_content_count(s, UC_CONTENT_FRAME, ptr::null_mut()) }, UC_INVALID);
    let mut required = 77;
    assert_eq!(unsafe { uc_content_id(s, UC_CONTENT_FRAME, 9, ptr::null_mut(), 0, &mut required) }, UC_INVALID);
    assert_eq!(unsafe { uc_content_id(s, UC_CONTENT_FRAME, 0, ptr::null_mut(), 4, &mut required) }, UC_INVALID);
    assert_eq!(required, 77);
    let (mut c, mut g) = (77u64, 77u64);
    assert_eq!(unsafe { uc_admitted_counts(s, &mut c, ptr::null_mut()) }, UC_INVALID);
    assert_eq!(c, 77, "both or neither");
    assert_eq!(unsafe { uc_admitted_counts(s, &mut c, &mut g) }, UC_OK);
    assert_eq!((c, g), (0, 0));
    unsafe {
        uc_stop(s);
        uc_destroy(s);
    }
}

/// §9 "F9-owned memory", the churn: 216,000 ticks; two strict attachments each creating, registering, using and
/// retiring an incarnation every 300 ticks, every third with its seat left held; delayed old-handle operations after
/// each (denied); one attachment detached and re-attached every 36,000 ticks. At every tick F9's structures hold only
/// the live handles, are back at their baseline after every retirement and detach, and stay within the derived bytes
/// (§4.7). The whole registrar's request records are reported, not gated (WP-F8 B4 bounds them).
#[test]
fn churn_of_two_strict_attachments_keeps_only_live_handles() {
    const TICKS: u64 = 216_000;
    let token = registrar();
    struct Lane {
        c: Client,
        ship: u64,
        phase: u64,
        live: Option<(u64, u64)>, // (generation, handle) registered, not yet retired
        seat_epoch: u64,
        delayed: Vec<(u32, u64, u64)>,
        cycles: u64,
    }
    let open = |actor| Client::strict(token, actor);
    let mut lanes = [
        Lane { c: open(2), ship: 40, phase: 0, live: None, seat_epoch: 0, delayed: vec![], cycles: 0 },
        Lane { c: open(3), ship: 41, phase: 150, live: None, seat_epoch: 0, delayed: vec![], cycles: 0 },
    ];
    let mut max_bound = 0;
    let mut retirements = 0;
    for t in 1..=TICKS {
        for (i, l) in lanes.iter_mut().enumerate() {
            let at = (t + 300 - l.phase) % 300;
            match at {
                1 => {
                    let tick = latest(l.c.s).tick;
                    assert_eq!(l.c.submit(UC_CREATE, l.ship, 0, create_words(UC_KIND_SHIP, 0, 0, [0; 3], [0; 3]), tick + 1), UC_ACCEPTED);
                }
                3 if l.live.is_none() => {
                    let g = latest(l.c.s).entities.iter().find(|e| e.entity == l.ship).expect("created").generation;
                    let h = l.c.register(l.ship, g, &[seat(1, true), door(0)]).unwrap();
                    l.live = Some((g, h));
                    l.c.grant(UC_SHIP_SEAT, ship_resource(h, 1), UC_CLAIM, 0, 0);
                    l.c.grant(UC_SHIP_DOOR, ship_resource(h, 0), UC_SET, 0, 1);
                    l.seat_epoch = 1;
                }
                100 if l.cycles % 3 != 2 && l.live.is_some() => {
                    let (_, h) = l.live.unwrap();
                    l.c.grant(UC_SHIP_SEAT, ship_resource(h, 1), UC_RELEASE, l.seat_epoch, 0);
                }
                200 if l.live.is_some() => {
                    let (g, _) = l.live.unwrap();
                    let tick = latest(l.c.s).tick;
                    l.c.destroy_at(l.ship, g, tick + 1);
                }
                202 if l.live.is_some() => {
                    assert_eq!(l.c.lane_receipt(l.ship).code, UC_APPLIED, "tick {t} lane {i}: the destroy");
                    let (g, h) = l.live.take().unwrap();
                    assert_eq!(l.c.retire(l.ship, g), UC_OK);
                    retirements += 1;
                    // Delayed operations of the retired incarnation: a seat claim and a door write.
                    l.delayed = vec![
                        (UC_SHIP_SEAT, ship_resource(h, 1), l.c.grant(UC_SHIP_SEAT, ship_resource(h, 1), UC_CLAIM, 0, 0).1),
                        (UC_SHIP_DOOR, ship_resource(h, 0), l.c.grant(UC_SHIP_DOOR, ship_resource(h, 0), UC_SET, 0, 0).1),
                    ];
                    l.cycles += 1;
                }
                205 => {
                    for (kind, resource, id) in std::mem::take(&mut l.delayed) {
                        let mut v = UcGrantView::default();
                        let code = unsafe { uc_grant_read(l.c.s, kind, resource, l.c.actor, id, &mut v) };
                        assert_eq!(code, UC_OK, "tick {t} lane {i} kind {kind} resource {resource:#x} id {id}");
                        assert_eq!(v.terminal, UC_DENIED, "tick {t} lane {i}: a retired handle's delayed operation");
                    }
                }
                _ => {}
            }
            assert_eq!(unsafe { uc_step(l.c.s, 1) }, UC_OK);
        }
        // Every 36,000 ticks the second attachment is detached and re-attached (its live handle retired by detach).
        if t % 36_000 == 0 {
            let l = &mut lanes[1];
            let closed = Client { s: ptr::null_mut(), actor: 3, seq: 0, grant_id: 0 };
            let old = std::mem::replace(&mut l.c, closed);
            // Request ids are the actor's for the registrar's lifetime (§2.1): the counter carries over.
            let ids = old.grant_id;
            assert_eq!(old.close(), (UC_OK, UC_OK));
            l.c = Client { grant_id: ids, ..Client::strict(token, 3) };
            l.live = None;
            l.delayed.clear();
            l.phase = (t + 1) % 300;
        }
        let expected = lanes.iter().filter(|l| l.live.is_some()).count();
        let (counts, bound) = with_rules(token, |g| (g.incarnation_counts(), g.incarnation_bytes_bound())).unwrap();
        assert_eq!((counts.handles, counts.index, counts.rows), (expected, expected, 2 * expected), "tick {t}");
        assert!(counts.ship_leases <= 3 * expected, "tick {t}: at most the rows and ShipFlight per live handle");
        max_bound = max_bound.max(bound);
    }
    let two = uc_rules::grants::IncarnationCounts { handles: 2, index: 2, rows: 4, ship_leases: 6 };
    assert!(max_bound <= uc_rules::grants::Grants::bytes_bound_for(two), "derived bytes");
    assert!(retirements >= 2 * (TICKS / 300) - 4, "{retirements} retirements");
    println!("churn: {retirements} retirements, F9 bound at most {max_bound} B with two live handles");
    for l in lanes {
        assert_eq!(l.c.close(), (UC_OK, UC_OK));
    }
    assert_eq!(with_rules(token, |g| g.incarnation_counts()).unwrap(), Default::default(), "back at the baseline");
    assert_eq!(uc_registrar_destroy(token), UC_OK);
}
