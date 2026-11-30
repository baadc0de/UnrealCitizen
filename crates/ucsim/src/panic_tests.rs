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
    let mut h: Host = Host::new(cfg, crate::toy::content(), 1).unwrap();
    let mut create = UcCommand::new(UC_CREATE, 1);
    create.header.source_seq = 1;
    create.header.request_id = 1;
    create.header.target_tick = 1;
    create.payload.raw = crate::host::create_words(UC_KIND_BODY, 0, 0, [0; 3], [60, 0, 0]);
    assert_eq!(h.admit(create, 0).code, UC_ACCEPTED);
    h.step(0).unwrap();
    let mut c = UcCommand::new(UC_THRUST, 1);
    c.header.generation = 1;
    c.header.frame_epoch = 1;
    c.header.source_seq = 2;
    c.header.request_id = 2;
    c.header.target_tick = 2;
    c.header.sample_ns = 10;
    c.payload.thrust = UcThrust {
        delta_v_mm_s: [90, 0, 0],
    };
    let expired = c.header.sample_ns + UC_INPUT_LIFETIME_NS + 1;
    assert_eq!(h.admit(c, expired).code, UC_STALE);
    assert_eq!(h.admit(c, c.header.sample_ns).code, UC_ACCEPTED);
    h.step(expired).unwrap();
    let p = h.latest();
    assert_eq!((p.receipts[0].code, p.receipts[0].generation), (UC_STALE, 1));
    assert!(p.events.is_empty());
    assert_eq!(p.entities[0].vel_mm_s, [60, 0, 0]);
    // Expiry across a destroy and a re-create: the receipt names the generation at execution (2).
    let mut destroy = UcCommand::new(UC_DESTROY, 1);
    destroy.header.generation = 1;
    destroy.header.frame_epoch = 1;
    destroy.header.source_seq = 3;
    destroy.header.request_id = 3;
    destroy.header.target_tick = 3;
    let mut again = create;
    again.header.source_seq = 4;
    again.header.request_id = 4;
    again.header.target_tick = 3;
    let mut late = c;
    late.header.source_seq = 5;
    late.header.request_id = 5;
    late.header.target_tick = 4;
    late.header.sample_ns = expired;
    for command in [destroy, again, late] {
        assert_eq!(h.admit(command, expired).code, UC_ACCEPTED);
    }
    h.step(expired).unwrap();
    h.step(expired + UC_INPUT_LIFETIME_NS + 1).unwrap();
    let p = h.latest();
    assert_eq!((p.receipts[0].request_id, p.receipts[0].code, p.receipts[0].generation), (5, UC_STALE, 2));
}
