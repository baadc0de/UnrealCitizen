//! Consumer-side contract tests exercise only the exported C ABI.
use std::{ptr, thread, time::Duration};
use ucsim::*;

struct Session(*mut UcSession);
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
    fn read(
        &self,
        cursor: UcCursor,
    ) -> (
        u32,
        UcPublication,
        Vec<UcEvent>,
        Vec<UcReceipt>,
        [UcEntityView; 2],
    ) {
        let mut h = UcPublication::default();
        let mut b = UcBuffers::empty();
        let mut frame = UcFrame::default();
        let mut bodies = [UcEntityView::default(); 2];
        let mut events = [UcEvent::default(); UC_QUEUE_CAPACITY as usize];
        let mut receipts = [UcReceipt::default(); UC_QUEUE_CAPACITY as usize];
        b.frames = &mut frame;
        b.frame_capacity = 1;
        b.entities = bodies.as_mut_ptr();
        b.entity_capacity = 2;
        b.events = events.as_mut_ptr();
        b.receipts = receipts.as_mut_ptr();
        b.event_capacity = events.len() as u32;
        b.receipt_capacity = receipts.len() as u32;
        let rc = unsafe { uc_read(self.0, &cursor, &b, &mut h) };
        assert!(matches!(rc, UC_OK | UC_RESYNC));
        (
            rc,
            h,
            events[..h.event_count as usize].to_vec(),
            receipts[..h.receipt_count as usize].to_vec(),
            bodies,
        )
    }
}
impl Drop for Session {
    fn drop(&mut self) {
        assert_eq!(unsafe { uc_destroy(self.0) }, UC_OK);
    }
}
fn cmd(entity: u64, seq: u64, kind: u32, tick: u64) -> UcCommand {
    UcCommand {
        header: UcCommandHeader {
            entity,
            source_seq: seq,
            request_id: seq,
            kind,
            target_tick: tick,
            ..UcCommand::toy().header
        },
        ..UcCommand::toy()
    }
}

#[test]
fn admission_and_terminal_receipts_survive_size_probe_and_contention() {
    let s = Session::new(UC_OFFLINE);
    let (_, baseline, ..) = s.read(UcCursor::default());
    let mut cmds = [cmd(2, 1, UC_CLAIM, 1), cmd(1, 2, UC_CLAIM, 1)];
    let admissions = s.submit(&cmds);
    assert!(
        admissions
            .iter()
            .all(|a| a.code == UC_ACCEPTED && a.tick == 0)
    );
    cmds[0].header.entity = 1; // owned copy at admission
    assert_eq!(s.submit(&cmds[1..])[0].code, UC_DUPLICATE);
    s.step(1);
    let mut h = UcPublication::default();
    let mut short = UcBuffers::empty();
    let mut untouched = UcEntityView {
        entity: 999,
        ..Default::default()
    };
    short.entities = &mut untouched;
    short.entity_capacity = 1;
    assert_eq!(
        unsafe { uc_read(s.0, &baseline.cursor, &short, &mut h) },
        UC_TOO_SMALL
    );
    assert_eq!(
        (
            h.frame_count,
            h.entity_count,
            h.receipt_count,
            h.event_count
        ),
        (1, 2, 2, 2)
    );
    assert_eq!(h.cursor, baseline.cursor);
    assert_eq!(untouched.entity, 999);
    let (_, p, events, receipts, bodies) = s.read(baseline.cursor);
    assert_eq!(bodies[0].seat_owner, 2);
    assert_eq!(
        (
            events[0].entity,
            events[0].tick,
            events[0].seq,
            events[0].request_id
        ),
        (1, 1, 0, 1)
    );
    assert_eq!(
        receipts
            .iter()
            .map(|r| (r.entity, r.request_id, r.tick, r.code))
            .collect::<Vec<_>>(),
        [(2, 1, 1, UC_GRANTED), (1, 2, 1, UC_DENIED)]
    );
    assert_eq!(s.submit(&[cmd(2, 2, UC_RELEASE, 2)])[0].code, UC_ACCEPTED);
    s.step(1);
    assert_eq!(s.read(p.cursor).4[0].seat_owner, 0);
}

#[test]
fn rewind_restores_pending_commands_and_changes_revision() {
    let s = Session::new(UC_OFFLINE);
    let mut c = cmd(1, 1, UC_THRUST, 2);
    c.thrust.delta_vx_mm_s = 3;
    s.submit(&[c]);
    let mut len = 0;
    assert_eq!(
        unsafe { uc_checkpoint(s.0, ptr::null_mut(), 0, &mut len) },
        UC_TOO_SMALL
    );
    let mut bytes = vec![0; len as usize];
    assert_eq!(
        unsafe { uc_checkpoint(s.0, bytes.as_mut_ptr(), len, &mut len) },
        UC_OK
    );
    s.step(2);
    let (_, old, _, a, _) = s.read(UcCursor::default());
    assert_eq!(unsafe { uc_restore(s.0, bytes.as_ptr(), len) }, UC_OK);
    assert_eq!(s.submit(&[c])[0].code, UC_DUPLICATE);
    s.step(2);
    let (rc, new, _, b, _) = s.read(old.cursor);
    assert_eq!(rc, UC_RESYNC);
    assert_eq!(old.state_hash, new.state_hash);
    assert_eq!(a, b);
    s.step(UC_HISTORY_CAPACITY + 1);
    assert_eq!(s.read(new.cursor).0, UC_RESYNC);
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
            assert!(d.bytes >= (2 * size_of::<UcEntityView>()) as u32);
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
    let mut intervals: Vec<_> = samples
        .windows(2)
        .map(|w| (w[1].sent_ns - w[0].sent_ns) as f64 / 1e6)
        .collect();
    intervals.sort_by(f64::total_cmp);
    let percentile = |p: usize| intervals[(p * intervals.len()).div_ceil(100) - 1];
    println!(
        "{} sends, ticks {}..{}, first send {:.2} ms, intervals (ms) mean {mean_ms:.2}, p50 {:.2}, p99 {:.2}, max {:.2}",
        samples.len(),
        first.tick,
        last.tick,
        first.sent_ns as f64 / 1e6,
        percentile(50),
        percentile(99),
        intervals.last().unwrap(),
    );
    assert!((45.0..=55.0).contains(&mean_ms), "{mean_ms} ms");
    assert!(last.tick >= 10 && last.tick > first.tick);
    assert_eq!(unsafe { uc_stop(s.0) }, UC_OK);
    assert_eq!(unsafe { uc_stop(s.0) }, UC_OK);
}
#[test]
fn bootstrap_negotiates_complete_slots_and_rejects_incompatible_identity() {
    unsafe {
        let mut raw = std::mem::MaybeUninit::<UcApi>::uninit();
        let out = raw.as_mut_ptr();
        assert_eq!(
            uc_get_api(UC_ABI_VERSION - 1, size_of::<UcApi>() as u32, out),
            UC_INCOMPATIBLE
        );
        assert_eq!(uc_get_api(UC_ABI_VERSION, 7, out), UC_TOO_SMALL);
        let prefix = std::mem::offset_of!(UcApi, create);
        let mut buffer = [0xfefefefefefefefeu64; 32];
        let short = buffer.as_mut_ptr().cast::<UcApi>();
        assert_eq!(uc_get_api(UC_ABI_VERSION, prefix as u32 + 3, short), UC_OK);
        assert_eq!(ptr::addr_of!((*short).size).read(), prefix as u32);
        assert_eq!(buffer[prefix / 8], 0xfefefefefefefefe);
        assert_eq!(
            uc_get_api(UC_ABI_VERSION, size_of::<UcApi>() as u32, out),
            UC_OK
        );
        let api = raw.assume_init();
        assert_eq!(api.capabilities & UC_CAP_LIVE, UC_CAP_LIVE);
        let mut s = ptr::null_mut();
        let mut cfg = api.toy_config;
        cfg.rules_version ^= 1;
        assert_eq!((api.create)(&cfg, &mut s), UC_INCOMPATIBLE);
        assert!(s.is_null());
        cfg = api.toy_config;
        cfg.rules_digest[0] ^= 1;
        assert_eq!((api.create)(&cfg, &mut s), UC_INCOMPATIBLE);
        assert!(s.is_null());
        cfg = api.toy_config;
        cfg.pack_digest[0] ^= 1;
        assert_eq!((api.create)(&cfg, &mut s), UC_INCOMPATIBLE);
        assert!(s.is_null());
        assert_eq!((api.create)(&api.toy_config, &mut s), UC_OK);
        assert_eq!((api.connect)(s, ptr::null()), UC_UNSUPPORTED);
        assert_eq!((api.destroy)(s), UC_OK);
    }
}

#[test]
fn corpus_repeats_tick_hashes_and_receipts_through_the_manual_step_path() {
    let mut thrust = cmd(2, 1, UC_THRUST, 2);
    thrust.thrust.delta_vx_mm_s = 9;
    let log = [
        cmd(1, 1, UC_CLAIM, 1),
        thrust,
        cmd(2, 2, UC_CLAIM, 2),
        cmd(1, 2, UC_RELEASE, 3),
    ];
    let run = |log: &[UcCommand]| {
        let s = Session::new(UC_OFFLINE);
        let mut trace = [UcCorpusTick::default(); 5];
        assert_eq!(
            unsafe {
                uc_run_corpus(
                    s.0,
                    log.as_ptr(),
                    log.len() as u32,
                    5,
                    trace.as_mut_ptr(),
                    4,
                )
            },
            UC_TOO_SMALL
        );
        assert_eq!(
            unsafe {
                uc_run_corpus(
                    s.0,
                    log.as_ptr(),
                    log.len() as u32,
                    5,
                    trace.as_mut_ptr(),
                    5,
                )
            },
            UC_OK
        );
        trace
    };
    let trace = run(&log);
    assert_eq!(trace, run(&log));
    let manual = Session::new(UC_OFFLINE);
    for row in trace {
        let inputs: Vec<_> = log
            .iter()
            .copied()
            .filter(|c| c.header.target_tick == row.tick)
            .collect();
        manual.submit(&inputs);
        manual.step(1);
        let (_, p, _, receipts, _) = manual.read(UcCursor::default());
        assert_eq!(p.state_hash, row.state_hash);
        let mut canonical = Vec::new();
        for r in receipts {
            canonical.extend(r.entity.to_le_bytes());
            canonical.extend(r.request_id.to_le_bytes());
            canonical.extend(r.tick.to_le_bytes());
            canonical.extend(r.code.to_le_bytes());
        }
        assert_eq!(*blake3::hash(&canonical).as_bytes(), row.receipt_hash);
    }
    let mut changed = log;
    changed[1].thrust.delta_vx_mm_s += 1;
    assert_ne!(trace[1].state_hash, run(&changed)[1].state_hash);
    let before = manual.read(UcCursor::default()).1;
    let mut out = [UcCorpusTick::default(); 5];
    assert_eq!(
        unsafe { uc_run_corpus(manual.0, log.as_ptr(), 4, 5, out.as_mut_ptr(), 5) },
        UC_INVALID
    );
    assert_eq!(manual.read(UcCursor::default()).1.cursor, before.cursor);
}

#[test]
fn invalid_restore_is_atomic_and_cursors_are_scoped_to_a_session() {
    let s = Session::new(UC_OFFLINE);
    let other = Session::new(UC_OFFLINE);
    let before = s.read(UcCursor::default()).1;
    assert_eq!(other.read(before.cursor).0, UC_RESYNC);
    let mut n = 0;
    assert_eq!(
        unsafe { uc_checkpoint(s.0, ptr::null_mut(), 0, &mut n) },
        UC_TOO_SMALL
    );
    let mut saved = vec![0; n as usize];
    assert_eq!(
        unsafe { uc_checkpoint(s.0, saved.as_mut_ptr(), n, &mut n) },
        UC_OK
    );
    assert_eq!(
        unsafe { uc_restore(s.0, saved.as_ptr(), n - 1) },
        UC_INVALID
    );
    saved[12] ^= 1; // first byte of rules digest
    assert_eq!(
        unsafe { uc_restore(s.0, saved.as_ptr(), n) },
        UC_INCOMPATIBLE
    );
    assert_eq!(s.read(UcCursor::default()).1, before);
}

#[test]
fn full_queue_allows_stop_and_cancellation_receipts() {
    let s = Session::new(UC_OFFLINE);
    let cmds: Vec<_> = (1..=u64::from(UC_QUEUE_CAPACITY))
        .map(|i| cmd(1, i, UC_CLAIM, 3))
        .collect();
    assert!(s.submit(&cmds).iter().all(|a| a.code == UC_ACCEPTED));
    assert_eq!(s.submit(&[cmd(2, 1, UC_RELEASE, 3)])[0].code, UC_FULL);
    assert_eq!(unsafe { uc_stop(s.0) }, UC_OK);
    assert_eq!(unsafe { uc_stop(s.0) }, UC_OK);
    let (_, _, _, receipts, _) = s.read(UcCursor::default());
    assert_eq!(receipts.len(), cmds.len());
    assert!(receipts.iter().all(|r| r.code == UC_CANCELLED));
    assert_eq!(unsafe { uc_step(s.0, 1) }, UC_STOPPED);
}

#[test]
fn thrust_coalesces_per_actor_and_tick_and_never_repeats_without_a_sample() {
    let s = Session::new(UC_OFFLINE);
    let mut rejected = cmd(1, 1, UC_THRUST, 1);
    rejected.header.frame_epoch = 9;
    assert_eq!(s.submit(&[rejected])[0].code, UC_STALE);
    assert_eq!(s.submit(&[cmd(1, 1, UC_THRUST, 0)])[0].code, UC_LATE);
    let mut first = cmd(1, 1, UC_THRUST, 1);
    first.thrust.delta_vx_mm_s = 600;
    let mut second = cmd(1, 2, UC_THRUST, 1);
    second.thrust.delta_vx_mm_s = 60;
    s.submit(&[first, second]);
    s.step(1);
    let (_, _, _, r, b) = s.read(UcCursor::default());
    assert_eq!(
        r.iter().map(|r| r.code).collect::<Vec<_>>(),
        [UC_SUPERSEDED, UC_APPLIED]
    );
    assert_eq!((b[0].x_mm, b[0].vx_mm_s), (2, 120));
    s.step(2);
    assert_eq!(s.read(UcCursor::default()).4[0].x_mm, 6);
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
            let mut frame = UcFrame::default();
            let mut bodies = [UcEntityView::default(); 2];
            let mut receipts = [UcReceipt::default(); 8];
            let mut events = [UcEvent::default(); 8];
            b.frames = &mut frame;
            b.frame_capacity = 1;
            b.entities = bodies.as_mut_ptr();
            b.entity_capacity = 2;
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
