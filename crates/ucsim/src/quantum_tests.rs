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
