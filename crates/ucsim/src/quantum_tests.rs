//! WP-F6 PR 2 at the session (`docs/work-packages/WP-F6-quantum-leg.md` §8.1, §12 "ABI", "The watermark", "Refusal
//! receipts across a checkpoint"): `UC_QUANTUM`'s admission (each malformed word on its own, at submission and in a
//! checkpoint's pending queue), tagged refusal receipts through a checkpoint and `uc_lane_receipt`, the validator's
//! representation-only rule, a tick of more than 128 events round-tripped, and the counter exhaustion policy (one test
//! per counter: refused before any mutation, the session terminal).
use crate::{checkpoint, host::Host, records::*, toy};

fn route_config() -> UcConfig {
    UcConfig { pack_digest: toy::route_digest(), seed: crate::CORPUS_SEED, ..UcConfig::toy() }
}
fn host() -> Host {
    Host::new(route_config(), toy::route_content(), 1).unwrap()
}
/// A command on lane `lane` with sequence `seq`, for tick `target`.
fn command(kind: u32, lane: u64, seq: u64, target: u64, words: [u64; 12]) -> UcCommand {
    let mut c = UcCommand::new(kind, lane);
    c.header.source_seq = seq;
    c.header.request_id = seq;
    c.header.target_tick = target;
    c.header.generation = if kind == UC_CREATE { 0 } else { 1 };
    c.payload = UcPayload { raw: words };
    c
}
fn order(pilot: u64, action: u32, destination: u32) -> [u64; 12] {
    let mut w = [0; 12];
    w[0] = pilot;
    w[1] = 1;
    w[2] = u64::from(action) | (u64::from(destination) << 32);
    w
}
fn create_ship(_lane: u64, x: i64) -> [u64; 12] {
    crate::host::create_words(UC_KIND_SHIP, 5, 1, [x, 0, 0], [0; 3])
}
fn pilot() -> [u64; 12] {
    let mut w = [0; 12];
    w[0] = 7;
    w[1] = 1;
    w
}

#[test]
fn quantum_orders_are_admitted_by_shape() {
    let mut h = host();
    let ok = command(UC_QUANTUM, 1, 1, 1, order(7, UC_QT_TARGET, 1));
    assert_eq!(h.admit(ok, 0).code, UC_ACCEPTED);
    let mut seq = 2;
    let mut refused = |h: &mut Host, mut c: UcCommand, what: &str| {
        c.header.source_seq = seq;
        c.header.request_id = seq;
        seq += 1;
        assert_eq!(h.admit(c, 0).code, UC_BAD_COMMAND, "{what}");
    };
    refused(&mut h, command(UC_QUANTUM, 1, 0, 1, order(0, UC_QT_SPOOL, 0)), "a zero pilot");
    refused(&mut h, command(UC_QUANTUM, 1, 0, 1, order(7, 0, 0)), "action 0");
    refused(&mut h, command(UC_QUANTUM, 1, 0, 1, order(7, 7, 0)), "action 7");
    refused(&mut h, command(UC_QUANTUM, 1, 0, 1, order(7, UC_QT_SPOOL, 1)), "a destination with Spool");
    let mut tail = order(7, UC_QT_SPOOL, 0);
    tail[11] = 1;
    refused(&mut h, command(UC_QUANTUM, 1, 0, 1, tail), "a non-zero tail");
    let mut framed = command(UC_QUANTUM, 1, 0, 1, order(7, UC_QT_SPOOL, 0));
    framed.header.frame = 5;
    refused(&mut h, framed, "a non-zero header frame");
    let mut epoch = command(UC_QUANTUM, 1, 0, 1, order(7, UC_QT_SPOOL, 0));
    epoch.header.frame_epoch = 1;
    refused(&mut h, epoch, "a non-zero header frame_epoch");
    // In a checkpoint's pending queue: the all-zero order restores; either header word non-zero is refused.
    let fresh = host();
    let bytes = checkpoint::encode(&h);
    assert!(checkpoint::decode(&fresh, &bytes, 0).is_ok());
    let mut forged = h.pending.clone();
    for word in 0..2 {
        let mut bad: Host = Host::new(route_config(), toy::route_content(), 1).unwrap();
        bad.lanes = h.lanes.clone();
        forged[0].header.frame = u32::from(word == 0);
        forged[0].header.frame_epoch = u64::from(word == 1);
        bad.pending = forged.clone();
        assert_eq!(checkpoint::decode(&fresh, &checkpoint::encode(&bad), 0).err(), Some(UC_INVALID));
    }
}

/// A bound session admits only its own actor's orders (WP-F4's rule for demands, WP-F6 §4.2).
#[test]
fn a_bound_session_admits_only_its_actor() {
    let config = UcConfig { registrar: 1, actor: 7, ..route_config() };
    assert!(crate::host::trusted_ok(&command(UC_QUANTUM, 1, 1, 1, order(7, UC_QT_SPOOL, 0)), &config));
    assert!(!crate::host::trusted_ok(&command(UC_QUANTUM, 1, 1, 1, order(8, UC_QT_SPOOL, 0)), &config));
}

/// §8.1: a refused order's receipt carries `(21 << 32) | code`; it survives a checkpoint as the lane's receipt; the
/// validator checks the representation: refused when untagged and non-zero, another high word, a code of 0 or 22, a tag
/// on another code, lane 0 or generation 0; an applied create whose requested id is `(21 << 32) | 1` restores.
#[test]
fn tagged_receipts_through_a_checkpoint() {
    let mut h = host();
    for c in [
        command(UC_CREATE, 1, 1, 1, create_ship(1, 1_000_000)),
        command(UC_PILOT, 1, 2, 1, pilot()),
        command(UC_QUANTUM, 1, 3, 1, order(7, UC_QT_ENGAGE, 0)),
    ] {
        assert_eq!(h.admit(c, 0).code, UC_ACCEPTED);
    }
    h.step(0).unwrap();
    let r = h.lanes[&1].receipt.unwrap();
    assert_eq!((r.code, r.result), (UC_DENIED, (21 << 32) | 1), "NOT_SPOOLED");
    let fresh = host();
    let restored = checkpoint::decode(&fresh, &checkpoint::encode(&h), 0).unwrap();
    assert_eq!(restored.lanes[&1].receipt, Some(r));
    let tamper = |edit: &dyn Fn(&mut UcReceipt)| {
        let mut bad: Host = Host::new(route_config(), toy::route_content(), 1).unwrap();
        bad.tick = h.tick;
        bad.world = uc_rules::World::restore(toy::route_content(), h.world.seed(), &h.world.encode(), h.tick).unwrap();
        bad.lanes = h.lanes.clone();
        edit(bad.lanes.get_mut(&1).unwrap().receipt.as_mut().unwrap());
        checkpoint::decode(&fresh, &checkpoint::encode(&bad), 0)
    };
    for (what, edit) in [
        ("untagged non-zero", &(|r: &mut UcReceipt| r.result = 5) as &dyn Fn(&mut UcReceipt)),
        ("high word 20", &|r: &mut UcReceipt| r.result = (20 << 32) | 1),
        ("code 0", &|r: &mut UcReceipt| r.result = 21 << 32),
        ("code 22", &|r: &mut UcReceipt| r.result = (21 << 32) | 22),
        ("tag on STALE", &|r: &mut UcReceipt| r.code = UC_STALE),
        ("tag on GRANTED", &|r: &mut UcReceipt| r.code = UC_GRANTED),
        ("tag on RELEASED", &|r: &mut UcReceipt| r.code = UC_RELEASED),
        ("tag on CANCELLED", &|r: &mut UcReceipt| r.code = UC_CANCELLED),
        ("tag on APPLIED", &|r: &mut UcReceipt| r.code = UC_APPLIED),
        ("generation 0", &|r: &mut UcReceipt| r.generation = 0),
    ] {
        assert_eq!(tamper(edit).err(), Some(UC_INVALID), "{what}");
    }
    // Code 21 on a live lane restores.
    assert!(tamper(&|r: &mut UcReceipt| r.result = (21 << 32) | 21).is_ok());
    // An applied create that requested the id (21 << 32) | 1 restores (its result is its id).
    let mut h2 = host();
    let id = (21u64 << 32) | 1;
    assert_eq!(h2.admit(command(UC_CREATE, id, 1, 1, create_ship(id, 0)), 0).code, UC_ACCEPTED);
    h2.step(0).unwrap();
    assert_eq!(h2.lanes[&id].receipt.unwrap().result, id);
    assert!(checkpoint::decode(&fresh, &checkpoint::encode(&h2), 0).is_ok());
    // Lane 0 with a tagged DENIED.
    let mut bad = host();
    bad.lanes.insert(
        0,
        crate::host::Lane {
            seq: 1,
            request: 1,
            receipt: Some(UcReceipt { lane: 0, request_id: 1, tick: 0, code: UC_DENIED, generation: 1, result: (21 << 32) | 1, ..Default::default() }),
        },
    );
    assert_eq!(checkpoint::decode(&fresh, &checkpoint::encode(&bad), 0).err(), Some(UC_INVALID));
}

/// §8.1 "The watermark" (unbound): a tick of more than 128 events (a full caller queue with quantum events, and many
/// ships' stage-3q events) is checkpointed and restored, restore-equal; the watermark advances by exactly the events.
#[test]
fn a_tick_of_more_than_128_events_round_trips() {
    let mut h = host();
    // Tick 1: 40 ships, each piloted, spooled and targeted (4 commands each would exceed 128): 32 ships × 4 = 128.
    let mut c = vec![];
    for i in 0..32u64 {
        let id = 100 + i;
        c.push(command(UC_CREATE, id, 1, 1, create_ship(id, 1_000_000 + i as i64 * 10_000)));
        c.push(command(UC_PILOT, id, 2, 1, pilot()));
        c.push(command(UC_QUANTUM, id, 3, 1, order(7, UC_QT_SPOOL, 0)));
        c.push(command(UC_QUANTUM, id, 4, 1, order(7, UC_QT_TARGET, 1)));
    }
    for x in c {
        assert_eq!(h.admit(x, 0).code, UC_ACCEPTED);
    }
    h.step(0).unwrap();
    // Run until the spool and calibration finish: tick 300 (32 QT_CALIBRATED) and 318 (32 QT_SPOOLED); then at 319
    // retarget every ship (32 QT_CALIBRATION_LOST at stage 1) and Engage 0 (refused 3): with the 3q steps, > 128.
    while h.tick < 318 {
        h.step(0).unwrap();
    }
    let mut seq = 5;
    for i in 0..32u64 {
        let id = 100 + i;
        let mut x = command(UC_QUANTUM, id, seq, 319, order(7, UC_QT_TARGET, 1));
        x.header.request_id = seq;
        assert_eq!(h.admit(x, 0).code, UC_ACCEPTED);
        let mut e = command(UC_QUANTUM, id, seq + 1, 319, order(7, UC_QT_UNSPOOL, 0));
        e.header.request_id = seq + 1;
        assert_eq!(h.admit(e, 0).code, UC_ACCEPTED);
        let mut s = command(UC_QUANTUM, id, seq + 2, 319, order(7, UC_QT_SPOOL, 0));
        s.header.request_id = seq + 2;
        assert_eq!(h.admit(s, 0).code, UC_ACCEPTED);
        let mut t = command(UC_QUANTUM, id, seq + 3, 319, order(7, UC_QT_TARGET, 1));
        t.header.request_id = seq + 3;
        assert_eq!(h.admit(t, 0).code, UC_ACCEPTED);
    }
    seq += 4;
    let _ = seq;
    let before = h.watermark;
    h.step(0).unwrap();
    let events = h.latest().events.len() as u64;
    println!("tick 319 publishes {events} events");
    assert!(events > 128, "{events}");
    assert!(events <= UC_EVENTS_PER_TICK_MAX);
    assert_eq!(h.watermark, before + events);
    let fresh = host();
    let mut r = checkpoint::decode(&fresh, &checkpoint::encode(&h), 0).unwrap();
    assert!(r.latest().events.is_empty(), "the restored publication's transient arrays are empty");
    assert_eq!((r.tick, r.watermark, r.world.state_hash()), (h.tick, h.watermark, h.world.state_hash()));
    h.step(0).unwrap();
    r.step(0).unwrap();
    assert_eq!((r.latest().events.clone(), r.world.state_hash()), (h.latest().events.clone(), h.world.state_hash()));
}

/// The counter exhaustion policy (§8.1), one test per counter: a call whose completion could exhaust the tick, the
/// watermark or the serial is refused before any mutation (the host's checkpoint encoding and pending queue unchanged);
/// a watermark exactly `u64::MAX − UC_EVENTS_PER_TICK_MAX` steps once, checkpoints and restores, then refuses.
#[test]
fn the_counter_exhaustion_policy() {
    let mut h = host();
    assert_eq!(h.admit(command(UC_CREATE, 1, 1, 1, create_ship(1, 1_000_000)), 0).code, UC_ACCEPTED);
    let check = |h: &Host, n: u64| {
        let before = (checkpoint::encode(h), h.pending.clone());
        let r = h.preflight(n, None);
        assert_eq!((checkpoint::encode(h), h.pending.clone()), before, "nothing changed");
        r
    };
    assert_eq!(check(&h, 1), Ok(()));
    // The tick.
    h.tick = u64::MAX - 1;
    assert_eq!(check(&h, 1), Ok(()), "the step to u64::MAX exhausts nothing");
    assert_eq!(check(&h, 2), Err(UC_INVALID));
    h.tick = 0;
    // The watermark.
    h.watermark = u64::MAX - UC_EVENTS_PER_TICK_MAX;
    assert_eq!(check(&h, 1), Ok(()));
    assert_eq!(check(&h, 2), Err(UC_INVALID));
    h.watermark = 0;
    // The serial (one publication kept for uc_stop).
    h.cursor.serial = u64::MAX - 2;
    assert_eq!(check(&h, 1), Ok(()));
    assert_eq!(check(&h, 2), Err(UC_INVALID));
    h.cursor.serial = 1;
    // A bound session's registrar final tick, origin + tick.
    assert_eq!(h.preflight(1, Some(u64::MAX - 1)), Ok(()));
    assert_eq!(h.preflight(2, Some(u64::MAX - 1)), Err(UC_INVALID));
    // A restored watermark at exactly u64::MAX − UC_EVENTS_PER_TICK_MAX (at a tick whose bound admits it) steps one tick
    // that emits one event, checkpoints and restores, restore-equal, and refuses its following step.
    h.step(0).unwrap();
    h.tick = (u64::MAX - UC_EVENTS_PER_TICK_MAX) / UC_EVENTS_PER_TICK_MAX + 1;
    h.watermark = u64::MAX - UC_EVENTS_PER_TICK_MAX;
    let next = h.tick + 1;
    assert_eq!(h.admit(command(UC_QUANTUM, 1, 2, next, order(7, UC_QT_SPOOL, 0)), 0).code, UC_ACCEPTED);
    let fresh = host();
    let mut r = checkpoint::decode(&fresh, &checkpoint::encode(&h), 0).unwrap();
    r.preflight(1, None).unwrap();
    r.step(0).unwrap();
    assert_eq!(r.latest().events.len(), 1, "one event: the order's (STALE: no pilot)");
    assert_eq!(r.watermark, u64::MAX - UC_EVENTS_PER_TICK_MAX + 1);
    let again = checkpoint::decode(&fresh, &checkpoint::encode(&r), 0).unwrap();
    assert_eq!((again.tick, again.watermark, again.world.state_hash()), (r.tick, r.watermark, r.world.state_hash()));
    assert_eq!(again.preflight(1, None), Err(UC_INVALID), "the following step is refused");
    let before = checkpoint::encode(&again);
    let _ = again.preflight(1, None);
    assert_eq!(checkpoint::encode(&again), before);
}

/// Through the C ABI: a session restored at tick `u64::MAX − 1` steps once (to `u64::MAX`, where `uc_schedule` reports
/// no next tick), checkpoints and restores; its next step is refused `UC_INVALID` and the session is terminal
/// (`uc_status`'s terminal error); `uc_run_corpus` the same, before its first admission or row.
#[test]
fn the_last_tick_through_the_abi() {
    use crate::*;
    use std::ptr;
    let config = route_config();
    let (mut s, mut t) = (ptr::null_mut(), ptr::null_mut());
    assert_eq!(unsafe { uc_create(&config, &mut s) }, UC_OK);
    let mut len = 0;
    assert_eq!(unsafe { uc_checkpoint(s, ptr::null_mut(), 0, &mut len) }, UC_TOO_SMALL);
    let mut bytes = vec![0u8; len as usize];
    assert_eq!(unsafe { uc_checkpoint(s, bytes.as_mut_ptr(), len, &mut len) }, UC_OK);
    // The tick field follows the magic, the rules version, the model tag and three 32-byte identities.
    let at = 8 + 4 + 4 + 96;
    bytes[at..at + 8].copy_from_slice(&(u64::MAX - 1).to_le_bytes());
    assert_eq!(unsafe { uc_restore(s, bytes.as_ptr(), bytes.len() as u32) }, UC_OK);
    assert_eq!(unsafe { uc_step(s, 1) }, UC_OK);
    let mut sched = UcSchedule::default();
    assert_eq!(unsafe { uc_schedule(s, &mut sched) }, UC_OK);
    assert_eq!((sched.sealed_tick, sched.next_tick, sched.next_deadline_ns), (u64::MAX, 0, 0));
    let mut len = 0;
    assert_eq!(unsafe { uc_checkpoint(s, ptr::null_mut(), 0, &mut len) }, UC_TOO_SMALL);
    let mut last = vec![0u8; len as usize];
    assert_eq!(unsafe { uc_checkpoint(s, last.as_mut_ptr(), len, &mut len) }, UC_OK);
    assert_eq!(unsafe { uc_create(&config, &mut t) }, UC_OK);
    assert_eq!(unsafe { uc_restore(t, last.as_ptr(), last.len() as u32) }, UC_OK);
    // The next step is refused, and the session terminal.
    assert_eq!(unsafe { uc_step(s, 1) }, UC_INVALID);
    let mut st = UcStatus::default();
    assert_eq!(unsafe { uc_status(s, &mut st) }, UC_OK);
    assert_eq!(st.terminal_error, UC_INVALID);
    assert_eq!(unsafe { uc_step(s, 1) }, UC_POISONED);
    // uc_run_corpus on the other: a due command, nothing admitted, no row written.
    let mut row = UcCorpusTick { tick: 77, ..Default::default() };
    let cmd = UcCorpusCommand { admit_after: u64::MAX, command: command(UC_CREATE, 1, 1, 0, create_ship(1, 0)) };
    assert_eq!(unsafe { uc_run_corpus(t, &cmd, 1, 1, &mut row, 1) }, UC_INVALID);
    assert_eq!(row.tick, 77, "no row written");
    let mut st = UcStatus::default();
    assert_eq!(unsafe { uc_status(t, &mut st) }, UC_OK);
    assert_eq!((st.terminal_error, st.pending), (UC_INVALID, 0));
    for x in [s, t] {
        assert_eq!(unsafe { uc_stop(x) }, UC_OK);
        assert_eq!(unsafe { uc_destroy(x) }, UC_OK);
    }
}

// ---- Helpers for the tests below ----

use std::sync::Arc;
use uc_protocol::PersistId;
use uc_rules::quantum::Phase;

/// A quantum order by `pilot` at `epoch`.
fn order_at(pilot: u64, epoch: u64, action: u32, destination: u32) -> [u64; 12] {
    let mut w = order(pilot, action, destination);
    w[1] = epoch;
    w
}
/// `UC_CREATE` words for a ship of `content` in `frame` at `pos_mm`, at rest (identity orientation).
fn ship_at(frame: u32, content: u32, pos_mm: [i64; 3]) -> [u64; 12] {
    crate::host::create_words(UC_KIND_SHIP, frame, content, pos_mm, [0; 3])
}
/// Admit every command into `h`, each accepted.
#[track_caller]
fn admit_all(h: &mut Host, commands: impl IntoIterator<Item = UcCommand>) {
    for c in commands {
        let a = h.admit(c, 0);
        assert_eq!(a.code, UC_ACCEPTED, "{c:?}");
    }
}
fn quantum_of(h: &Host, id: u64) -> uc_rules::quantum::QuantumState {
    h.world.entities()[&PersistId(id)].ship.as_ref().unwrap().quantum
}
/// Step `h` until ship `id` is Spooled and calibrated.
#[track_caller]
fn step_until_ready(h: &mut Host, id: u64, limit: u64) {
    h.step(0).unwrap();
    for _ in 0..limit {
        let q = quantum_of(h, id);
        if q.phase == Phase::Spooled && q.sample.requirement > 0 && q.calibration >= q.sample.requirement {
            return;
        }
        h.step(0).unwrap();
    }
    panic!("ship {id} not ready: {:?}", quantum_of(h, id));
}
/// The receipt the latest publication holds for `(lane, request)`.
#[track_caller]
fn published(h: &Host, lane: u64, request: u64) -> UcReceipt {
    *h.latest().receipts.iter().find(|r| r.lane == lane && r.request_id == request).expect("a published receipt")
}
/// Replace `h`'s world by its own state with `edit` applied, restored at the current tick (a state the rules validate).
fn edit_world(h: &mut Host, edit: impl FnOnce(&mut uc_rules::encoding::Decoded)) {
    let mut d = uc_rules::encoding::decode(&h.world.encode()).unwrap();
    edit(&mut d);
    let bytes = uc_rules::encoding::encode(&d.registry, d.entities.iter());
    h.world = uc_rules::World::restore(h.world.content().clone(), h.world.seed(), &bytes, h.tick).unwrap();
}
/// Read the latest publication after `since` through the C ABI, with buffers sized by a probe: the return code (`UC_OK`
/// or `UC_RESYNC`), the header and the receipts.
unsafe fn read_after(s: *mut crate::UcSession, since: &UcCursor) -> (u32, UcPublication, Vec<UcReceipt>) {
    use crate::uc_read;
    let mut h = UcPublication::default();
    let probe = UcBuffers::empty();
    assert_eq!(unsafe { uc_read(s, since, &probe, &mut h) }, UC_TOO_SMALL);
    let mut frames = vec![UcFrame::default(); h.frame_count as usize];
    let mut entities = vec![UcEntityView::default(); h.entity_count as usize];
    let mut receipts = vec![UcReceipt::default(); h.receipt_count as usize];
    let mut events = vec![UcEvent::default(); h.event_count as usize];
    let mut tombstones = vec![UcTombstone::default(); h.tombstone_count as usize];
    let mut motions = vec![UcMotion::default(); h.motion_count as usize];
    let mut actuations = vec![UcActuation::default(); h.actuation_count as usize];
    let mut quantums = vec![UcQuantum::default(); h.quantum_count as usize];
    let mut b = UcBuffers::empty();
    (b.frames, b.frame_capacity) = (frames.as_mut_ptr(), frames.len() as u32);
    (b.entities, b.entity_capacity) = (entities.as_mut_ptr(), entities.len() as u32);
    (b.receipts, b.receipt_capacity) = (receipts.as_mut_ptr(), receipts.len() as u32);
    (b.events, b.event_capacity) = (events.as_mut_ptr(), events.len() as u32);
    (b.tombstones, b.tombstone_capacity) = (tombstones.as_mut_ptr(), tombstones.len() as u32);
    (b.motions, b.motion_capacity) = (motions.as_mut_ptr(), motions.len() as u32);
    (b.actuations, b.actuation_capacity) = (actuations.as_mut_ptr(), actuations.len() as u32);
    (b.quantums, b.quantum_capacity) = (quantums.as_mut_ptr(), quantums.len() as u32);
    let mut out = UcPublication::default();
    let rc = unsafe { uc_read(s, since, &b, &mut out) };
    receipts.truncate(out.receipt_count as usize);
    (rc, out, receipts)
}
/// Restore checkpoint `bytes` into a fresh session through the C ABI; a reader holding `cursor` (the writer's) is told
/// to resync, and then recovers `lane`'s receipt with `uc_lane_receipt`.
unsafe fn recover_through_a_fresh_session(bytes: &[u8], cursor: &UcCursor, lane: u64) -> UcReceipt {
    use crate::*;
    let mut s = ptr::null_mut();
    assert_eq!(unsafe { uc_create(&route_config(), &mut s) }, UC_OK);
    assert_eq!(unsafe { uc_restore(s, bytes.as_ptr(), bytes.len() as u32) }, UC_OK);
    let (rc, _, receipts) = unsafe { read_after(s, cursor) };
    assert_eq!(rc, UC_RESYNC, "a reader of the writer's history resyncs");
    assert!(receipts.is_empty(), "the restored publication's transient arrays are empty");
    let mut r = UcReceipt::default();
    assert_eq!(unsafe { uc_lane_receipt(s, lane, &mut r) }, UC_OK);
    assert_eq!(unsafe { uc_destroy(s) }, UC_OK);
    r
}

/// A publication's whole record but the receiver's cursor and the wall-clock stamp (§8.2 "equal from `K + 1` on").
#[allow(clippy::type_complexity)]
fn whole(
    p: &crate::host::Publication,
) -> (
    UcPublication,
    Vec<UcFrame>,
    Vec<UcEntityView>,
    Vec<UcReceipt>,
    Vec<UcEvent>,
    Vec<UcTombstone>,
    Vec<UcMotion>,
    Vec<UcActuation>,
    Vec<UcQuantum>,
) {
    let mut header = p.header;
    (header.cursor, header.published_ns) = (UcCursor::default(), 0);
    (
        header,
        p.frames.clone(),
        p.entities.clone(),
        p.receipts.clone(),
        p.events.clone(),
        p.tombstones.clone(),
        p.motions.clone(),
        p.actuations.clone(),
        p.quantums.clone(),
    )
}
/// §8.2's restore-equal at `K` (code review r3, finding 4): the receiver's republished views (frames, entities, motions,
/// actuations, quantum views), tick, watermark and state hash equal the reference's latest; every lane's recoverable
/// receipt equal; the cursor the receiver's own (its epoch, its previous revision + 1); the event, receipt and tombstone
/// arrays empty.
#[track_caller]
fn restore_equal_at(reference: &Host, receiver: &Host, previous: UcCursor) {
    let (a, b) = (reference.latest(), receiver.latest());
    let views = |p: &crate::host::Publication| {
        let h = p.header;
        ((h.tick, h.event_watermark, h.state_hash), p.frames.clone(), p.entities.clone(), p.motions.clone(), p.actuations.clone(), p.quantums.clone())
    };
    assert_eq!(views(b), views(a), "the views at K = {}", reference.tick);
    assert_eq!((receiver.tick, receiver.watermark), (reference.tick, reference.watermark));
    let receipts = |h: &Host| h.lanes.iter().map(|(l, x)| (*l, x.receipt)).collect::<Vec<_>>();
    assert_eq!(receipts(receiver), receipts(reference), "lane receipts at K");
    let c = b.header.cursor;
    assert_eq!((c.epoch, c.revision), (previous.epoch, previous.revision + 1), "the receiver's cursor");
    assert!(b.events.is_empty() && b.receipts.is_empty() && b.tombstones.is_empty(), "transient arrays at K");
}

// ---- §8.1 "Refusal receipts": the codes the corpus cannot produce ----

/// §12 "Refusal receipts across a checkpoint" for the codes the corpus cannot leave as a lane's latest receipt: 14 and
/// 20 need forged or extreme states, and the corpus's code 2 is always followed in its tick by its lane's Target and
/// Engage (`uc-conformance`'s `quantum_refusal_receipts_recover_through_a_checkpoint` covers the others). Each produced by
/// execution in the host, published `DENIED` with `(21 << 32) | code` on its lane with the ship's generation; a
/// checkpoint right after it restores into a fresh session, where a reader resyncs and `uc_lane_receipt` returns the
/// published words. Code 2: Spooled without a target. Code 14: both epochs exhausted (a restored state), the departure
/// reframe refused. Code 20: a passenger whose upward walk leaves the admitted range at its carrier's link.
#[test]
fn refusals_two_fourteen_and_twenty_recover_through_a_checkpoint() {
    // 14.
    let mut h = host();
    admit_all(&mut h, [
        command(UC_CREATE, 1, 1, 1, ship_at(5, 1, [1_000_000, 0, 0])),
        command(UC_PILOT, 1, 2, 1, pilot()),
        command(UC_QUANTUM, 1, 3, 1, order(7, UC_QT_SPOOL, 0)),
        command(UC_QUANTUM, 1, 4, 1, order(7, UC_QT_TARGET, 1)),
    ]);
    step_until_ready(&mut h, 1, 400);
    let own = h.world.entities()[&PersistId(1)].ship.as_ref().unwrap().frame;
    edit_world(&mut h, |d| {
        d.entities.get_mut(&PersistId(1)).unwrap().membership = u64::MAX;
        d.registry.frames.get_mut(&own).unwrap().epoch = u64::MAX;
    });
    // 20: the carrier 9.2 × 10¹⁵ m out in the star frame, the passenger 3 × 10¹³ m beyond it in its frame.
    let t = h.tick + 1;
    admit_all(&mut h, [command(UC_CREATE, 2, 1, t, ship_at(2, 0, [9_200_000_000_000_000_000, 0, 0]))]);
    h.step(0).unwrap();
    let carrier = h.world.entities()[&PersistId(2)].ship.as_ref().unwrap().frame;
    let t = h.tick + 1;
    admit_all(&mut h, [
        command(UC_CREATE, 3, 1, t, ship_at(carrier, 1, [30_000_000_000_000_000, 0, 0])),
        command(UC_PILOT, 3, 2, t, pilot()),
        command(UC_QUANTUM, 3, 3, t, order(7, UC_QT_SPOOL, 0)),
        command(UC_QUANTUM, 3, 4, t, order(7, UC_QT_TARGET, 1)),
        // 2: Spooled, with no target.
        command(UC_CREATE, 4, 1, t, ship_at(5, 1, [1_200_000, 0, 0])),
        command(UC_PILOT, 4, 2, t, pilot()),
        command(UC_QUANTUM, 4, 3, t, order(7, UC_QT_SPOOL, 0)),
    ]);
    for _ in 0..320 {
        h.step(0).unwrap();
    }
    assert_eq!((quantum_of(&h, 3).phase, quantum_of(&h, 4).phase), (Phase::Spooled, Phase::Spooled));
    let t = h.tick + 1;
    admit_all(&mut h, [
        command(UC_QUANTUM, 1, 5, t, order(7, UC_QT_ENGAGE, 0)),
        command(UC_QUANTUM, 3, 5, t, order(7, UC_QT_ENGAGE, 0)),
        command(UC_QUANTUM, 4, 4, t, order(7, UC_QT_ENGAGE, 0)),
    ]);
    h.step(0).unwrap();
    let bytes = checkpoint::encode(&h);
    let cursor = h.latest().header.cursor;
    for (lane, request, code) in [(4u64, 4u64, 2u64), (1, 5, 14), (3, 5, 20)] {
        let r = published(&h, lane, request);
        assert_eq!((r.code, r.result, r.generation), (UC_DENIED, (21 << 32) | code, 1), "lane {lane}");
        assert_eq!(h.lanes[&lane].receipt, Some(r), "the lane's latest receipt");
        assert_eq!(unsafe { recover_through_a_fresh_session(&bytes, &cursor, lane) }, r, "code {code} recovered");
    }
}

// ---- §4.4, §8.1: the pilot handoff and the watermark in a bound session ----

/// A registrar with `seats` and a session on the route bundle bound to it as `actor`.
unsafe fn bound(seats: &[UcSeatSpec], actor: u64) -> (u64, *mut crate::UcSession) {
    use crate::*;
    let mut token = 0;
    assert_eq!(unsafe { uc_registrar_create(0, seats.as_ptr(), seats.len() as u32, &mut token) }, UC_OK);
    let config = UcConfig { registrar: token, actor, ..route_config() };
    let mut s = ptr::null_mut();
    assert_eq!(unsafe { uc_create(&config, &mut s) }, UC_OK);
    (token, s)
}
unsafe fn submit(s: *mut crate::UcSession, c: UcCommand) -> u32 {
    let mut a = UcAdmission::default();
    assert_eq!(unsafe { crate::uc_submit(s, &c, 1, &mut a) }, UC_OK);
    a.code
}
unsafe fn grant(s: *mut crate::UcSession, operation: u32, id: u64, seat: u64, epoch: u64) {
    let c = UcGrantCommand { request_id: id, operation, kind: UC_SEAT, resource: seat, epoch, ..Default::default() };
    let mut a = UcGrantAdmission::default();
    assert_eq!(unsafe { crate::uc_grant_submit(s, &c, &mut a) }, UC_OK);
    assert_eq!(a.code, UC_ACCEPTED);
}
/// The host behind a session (in-process: the tests below read what the ABI publishes without copying it out).
unsafe fn host_of<'a>(s: *mut crate::UcSession) -> std::sync::MutexGuard<'a, Host> {
    unsafe { (&(*s).shared).host.lock().unwrap() }
}

/// §12 "The pilot handoff" (review r8, finding 6) through the bound ABI: a `UC_QUANTUM` naming another actor is refused
/// at admission; the configured actor's release and reacquisition of the pilot seat during a leg gives it a new epoch
/// (the registrar's transitions, applied by the host): its Abort under the old epoch is `STALE` (result 0), under the
/// new one `APPLIED`, and the leg ran on throughout.
#[test]
fn a_bound_pilot_hands_off_during_a_leg() {
    unsafe {
        use crate::*;
        let seat = UcSeatSpec { seat: 17, ship: 4, pilot: 1, ..Default::default() };
        let (token, s) = bound(&[seat], 1);
        let next = |s: *mut UcSession| host_of(s).tick + 1;
        let pilot_of = |s: *mut UcSession| {
            let p = host_of(s).world.entities()[&PersistId(4)].ship.as_ref().unwrap().pilot;
            (p.holder, p.epoch)
        };
        assert_eq!(submit(s, command(UC_CREATE, 4, 1, 1, ship_at(5, 1, [1_000_000, 0, 0]))), UC_ACCEPTED);
        assert_eq!(uc_step(s, 1), UC_OK);
        grant(s, UC_CLAIM, 1, 17, 0);
        assert_eq!(uc_step(s, 3), UC_OK);
        assert_eq!(pilot_of(s), (1, 1), "the registrar's claim");
        let t = next(s);
        assert_eq!(submit(s, command(UC_QUANTUM, 4, 2, t, order_at(1, 1, UC_QT_SPOOL, 0))), UC_ACCEPTED);
        assert_eq!(submit(s, command(UC_QUANTUM, 4, 3, t, order_at(1, 1, UC_QT_TARGET, 1))), UC_ACCEPTED);
        assert_eq!(uc_step(s, 330), UC_OK);
        let t = next(s);
        assert_eq!(submit(s, command(UC_QUANTUM, 4, 4, t, order_at(1, 1, UC_QT_ENGAGE, 0))), UC_ACCEPTED);
        assert_eq!(uc_step(s, 1), UC_OK);
        assert_eq!(host_of(s).latest().receipts[0].code, UC_APPLIED, "departed");
        // Another actor's order: refused at admission.
        let t = next(s);
        assert_eq!(submit(s, command(UC_QUANTUM, 4, 5, t, order_at(2, 1, UC_QT_ABORT, 0))), UC_BAD_COMMAND);
        // Release and reacquire during the leg: (0, 2), then (1, 3).
        grant(s, UC_RELEASE, 2, 17, 1);
        assert_eq!(uc_step(s, 3), UC_OK);
        assert_eq!(pilot_of(s), (0, 2));
        grant(s, UC_CLAIM, 3, 17, 2);
        assert_eq!(uc_step(s, 3), UC_OK);
        assert_eq!(pilot_of(s), (1, 3));
        let index = quantum_of(&host_of(s), 4).leg.expect("the leg keeps running").index;
        assert!(index > 5, "index {index}");
        let t = next(s);
        assert_eq!(submit(s, command(UC_QUANTUM, 4, 6, t, order_at(1, 1, UC_QT_ABORT, 0))), UC_ACCEPTED);
        assert_eq!(submit(s, command(UC_QUANTUM, 4, 7, t, order_at(1, 3, UC_QT_ABORT, 0))), UC_ACCEPTED);
        assert_eq!(uc_step(s, 1), UC_OK);
        {
            let h = host_of(s);
            let (old, new) = (published(&h, 4, 6), published(&h, 4, 7));
            assert_eq!((old.code, old.result), (UC_STALE, 0), "the old epoch's Abort");
            assert_eq!((new.code, new.result), (UC_APPLIED, 0), "the new epoch's Abort");
            assert_ne!(quantum_of(&h, 4).leg.unwrap().cut, 0, "cut");
        }
        assert_eq!(uc_destroy(s), UC_OK);
        assert_eq!(uc_registrar_destroy(token), UC_OK);
    }
}

/// §8.1 "The watermark", measured in a bound session (review r3, finding 2; review r4, findings 2–3; review r5,
/// finding 6): one tick with a full caller queue (128 quantum orders, among them Engage and Abort, whose extra events
/// follow), 64 registrar pilot transitions (other actors' seat claims, applied by the host as system commands outside the
/// caller capacity) and 32 ships' stage-3q `QT_SPOOLED` and `QT_CALIBRATED`. The tick's events counted by source: 128
/// caller command events, 64 registrar command events, 160 quantum events; their total, 352, exceeds the old
/// `128 × tick` bound for that one tick and stays within `UC_EVENTS_PER_TICK_MAX`; the watermark advances by exactly
/// it; `uc_checkpoint` and `uc_restore` are `UC_UNSUPPORTED` there.
///
/// The 64 ships that the session's own actor orders are given that actor as their pilot by the host's own trusted
/// path (`Host::submit_pilot`, the registrar's transition): one actor holds one seat at a time, so the registrar alone
/// cannot seat it in 64 ships.
#[test]
fn the_watermark_measured_in_a_bound_session() {
    unsafe {
        use crate::*;
        use uc_rules::grants::{Action as GrantAction, Request, Resource};
        // Seats 1000 + j for the ships 101 + j, claimed later by actors 200 + j.
        let seats: Vec<UcSeatSpec> =
            (0..64u64).map(|j| UcSeatSpec { seat: 1_000 + j, ship: 101 + j, pilot: 1, ..Default::default() }).collect();
        let (token, s) = bound(&seats, 1);
        // Tick 1: 128 creates (the caller capacity): A = 1..=32 and C = 41..=72 (zero-delay twins, the actor's own) and
        // B = 101..=164 (seated by the registrar later); A and C piloted by actor 1.
        let mut creates = vec![];
        for i in 0..32i64 {
            creates.push(command(UC_CREATE, 1 + i as u64, 1, 1, ship_at(5, 1, [1_000_000 + i * 10_000, 0, 0])));
            creates.push(command(UC_CREATE, 41 + i as u64, 1, 1, ship_at(5, 1, [2_000_000 + i * 10_000, 0, 0])));
        }
        for j in 0..64i64 {
            creates.push(command(UC_CREATE, 101 + j as u64, 1, 1, ship_at(5, 0, [3_000_000 + j * 10_000, 0, 0])));
        }
        for c in creates {
            assert_eq!(submit(s, c), UC_ACCEPTED);
        }
        {
            let mut h = host_of(s);
            for id in (1..=32).chain(41..=72) {
                h.submit_pilot(id, 1, 1, 1, false);
            }
        }
        let orders = |ids: std::ops::RangeInclusive<u64>, seq: u64, tick: u64, action: u32, dest: u32| {
            ids.map(move |id| command(UC_QUANTUM, id, seq, tick, order_at(1, 1, action, dest))).collect::<Vec<_>>()
        };
        assert_eq!(uc_step(s, 1), UC_OK);
        // C: Spool and Target at 2 (calibrated at 301, Spooled at 319). A: Spool at 13, Target at 31: both end at 330.
        for c in orders(41..=72, 2, 2, UC_QT_SPOOL, 0).into_iter().chain(orders(41..=72, 3, 2, UC_QT_TARGET, 1)) {
            assert_eq!(submit(s, c), UC_ACCEPTED);
        }
        assert_eq!(uc_step(s, 11), UC_OK);
        for c in orders(1..=32, 2, 13, UC_QT_SPOOL, 0) {
            assert_eq!(submit(s, c), UC_ACCEPTED);
        }
        assert_eq!(uc_step(s, 18), UC_OK);
        for c in orders(1..=32, 3, 31, UC_QT_TARGET, 1) {
            assert_eq!(submit(s, c), UC_ACCEPTED);
        }
        assert_eq!(uc_step(s, 328 - 30), UC_OK);
        assert_eq!(host_of(s).tick, 328);
        // B: 64 other actors claim their seats now; the registrar decides them at 329 and the host queues their pilot
        // transitions for 330.
        {
            let binding = (&(*s).shared).binding.as_ref().unwrap();
            for j in 0..64u64 {
                let r = Request { actor: 200 + j, id: 1, target: Resource::Seat(1_000 + j), epoch: 0, action: GrantAction::Claim };
                assert_eq!(binding.registrar.submit(r).unwrap().code, UC_ACCEPTED);
            }
        }
        assert_eq!(uc_step(s, 1), UC_OK);
        assert_eq!(host_of(s).pending.iter().filter(|c| crate::host::is_system(c)).count(), 64, "64 registrar transitions queued for 330");
        // The full caller queue for 330: each C ship's Engage, Abort (index 0), Target (4) and Abort (15).
        let mut queue = vec![];
        for id in 41..=72u64 {
            queue.push(command(UC_QUANTUM, id, 4, 330, order_at(1, 1, UC_QT_ENGAGE, 0)));
            queue.push(command(UC_QUANTUM, id, 5, 330, order_at(1, 1, UC_QT_ABORT, 0)));
            queue.push(command(UC_QUANTUM, id, 6, 330, order_at(1, 1, UC_QT_TARGET, 0)));
            queue.push(command(UC_QUANTUM, id, 7, 330, order_at(1, 1, UC_QT_ABORT, 0)));
        }
        for c in queue {
            assert_eq!(submit(s, c), UC_ACCEPTED);
        }
        assert_eq!(submit(s, command(UC_QUANTUM, 1, 4, 330, order_at(1, 1, UC_QT_ABORT, 0))), UC_FULL, "the caller queue is full");
        let before = host_of(s).watermark;
        assert_eq!(uc_step(s, 1), UC_OK);
        let h = host_of(s);
        assert_eq!(h.tick, 330);
        let events = &h.latest().events;
        let caller = events.iter().filter(|e| e.code < 64 && e.request_id != 0).count() as u64;
        let registrar = events.iter().filter(|e| e.code < 64 && e.request_id == 0).count() as u64;
        let quantum = events.iter().filter(|e| e.code >= 64).count() as u64;
        let count = |code: u32| events.iter().filter(|e| e.code == code).count();
        println!("tick 330: {caller} caller, {registrar} registrar, {quantum} quantum events");
        assert_eq!((caller, registrar, quantum), (128, 64, 160));
        assert_eq!(
            [UC_QT_DEPARTED, UC_QT_ABORTED, UC_QT_DROPPED, UC_QT_SPOOLED, UC_QT_CALIBRATED].map(count),
            [32, 32, 32, 32, 32]
        );
        let total = caller + registrar + quantum;
        assert!(total > 128 && total <= UC_EVENTS_PER_TICK_MAX);
        assert_eq!((h.watermark - before, h.latest().header.event_watermark), (total, h.watermark));
        for j in 0..64u64 {
            let p = h.world.entities()[&PersistId(101 + j)].ship.as_ref().unwrap().pilot;
            assert_eq!((p.holder, p.epoch), (200 + j, 1));
        }
        drop(h);
        let mut len = 0;
        assert_eq!(uc_checkpoint(s, ptr::null_mut(), 0, &mut len), UC_UNSUPPORTED);
        let bytes = checkpoint::encode(&host_of(s));
        assert_eq!(uc_restore(s, bytes.as_ptr(), bytes.len() as u32), UC_UNSUPPORTED);
        assert_eq!(uc_destroy(s), UC_OK);
        assert_eq!(uc_registrar_destroy(token), UC_OK);
    }
}

// ---- §8.2: malformed and forged checkpoints through `uc_restore` ----

/// A checkpoint with its registry re-encoded after `edit` and its tick set to `tick` (the registry is length-prefixed
/// after the magic, the rules version, the model tag, three identities, the tick and the watermark).
fn forge(bytes: &[u8], tick: u64, edit: impl FnOnce(&mut uc_rules::encoding::Decoded)) -> Vec<u8> {
    let at = 8 + 4 + 4 + 96;
    let len = u64::from_le_bytes(bytes[at + 16..at + 24].try_into().unwrap()) as usize;
    let mut d = uc_rules::encoding::decode(&bytes[at + 24..at + 24 + len]).unwrap();
    edit(&mut d);
    let registry = uc_rules::encoding::encode(&d.registry, d.entities.iter());
    let mut out = bytes[..at].to_vec();
    out.extend(tick.to_le_bytes());
    out.extend(&bytes[at + 8..at + 16]);
    out.extend((registry.len() as u64).to_le_bytes());
    out.extend(&registry);
    out.extend(&bytes[at + 24 + len..]);
    out
}
unsafe fn checkpoint_of(s: *mut crate::UcSession) -> Vec<u8> {
    use crate::*;
    let mut len = 0;
    assert_eq!(unsafe { uc_checkpoint(s, ptr::null_mut(), 0, &mut len) }, UC_TOO_SMALL);
    let mut bytes = vec![0u8; len as usize];
    assert_eq!(unsafe { uc_checkpoint(s, bytes.as_mut_ptr(), len, &mut len) }, UC_OK);
    bytes
}
/// `uc_restore` of `bytes` into the live receiver `r`: refused `UC_INVALID` with the receiver unchanged (its checkpoint
/// byte for byte), not terminal, and still stepping afterwards.
#[track_caller]
fn refused_through_the_abi(r: *mut crate::UcSession, bytes: &[u8], what: &str) {
    use crate::*;
    let before = unsafe { checkpoint_of(r) };
    assert_eq!(unsafe { uc_restore(r, bytes.as_ptr(), bytes.len() as u32) }, UC_INVALID, "{what}");
    assert_eq!(unsafe { checkpoint_of(r) }, before, "{what}: the receiver unchanged");
    let mut st = UcStatus::default();
    assert_eq!(unsafe { uc_status(r, &mut st) }, UC_OK);
    assert_eq!((st.terminal_error, st.stopped), (0, 0), "{what}: the receiver survives");
}

/// §12 "Malformed historical inputs" and "Restore" (code review r3, finding 3), through `uc_restore`: a Transit
/// checkpoint of the route fixture's leg (departed at 391, five ticks on) with one field forged at a time (an all-zero
/// and a non-canonical `origin_q`, an `origin_pos` and a `start` one s-unit beyond F4's range, `departure_tick` 0 and
/// `K + 1`, an `origin_frame` naming no frame and naming a ship frame, a future cut, the forged early departure at 390)
/// is refused `UC_INVALID`, and the receiving session (a live one with its own ship) survives each refusal unchanged and
/// still steps; the unforged checkpoint restores.
#[test]
fn malformed_checkpoints_are_refused_through_the_abi() {
    use crate::*;
    use uc_rules::position::MAX;
    let config = route_config();
    let mut s = ptr::null_mut();
    assert_eq!(unsafe { uc_create(&config, &mut s) }, UC_OK);
    for c in [
        command(UC_CREATE, 1, 1, 1, ship_at(5, 0, [1_000_000, 0, 0])),
        command(UC_PILOT, 1, 2, 1, pilot()),
        command(UC_QUANTUM, 1, 3, 1, order(7, UC_QT_SPOOL, 0)),
        command(UC_QUANTUM, 1, 4, 1, order(7, UC_QT_TARGET, 1)),
    ] {
        assert_eq!(unsafe { submit(s, c) }, UC_ACCEPTED);
    }
    assert_eq!(unsafe { uc_step(s, 390) }, UC_OK);
    assert_eq!(unsafe { submit(s, command(UC_QUANTUM, 1, 5, 391, order(7, UC_QT_ENGAGE, 0))) }, UC_ACCEPTED);
    assert_eq!(unsafe { uc_step(s, 6) }, UC_OK);
    let k = 396;
    let own = unsafe { host_of(s) }.world.entities()[&PersistId(1)].ship.as_ref().unwrap().frame;
    let bytes = unsafe { checkpoint_of(s) };
    // The receiver: a live session of its own, mid-run.
    let mut r = ptr::null_mut();
    assert_eq!(unsafe { uc_create(&config, &mut r) }, UC_OK);
    assert_eq!(unsafe { submit(r, command(UC_CREATE, 3, 1, 1, ship_at(5, 1, [2_000_000, 0, 0]))) }, UC_ACCEPTED);
    assert_eq!(unsafe { uc_step(r, 10) }, UC_OK);
    type Edit = Box<dyn Fn(&mut uc_rules::quantum::Leg)>;
    let cases: Vec<(&str, u64, Edit)> = vec![
        ("an all-zero origin_q", k, Box::new(|l| l.origin_q = uc_rules::flight::Quat([0; 4]))),
        ("a non-canonical origin_q", k, Box::new(|l| l.origin_q = uc_rules::flight::Quat([0, 0, 0, 1 << 29]))),
        ("origin_pos beyond F4's range", k, Box::new(|l| l.origin_pos[0] = MAX + 1)),
        ("start beyond F4's range", k, Box::new(|l| l.start[0] = MAX + 1)),
        ("departure_tick 0", k, Box::new(|l| l.departure_tick = 0)),
        ("departure_tick K + 1", k, Box::new(|l| l.departure_tick = 397)),
        ("an origin_frame naming no frame", k, Box::new(|l| l.origin_frame = 99)),
        ("an origin_frame naming a ship frame", k, Box::new(move |l| l.origin_frame = own)),
        ("a future cut", k, Box::new(|l| l.cut = l.index + 1)),
        ("the forged early departure at 390", k - 1, Box::new(|l| l.departure_tick = 390)),
    ];
    for (what, tick, edit) in cases {
        let forged = forge(&bytes, tick, |d| {
            edit(d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().quantum.leg.as_mut().unwrap())
        });
        refused_through_the_abi(r, &forged, what);
    }
    assert_eq!(unsafe { uc_step(r, 1) }, UC_OK, "the receiver steps after every refusal");
    assert_eq!(unsafe { uc_restore(r, bytes.as_ptr(), bytes.len() as u32) }, UC_OK, "the unforged checkpoint restores");
    assert_eq!(unsafe { host_of(r) }.tick, k);
    for x in [s, r] {
        assert_eq!(unsafe { uc_destroy(x) }, UC_OK);
    }
}

/// §12 "Restore" (review r5, findings 1 and 7; code review r3, finding 3): a self-consistent Transit checkpoint whose
/// route crosses a **third** destination's obstruction sphere is refused by the re-run obstruction predicate, through
/// `uc_restore`. A bundle whose moon lies off the planet's spin axis (the moving moon of `quantum_arrival.rs`) is created
/// with `uc_create_with_pack`; a leg toward the planet departs at `k₀` with the moon's 50 km sphere clear of its route at
/// `q(k₀ − 1)`. Its checkpoint five ticks on restores; restated with the departure (and `K`) one tick later, the same
/// plan, pose, remainder and progress, the sphere is still clear: it restores (the control); restated `N` ticks later,
/// so that the departure's `q(k₀ − 1)` is the arrival tick's, where the moon's sphere covers `A`, every stored field is
/// as consistent as before but the route is obstructed: `UC_INVALID`, the receiver unchanged (the rules name the
/// obstruction).
#[test]
fn a_checkpoint_whose_route_crosses_a_third_sphere_is_refused() {
    use crate::*;
    const PLANET_X_MM: i64 = 12_850_457_093_000;
    const S: i128 = 3_600_000;
    let start = [PLANET_X_MM - 2_500_000_000, 0, 0];
    let setup = |submit_to: &mut dyn FnMut(UcCommand)| {
        for c in [
            command(UC_CREATE, 1, 1, 1, ship_at(2, 1, start)),
            command(UC_PILOT, 1, 2, 1, pilot()),
            command(UC_QUANTUM, 1, 3, 1, order(7, UC_QT_SPOOL, 0)),
            command(UC_QUANTUM, 1, 4, 1, order(7, UC_QT_TARGET, 1)),
        ] {
            submit_to(c);
        }
    };
    // The fixture's timeline: k₀ and the arrival tick k.
    let mut h = host();
    setup(&mut |c| assert_eq!(h.admit(c, 0).code, UC_ACCEPTED));
    step_until_ready(&mut h, 1, 400);
    let k0 = h.tick + 1;
    admit_all(&mut h, [command(UC_QUANTUM, 1, 5, k0, order(7, UC_QT_ENGAGE, 0))]);
    h.step(0).unwrap();
    while quantum_of(&h, 1).phase == Phase::Transit {
        h.step(0).unwrap();
    }
    let k = h.tick;
    // The moon's centre 49.9 km from A across the route at q(k), on the side the spin carries toward A.
    let a = [i128::from(PLANET_X_MM - 1_050_000_000) * S, 0, 0];
    let off = 49_900_000 * S;
    let w = &h.world;
    let clear = |c: [i128; 3]| (((c[0] - a[0]) as f64).powi(2) + (c[1] as f64).powi(2) + (c[2] as f64).powi(2)).sqrt() / S as f64;
    let (centre, before) = [1i128, -1]
        .into_iter()
        .map(|side| {
            let t = w.carry_position(2, [a[0], side * off, 0], 3, k).unwrap();
            (t, w.carry_position(3, t, 2, k0 - 1).unwrap())
        })
        .max_by(|x, y| clear(x.1).total_cmp(&clear(y.1)))
        .unwrap();
    assert!(before[0] < a[0] + 1_000_000_000 * S && clear(before) > 50_000_000.0, "clear of the route at q(k₀ − 1)");
    let mut bundle = toy::route_content().bundle().clone();
    for s in &mut bundle.sections {
        if let uc_pack::Body::World(w) = &mut s.body {
            w.frames[7].translation_um = centre.map(|c| (c / 3_600) as i64);
        }
    }
    let pack = bundle.encode().unwrap();
    let digest = *uc_pack::Bundle::decode(&pack).unwrap().1.as_bytes();
    let config = UcConfig { pack_digest: digest, ..route_config() };
    let session = || {
        let mut s = ptr::null_mut();
        assert_eq!(unsafe { uc_create_with_pack(&config, pack.as_ptr(), pack.len() as u32, &mut s) }, UC_OK);
        s
    };
    // The leg on the variant, through the ABI, departing at k₀; its checkpoint five ticks on.
    let s = session();
    setup(&mut |c| assert_eq!(unsafe { submit(s, c) }, UC_ACCEPTED));
    assert_eq!(unsafe { uc_step(s, (k0 - 1) as u32) }, UC_OK);
    assert_eq!(unsafe { submit(s, command(UC_QUANTUM, 1, 5, k0, order(7, UC_QT_ENGAGE, 0))) }, UC_ACCEPTED);
    assert_eq!(unsafe { uc_step(s, 6) }, UC_OK);
    let guard = unsafe { host_of(s) };
    let leg = quantum_of(&guard, 1).leg.expect("departed on the variant");
    drop(guard);
    assert_eq!((leg.departure_tick, leg.index), (k0, 6));
    let kk = k0 + 5;
    let bytes = unsafe { checkpoint_of(s) };
    let n = k - k0 + 1;
    let shifted = |by: u64| forge(&bytes, kk + by, |d| {
        d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().quantum.leg.as_mut().unwrap().departure_tick += by;
    });
    let r = session();
    assert_eq!(unsafe { uc_step(r, 3) }, UC_OK);
    assert_eq!(unsafe { uc_restore(r, bytes.as_ptr(), bytes.len() as u32) }, UC_OK, "the real checkpoint");
    let control = shifted(1);
    assert_eq!(unsafe { uc_restore(r, control.as_ptr(), control.len() as u32) }, UC_OK, "the clear-route control");
    let obstructed = shifted(n);
    refused_through_the_abi(r, &obstructed, "the route through the moon's sphere at q(k)");
    // The rules name the reason.
    let at = 8 + 4 + 4 + 96;
    let len = u64::from_le_bytes(obstructed[at + 16..at + 24].try_into().unwrap()) as usize;
    let content = unsafe { host_of(r) }.world.content().clone();
    let err = uc_rules::World::<uc_rules::Reference>::restore(content, uc_protocol::UniverseSeed(CORPUS_SEED), &obstructed[at + 24..at + 24 + len], kk + n)
        .err()
        .expect("refused");
    assert!(err.0.contains("obstruction"), "{}", err.0);
    for x in [s, r] {
        assert_eq!(unsafe { uc_destroy(x) }, UC_OK);
    }
}

// ---- §8.1: whole-call exhaustion through the ABI ----

/// §8.1 "The counter exhaustion policy", whole calls through the ABI (code review r3, finding 2): `uc_step(2)` and
/// `uc_run_corpus` over two ticks, each on a session with room for **exactly one** tick in one counter (the tick at
/// `u64::MAX − 1`, the watermark at `u64::MAX − UC_EVENTS_PER_TICK_MAX`, the serial at `u64::MAX − 2`, and for `uc_step`
/// a bound session's registrar final tick at `origin + tick = u64::MAX − 1`, its origin positive) and a command due on
/// that one tick. The two-tick call is refused `UC_INVALID` with nothing committed, not even its first tick: the host's
/// checkpoint encoding and queue are byte-identical (read in process), the corpus output rows untouched, and the
/// session terminal. Controls on the same setup: a one-tick call succeeds. (`uc_run_corpus` refuses a bound session
/// outright, so the registrar's counter is `uc_step`'s only.)
#[test]
fn whole_call_exhaustion_through_the_abi() {
    use crate::*;
    // For the registrar's counter, each session gets its own registrar whose clock a first session has run 3 ticks, so
    // its origin is positive (and a control's step to the end of time cannot move the next case's origin).
    let mut registrars = vec![];
    // A session with room for exactly one tick in `counter`, and a command due on that tick.
    let mut make = |counter: &str| -> (*mut UcSession, u64) {
        let config = if counter == "registrar" {
            let mut token = 0;
            let seat = UcSeatSpec { seat: 1, ship: 1, pilot: 1, ..Default::default() };
            assert_eq!(unsafe { uc_registrar_create(0, &seat, 1, &mut token) }, UC_OK);
            let mut first = ptr::null_mut();
            assert_eq!(unsafe { uc_create(&UcConfig { registrar: token, actor: 1, ..route_config() }, &mut first) }, UC_OK);
            assert_eq!(unsafe { uc_step(first, 3) }, UC_OK);
            registrars.push((token, first));
            UcConfig { registrar: token, actor: 2, ..route_config() }
        } else {
            route_config()
        };
        let mut s = ptr::null_mut();
        assert_eq!(unsafe { uc_create(&config, &mut s) }, UC_OK);
        let shared = unsafe { &(*s).shared };
        let mut h = shared.host.lock().unwrap();
        match counter {
            "tick" => h.tick = u64::MAX - 1,
            "watermark" => h.watermark = u64::MAX - UC_EVENTS_PER_TICK_MAX,
            "serial" => h.cursor.serial = u64::MAX - 2,
            _ => {
                let origin = shared.origin().unwrap();
                assert!(origin >= 1, "a positive origin");
                h.tick = u64::MAX - origin - 1;
            }
        }
        assert_eq!(h.preflight(1, shared.origin()), Ok(()), "{counter}: room for one tick");
        assert_eq!(h.preflight(2, shared.origin()), Err(UC_INVALID), "{counter}: not for two");
        let tick = h.tick;
        drop(h);
        (s, tick)
    };
    let create = |tick: u64| command(UC_CREATE, 9, 1, tick + 1, create_ship(9, 0));
    let snapshot = |s: *mut UcSession| {
        let h = unsafe { (&(*s).shared).host.lock().unwrap() };
        (checkpoint::encode(&h), h.pending.clone())
    };
    let terminal = |s: *mut UcSession| {
        let mut st = UcStatus::default();
        assert_eq!(unsafe { uc_status(s, &mut st) }, UC_OK);
        st.terminal_error
    };
    for counter in ["tick", "watermark", "serial", "registrar"] {
        // uc_step: the control, then the two-tick call.
        let (s, tick) = make(counter);
        assert_eq!(unsafe { submit(s, create(tick)) }, UC_ACCEPTED);
        assert_eq!(unsafe { uc_step(s, 1) }, UC_OK, "{counter}: one tick fits");
        unsafe { uc_destroy(s) };
        let (s, tick) = make(counter);
        assert_eq!(unsafe { submit(s, create(tick)) }, UC_ACCEPTED);
        let before = snapshot(s);
        assert_eq!(before.1.len(), 1, "the due command is queued");
        assert_eq!(unsafe { uc_step(s, 2) }, UC_INVALID, "{counter}: uc_step(2)");
        assert_eq!(snapshot(s), before, "{counter}: nothing committed, not even the first tick");
        assert_eq!(terminal(s), UC_INVALID, "{counter}: terminal");
        assert_eq!(unsafe { uc_step(s, 1) }, UC_POISONED);
        unsafe { uc_destroy(s) };
        if counter == "registrar" {
            continue;
        }
        // uc_run_corpus: the control, then the two-tick run, its output rows untouched.
        let (s, tick) = make(counter);
        let commands = [UcCorpusCommand { admit_after: tick, command: create(tick) }];
        let mut row = UcCorpusTick::default();
        assert_eq!(unsafe { uc_run_corpus(s, commands.as_ptr(), 1, 1, &mut row, 1) }, UC_OK, "{counter}: one tick fits");
        unsafe { uc_destroy(s) };
        let (s, tick) = make(counter);
        let commands = [UcCorpusCommand { admit_after: tick, command: create(tick) }];
        let sentinel = UcCorpusTick { tick: 0xDEAD_BEEF, state_hash: [0x5A; 32], ..Default::default() };
        let mut rows = [sentinel; 2];
        let before = snapshot(s);
        assert_eq!(unsafe { uc_run_corpus(s, commands.as_ptr(), 1, 2, rows.as_mut_ptr(), 2) }, UC_INVALID, "{counter}: corpus");
        assert_eq!(rows, [sentinel; 2], "{counter}: no row written");
        assert_eq!(snapshot(s), before, "{counter}: nothing admitted or committed");
        assert_eq!(terminal(s), UC_INVALID);
        unsafe { uc_destroy(s) };
    }
    for (token, first) in registrars {
        assert_eq!(unsafe { uc_destroy(first) }, UC_OK);
        assert_eq!(uc_registrar_destroy(token), UC_OK);
    }
}

// ---- §8.1: the live worker under the counter exhaustion policy ----

/// §8.1 "The counter exhaustion policy" for the live worker (review r13, finding 4; review r15, finding 2), one session
/// per counter, each injected under the host lock: the tick at `u64::MAX`, the watermark one event past its headroom,
/// the serial with no publication in reserve, and (a bound session whose registrar origin is positive) the registrar's
/// final tick `origin + tick` at `u64::MAX`. With a command pending and a seeded `last_tick_lateness_ns`, the worker's
/// next tick is refused before anything it writes: the session is terminal with `UC_INVALID` (no panic), and the sealed
/// tick, the pending count and the seeded lateness survive; the host is byte-identical (its checkpoint encoding) and its
/// last publication is still the one before the refusal, readable in process (through the ABI, F1's terminal path:
/// `uc_read` reports `UC_POISONED`, while status, stop and destroy remain available).
#[test]
fn the_live_worker_refuses_at_an_exhausted_counter() {
    use crate::*;
    use std::time::{Duration, Instant};
    let wait_for = |s: *mut UcSession, until: &dyn Fn(&UcStatus) -> bool| {
        let deadline = Instant::now() + Duration::from_secs(5);
        loop {
            let mut st = UcStatus::default();
            if unsafe { uc_status(s, &mut st) } == UC_OK && until(&st) {
                return st;
            }
            assert!(Instant::now() < deadline, "timed out: {st:?}");
            std::thread::sleep(Duration::from_millis(2));
        }
    };
    // A live registrar for the bound case: its first session starts the registrar's clock, the second attaches later
    // with a positive origin.
    let mut token = 0;
    let seat = UcSeatSpec { seat: 1, ship: 1, pilot: 1, ..Default::default() };
    assert_eq!(unsafe { uc_registrar_create(0, &seat, 1, &mut token) }, UC_OK);
    let mut first = ptr::null_mut();
    let live = UcConfig { mode: UC_LIVE, ..route_config() };
    assert_eq!(unsafe { uc_create(&UcConfig { registrar: token, actor: 1, ..live }, &mut first) }, UC_OK);
    std::thread::sleep(Duration::from_millis(100));
    for counter in ["tick", "watermark", "serial", "registrar"] {
        let config = if counter == "registrar" { UcConfig { registrar: token, actor: 2, ..live } } else { live };
        let mut s = ptr::null_mut();
        assert_eq!(unsafe { uc_create(&config, &mut s) }, UC_OK);
        wait_for(s, &|st| st.tick >= 2);
        let shared = unsafe { &(*s).shared };
        let (tick, pending, last, bytes) = {
            let mut h = shared.host.lock().unwrap();
            let t = h.tick + 1_000;
            let a = h.admit(command(UC_CREATE, 9, 1, t, create_ship(9, 0)), 0);
            assert_eq!(a.code, UC_ACCEPTED);
            match counter {
                "tick" => h.tick = u64::MAX,
                "watermark" => h.watermark = u64::MAX - UC_EVENTS_PER_TICK_MAX + 1,
                "serial" => h.cursor.serial = u64::MAX - 1,
                _ => {
                    let origin = shared.origin().unwrap();
                    assert!(origin >= 1, "a positive registrar origin");
                    h.tick = u64::MAX - origin;
                }
            }
            assert_eq!(h.preflight(1, shared.origin()), Err(UC_INVALID), "{counter}: the next tick exhausts it");
            shared.lateness.store(123_456_789, SeqCst);
            (h.tick, h.pending.len() as u32, Arc::clone(h.latest()), checkpoint::encode(&h))
        };
        let st = wait_for(s, &|st| st.terminal_error != 0);
        assert_eq!((st.terminal_error, st.stopped), (UC_INVALID, 1), "{counter}: terminal, not a panic");
        assert_eq!((st.tick, st.pending, st.last_tick_lateness_ns), (tick, pending, 123_456_789), "{counter}");
        {
            let h = shared.host.lock().unwrap();
            assert!(Arc::ptr_eq(h.latest(), &last), "{counter}: the last publication, unchanged and readable");
            assert_eq!(h.latest().header.tick, last.header.tick);
            assert_eq!(checkpoint::encode(&h), bytes, "{counter}: nothing written");
        }
        let mut header = UcPublication::default();
        assert_eq!(unsafe { uc_read(s, &UcCursor::default(), &UcBuffers::empty(), &mut header) }, UC_POISONED);
        assert_eq!(unsafe { uc_stop(s) }, UC_OK);
        assert_eq!(unsafe { uc_destroy(s) }, UC_OK);
    }
    assert_eq!(unsafe { uc_destroy(first) }, UC_OK);
    assert_eq!(uc_registrar_destroy(token), UC_OK);
}

// ---- §12 "Target at the end of time" ----

/// §12 "Target at the end of time" (r2 finding 7; review r11, finding 7): the Golem (id 1) and its zero-delay twin
/// (id 2), Spooled without a target, restored at `2⁶⁴ − 3`; a Target at `2⁶⁴ − 2` for both; that state checkpointed and
/// restored ("restored at `2⁶⁴ − 2` with a target selected at that tick"), then stepped once without overflow: the Golem's
/// delay bit 0 on both ticks, the twin calibrating on both. At `u64::MAX`, `uc_schedule` returns `UC_OK` with
/// `next_tick` 0 and `next_deadline_ns` 0, the publication is read, a checkpoint restores, and the next step is refused by
/// the counter exhaustion policy, the session then terminal.
#[test]
fn a_target_at_the_end_of_time() {
    use crate::*;
    let mut h = host();
    admit_all(&mut h, [
        command(UC_CREATE, 1, 1, 1, ship_at(5, 0, [1_000_000, 0, 0])),
        command(UC_CREATE, 2, 1, 1, ship_at(5, 1, [1_100_000, 0, 0])),
        command(UC_PILOT, 1, 2, 1, pilot()),
        command(UC_PILOT, 2, 2, 1, pilot()),
        command(UC_QUANTUM, 1, 3, 1, order(7, UC_QT_SPOOL, 0)),
        command(UC_QUANTUM, 2, 3, 1, order(7, UC_QT_SPOOL, 0)),
    ]);
    while h.tick < 320 {
        h.step(0).unwrap();
    }
    assert!([1, 2].iter().all(|&id| quantum_of(&h, id).phase == Phase::Spooled));
    let checkpoint_of = |s: *mut UcSession| {
        let mut len = 0;
        assert_eq!(unsafe { uc_checkpoint(s, ptr::null_mut(), 0, &mut len) }, UC_TOO_SMALL);
        let mut bytes = vec![0u8; len as usize];
        assert_eq!(unsafe { uc_checkpoint(s, bytes.as_mut_ptr(), len, &mut len) }, UC_OK);
        bytes
    };
    let restored = |bytes: &[u8]| {
        let mut s = ptr::null_mut();
        assert_eq!(unsafe { uc_create(&route_config(), &mut s) }, UC_OK);
        assert_eq!(unsafe { uc_restore(s, bytes.as_ptr(), bytes.len() as u32) }, UC_OK);
        s
    };
    let views = |s: *mut UcSession| {
        let h = unsafe { host_of(s) };
        (h.tick, h.latest().quantums.iter().map(|q| (q.entity, q.destination, q.flags, q.calibration_ppm)).collect::<Vec<_>>())
    };
    // The checkpoint's tick field (after the magic, the rules version, the model tag and three identities) at 2⁶⁴ − 3.
    let mut bytes = checkpoint::encode(&h);
    let at = 8 + 4 + 4 + 96;
    bytes[at..at + 8].copy_from_slice(&(u64::MAX - 2).to_le_bytes());
    let s = restored(&bytes);
    for id in [1u64, 2] {
        assert_eq!(unsafe { submit(s, command(UC_QUANTUM, id, 4, u64::MAX - 1, order(7, UC_QT_TARGET, 1))) }, UC_ACCEPTED);
    }
    assert_eq!(unsafe { uc_step(s, 1) }, UC_OK);
    let (tick, v) = views(s);
    assert_eq!(tick, u64::MAX - 1);
    assert_eq!((v[0].1, v[0].2 & (1 << 3), v[0].3), (2, 0, 0), "the Golem: targeted, its delay pending");
    assert_eq!((v[1].1, v[1].2 & (1 << 3)), (2, 1 << 3), "the twin: its delay elapsed");
    assert!(v[1].3 > 0, "the twin calibrates on its Target's tick");
    // Restored at 2⁶⁴ − 2 with the target selected at that tick, then one step.
    let t = restored(&checkpoint_of(s));
    assert_eq!(unsafe { uc_step(t, 1) }, UC_OK);
    let (tick, w) = views(t);
    assert_eq!(tick, u64::MAX);
    assert_eq!((w[0].2 & (1 << 3), w[0].3), (0, 0), "the Golem's delay bit stays 0");
    assert!(w[1].3 > v[1].3, "the twin's second step");
    let mut sched = UcSchedule::default();
    assert_eq!(unsafe { uc_schedule(t, &mut sched) }, UC_OK);
    assert_eq!((sched.sealed_tick, sched.next_tick, sched.next_deadline_ns), (u64::MAX, 0, 0));
    let (rc, header, _) = unsafe { read_after(t, &UcCursor::default()) };
    assert_eq!((rc, header.tick), (UC_OK, u64::MAX));
    let u = restored(&checkpoint_of(t));
    assert_eq!(views(u), views(t), "the checkpoint at u64::MAX restores");
    assert_eq!(unsafe { uc_step(t, 1) }, UC_INVALID);
    let mut st = UcStatus::default();
    assert_eq!(unsafe { uc_status(t, &mut st) }, UC_OK);
    assert_eq!(st.terminal_error, UC_INVALID);
    for x in [s, t, u] {
        assert_eq!(unsafe { uc_destroy(x) }, UC_OK);
    }
}

// ---- §8.1 publication: calibration_ppm at the largest requirement ----

/// The route bundle's content with every ship's `normal` profile edited (kind 6; kind 3 does not hold the edited
/// fields or the rules do not read them), admitted under a test digest.
fn route_with(edit: impl Fn(&mut uc_pack::quantum::Profile)) -> Result<Arc<uc_rules::Content>, String> {
    let mut bundle = toy::route_content().bundle().clone();
    for s in &mut bundle.sections {
        if let uc_pack::Body::Quantum(q) = &mut s.body {
            edit(&mut q.normal);
        }
    }
    uc_rules::Content::new(uc_rules::interior::with_inert_interiors(bundle), [0x46; 32], &uc_rules::Requirements::rules()).map(Arc::new)
}

/// §12 "Publication" (review r7, finding 10): `maxCalibrationRequirement` = 1,125,899,904 (an f32; `max_ppm` =
/// 1,125,899,904,000,000 ≤ 2⁵⁰), the requirement (min = max) reached, end to end through the publication: `UcQuantum`'s
/// `calibration_ppm` is 10⁶ with flag bit 0 (the `u128` product `10⁶ × calibration` is about 2⁷⁰), and on every tick before
/// it the floor of `10⁶ × calibration ÷ requirement`; the next binary32, 1,125,900,032, is refused at admission.
#[test]
fn calibration_ppm_at_the_largest_requirement() {
    let top = uc_pack::flight::ext::Signed(1_125_899_904f32.to_bits());
    let content = route_with(|p| {
        p.min_calibration_requirement = top;
        p.max_calibration_requirement = top;
        p.calibration_rate = uc_pack::flight::ext::Signed(1_099_511f32.to_bits());
        p.calibration_delay_us = 0;
    })
    .expect("the largest admitted requirement");
    let req = content.quantum(0).unwrap().normal.max_ppm as u64;
    assert_eq!(req, 1_125_899_904_000_000);
    let next = uc_pack::flight::ext::Signed(f32::from_bits(1_125_899_904f32.to_bits() + 1).to_bits());
    assert_eq!(f32::from_bits(next.0), 1_125_900_032f32);
    let err = route_with(|p| p.max_calibration_requirement = next).err().expect("refused at admission");
    assert!(err.contains("max_calibration_requirement"), "{err}");
    let mut h: Host = Host::new(route_config(), content, 1).unwrap();
    admit_all(&mut h, [
        command(UC_CREATE, 1, 1, 1, ship_at(5, 0, [1_000_000, 0, 0])),
        command(UC_PILOT, 1, 2, 1, pilot()),
        command(UC_QUANTUM, 1, 3, 1, order(7, UC_QT_SPOOL, 0)),
        command(UC_QUANTUM, 1, 4, 1, order(7, UC_QT_TARGET, 1)),
    ]);
    let mut ticks = 0u64;
    loop {
        h.step(0).unwrap();
        ticks += 1;
        let cal = quantum_of(&h, 1).calibration;
        let q = h.latest().quantums[0];
        if cal >= req {
            assert_eq!(cal, req, "the step is capped at the requirement");
            assert_eq!((q.calibration_ppm, q.flags & 1), (1_000_000, 1));
            assert!(1_000_000u128 * u128::from(cal) > u128::from(u64::MAX), "the product needs u128");
            break;
        }
        assert_eq!(u128::from(q.calibration_ppm), 1_000_000u128 * u128::from(cal) / u128::from(req));
        assert_eq!(q.flags & 1, 0);
        assert!(ticks < 70_000);
    }
    println!("calibrated to 1,125,899,904,000,000 ppm in {ticks} ticks");
}

// ---- §5.3, §8.2: every tick of the clamped cooldown restores ----

/// §12 "The clamp" (review r5, finding 2; review r8, finding 8), on review r5's flat drive (`D = E` = 1 mm/s, `A₁ = A₂`
/// = 1 mm/s², cooldown 3,600 s) from rest on `L` = 3,959,999 s-units (`h` 61, `c` 3, `N` 125, `d(63)` = 60,001): Abort at
/// `index` 63 (accepted, `63 < h + c`), `N_eff` = 124, `T_abort` = 216,000 = `T_cool` (216,004 without the clamp).
/// - At an ordinary `k₀` the drop-out sets `cooldown_end = k₀ + 123 + 216,000`, and **every** tick `K` of that cooldown
///   restores, checked linearly in §8.2's short form: the uninterrupted timeline runs once; at each `K` its checkpoint is
///   restored into both receiving sessions (the same host, and a fresh one), each equal to the timeline at `K`, and their
///   next tick (state hash, events, receipts) equal to the timeline's `K + 1`. Full suffix replays through `QT_READY` and
///   the first Idle tick run from three anchors: the cooldown's entry tick, its last tick and the Idle transition.
/// - At the admission boundary, `k₀` with `k₀ + N − 1 + T_cool = 2⁶⁴ − 1` is admitted (one tick later refused 13); the same
///   Abort gives `cooldown_end = 2⁶⁴ − 2`, representable, which checkpoints and restores.
#[test]
fn every_tick_of_the_clamped_cooldown_restores() {
    use uc_rules::position::PER_MM;
    let content = route_with(|p| {
        (p.drive_speed_mm_s, p.engage_speed_mm_s, p.stage_one_accel_mm_s2, p.stage_two_accel_mm_s2) = (1, 1, 1, 1);
        p.calibration_delay_us = 0;
        p.cooldown_us = 3_600_000_000;
    })
    .unwrap();
    assert_eq!(content.quantum(0).unwrap().normal.ticks.cool, 216_000);
    let fresh = || -> Host { Host::new(route_config(), content.clone(), 2).unwrap() };
    // The ship facing the station from −X, calibrated, then placed at S = M − (R + L) at rest.
    let station_x = (11_565_411_328_000i128 - 3_998_890_000) * PER_MM;
    let s = station_x - 24_000_000_000 * 3_600 - 3_959_999;
    let mut h: Host = Host::new(route_config(), content.clone(), 1).unwrap();
    admit_all(&mut h, [
        command(UC_CREATE, 1, 1, 1, ship_at(2, 0, [11_565_411_328_000 - 3_998_890_000 - 100_000_000, 0, 0])),
        command(UC_PILOT, 1, 2, 1, pilot()),
        command(UC_QUANTUM, 1, 3, 1, order(7, UC_QT_SPOOL, 0)),
        command(UC_QUANTUM, 1, 4, 1, order(7, UC_QT_TARGET, 0)),
    ]);
    step_until_ready(&mut h, 1, 400);
    edit_world(&mut h, |d| d.entities.get_mut(&PersistId(1)).unwrap().pos = [s, 0, 0]);
    let ready = checkpoint::encode(&h);
    // Fly from `host` (ready at its tick): Engage, run to index 63, Abort, run to the drop-out; returns k₀.
    let fly = |h: &mut Host| {
        let k0 = h.tick + 1;
        admit_all(h, [command(UC_QUANTUM, 1, 5, k0, order(7, UC_QT_ENGAGE, 0))]);
        h.step(0).unwrap();
        assert_eq!(published(h, 1, 5).code, UC_APPLIED);
        let leg = quantum_of(h, 1).leg.unwrap();
        assert_eq!((leg.h, leg.c, 2 * leg.h + leg.c, leg.length), (61, 3, 125, 3_959_999));
        while quantum_of(h, 1).leg.unwrap().index < 63 {
            h.step(0).unwrap();
        }
        admit_all(h, [command(UC_QUANTUM, 1, 6, h.tick + 1, order(7, UC_QT_ABORT, 0))]);
        h.step(0).unwrap();
        assert_eq!(published(h, 1, 6).code, UC_APPLIED, "63 < h + c");
        while quantum_of(h, 1).phase == Phase::Transit {
            h.step(0).unwrap();
        }
        assert_eq!(h.tick, k0 + 123, "N_eff = 124");
        assert_eq!(quantum_of(h, 1).cooldown_end, k0 + 123 + 216_000, "T_abort = T_cool, clamped");
        k0
    };
    // The ordinary k₀.
    let mut tl = checkpoint::decode(&fresh(), &ready, 0).unwrap();
    let k0 = fly(&mut tl);
    let (entry, end) = (tl.tick, k0 + 123 + 216_000);
    let mut timeline = vec![(tl.tick, tl.world.state_hash(), tl.latest().events.clone())];
    let mut anchors = vec![];
    let other = fresh();
    while tl.tick < end {
        let bytes = checkpoint::encode(&tl);
        if tl.tick == entry || tl.tick == end - 1 {
            anchors.push(bytes.clone());
        }
        let mut same = checkpoint::decode(&tl, &bytes, 0).unwrap();
        let mut new = checkpoint::decode(&other, &bytes, 0).unwrap();
        // §8.2 at K, both receivers (code review r3, finding 4).
        restore_equal_at(&tl, &same, tl.cursor);
        restore_equal_at(&tl, &new, other.cursor);
        tl.step(0).unwrap();
        same.step(0).unwrap();
        new.step(0).unwrap();
        let p = tl.latest();
        for r in [&same, &new] {
            assert_eq!(whole(r.latest()), whole(p), "the whole publication at K + 1 = {}", tl.tick);
            assert_eq!(r.world.state_hash(), tl.world.state_hash());
        }
        timeline.push((tl.tick, tl.world.state_hash(), p.events.clone()));
    }
    // The Idle transition's tick (QT_READY), then the first Idle tick.
    assert_eq!(quantum_of(&tl, 1).phase, Phase::Idle);
    anchors.push(checkpoint::encode(&tl));
    tl.step(0).unwrap();
    timeline.push((tl.tick, tl.world.state_hash(), tl.latest().events.clone()));
    assert_eq!(timeline.len() as u64, 216_000 + 2);
    let ready_event = &timeline[216_000].2;
    assert_eq!((timeline[216_000].0, ready_event.len(), ready_event[0].code), (end, 1, UC_QT_READY));
    // Full suffix replays from the three anchors (the cooldown's entry tick, its last tick, the Idle transition),
    // through QT_READY and the first Idle tick.
    for bytes in &anchors {
        let mut r = checkpoint::decode(&fresh(), bytes, 0).unwrap();
        let anchor = r.tick;
        assert_eq!(r.world.state_hash(), timeline[(anchor - entry) as usize].1, "anchor {anchor}");
        while r.tick < end + 1 {
            r.step(0).unwrap();
            let (t, hash, events) = &timeline[(r.tick - entry) as usize];
            assert_eq!((r.tick, r.world.state_hash(), &r.latest().events), (*t, *hash, events), "from anchor {anchor}");
        }
    }
    assert_eq!(anchors.len(), 3);
    println!("cooldown {entry}..{end}: {} ticks restored in the short form, three anchors replayed", end - entry);
    // The admission boundary: k₀ + N − 1 + T_cool = 2⁶⁴ − 1.
    let edge = u64::MAX - 124 - 216_000;
    let mut late = ready.clone();
    let at = 8 + 4 + 4 + 96;
    late[at..at + 8].copy_from_slice(&edge.to_le_bytes());
    let mut refused = checkpoint::decode(&fresh(), &late, 0).unwrap();
    admit_all(&mut refused, [command(UC_QUANTUM, 1, 5, edge + 1, order(7, UC_QT_ENGAGE, 0))]);
    refused.step(0).unwrap();
    assert_eq!(published(&refused, 1, 5).result, (21 << 32) | 13, "2⁶⁴: refused 13");
    late[at..at + 8].copy_from_slice(&(edge - 1).to_le_bytes());
    let mut b = checkpoint::decode(&fresh(), &late, 0).unwrap();
    assert_eq!(fly(&mut b), edge);
    assert_eq!(quantum_of(&b, 1).cooldown_end, u64::MAX - 1, "2⁶⁴ − 2, representable");
    let r = checkpoint::decode(&fresh(), &checkpoint::encode(&b), 0).unwrap();
    assert_eq!(r.world.state_hash(), b.world.state_hash());
}

// ---- §6.6, §7.1: the settled tick after a prior thrust ----

/// §12 "The settled tick" (r2 finding 2; r3 finding 6; review r4, finding 10; review r13, finding 5): a ship that
/// actuated on the tick before (a forward demand: non-zero demanded and applied fractions) Engages and Aborts at
/// `index = 0`: that tick's `UcActuation` has mode SCM and every demanded and applied fraction zero, while its pilot (the
/// occupied pilot who ordered both), entity and generation are published unchanged; its `UcMotion` has the ship at `S`
/// with the exit velocity; the rules' counters record no stage-2 sample, gravity walk, containment test or crossing for
/// it in stages 2–6 of that tick. A checkpoint of the settled tick restores restore-equal (its republished actuation the
/// same) and replays equally; on the next tick it is stepped as an ordinary ship in Cooldown (sampled, F5's crossings
/// evaluated).
#[test]
fn the_settled_tick_after_a_prior_thrust() {
    use uc_rules::quantum::geometry as geo;
    let mut h = host();
    admit_all(&mut h, [
        command(UC_CREATE, 1, 1, 1, ship_at(5, 1, [1_000_000, 0, 0])),
        command(UC_PILOT, 1, 2, 1, pilot()),
        command(UC_QUANTUM, 1, 3, 1, order(7, UC_QT_SPOOL, 0)),
        command(UC_QUANTUM, 1, 4, 1, order(7, UC_QT_TARGET, 1)),
    ]);
    step_until_ready(&mut h, 1, 400);
    // Tick k − 1: a forward demand, held one tick.
    let mut demand = UcCommand::new(UC_DEMAND, 1);
    (demand.header.source_seq, demand.header.request_id, demand.header.target_tick, demand.header.generation) = (5, 5, h.tick + 1, 1);
    demand.payload.demand = UcDemand { pilot: 7, flight_epoch: 1, linear: [100_000, 0, 0], mode: UC_MODE_SCM, hold_ticks: 1, ..Default::default() };
    admit_all(&mut h, [demand]);
    h.step(0).unwrap();
    let a = h.latest().actuations[0];
    assert!(a.demanded[0] != 0 && a.applied[0] != 0, "actuating before: {a:?}");
    let e = h.world.entities()[&PersistId(1)].clone();
    let s_pos = h.world.carry_position(e.frame, e.pos, 2, h.tick).unwrap();
    let v0 = i128::from(e.vel[0]);
    assert!(v0 > 0);
    // Tick k: Engage and Abort in one batch; the rules' counters around stages 2–6 of a copy of that tick.
    let k = h.tick + 1;
    admit_all(&mut h, [
        command(UC_QUANTUM, 1, 6, k, order(7, UC_QT_ENGAGE, 0)),
        command(UC_QUANTUM, 1, 7, k, order(7, UC_QT_ABORT, 0)),
    ]);
    {
        let mut w: uc_rules::World = uc_rules::World::restore(h.world.content().clone(), h.world.seed(), &h.world.encode(), h.tick).unwrap();
        for p in &h.pending {
            assert_eq!(w.apply(&crate::host::op(p), uc_protocol::Tick(k)).code, uc_rules::Code::Applied);
        }
        let c0 = w.counters();
        w.advance(uc_protocol::Tick(k));
        let c1 = w.counters();
        assert_eq!((c1.samples, c1.walks, c1.contains, c1.crossings), (c0.samples, c0.walks, c0.contains, c0.crossings), "settled: no stage 2–6 work");
        let next = k + 1;
        w.advance(uc_protocol::Tick(next));
        let c2 = w.counters();
        assert!(c2.samples > c1.samples && c2.crossings > c1.crossings, "the next tick: an ordinary ship in Cooldown");
    }
    h.step(0).unwrap();
    let p = h.latest().clone();
    assert_eq!(p.events.iter().filter(|e| e.code >= 64).map(|e| e.code).collect::<Vec<_>>(), [UC_QT_DEPARTED, UC_QT_ABORTED, UC_QT_DROPPED]);
    let a = p.actuations[0];
    assert_eq!((a.entity, a.generation, a.pilot, a.mode), (1, 1, 7, UC_MODE_SCM));
    assert_eq!((a.demanded, a.applied), ([0; 6], [0; 6]), "every fraction zero");
    let planet_a = [12_850_457_093_000i128 * uc_rules::position::PER_MM - 1_050_000_000_000 * 3_600, 0, 0];
    let delta = [planet_a[0] - s_pos[0], planet_a[1] - s_pos[1], planet_a[2] - s_pos[2]];
    let l = geo::route_length(&delta);
    let exit = delta.map(|d| uc_rules::flight::num::div_half_away(v0 * d, l) as i64);
    let m = p.motions[0];
    let e = &h.world.entities()[&PersistId(1)];
    assert_eq!((e.frame, e.pos, e.vel), (2, s_pos, exit), "at S with the exit velocity");
    assert_eq!((m.s_um3600, m.vel_v), (uc_rules::position::remainder(s_pos), exit));
    assert_eq!(quantum_of(&h, 1).phase, Phase::Cooldown);
    // A checkpoint of the settled tick: restore-equal, the same actuation republished; replays equally.
    let mut r = checkpoint::decode(&fresh_route_host(), &checkpoint::encode(&h), 0).unwrap();
    assert_eq!(r.world.state_hash(), h.world.state_hash());
    assert_eq!((r.latest().actuations.clone(), r.latest().motions.clone()), (p.actuations.clone(), p.motions.clone()));
    for _ in 0..3 {
        h.step(0).unwrap();
        r.step(0).unwrap();
        assert_eq!((r.world.state_hash(), &r.latest().events, &r.latest().actuations), (h.world.state_hash(), &h.latest().events, &h.latest().actuations));
    }
}
fn fresh_route_host() -> Host {
    Host::new(route_config(), toy::route_content(), 2).unwrap()
}

/// §8.1 "The expired-thrust path" (review r15, finding 3; code review r2, finding 9): one live-mode tick holding a
/// `UC_THRUST` that expires before execution, then a valid Engage for the same ship. The thrust's receipt is `STALE`
/// with no command event; the Engage's receipt `APPLIED`, its command event and then `QT_DEPARTED`, in that order; the
/// watermark advances by exactly the two events.
#[test]
fn an_expired_thrust_then_an_engage_in_one_live_tick() {
    let config = UcConfig { mode: UC_LIVE, ..route_config() };
    let mut h: Host = Host::new(config, toy::route_content(), 1).unwrap();
    admit_all(&mut h, [
        command(UC_CREATE, 1, 1, 1, ship_at(5, 1, [1_000_000, 0, 0])),
        command(UC_PILOT, 1, 2, 1, pilot()),
        command(UC_QUANTUM, 1, 3, 1, order(7, UC_QT_SPOOL, 0)),
        command(UC_QUANTUM, 1, 4, 1, order(7, UC_QT_TARGET, 1)),
    ]);
    step_until_ready(&mut h, 1, 400);
    let t = h.tick + 1;
    let e = &h.world.entities()[&PersistId(1)];
    let mut thrust = UcCommand::new(UC_THRUST, 1);
    (thrust.header.generation, thrust.header.frame, thrust.header.frame_epoch) = (1, e.frame, e.membership);
    (thrust.header.source_seq, thrust.header.request_id, thrust.header.target_tick, thrust.header.sample_ns) = (5, 5, t, 10);
    thrust.payload.thrust = UcThrust { delta_v_mm_s: [90, 0, 0] };
    assert_eq!(h.admit(thrust, 10).code, UC_ACCEPTED, "live at admission");
    assert_eq!(h.admit(command(UC_QUANTUM, 1, 6, t, order(7, UC_QT_ENGAGE, 0)), 10).code, UC_ACCEPTED);
    let before = h.watermark;
    h.step(10 + UC_INPUT_LIFETIME_NS + 1).unwrap();
    let p = h.latest();
    let receipts: Vec<_> = p.receipts.iter().map(|r| (r.request_id, r.code)).collect();
    assert_eq!(receipts, [(5, UC_STALE), (6, UC_APPLIED)]);
    let events: Vec<_> = p.events.iter().map(|e| (e.seq, e.code, e.entity, e.request_id)).collect();
    assert_eq!(events, [(0, UC_APPLIED, 1, 6), (1, UC_QT_DEPARTED, 1, 0)], "the Engage's command event, then QT_DEPARTED");
    assert_eq!(h.watermark - before, 2);
    assert_eq!(p.header.event_watermark, h.watermark);
    assert_eq!(quantum_of(&h, 1).phase, Phase::Transit);
}
