//! Consumer-side contract tests exercise only the exported C ABI (v3, WP-F1; v3.2, WP-F4).
use std::{ptr, thread, time::Duration};
use ucsim::*;

struct Session(*mut UcSession);

/// One publication read into growable arrays.
#[derive(Clone, Debug, Default)]
struct Read {
    rc: u32,
    header: UcPublication,
    frames: Vec<UcFrame>,
    entities: Vec<UcEntityView>,
    receipts: Vec<UcReceipt>,
    events: Vec<UcEvent>,
    tombstones: Vec<UcTombstone>,
    motions: Vec<UcMotion>,
    actuations: Vec<UcActuation>,
    quantums: Vec<UcQuantum>,
}

impl Session {
    fn new(mode: u32) -> Self {
        let mut s = ptr::null_mut();
        let mut config = UcConfig::toy();
        config.mode = mode;
        assert_eq!(unsafe { uc_create(&config, &mut s) }, UC_OK);
        Self(s)
    }
    fn submit(&self, cmds: &[UcCommand]) -> Vec<UcAdmission> {
        let mut a = vec![UcAdmission::default(); cmds.len()];
        assert_eq!(
            unsafe { uc_submit(self.0, cmds.as_ptr(), cmds.len() as u32, a.as_mut_ptr()) },
            UC_OK
        );
        a
    }
    fn step(&self, n: u32) {
        assert_eq!(unsafe { uc_step(self.0, n) }, UC_OK);
    }
    /// Probe sizes, then read; the v3.2 layout with tombstones, motions and actuations.
    fn read(&self, cursor: UcCursor) -> Read {
        let mut h = UcPublication::default();
        let probe = UcBuffers::empty();
        let rc = unsafe { uc_read(self.0, &cursor, &probe, &mut h) };
        let mut r = Read {
            frames: vec![UcFrame::default(); h.frame_count as usize],
            entities: vec![UcEntityView::default(); h.entity_count as usize],
            receipts: vec![UcReceipt::default(); h.receipt_count as usize],
            events: vec![UcEvent::default(); h.event_count as usize],
            tombstones: vec![UcTombstone::default(); h.tombstone_count as usize],
            motions: vec![UcMotion::default(); h.motion_count as usize],
            actuations: vec![UcActuation::default(); h.actuation_count as usize],
            quantums: vec![UcQuantum::default(); h.quantum_count as usize],
            ..Default::default()
        };
        if rc == UC_OK || rc == UC_RESYNC {
            // Nothing to copy: the probe was enough.
            r.rc = rc;
            r.header = h;
            return r;
        }
        assert_eq!(rc, UC_TOO_SMALL);
        let mut b = UcBuffers::empty();
        b.frames = r.frames.as_mut_ptr();
        b.frame_capacity = r.frames.len() as u32;
        b.entities = r.entities.as_mut_ptr();
        b.entity_capacity = r.entities.len() as u32;
        b.receipts = r.receipts.as_mut_ptr();
        b.receipt_capacity = r.receipts.len() as u32;
        b.events = r.events.as_mut_ptr();
        b.event_capacity = r.events.len() as u32;
        b.tombstones = r.tombstones.as_mut_ptr();
        b.tombstone_capacity = r.tombstones.len() as u32;
        b.motions = r.motions.as_mut_ptr();
        b.motion_capacity = r.motions.len() as u32;
        b.actuations = r.actuations.as_mut_ptr();
        b.actuation_capacity = r.actuations.len() as u32;
        b.quantums = r.quantums.as_mut_ptr();
        b.quantum_capacity = r.quantums.len() as u32;
        let mut h = UcPublication::default();
        r.rc = unsafe { uc_read(self.0, &cursor, &b, &mut h) };
        assert!(matches!(r.rc, UC_OK | UC_RESYNC), "{}", r.rc);
        r.header = h;
        r
    }
    fn checkpoint(&self) -> Vec<u8> {
        let mut len = 0;
        assert_eq!(
            unsafe { uc_checkpoint(self.0, ptr::null_mut(), 0, &mut len) },
            UC_TOO_SMALL
        );
        let mut bytes = vec![0; len as usize];
        assert_eq!(
            unsafe { uc_checkpoint(self.0, bytes.as_mut_ptr(), len, &mut len) },
            UC_OK
        );
        bytes
    }
    fn entity(&self, id: u64) -> UcEntityView {
        *self
            .read(UcCursor::default())
            .entities
            .iter()
            .find(|e| e.entity == id)
            .expect("live")
    }
}
impl Drop for Session {
    fn drop(&mut self) {
        assert_eq!(unsafe { uc_destroy(self.0) }, UC_OK);
    }
}

fn header(c: &mut UcCommand, seq: u64, tick: u64) {
    c.header.source_seq = seq;
    c.header.request_id = seq;
    c.header.target_tick = tick;
}
fn create(lane: u64, seq: u64, tick: u64, kind: u32, frame: u32, pos: [i64; 3], vel: [i64; 3]) -> UcCommand {
    let mut c = UcCommand::new(UC_CREATE, lane);
    header(&mut c, seq, tick);
    c.payload.raw = create_words(kind, frame, 0, pos, vel);
    c
}
/// A command fenced on the entity as published.
fn on(e: &UcEntityView, kind: u32, seq: u64, tick: u64) -> UcCommand {
    let mut c = UcCommand::new(kind, e.entity);
    header(&mut c, seq, tick);
    c.header.generation = e.generation;
    c.header.frame = e.frame;
    c.header.frame_epoch = e.membership_epoch;
    c
}
fn thrust(e: &UcEntityView, seq: u64, tick: u64, dv: [i64; 3]) -> UcCommand {
    let mut c = on(e, UC_THRUST, seq, tick);
    c.payload.thrust = UcThrust { delta_v_mm_s: dv };
    c
}
/// UC_PILOT on a ship incarnation (an unbound session accepts it from its caller).
fn pilot(ship: u64, generation: u64, seq: u64, tick: u64, actor: u64, epoch: u64) -> UcCommand {
    let mut c = UcCommand::new(UC_PILOT, ship);
    header(&mut c, seq, tick);
    c.header.generation = generation;
    c.payload.pilot = UcPilot {
        actor,
        flight_epoch: epoch,
    };
    c
}
/// UC_DEMAND on a ship incarnation.
fn demand(ship: u64, generation: u64, seq: u64, tick: u64, d: UcDemand) -> UcCommand {
    let mut c = UcCommand::new(UC_DEMAND, ship);
    header(&mut c, seq, tick);
    c.header.generation = generation;
    c.payload.demand = d;
    c
}
fn reframe(e: &UcEntityView, seq: u64, tick: u64, frame: u32) -> UcCommand {
    let mut c = on(e, UC_REFRAME, seq, tick);
    c.payload.reframe = UcReframe { frame, reserved: 0 };
    c
}
fn seat(e: &UcEntityView, kind: u32, seq: u64, tick: u64, ship: &UcEntityView) -> UcCommand {
    let mut c = on(e, kind, seq, tick);
    c.payload.seat = UcSeatTarget {
        ship: ship.entity,
        ship_generation: ship.generation,
    };
    c
}
fn codes(r: &[UcReceipt]) -> Vec<u32> {
    r.iter().map(|r| r.code).collect()
}

#[test]
fn bootstrap_negotiates_complete_slots_and_rejects_v2_and_incompatible_identity() {
    unsafe {
        let mut raw = std::mem::MaybeUninit::<UcApi>::uninit();
        let out = raw.as_mut_ptr();
        assert_eq!(uc_get_api(2, size_of::<UcApi>() as u32, out), UC_INCOMPATIBLE);
        assert_eq!(uc_get_api(UC_ABI_VERSION, 7, out), UC_TOO_SMALL);
        let prefix = std::mem::offset_of!(UcApi, create);
        let mut buffer = [0xfefefefefefefefeu64; 40];
        let short = buffer.as_mut_ptr().cast::<UcApi>();
        assert_eq!(uc_get_api(UC_ABI_VERSION, prefix as u32 + 3, short), UC_OK);
        assert_eq!(ptr::addr_of!((*short).size).read(), prefix as u32);
        assert_eq!(buffer[prefix / 8], 0xfefefefefefefefe);
        assert_eq!(uc_get_api(UC_ABI_VERSION, size_of::<UcApi>() as u32, out), UC_OK);
        let api = raw.assume_init();
        assert_eq!(api.version, 3);
        assert_eq!(
            api.capabilities & (UC_CAP_LIVE | UC_CAP_REGISTRY | UC_CAP_TOMBSTONES),
            UC_CAP_LIVE | UC_CAP_REGISTRY | UC_CAP_TOMBSTONES
        );
        let mut s = ptr::null_mut();
        let mut cfg = api.toy_config;
        cfg.rules_version ^= 1;
        assert_eq!((api.create)(&cfg, &mut s), UC_INCOMPATIBLE);
        assert!(s.is_null());
        cfg = api.toy_config;
        cfg.rules_digest[0] ^= 1;
        assert_eq!((api.create)(&cfg, &mut s), UC_INCOMPATIBLE);
        cfg = api.toy_config;
        cfg.pack_digest[0] ^= 1;
        assert_eq!((api.create)(&cfg, &mut s), UC_INCOMPATIBLE);
        cfg = api.toy_config;
        cfg.version = 2;
        assert_eq!((api.create)(&cfg, &mut s), UC_INVALID);
        assert!(s.is_null());
        assert_eq!((api.create)(&api.toy_config, &mut s), UC_OK);
        assert_eq!((api.connect)(s, ptr::null()), UC_UNSUPPORTED);
        let mut receipt = UcReceipt::default();
        assert_eq!((api.lane_receipt)(s, 1, &mut receipt), UC_NO_DATA);
        assert_eq!((api.destroy)(s), UC_OK);
    }
}

#[test]
fn a_body_boards_a_moving_ship_rides_it_and_leaves_exactly() {
    let s = Session::new(UC_OFFLINE);
    let baseline = s.read(UcCursor::default());
    // The root and the toy content frame 1 (WP-F4: it carries the platform environment).
    assert_eq!((baseline.frames.len(), baseline.entities.len()), (2, 0));
    // A ship moving at 90 mm/s along X (1.5 mm per tick), a body at rest beside it, both requested ids. The ship is
    // piloted and holds a precision demand of exactly its velocity (WP-F4: an unpiloted ship brakes to rest).
    let cruise = UcDemand {
        pilot: 7,
        flight_epoch: 1,
        linear: [90 * 60_000, 0, 0],
        mode: UC_MODE_PRECISION,
        hold_ticks: UC_HOLD_MAX,
        ..Default::default()
    };
    s.submit(&[
        create(10, 1, 1, UC_KIND_SHIP, 0, [1000, 0, 0], [90, 0, 0]),
        create(20, 1, 1, UC_KIND_BODY, 0, [1000, 500, 0], [0, 0, 0]),
        pilot(10, 1, 2, 1, 7, 1),
        demand(10, 1, 3, 1, cruise),
    ]);
    s.step(1);
    let r = s.read(UcCursor::default());
    assert_eq!(codes(&r.receipts), [UC_APPLIED; 4]);
    assert_eq!(
        r.receipts.iter().map(|r| (r.lane, r.result, r.generation)).collect::<Vec<_>>(),
        [(10, 10, 1), (20, 20, 1), (10, 0, 1), (10, 0, 1)]
    );
    // The v3.2 arrays: exact motion for both, the ship's actuation (holding: nothing applied) and its pilot.
    assert_eq!(r.motions.iter().map(|m| (m.entity, m.vel_v)).collect::<Vec<_>>(), [(10, [5_400_000, 0, 0]), (20, [0; 3])]);
    assert_eq!(r.motions[0].s_um3600, [1_800_000, 0, 0]);
    assert_eq!(r.actuations.len(), 1);
    let a = r.actuations[0];
    assert_eq!((a.entity, a.mode, a.pilot, a.applied), (10, UC_MODE_PRECISION, 7, [0; 6]));
    assert_eq!(a.demanded[0], (5_400_000i64 * 1_000_000 / (203_000 * 60_000)) as i32);
    let ship = r.entities[0];
    let body = r.entities[1];
    let ship_frame = r.frames.iter().find(|f| f.kind == UC_FRAME_SHIP).unwrap();
    assert_eq!((ship_frame.owner, ship_frame.parent), (10, 0));
    // The ship moved 1.5 mm in its first tick: 1001 mm and 30 sixtieths.
    assert_eq!((ship.pos_mm, ship.sub_mm), ([1001, 0, 0], [30, 0, 0]));
    // Board: the body's position becomes relative to the ship; its velocity relative to the moving frame.
    s.submit(&[reframe(&body, 2, 2, ship_frame.frame)]);
    s.step(1);
    let aboard = s.entity(20);
    assert_eq!(aboard.frame, ship_frame.frame);
    assert_eq!(aboard.membership_epoch, 2);
    assert_eq!(aboard.vel_mm_s, [-90, 0, 0]);
    // Exact: 1000 − 1001.5 = −1.5 mm at boarding, then one tick at −90 mm/s: −3 mm.
    assert_eq!((aboard.pos_mm, aboard.sub_mm), ([-3, 500, 0], [0, 0, 0]));
    // Ride along: zero velocity in the ship's frame.
    s.submit(&[thrust(&aboard, 3, 3, [90, 0, 0])]);
    s.step(1);
    let riding = s.entity(20);
    assert_eq!((riding.pos_mm, riding.vel_mm_s), ([-3, 500, 0], [0, 0, 0]));
    // Leave: back in the root frame, moving with the ship.
    s.submit(&[reframe(&riding, 4, 4, 0)]);
    s.step(1);
    let ship_now = s.entity(10);
    let left = s.entity(20);
    assert_eq!(left.frame, 0);
    assert_eq!(left.vel_mm_s, [90, 0, 0]);
    let exact = |e: &UcEntityView| e.pos_mm[0] as i128 * 60 + e.sub_mm[0] as i128;
    assert_eq!(exact(&left), exact(&ship_now) - 3 * 60);
    // A reframe into its current frame changes nothing and is denied; into an unknown frame too.
    s.submit(&[reframe(&left, 5, 5, 0), reframe(&left, 6, 5, 99)]);
    s.step(1);
    assert_eq!(codes(&s.read(UcCursor::default()).receipts), [UC_DENIED, UC_DENIED]);
}

#[test]
fn admission_checks_shape_and_execution_checks_the_target() {
    let s = Session::new(UC_OFFLINE);
    s.submit(&[create(7, 1, 1, UC_KIND_BODY, 0, [0; 3], [0; 3])]);
    s.step(1);
    let body = s.entity(7);
    // Shape: a non-zero unused payload byte, a v2 record, an unknown kind, an entity-less thrust.
    let mut dirty = thrust(&body, 2, 2, [1, 0, 0]);
    let mut words = dirty.payload.words();
    words[11] = 1;
    dirty.payload.raw = words;
    let mut v2 = thrust(&body, 2, 2, [1, 0, 0]);
    v2.header.version = 2;
    let mut unknown = thrust(&body, 2, 2, [0; 3]);
    unknown.header.kind = 99;
    let mut nobody = thrust(&body, 2, 2, [0; 3]);
    nobody.header.entity = 0;
    let a = s.submit(&[dirty, v2, unknown, nobody]);
    assert!(a.iter().all(|a| a.code == UC_BAD_COMMAND), "{a:?}");
    // A stale generation and an unknown entity are admitted: their outcome is decided at execution.
    let mut stale = thrust(&body, 2, 2, [1, 0, 0]);
    stale.header.generation = 9;
    let mut unknown_entity = thrust(&body, 1, 2, [1, 0, 0]);
    unknown_entity.header.entity = 555;
    assert!(s.submit(&[stale, unknown_entity]).iter().all(|a| a.code == UC_ACCEPTED));
    assert_eq!(s.submit(&[thrust(&body, 2, 2, [0; 3])])[0].code, UC_DUPLICATE);
    assert_eq!(s.submit(&[thrust(&body, 3, 1, [0; 3])])[0].code, UC_LATE);
    // A command accepted for a later tick sees the destroy that happens before it.
    let later = thrust(&body, 5, 4, [1, 0, 0]);
    s.submit(&[on(&body, UC_DESTROY, 4, 3), later]);
    let mut all = Vec::new();
    for _ in 0..3 {
        s.step(1);
        all.extend(s.read(UcCursor::default()).receipts);
    }
    let by = |lane: u64, req: u64| all.iter().find(|r| r.lane == lane && r.request_id == req).unwrap().code;
    assert_eq!(by(7, 2), UC_STALE);
    assert_eq!(by(555, 1), UC_DENIED);
    assert_eq!(by(7, 4), UC_APPLIED);
    assert_eq!(by(7, 5), UC_STALE);
    // The lane's latest terminal receipt is kept for recovery.
    let mut lane = UcReceipt::default();
    assert_eq!(unsafe { uc_lane_receipt(s.0, 7, &mut lane) }, UC_OK);
    assert_eq!((lane.request_id, lane.code, lane.generation), (5, UC_STALE, 1));
}

#[test]
fn test_seat_is_fenced_by_incarnation_and_destroy_respects_members() {
    let s = Session::new(UC_OFFLINE);
    s.submit(&[
        create(1, 1, 1, UC_KIND_SHIP, 0, [0; 3], [0; 3]),
        create(2, 1, 1, UC_KIND_BODY, 0, [0; 3], [0; 3]),
        create(3, 1, 1, UC_KIND_BODY, 0, [0; 3], [0; 3]),
    ]);
    s.step(1);
    let (ship, a, b) = (s.entity(1), s.entity(2), s.entity(3));
    s.submit(&[seat(&a, UC_CLAIM, 2, 2, &ship), seat(&b, UC_CLAIM, 2, 2, &ship)]);
    s.step(1);
    assert_eq!(codes(&s.read(UcCursor::default()).receipts), [UC_GRANTED, UC_DENIED]);
    assert_eq!(s.entity(1).seat_holder, 2);
    // The holder is destroyed and re-created: the seat is vacated; the old incarnation's release is stale.
    s.submit(&[on(&a, UC_DESTROY, 3, 3)]);
    s.submit(&[create(2, 4, 3, UC_KIND_BODY, 0, [0; 3], [0; 3])]);
    s.step(1);
    let r = s.read(UcCursor::default());
    assert_eq!(codes(&r.receipts), [UC_APPLIED, UC_APPLIED]);
    assert_eq!((r.receipts[1].result, r.receipts[1].generation), (2, 2));
    assert_eq!(s.entity(1).seat_holder, 0);
    s.submit(&[seat(&a, UC_RELEASE, 5, 4, &ship)]);
    s.step(1);
    assert_eq!(codes(&s.read(UcCursor::default()).receipts), [UC_STALE]);
    // A ship with a member cannot be destroyed until the member leaves.
    let ship_frame = s.read(UcCursor::default()).frames.iter().find(|f| f.owner == 1).unwrap().frame;
    let b_now = s.entity(3);
    s.submit(&[reframe(&b_now, 3, 5, ship_frame)]);
    s.step(1);
    s.submit(&[on(&s.entity(1), UC_DESTROY, 2, 6)]);
    s.step(1);
    assert_eq!(codes(&s.read(UcCursor::default()).receipts), [UC_DENIED]);
}

#[test]
fn minted_ids_skip_requested_ones_and_tombstones_reach_v31_readers() {
    let s = Session::new(UC_OFFLINE);
    // Requested id 2, then three minted creates on lane 0: 1, 3, 4.
    s.submit(&[create(2, 1, 1, UC_KIND_BODY, 0, [0; 3], [0; 3])]);
    s.submit(&[
        create(0, 1, 1, UC_KIND_BODY, 0, [0; 3], [0; 3]),
        create(0, 2, 1, UC_KIND_BODY, 0, [0; 3], [0; 3]),
        create(0, 3, 1, UC_KIND_BODY, 0, [0; 3], [0; 3]),
    ]);
    s.step(1);
    let r = s.read(UcCursor::default());
    assert_eq!(r.receipts.iter().map(|r| r.result).collect::<Vec<_>>(), [2, 1, 3, 4]);
    // A requested id that is live is denied.
    s.submit(&[create(3, 1, 2, UC_KIND_BODY, 0, [0; 3], [0; 3])]);
    let e = s.entity(3);
    s.submit(&[on(&e, UC_DESTROY, 2, 3)]);
    s.step(2);
    let mut cursor = r.header.cursor;
    let tick2 = s.read(cursor);
    assert_eq!(codes(&tick2.receipts), [UC_DENIED]);
    cursor = tick2.header.cursor;
    let tick3 = s.read(cursor);
    assert_eq!(
        tick3.tombstones.iter().map(|t| (t.entity, t.generation, t.tick)).collect::<Vec<_>>(),
        [(3, 1, 3)]
    );
    // The mint cursor is already past 4.
    s.submit(&[create(0, 4, 4, UC_KIND_BODY, 0, [0; 3], [0; 3])]);
    s.step(1);
    assert_eq!(s.read(UcCursor::default()).receipts[0].result, 5);
}

#[test]
fn checkpoint_restores_pending_commands_lanes_and_changes_revision() {
    let s = Session::new(UC_OFFLINE);
    s.submit(&[create(1, 1, 1, UC_KIND_BODY, 0, [0; 3], [5, 0, 0])]);
    s.step(1);
    let body = s.entity(1);
    // Two pending commands on one lane, and a new lane with nothing executed yet.
    s.submit(&[thrust(&body, 2, 3, [7, 0, 0]), thrust(&body, 3, 4, [1, 0, 0])]);
    s.submit(&[create(u64::MAX - 1, 1, 4, UC_KIND_BODY, 0, [0; 3], [0; 3])]);
    let bytes = s.checkpoint();
    s.step(3);
    let old = s.read(UcCursor::default());
    assert_eq!(unsafe { uc_restore(s.0, bytes.as_ptr(), bytes.len() as u32) }, UC_OK);
    assert_eq!(s.submit(&[thrust(&body, 3, 5, [0; 3])])[0].code, UC_DUPLICATE);
    s.step(3);
    let new = s.read(old.header.cursor);
    assert_eq!(new.rc, UC_RESYNC);
    assert_eq!(old.header.state_hash, new.header.state_hash);
    assert_eq!(old.entities, new.entities);
    // A high requested id lives beside a mint cursor at 1.
    assert!(new.entities.iter().any(|e| e.entity == u64::MAX - 1));
    s.step(UC_HISTORY_CAPACITY + 1);
    assert_eq!(s.read(new.header.cursor).rc, UC_RESYNC);
}

#[test]
fn invalid_restore_is_atomic_and_older_checkpoints_are_refused() {
    let s = Session::new(UC_OFFLINE);
    let other = Session::new(UC_OFFLINE);
    s.submit(&[create(1, 1, 1, UC_KIND_SHIP, 0, [0; 3], [0; 3])]);
    s.step(1);
    let before = s.read(UcCursor::default());
    assert_eq!(other.read(before.header.cursor).rc, UC_RESYNC);
    let mut saved = s.checkpoint();
    let n = saved.len() as u32;
    assert_eq!(unsafe { uc_restore(s.0, saved.as_ptr(), n - 1) }, UC_INVALID);
    for magic in [b"UCN1CP01", b"UCN1CP07"] {
        let mut old = saved.clone();
        old[..8].copy_from_slice(magic);
        assert_eq!(unsafe { uc_restore(s.0, old.as_ptr(), n) }, UC_INCOMPATIBLE);
    }
    let mut seed = saved.clone();
    seed[8 + 4 + 64] ^= 1; // first byte of the seed
    assert_eq!(unsafe { uc_restore(s.0, seed.as_ptr(), n) }, UC_INCOMPATIBLE);
    saved[12] ^= 1; // first byte of the rules digest
    assert_eq!(unsafe { uc_restore(s.0, saved.as_ptr(), n) }, UC_INCOMPATIBLE);
    let after = s.read(UcCursor::default());
    assert_eq!(after.header, before.header);
}

#[test]
fn full_queue_allows_stop_and_cancellation_receipts() {
    let s = Session::new(UC_OFFLINE);
    let cmds: Vec<_> = (1..=u64::from(UC_QUEUE_CAPACITY))
        .map(|i| create(0, i, 3, UC_KIND_BODY, 0, [0; 3], [0; 3]))
        .collect();
    assert!(s.submit(&cmds).iter().all(|a| a.code == UC_ACCEPTED));
    assert_eq!(s.submit(&[create(9, 1, 3, UC_KIND_BODY, 0, [0; 3], [0; 3])])[0].code, UC_FULL);
    assert_eq!(unsafe { uc_stop(s.0) }, UC_OK);
    assert_eq!(unsafe { uc_stop(s.0) }, UC_OK);
    let r = s.read(UcCursor::default());
    assert_eq!(r.receipts.len(), cmds.len());
    assert!(r.receipts.iter().all(|r| r.code == UC_CANCELLED));
    assert_eq!(unsafe { uc_step(s.0, 1) }, UC_STOPPED);
}

#[test]
fn corpus_repeats_hashes_receipts_and_admissions_of_the_manual_path() {
    let log: Vec<UcCorpusCommand> = vec![
        UcCorpusCommand {
            admit_after: 0,
            command: create(1, 1, 1, UC_KIND_SHIP, 0, [0; 3], [60, 0, 0]),
        },
        UcCorpusCommand {
            admit_after: 0,
            command: create(2, 1, 2, UC_KIND_BODY, 0, [0; 3], [0; 3]),
        },
        UcCorpusCommand {
            // Refused at admission (late): a witness, not an error.
            admit_after: 2,
            command: create(3, 1, 2, UC_KIND_BODY, 0, [0; 3], [0; 3]),
        },
    ];
    let run = |log: &[UcCorpusCommand]| {
        let s = Session::new(UC_OFFLINE);
        let mut trace = [UcCorpusTick::default(); 4];
        let n = log.len() as u32;
        let out = trace.as_mut_ptr();
        assert_eq!(unsafe { uc_run_corpus(s.0, log.as_ptr(), n, 4, out, 3) }, UC_TOO_SMALL);
        assert_eq!(unsafe { uc_run_corpus(s.0, log.as_ptr(), n, 4, out, 4) }, UC_OK);
        trace
    };
    let trace = run(&log);
    assert_eq!(trace, run(&log));
    let manual = Session::new(UC_OFFLINE);
    for row in trace {
        let inputs: Vec<UcCommand> = log
            .iter()
            .filter(|c| c.admit_after == row.tick - 1)
            .map(|c| c.command)
            .collect();
        let admissions = manual.submit(&inputs);
        manual.step(1);
        let r = manual.read(UcCursor::default());
        assert_eq!(r.header.state_hash, row.state_hash);
        let mut canonical = Vec::new();
        for x in &r.receipts {
            for v in [x.lane, x.request_id, x.tick, x.generation, x.result] {
                canonical.extend(v.to_le_bytes());
            }
            canonical.extend(x.code.to_le_bytes());
        }
        assert_eq!(*blake3::hash(&canonical).as_bytes(), row.receipt_hash);
        let mut admitted = Vec::new();
        for a in &admissions {
            for v in [a.entity, a.request_id, a.tick] {
                admitted.extend(v.to_le_bytes());
            }
            admitted.extend(a.code.to_le_bytes());
        }
        assert_eq!(*blake3::hash(&admitted).as_bytes(), row.admission_hash);
    }
    // A decreasing admit_after is refused and advances nothing.
    let mut bad = log.clone();
    bad.swap(1, 2);
    let s = Session::new(UC_OFFLINE);
    let mut out = [UcCorpusTick::default(); 4];
    assert_eq!(
        unsafe { uc_run_corpus(s.0, bad.as_ptr(), 3, 4, out.as_mut_ptr(), 4) },
        UC_INVALID
    );
    assert_eq!(s.read(UcCursor::default()).header.tick, 0);
}

/// The v3.0 layouts, compiled as an older caller would have them.
#[repr(C)]
#[derive(Clone, Copy)]
struct BuffersV30 {
    size: u32,
    version: u32,
    frames: *mut UcFrame,
    entities: *mut UcEntityView,
    receipts: *mut UcReceipt,
    events: *mut UcEvent,
    capacities: [u32; 4],
    strides: [u32; 4],
}
#[repr(C)]
#[derive(Clone, Copy)]
struct PublicationV30 {
    size: u32,
    version: u32,
    cursor: UcCursor,
    tick: u64,
    published_ns: u64,
    event_watermark: u64,
    state_hash: [u8; 32],
    counts: [u32; 4],
}

/// A session at tick 2 (the root, the toy content frame and two ship frames): two ships and two bodies, one body destroyed in tick 2 (a tombstone), several receipts.
fn populated() -> (Session, UcCursor) {
    let s = Session::new(UC_OFFLINE);
    s.submit(&[
        create(1, 1, 1, UC_KIND_SHIP, 0, [0; 3], [0; 3]),
        create(2, 1, 1, UC_KIND_SHIP, 0, [0; 3], [0; 3]),
        create(3, 1, 1, UC_KIND_BODY, 0, [0; 3], [0; 3]),
        create(4, 1, 1, UC_KIND_BODY, 0, [0; 3], [0; 3]),
    ]);
    s.step(1);
    let cursor = s.read(UcCursor::default()).header.cursor;
    s.submit(&[on(&s.entity(4), UC_DESTROY, 2, 2), create(5, 1, 2, UC_KIND_BODY, 0, [0; 3], [0; 3])]);
    s.step(1);
    (s, cursor)
}

const GUARD: u8 = 0xA5;

/// Eight-byte aligned storage filled with guard bytes, and its bytes.
fn guarded(bytes: usize) -> Vec<u64> {
    vec![u64::from_ne_bytes([GUARD; 8]); bytes.div_ceil(8)]
}
fn bytes_of(words: &[u64]) -> Vec<u8> {
    words.iter().flat_map(|w| w.to_ne_bytes()).collect()
}

#[test]
fn an_old_caller_reads_v30_records_without_tombstones() {
    let (s, cursor) = populated();
    let mut frames = guarded(5 * 104);
    let mut entities = guarded(5 * 192);
    let mut receipts = guarded(3 * 56);
    let mut events = guarded(3 * 64);
    let b = BuffersV30 {
        size: UC_BUFFERS_SIZE_V3_0,
        version: UC_ABI_VERSION,
        frames: frames.as_mut_ptr().cast(),
        entities: entities.as_mut_ptr().cast(),
        receipts: receipts.as_mut_ptr().cast(),
        events: events.as_mut_ptr().cast(),
        capacities: [4, 4, 2, 2],
        strides: [104, 192, 56, 64],
    };
    #[repr(C, align(8))]
    struct Out([u8; 128]);
    let mut out = Out([GUARD; 128]);
    out.0[..4].copy_from_slice(&UC_PUBLICATION_SIZE_V3_0.to_le_bytes());
    let rc = unsafe { uc_read(s.0, &cursor, (&raw const b).cast(), out.0.as_mut_ptr().cast()) };
    assert_eq!(rc, UC_OK);
    let p = unsafe { out.0.as_ptr().cast::<PublicationV30>().read() };
    assert_eq!(p.size, UC_PUBLICATION_SIZE_V3_0);
    assert_eq!(p.counts, [4, 4, 2, 2]);
    assert!(out.0[112..].iter().all(|&g| g == GUARD), "nothing past the v3.0 publication");
    // Stride 104 frames packed back to back; the bytes past the last element are untouched.
    let flat = bytes_of(&frames);
    assert!(flat[4 * 104..].iter().all(|&g| g == GUARD));
    assert!(bytes_of(&receipts)[2 * 56..].iter().all(|&g| g == GUARD));
    assert!(bytes_of(&events)[2 * 64..].iter().all(|&g| g == GUARD));
    let entity_bytes = bytes_of(&entities);
    assert!(entity_bytes[4 * 192..].iter().all(|&g| g == GUARD));
    let second = unsafe { entity_bytes.as_ptr().add(192).cast::<UcEntityView>().read_unaligned() };
    assert_eq!((second.size, second.entity), (192, 2));
}

#[test]
fn a_new_caller_gets_tombstones_at_larger_strides() {
    let (s, cursor) = populated();
    let stride = 200u32;
    let mut entities = vec![GUARD; 5 * stride as usize];
    let mut tombstones = vec![GUARD; 3 * 40];
    let mut frames = vec![UcFrame::default(); 4];
    let mut receipts = vec![UcReceipt::default(); 2];
    let mut events = vec![UcEvent::default(); 2];
    let mut b = UcBuffers::empty();
    b.frames = frames.as_mut_ptr();
    b.frame_capacity = 4;
    b.receipts = receipts.as_mut_ptr();
    b.receipt_capacity = 2;
    b.events = events.as_mut_ptr();
    b.event_capacity = 2;
    // Byte buffers of u8 are not 8-aligned in general: copy through aligned words.
    let mut entity_words = vec![u64::from_ne_bytes([GUARD; 8]); entities.len() / 8];
    let mut tomb_words = vec![u64::from_ne_bytes([GUARD; 8]); tombstones.len() / 8];
    b.entities = entity_words.as_mut_ptr().cast();
    b.entity_capacity = 4;
    b.entity_stride = stride;
    b.tombstones = tomb_words.as_mut_ptr().cast();
    b.tombstone_capacity = 2;
    b.tombstone_stride = 40;
    // A v3.1 caller: both selected prefixes cover the tombstones, neither the flight arrays.
    b.size = UC_BUFFERS_SIZE_V3_1;
    let mut h = UcPublication {
        size: UC_PUBLICATION_SIZE_V3_1,
        ..Default::default()
    };
    assert_eq!(unsafe { uc_read(s.0, &cursor, &b, &mut h) }, UC_OK);
    assert_eq!((h.size, h.entity_count, h.tombstone_count), (UC_PUBLICATION_SIZE_V3_1, 4, 1));
    for (dst, w) in entities.chunks_mut(8).zip(&entity_words) {
        dst.copy_from_slice(&w.to_ne_bytes());
    }
    for (dst, w) in tombstones.chunks_mut(8).zip(&tomb_words) {
        dst.copy_from_slice(&w.to_ne_bytes());
    }
    for i in 0..4 {
        let at = i * stride as usize;
        let e = unsafe { entities.as_ptr().add(at).cast::<UcEntityView>().read_unaligned() };
        assert_eq!(e.size, 192);
        assert!(entities[at + 192..at + 200].iter().all(|&z| z == 0), "zero to the stride");
    }
    assert!(entities[4 * 200..].iter().all(|&g| g == GUARD));
    let t = unsafe { tombstones.as_ptr().cast::<UcTombstone>().read_unaligned() };
    assert_eq!((t.size, t.entity, t.generation, t.tick), (32, 4, 1, 2));
    assert!(tombstones[40..].iter().all(|&g| g == GUARD));
}

#[test]
fn mismatched_coverage_misaligned_strides_and_dirty_tails_are_refused() {
    let (s, cursor) = populated();
    let read = |b: *const UcBuffers, h: *mut UcPublication| unsafe { uc_read(s.0, &cursor, b, h) };
    // A 116-byte publication selects the v3.0 prefix; with v3.1 buffers that is mixed coverage.
    #[repr(C, align(8))]
    struct Out([u8; 128]);
    let mut out = Out([0; 128]);
    out.0[..4].copy_from_slice(&116u32.to_le_bytes());
    let b = UcBuffers::empty();
    assert_eq!(read(&b, out.0.as_mut_ptr().cast()), UC_INVALID);
    // v3.0 buffers with a v3.1 publication: mixed coverage.
    let mut b30 = UcBuffers::empty();
    b30.size = UC_BUFFERS_SIZE_V3_0;
    let mut h = UcPublication::default();
    assert_eq!(read(&b30, &mut h), UC_INVALID);
    // A stride of 193 is not a multiple of 8.
    let mut entities = vec![0u64; 100];
    let mut b = UcBuffers::empty();
    b.frame_capacity = 8;
    b.receipt_capacity = 8;
    b.event_capacity = 8;
    b.tombstone_capacity = 8;
    let mut frames = vec![UcFrame::default(); 8];
    let mut receipts = vec![UcReceipt::default(); 8];
    let mut events = vec![UcEvent::default(); 8];
    let mut tombs = vec![UcTombstone::default(); 8];
    let mut motions = vec![UcMotion::default(); 8];
    let mut actuations = vec![UcActuation::default(); 8];
    let mut quantums = vec![UcQuantum::default(); 8];
    b.frames = frames.as_mut_ptr();
    b.receipts = receipts.as_mut_ptr();
    b.events = events.as_mut_ptr();
    b.tombstones = tombs.as_mut_ptr();
    b.motions = motions.as_mut_ptr();
    b.motion_capacity = 8;
    b.actuations = actuations.as_mut_ptr();
    b.actuation_capacity = 8;
    b.quantums = quantums.as_mut_ptr();
    b.quantum_capacity = 8;
    // v3.1 buffers with a v3.3 publication: mixed coverage; and v3.2 buffers with it (WP-F6 §8.1: the quantum array).
    let mut b31 = b;
    b31.size = UC_BUFFERS_SIZE_V3_1;
    assert_eq!(read(&b31, &mut h), UC_INVALID);
    let mut b32 = b;
    b32.size = UC_BUFFERS_SIZE_V3_2;
    assert_eq!(read(&b32, &mut h), UC_INVALID);
    b.entities = entities.as_mut_ptr().cast();
    b.entity_capacity = 4;
    b.entity_stride = 193;
    assert_eq!(read(&b, &mut h), UC_INVALID);
    // Buffers larger than the library knows: a zero tail is accepted, a non-zero tail refused.
    #[repr(C)]
    struct Larger {
        b: UcBuffers,
        tail: [u64; 2],
    }
    b.entity_stride = 192;
    let mut larger = Larger { b, tail: [0; 2] };
    larger.b.size = size_of::<Larger>() as u32;
    let mut h = UcPublication::default();
    assert_eq!(read((&raw const larger).cast(), &mut h), UC_OK);
    larger.tail[1] = 1;
    assert_eq!(read((&raw const larger).cast(), &mut h), UC_INVALID);
    // A publication larger than the library knows: the v3.4 prefix is written (WP-F8 §7.4), the rest zeroed.
    #[repr(C)]
    struct BigOut {
        h: UcPublication,
        tail: [u64; 2],
    }
    let mut big = BigOut {
        h: UcPublication::default(),
        tail: [u64::MAX; 2],
    };
    big.h.size = size_of::<BigOut>() as u32;
    larger.tail[1] = 0;
    assert_eq!(read((&raw const larger).cast(), (&raw mut big).cast()), UC_OK);
    assert_eq!((big.h.size, big.tail), (UC_PUBLICATION_SIZE_V3_4, [0, 0]));
}

/// WP-F6 §8.1, §12 "ABI" (code review r3, finding 7): a v3.2 caller is still served. Both prefixes at v3.2 (buffers of
/// 120 bytes, a publication of 128), a live ship moving with a pilot's demand, valid motion and actuation buffers:
/// `UC_OK`, the motion and actuation arrays written, and nothing written past the caller's 128-byte publication prefix
/// (a sentinel there survives: the v3.3 `quantum_count` is not the caller's).
#[test]
fn a_v3_2_reader_is_served_its_prefix() {
    let s = Session::new(UC_OFFLINE);
    s.submit(&[create(1, 1, 1, UC_KIND_SHIP, 0, [1_000, 0, 0], [90, 0, 0])]);
    s.step(1);
    s.submit(&[pilot(1, 1, 2, 2, 7, 1)]);
    s.step(1);
    let d = UcDemand { pilot: 7, flight_epoch: 1, linear: [500_000, 0, 0], mode: UC_MODE_SCM, hold_ticks: 5, ..Default::default() };
    s.submit(&[demand(1, 1, 3, 3, d)]);
    s.step(2);
    let mut frames = vec![UcFrame::default(); 8];
    let mut entities = vec![UcEntityView::default(); 8];
    let mut receipts = vec![UcReceipt::default(); 8];
    let mut events = vec![UcEvent::default(); 8];
    let mut tombs = vec![UcTombstone::default(); 8];
    let mut motions = vec![UcMotion::default(); 8];
    let mut actuations = vec![UcActuation::default(); 8];
    let mut b = UcBuffers::empty();
    b.size = UC_BUFFERS_SIZE_V3_2;
    (b.frames, b.frame_capacity) = (frames.as_mut_ptr(), 8);
    (b.entities, b.entity_capacity) = (entities.as_mut_ptr(), 8);
    (b.receipts, b.receipt_capacity) = (receipts.as_mut_ptr(), 8);
    (b.events, b.event_capacity) = (events.as_mut_ptr(), 8);
    (b.tombstones, b.tombstone_capacity) = (tombs.as_mut_ptr(), 8);
    (b.motions, b.motion_capacity) = (motions.as_mut_ptr(), 8);
    (b.actuations, b.actuation_capacity) = (actuations.as_mut_ptr(), 8);
    // The caller's 128-byte v3.2 publication, then a sentinel the library must not touch.
    #[repr(C, align(8))]
    struct Out([u8; 160]);
    let mut out = Out([0xA5; 160]);
    out.0[..4].copy_from_slice(&UC_PUBLICATION_SIZE_V3_2.to_le_bytes());
    out.0[4..8].copy_from_slice(&UC_ABI_VERSION.to_le_bytes());
    let rc = unsafe { uc_read(s.0, &UcCursor::default(), &b, out.0.as_mut_ptr().cast()) };
    assert_eq!(rc, UC_OK);
    assert!(out.0[UC_PUBLICATION_SIZE_V3_2 as usize..].iter().all(|&x| x == 0xA5), "nothing past the v3.2 prefix");
    let size = u32::from_le_bytes(out.0[..4].try_into().unwrap());
    assert_eq!(size, UC_PUBLICATION_SIZE_V3_2, "the selected prefix");
    // The header's counts at their v3.2 offsets (the counters after the state hash: frame, entity, receipt, event,
    // tombstone, reserved, motion, actuation).
    let word = |at: usize| u32::from_le_bytes(out.0[at..at + 4].try_into().unwrap());
    let counts = 8 + 32 + 8 + 8 + 8 + 32;
    let (entity_count, motion_count, actuation_count) = (word(counts + 4), word(counts + 24), word(counts + 28));
    assert_eq!((entity_count, motion_count, actuation_count), (1, 1, 1));
    let (m, a) = (motions[0], actuations[0]);
    assert_eq!((m.entity, a.entity, a.pilot, a.mode), (1, 1, 7, UC_MODE_SCM));
    assert!(m.vel_v[0] > 90 * 60_000, "the ship accelerates under the demand: {m:?}");
    assert!(a.demanded[0] > 0 && a.applied[0] != 0, "{a:?}");
}

#[test]
fn a_batch_of_two_commands_writes_exactly_two_admissions() {
    let s = Session::new(UC_OFFLINE);
    let cmds = [
        create(1, 1, 1, UC_KIND_BODY, 0, [0; 3], [0; 3]),
        create(2, 1, 1, UC_KIND_BODY, 0, [0; 3], [0; 3]),
    ];
    let mut out = [UcAdmission::default(); 3];
    out[2].entity = 0xA5A5;
    assert_eq!(unsafe { uc_submit(s.0, cmds.as_ptr(), 2, out.as_mut_ptr()) }, UC_OK);
    assert_eq!((out[0].code, out[1].code, out[1].entity), (UC_ACCEPTED, UC_ACCEPTED, 2));
    assert_eq!(out[2].entity, 0xA5A5);
}

#[test]
fn receipts_lost_across_history_rollover_and_restore_are_recovered() {
    let s = Session::new(UC_OFFLINE);
    let first = s.read(UcCursor::default()).header.cursor;
    s.submit(&[create(42, 1, 1, UC_KIND_SHIP, 0, [0; 3], [0; 3])]);
    s.step(1);
    let ship = s.entity(42);
    s.submit(&[on(&ship, UC_DESTROY, 2, 2)]);
    s.step(UC_HISTORY_CAPACITY + 2);
    // The reader fell behind: a full baseline, in which the destroyed ship is absent.
    let r = s.read(first);
    assert_eq!(r.rc, UC_RESYNC);
    assert!(r.entities.is_empty());
    let mut lane = UcReceipt::default();
    assert_eq!(unsafe { uc_lane_receipt(s.0, 42, &mut lane) }, UC_OK);
    assert_eq!((lane.request_id, lane.code, lane.tick), (2, UC_APPLIED, 2));
    // Across a restore: the lane receipt survives in the checkpoint.
    s.submit(&[create(42, 3, 40, UC_KIND_SHIP, 0, [0; 3], [0; 3])]);
    s.step(10);
    let bytes = s.checkpoint();
    assert_eq!(unsafe { uc_restore(s.0, bytes.as_ptr(), bytes.len() as u32) }, UC_OK);
    let mut lane = UcReceipt::default();
    assert_eq!(unsafe { uc_lane_receipt(s.0, 42, &mut lane) }, UC_OK);
    assert_eq!((lane.request_id, lane.code, lane.result, lane.generation), (3, UC_APPLIED, 42, 2));
}

#[test]
fn live_ticks_and_timestamped_messages_continue_during_a_caller_stall() {
    let s = Session::new(UC_LIVE);
    assert_eq!(unsafe { uc_step(s.0, 1) }, UC_UNSUPPORTED);
    let mut samples = Vec::new();
    for stall_ms in [250, 850] {
        thread::sleep(Duration::from_millis(stall_ms));
        loop {
            let mut d = UcSendSample::default();
            let rc = unsafe { uc_diagnostics(s.0, &mut d) };
            if rc == UC_NO_DATA {
                break;
            }
            assert_eq!(rc, UC_OK);
            assert!(d.bytes >= (size_of::<UcPublication>() + size_of::<UcFrame>()) as u32);
            samples.push(d);
        }
        if stall_ms == 250 {
            assert!(samples.len() >= 4, "{samples:?}");
            assert!(samples.last().unwrap().tick >= 10);
        }
    }
    assert!(samples.len() >= 11, "{samples:?}");
    let first = samples.first().unwrap();
    let last = samples.last().unwrap();
    let mean_ms = (last.sent_ns - first.sent_ns) as f64 / (samples.len() - 1) as f64 / 1e6;
    assert!((45.0..=55.0).contains(&mean_ms), "{mean_ms} ms");
    assert!(last.tick >= 10 && last.tick > first.tick);
    assert_eq!(unsafe { uc_stop(s.0) }, UC_OK);
    assert_eq!(unsafe { uc_stop(s.0) }, UC_OK);
}

/// Tick lateness against the scheduler's own timeline and loopback send intervals, both in ms, over a live run.
fn live_timing(run: Duration) -> (Vec<f64>, Vec<f64>) {
    let s = Session::new(UC_LIVE);
    let mut cursor = UcCursor::default();
    let mut lateness_ms = Vec::new();
    let mut sends = Vec::new();
    let end = std::time::Instant::now() + run;
    while std::time::Instant::now() < end {
        loop {
            let mut h = UcPublication::default();
            let mut b = UcBuffers::empty();
            let mut frames = [UcFrame::default(); 2];
            let mut receipts = [UcReceipt::default(); 8];
            let mut events = [UcEvent::default(); 8];
            b.frames = frames.as_mut_ptr();
            b.frame_capacity = 2;
            b.receipts = receipts.as_mut_ptr();
            b.receipt_capacity = receipts.len() as u32;
            b.events = events.as_mut_ptr();
            b.event_capacity = events.len() as u32;
            let rc = unsafe { uc_read(s.0, &cursor, &b, &mut h) };
            if rc != UC_OK && rc != UC_RESYNC {
                break;
            }
            if cursor.serial != 0 && rc == UC_OK {
                let mut sch = UcSchedule::default();
                // The deadline of this tick on the scheduler's timeline (no debt reset in this run).
                if unsafe { uc_schedule(s.0, &mut sch) } == UC_OK && sch.debt_resets == 0 {
                    let deadline = sch.origin_ns + (h.tick - sch.origin_tick) * sch.interval_ns;
                    lateness_ms.push((h.published_ns as f64 - deadline as f64) / 1e6);
                }
            }
            cursor = h.cursor;
        }
        loop {
            let mut d = UcSendSample::default();
            if unsafe { uc_diagnostics(s.0, &mut d) } != UC_OK {
                break;
            }
            sends.push(d.sent_ns);
        }
        thread::sleep(Duration::from_millis(5));
    }
    let intervals = sends
        .windows(2)
        .map(|w| (w[1] - w[0]) as f64 / 1e6)
        .collect();
    (lateness_ms, intervals)
}

fn median(values: &[f64]) -> f64 {
    let mut v = values.to_vec();
    v.sort_by(f64::total_cmp);
    v[v.len() / 2]
}

/// WP-N1b regression: live deadlines do not follow the process's system timer resolution. Windows grants a 1 ms
/// resolution only on request (and Windows 11 ignores the request of a hidden or minimized window, such as the game
/// in agent mode); a timed park then wakes on a 15.6 ms timer, so the median tick is about 8 ms late and every send
/// interval is 47 or 62 ms. This test process requests none. Medians keep it insensitive to occasional OS scheduling
/// delays; the maximum is measured by the ignored test below.
#[test]
fn live_deadlines_do_not_follow_the_system_timer_resolution() {
    let (lateness, intervals) = live_timing(Duration::from_millis(2500));
    let errors: Vec<f64> = intervals.iter().map(|i| (i - 50.0).abs()).collect();
    println!(
        "{} ticks, median lateness {:.2} ms; {} sends, median interval error {:.2} ms",
        lateness.len(),
        median(&lateness),
        intervals.len() + 1,
        median(&errors)
    );
    assert!(lateness.len() >= 120, "{} ticks", lateness.len());
    assert!(intervals.len() >= 40, "{} send intervals", intervals.len());
    assert!(median(&lateness) < 4.0, "{lateness:?}");
    assert!(median(&errors) < 2.0, "{intervals:?}");
}

/// A timing measurement, not a contract: the worst tick and send on an idle machine. Run explicitly
/// (`cargo test -p ucsim --test session -- --ignored --nocapture`); OS scheduling under load can exceed it.
#[test]
#[ignore]
fn live_deadline_extremes_on_an_idle_machine() {
    let (lateness, intervals) = live_timing(Duration::from_millis(5000));
    let worst_tick = lateness.iter().cloned().fold(0.0, f64::max);
    let worst_send = intervals
        .iter()
        .map(|i| (i - 50.0).abs())
        .fold(0.0, f64::max);
    println!(
        "{} ticks, worst lateness {worst_tick:.2} ms; {} intervals, worst error {worst_send:.2} ms",
        lateness.len(),
        intervals.len()
    );
    assert!(intervals.len() >= 90, "{} send intervals", intervals.len());
    assert!(worst_tick < 5.0, "{lateness:?}");
    assert!(worst_send < 5.0, "{intervals:?}");
}
