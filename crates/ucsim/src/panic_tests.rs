//! Fault injection exists only in the Rust unit-test build, behind the real C entries.
use super::*;
use std::{
    thread,
    time::{Duration, Instant},
};

fn session(mode: u32) -> *mut UcSession {
    let mut cfg = UcConfig::toy();
    cfg.mode = mode;
    let mut handle = ptr::null_mut();
    assert_eq!(unsafe { uc_create(&cfg, &mut handle) }, UC_OK);
    handle
}

#[test]
fn panicking_mutation_poison_is_queryable_and_teardown_is_safe() {
    unsafe {
        let s = session(UC_OFFLINE);
        (*s).shared.as_ref().fail_step.store(true, SeqCst);
        assert_eq!(uc_step(s, 1), UC_PANIC);
        assert_eq!(uc_step(s, 1), UC_POISONED);
        let mut status = UcStatus::default();
        assert_eq!(uc_status(s, &mut status), UC_OK);
        assert_eq!((status.terminal_error, status.stopped), (UC_PANIC, 1));
        assert_eq!(uc_stop(s), UC_OK);
        assert_eq!(uc_destroy(s), UC_OK);
    }
}

#[test]
fn worker_unwind_is_terminal_and_survives_status_polling() {
    unsafe {
        let s = session(UC_LIVE);
        (*s).shared.as_ref().fail_worker.store(true, SeqCst);
        let until = Instant::now() + Duration::from_secs(2);
        loop {
            let mut status = UcStatus::default();
            if uc_status(s, &mut status) == UC_OK && status.terminal_error == UC_PANIC {
                assert_eq!(status.stopped, 1);
                break;
            }
            assert!(Instant::now() < until);
            thread::sleep(Duration::from_millis(1));
        }
        assert_eq!(uc_submit(s, ptr::null(), 0, ptr::null_mut()), UC_POISONED);
        assert_eq!(uc_destroy(s), UC_OK);
    }
}
#[test]
fn live_expiry_uses_the_sample_clock_at_admission_and_at_apply() {
    let mut cfg = UcConfig::toy();
    cfg.mode = UC_LIVE;
    let mut h = Host::new(cfg, 1);
    let c = UcCommand {
        header: UcCommandHeader {
            entity: 1,
            source_seq: 1,
            request_id: 1,
            kind: UC_THRUST,
            target_tick: 1,
            sample_ns: 10,
            ..UcCommand::toy().header
        },
        thrust: UcThrust { delta_vx_mm_s: 90 },
    };
    let expired = c.header.sample_ns + UC_INPUT_LIFETIME_NS + 1;
    assert_eq!(h.admit(c, expired).code, UC_STALE);
    assert_eq!(h.admit(c, c.header.sample_ns).code, UC_ACCEPTED);
    h.step(expired).unwrap();
    let p = h.latest();
    assert_eq!(p.receipts[0].code, UC_STALE);
    assert!(p.events.is_empty());
    assert_eq!(p.bodies[0].vx_mm_s, 60);
}
