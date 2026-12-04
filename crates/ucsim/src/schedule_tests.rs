//! WP-N1b: the scheduler's own timeline through uc_schedule. A suspension longer than the catch-up bound discards
//! wall-clock debt, so a target derived from elapsed time runs ahead of the simulation; the reported next tick does not.
use super::*;
use std::{
    thread,
    time::{Duration, Instant},
};
use uc_core::executor::TICK_NANOS;

fn live() -> *mut UcSession {
    let mut cfg = UcConfig::toy();
    cfg.mode = UC_LIVE;
    let mut handle = ptr::null_mut();
    assert_eq!(unsafe { uc_create(&cfg, &mut handle) }, UC_OK);
    handle
}

fn schedule(s: *mut UcSession) -> UcSchedule {
    let until = Instant::now() + Duration::from_secs(1);
    loop {
        let mut out = UcSchedule::default();
        match unsafe { uc_schedule(s, &mut out) } {
            UC_OK => return out,
            UC_BUSY if Instant::now() < until => thread::yield_now(),
            rc => panic!("uc_schedule returned {rc}"),
        }
    }
}

/// The terminal receipt of (entity, request), reading publications from a fresh cursor on.
fn receipt(s: *mut UcSession, entity: u64, request: u64, timeout: Duration) -> Option<UcReceipt> {
    let until = Instant::now() + timeout;
    let mut cursor = UcCursor::default();
    while Instant::now() < until {
        let mut h = UcPublication::default();
        let mut b = UcBuffers::empty();
        let mut frames = [UcFrame::default(); 4];
        let mut bodies = [UcEntityView::default(); 4];
        let mut receipts = [UcReceipt::default(); 16];
        let mut events = [UcEvent::default(); 16];
        let mut tombstones = [UcTombstone::default(); 4];
        let mut motions = [UcMotion::default(); 4];
        let mut actuations = [UcActuation::default(); 4];
        let mut quantums = [UcQuantum::default(); 4];
        b.motions = motions.as_mut_ptr();
        b.motion_capacity = 4;
        b.actuations = actuations.as_mut_ptr();
        b.actuation_capacity = 4;
        b.quantums = quantums.as_mut_ptr();
        b.quantum_capacity = 4;
        b.frames = frames.as_mut_ptr();
        b.frame_capacity = 4;
        b.entities = bodies.as_mut_ptr();
        b.entity_capacity = 4;
        b.tombstones = tombstones.as_mut_ptr();
        b.tombstone_capacity = 4;
        b.receipts = receipts.as_mut_ptr();
        b.receipt_capacity = receipts.len() as u32;
        b.events = events.as_mut_ptr();
        b.event_capacity = events.len() as u32;
        match unsafe { uc_read(s, &cursor, &b, &mut h) } {
            UC_OK | UC_RESYNC => {
                cursor = h.cursor;
                if let Some(r) = receipts[..h.receipt_count as usize]
                    .iter()
                    .find(|r| r.lane == entity && r.request_id == request)
                {
                    return Some(*r);
                }
            }
            _ => thread::sleep(Duration::from_millis(2)),
        }
    }
    None
}

/// Submit one command, retrying UC_BUSY (the scheduler holds the session while it steps).
fn submit(s: *mut UcSession, cmd: &UcCommand) -> UcAdmission {
    let until = Instant::now() + Duration::from_secs(1);
    loop {
        let mut a = UcAdmission::default();
        match unsafe { uc_submit(s, cmd, 1, &mut a) } {
            UC_OK => return a,
            UC_BUSY if Instant::now() < until => thread::yield_now(),
            rc => panic!("uc_submit returned {rc}"),
        }
    }
}

/// A live thrust sample; its expiry is decided at admission and at execution, before the rules.
fn thrust(entity: u64, id: u64, tick: u64, sample_ns: u64) -> UcCommand {
    let mut c = UcCommand::new(UC_THRUST, entity);
    c.header.generation = 1;
    c.header.frame_epoch = 1;
    c.header.source_seq = id;
    c.header.request_id = id;
    c.header.target_tick = tick;
    c.header.sample_ns = sample_ns;
    c.payload.thrust = UcThrust {
        delta_v_mm_s: [5, 0, 0],
    };
    c
}
/// A body created under a requested id: applied at its target tick.
fn create(entity: u64, id: u64, tick: u64) -> UcCommand {
    let mut c = UcCommand::new(UC_CREATE, entity);
    c.header.source_seq = id;
    c.header.request_id = id;
    c.header.target_tick = tick;
    c.payload.raw = crate::host::create_words(UC_KIND_BODY, 0, 0, [0; 3], [0; 3]);
    c
}

#[test]
fn offline_schedule_reports_the_next_tick_without_deadlines() {
    let mut cfg = UcConfig::toy();
    cfg.mode = UC_OFFLINE;
    let mut s = ptr::null_mut();
    unsafe {
        assert_eq!(uc_create(&cfg, &mut s), UC_OK);
        assert_eq!(uc_step(s, 3), UC_OK);
        let sch = schedule(s);
        assert_eq!((sch.sealed_tick, sch.next_tick), (3, 4));
        assert_eq!(
            (sch.next_deadline_ns, sch.origin_ns, sch.debt_resets),
            (0, 0, 0)
        );
        assert_eq!(sch.interval_ns, TICK_NANOS);
        assert_eq!(uc_destroy(s), UC_OK);
    }
}

#[test]
fn a_suspension_restarts_the_timeline_and_the_reported_next_tick_applies_on_time() {
    let s = live();
    thread::sleep(Duration::from_millis(100));
    let before = schedule(s);
    assert_eq!(before.debt_resets, 0);
    assert_eq!(
        before.next_deadline_ns,
        before.origin_ns + (before.next_tick - before.origin_tick) * TICK_NANOS,
        "{before:?}"
    );
    // Suspend the scheduler for 24 intervals: it catches up four ticks and discards the rest.
    {
        let session = unsafe { &*s };
        let _held = session.shared.host.lock().unwrap();
        thread::sleep(Duration::from_millis(400));
    }
    thread::sleep(Duration::from_millis(100));
    let after = schedule(s);
    assert!(after.debt_resets >= 1, "{after:?}");
    assert!(after.origin_tick > before.next_tick, "{after:?}");
    assert_eq!(
        after.next_deadline_ns,
        after.origin_ns + (after.next_tick - after.origin_tick) * TICK_NANOS,
        "{after:?}"
    );
    // Elapsed time alone now names a tick far beyond the simulation's.
    let wall = after.now_ns / TICK_NANOS + 1;
    assert!(
        wall >= after.next_tick + 10,
        "wall {wall} next {}",
        after.next_tick
    );
    // The reported next tick, or the one after it when its deadline is about to pass, applies within two intervals.
    let target = if after.next_deadline_ns > after.now_ns + 2_000_000 {
        after.next_tick
    } else {
        after.next_tick + 1
    };
    let sent = Instant::now();
    let a = submit(s, &create(1, 1, target));
    assert_eq!(a.code, UC_ACCEPTED, "{a:?}");
    let r = receipt(s, 1, 1, Duration::from_secs(1)).expect("terminal receipt");
    assert_eq!((r.code, r.tick), (UC_APPLIED, target));
    assert!(
        sent.elapsed() < Duration::from_millis(250),
        "{:?}",
        sent.elapsed()
    );
    // The elapsed-time target would wait for the discarded debt and expire.
    let late = submit(s, &thrust(2, 1, wall, schedule(s).now_ns));
    assert_eq!(late.code, UC_ACCEPTED);
    let r = receipt(s, 2, 1, Duration::from_secs(2)).expect("terminal receipt");
    assert_eq!(r.code, UC_STALE, "{r:?}");
    unsafe { assert_eq!(uc_destroy(s), UC_OK) };
}

#[test]
fn a_late_admission_names_the_sealed_tick_to_retarget_from() {
    let s = live();
    thread::sleep(Duration::from_millis(50));
    let sch = schedule(s);
    let a = submit(s, &thrust(1, 1, sch.sealed_tick, sch.now_ns));
    assert_eq!(a.code, UC_LATE);
    assert!(a.tick >= sch.sealed_tick);
    // The same request, retargeted after the reported sealed tick, is admitted.
    let a = submit(s, &thrust(1, 1, a.tick + 2, sch.now_ns));
    assert_eq!(a.code, UC_ACCEPTED);
    unsafe { assert_eq!(uc_destroy(s), UC_OK) };
}
