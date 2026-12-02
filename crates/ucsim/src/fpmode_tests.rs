//! The pinned floating-point mode through the C ABI (`fpmode`, `docs/04-persistent-universe.md` §3): a caller holding
//! FTZ and DAZ (and round toward zero) creates a session on the route toy, steps a ship through spool, calibration and
//! into a quantum leg, checkpoints, restores into a fresh session and runs it on with `uc_run_corpus`. After every call
//! the caller's MXCSR is exactly what it set, every publication the call made ran in the canonical mode (the test probe
//! in `Host::publish`), and every published state hash equals the run made in the default mode.
use crate::{
    fpmode::{self, FpModeGuard, Outer, probe},
    *,
};
use std::{
    ptr,
    thread,
    time::{Duration, Instant},
};
use uc_protocol::PersistId;

const FTZ_DAZ: u32 = FpModeGuard::CANONICAL | FpModeGuard::FTZ | FpModeGuard::DAZ;
const HOSTILE: u32 = FTZ_DAZ | FpModeGuard::ROUND_TOWARD_ZERO;

fn route_config() -> UcConfig {
    UcConfig { pack_digest: toy::route_digest(), seed: CORPUS_SEED, ..UcConfig::toy() }
}
/// A command on lane 1 with sequence `seq`, for tick `target`.
fn command(kind: u32, seq: u64, target: u64, words: [u64; 12]) -> UcCommand {
    let mut c = UcCommand::new(kind, 1);
    c.header.source_seq = seq;
    c.header.request_id = seq;
    c.header.target_tick = target;
    c.header.generation = if kind == UC_CREATE { 0 } else { 1 };
    c.payload = UcPayload { raw: words };
    c
}
/// Pilot 7's quantum order at epoch 1.
fn order(action: u32, destination: u32) -> [u64; 12] {
    let mut w = [0; 12];
    (w[0], w[1], w[2]) = (7, 1, u64::from(action) | (u64::from(destination) << 32));
    w
}

/// Calls made by a caller holding `mode`.
struct Caller {
    mode: u32,
}
impl Caller {
    /// Make one call under the caller's mode. Afterwards the caller's MXCSR is exactly its own, and each publication the
    /// call made (at least one when `publishes`) ran in the canonical mode.
    fn call(&self, what: &str, publishes: bool, f: impl FnOnce() -> u32) -> u32 {
        probe::take();
        let outer = Outer::set(self.mode);
        let rc = f();
        let after = fpmode::current();
        drop(outer);
        let seen = probe::take();
        assert_eq!(after, self.mode, "{what}: the caller's MXCSR afterwards");
        assert!(!publishes || !seen.is_empty(), "{what} publishes");
        // The call's own arithmetic may have raised exception flags by then; the mode bits are the canonical ones.
        assert!(seen.iter().all(|&v| v & !FpModeGuard::FLAGS == FpModeGuard::CANONICAL), "{what} published under {seen:#x?}");
        rc
    }
    /// The latest publication's tick and state hash, read with empty buffers (the header alone).
    fn state(&self, s: *mut UcSession) -> (u64, [u8; 32]) {
        let mut h = UcPublication::default();
        let rc = self.call("uc_read", false, || unsafe { uc_read(s, &UcCursor::default(), &UcBuffers::empty(), &mut h) });
        assert_eq!(rc, UC_TOO_SMALL);
        (h.tick, h.state_hash)
    }
    fn submit(&self, s: *mut UcSession, commands: &[UcCommand]) {
        let mut a = vec![UcAdmission::default(); commands.len()];
        let rc = self.call("uc_submit", false, || unsafe {
            uc_submit(s, commands.as_ptr(), commands.len() as u32, a.as_mut_ptr())
        });
        assert_eq!(rc, UC_OK);
        assert!(a.iter().all(|a| a.code == UC_ACCEPTED), "{a:?}");
    }
}

/// The scenario's published (tick, state hash) observations under a caller holding `mode`.
fn scenario(mode: u32) -> Vec<(u64, [u8; 32])> {
    let caller = Caller { mode };
    let config = route_config();
    let (mut s, mut t) = (ptr::null_mut(), ptr::null_mut());
    let mut seen = Vec::new();
    unsafe {
        assert_eq!(caller.call("uc_create", true, || uc_create(&config, &mut s)), UC_OK);
        caller.submit(s, &[
            command(UC_CREATE, 1, 1, crate::host::create_words(UC_KIND_SHIP, 5, 1, [1_000_000, 0, 0], [0; 3])),
            command(UC_PILOT, 2, 1, [7, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]),
            command(UC_QUANTUM, 3, 1, order(UC_QT_SPOOL, 0)),
            command(UC_QUANTUM, 4, 1, order(UC_QT_TARGET, 1)),
        ]);
        assert_eq!(caller.call("uc_step", true, || uc_step(s, 330)), UC_OK);
        seen.push(caller.state(s));
        caller.submit(s, &[command(UC_QUANTUM, 5, 331, order(UC_QT_ENGAGE, 0))]);
        assert_eq!(caller.call("uc_step", true, || uc_step(s, 61)), UC_OK);
        seen.push(caller.state(s));
        {
            let host = (*s).shared.as_ref().host.lock().unwrap();
            let q = host.world.entities()[&PersistId(1)].ship.as_ref().unwrap().quantum;
            assert_eq!(q.phase, uc_rules::quantum::Phase::Transit, "the leg is under way");
        }
        let mut len = 0;
        assert_eq!(caller.call("uc_checkpoint", false, || uc_checkpoint(s, ptr::null_mut(), 0, &mut len)), UC_TOO_SMALL);
        let mut bytes = vec![0u8; len as usize];
        assert_eq!(caller.call("uc_checkpoint", false, || uc_checkpoint(s, bytes.as_mut_ptr(), len, &mut len)), UC_OK);
        assert_eq!(caller.call("uc_create", true, || uc_create(&config, &mut t)), UC_OK);
        assert_eq!(caller.call("uc_restore", true, || uc_restore(t, bytes.as_ptr(), len)), UC_OK);
        seen.push(caller.state(t));
        let mut rows = vec![UcCorpusTick::default(); 60];
        let rc = caller.call("uc_run_corpus", true, || uc_run_corpus(t, ptr::null(), 0, 60, rows.as_mut_ptr(), 60));
        assert_eq!(rc, UC_OK);
        seen.extend(rows.iter().map(|r| (r.tick, r.state_hash)));
        assert_eq!(caller.call("uc_step", true, || uc_step(s, 60)), UC_OK);
        assert_eq!(caller.state(s), caller.state(t), "the restored session ran on as the original did");
        for x in [s, t] {
            assert_eq!(caller.call("uc_stop", false, || uc_stop(x)), UC_OK);
            assert_eq!(caller.call("uc_destroy", false, || uc_destroy(x)), UC_OK);
        }
    }
    seen
}

#[test]
fn abi_calls_pin_the_canonical_mode_and_publish_the_default_modes_states() {
    let reference = scenario(FpModeGuard::CANONICAL);
    for mode in [FTZ_DAZ, HOSTILE] {
        assert_eq!(scenario(mode), reference, "caller mode {mode:#x}");
    }
}

/// A live session created by a caller holding FTZ, DAZ and round toward zero: its scheduler runs in the canonical mode
/// (debug builds assert it before each tick; a failed assertion is a worker panic, terminal as `UC_PANIC`).
#[test]
fn the_live_worker_ticks_in_the_canonical_mode() {
    let caller = Caller { mode: HOSTILE };
    let config = UcConfig { mode: UC_LIVE, ..route_config() };
    let mut s = ptr::null_mut();
    assert_eq!(caller.call("uc_create", true, || unsafe { uc_create(&config, &mut s) }), UC_OK);
    let until = Instant::now() + Duration::from_secs(5);
    loop {
        let mut status = UcStatus::default();
        if caller.call("uc_status", false, || unsafe { uc_status(s, &mut status) }) == UC_OK {
            assert_eq!(status.terminal_error, UC_OK, "the worker is not terminal");
            if status.tick >= 3 {
                break;
            }
        }
        assert!(Instant::now() < until, "the live session ticks");
        thread::sleep(Duration::from_millis(5));
    }
    assert_eq!(unsafe { uc_destroy(s) }, UC_OK);
}
