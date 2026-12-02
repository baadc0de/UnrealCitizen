//! The floating-point mode check at the C ABI (`fpmode`, `docs/04-persistent-universe.md` §3). The register is never
//! written here: the check reads a substituted value (`fpmode::fake`), so no Rust code runs in another mode. Every entry
//! point refuses a call made under FTZ | DAZ with `UC_BAD_FP_MODE`, before it reads its arguments or touches any state
//! (outputs untouched, the session's checkpoint, status and registrar unchanged); raised exception flags alone are no
//! reason to refuse; a live worker that starts in another mode ends its session with that terminal error. The hostile
//! mode itself, set for real around real calls, is tested from C++ (`UnrealCitizen.Sim.FpMode`).
use crate::{fpmode::fake, *};
use std::{
    ptr,
    thread,
    time::{Duration, Instant},
};

const FTZ_DAZ: u32 = UC_MXCSR_DEFAULT | 1 << 15 | 1 << 6;

fn route_config() -> UcConfig {
    UcConfig { pack_digest: toy::route_digest(), seed: CORPUS_SEED, ..UcConfig::toy() }
}
fn create(lane: u64, seq: u64, target: u64) -> UcCommand {
    let mut c = UcCommand::new(UC_CREATE, lane);
    (c.header.source_seq, c.header.request_id, c.header.target_tick) = (seq, seq, target);
    c.payload = UcPayload { raw: crate::host::create_words(UC_KIND_SHIP, 5, 1, [1_000_000, 0, 0], [0; 3]) };
    c
}
unsafe fn checkpoint_of(s: *mut UcSession) -> Vec<u8> {
    let mut len = 0;
    assert_eq!(unsafe { uc_checkpoint(s, ptr::null_mut(), 0, &mut len) }, UC_TOO_SMALL);
    let mut bytes = vec![0u8; len as usize];
    assert_eq!(unsafe { uc_checkpoint(s, bytes.as_mut_ptr(), len, &mut len) }, UC_OK);
    bytes
}
unsafe fn status_of(s: *mut UcSession) -> UcStatus {
    let mut st = UcStatus::default();
    assert_eq!(unsafe { uc_status(s, &mut st) }, UC_OK);
    st
}

#[test]
fn every_entry_point_refuses_another_mode_before_touching_anything() {
    unsafe {
        let config = route_config();
        let mut s = ptr::null_mut();
        assert_eq!(uc_create(&config, &mut s), UC_OK);
        let mut a = UcAdmission::default();
        assert_eq!(uc_submit(s, &create(1, 1, 1), 1, &mut a), UC_OK);
        assert_eq!(a.code, UC_ACCEPTED);
        assert_eq!(uc_step(s, 3), UC_OK);
        // One command pending, so a stop would publish its cancellation.
        assert_eq!(uc_submit(s, &create(2, 1, 9), 1, &mut a), UC_OK);
        let seat = UcSeatSpec { seat: 17, ship: 4, pilot: 1, ..Default::default() };
        let mut token = 0;
        assert_eq!(uc_registrar_create(0, &seat, 1, &mut token), UC_OK);
        let before = checkpoint_of(s);
        let status = status_of(s);

        let refused = {
            let _fake = fake::Scope::new(FTZ_DAZ);
            // Outputs carry sentinels: a refused call writes none of them.
            let sentinel = ptr::dangling_mut::<UcSession>();
            let mut out_session = sentinel;
            // Plain words, not a UcApi: a zeroed table would hold null function pointers.
            let mut api = [0u64; size_of::<UcApi>() / 8];
            let mut admission = UcAdmission { code: 77, ..Default::default() };
            let mut publication = UcPublication { tick: 77, ..Default::default() };
            let mut st = UcStatus { tick: 77, ..Default::default() };
            let mut schedule = UcSchedule { sealed_tick: 77, ..Default::default() };
            let mut required = 77u32;
            let mut sample = UcSendSample { tick: 77, ..Default::default() };
            let mut rows = [UcCorpusTick { tick: 77, ..Default::default() }];
            let mut receipt = UcReceipt { tick: 77, ..Default::default() };
            let mut out_token = 77u64;
            let mut grant_admission = UcGrantAdmission { code: 77, ..Default::default() };
            let mut view = UcGrantView { tick: 77, ..Default::default() };
            let pack = toy::route_encoded();
            let corpus = UcCorpusCommand { admit_after: 3, command: create(3, 1, 4) };
            let grant = UcGrantCommand { request_id: 1, operation: UC_CLAIM, kind: UC_SEAT, resource: 17, ..Default::default() };
            let calls: Vec<(&str, u32)> = vec![
                ("uc_get_api", uc_get_api(UC_ABI_VERSION, size_of::<UcApi>() as u32, api.as_mut_ptr().cast())),
                ("uc_create", uc_create(&config, &mut out_session)),
                ("uc_create_with_pack", uc_create_with_pack(&config, pack.as_ptr(), pack.len() as u32, &mut out_session)),
                ("uc_connect", uc_connect(s, &config)),
                ("uc_submit", uc_submit(s, &create(3, 1, 9), 1, &mut admission)),
                ("uc_read", uc_read(s, &UcCursor::default(), &UcBuffers::empty(), &mut publication)),
                ("uc_status", uc_status(s, &mut st)),
                ("uc_schedule", uc_schedule(s, &mut schedule)),
                ("uc_step", uc_step(s, 1)),
                ("uc_checkpoint", uc_checkpoint(s, ptr::null_mut(), 0, &mut required)),
                ("uc_restore", uc_restore(s, before.as_ptr(), before.len() as u32)),
                ("uc_diagnostics", uc_diagnostics(s, &mut sample)),
                ("uc_run_corpus", uc_run_corpus(s, &corpus, 1, 1, rows.as_mut_ptr(), 1)),
                ("uc_lane_receipt", uc_lane_receipt(s, 1, &mut receipt)),
                ("uc_registrar_create", uc_registrar_create(0, &seat, 1, &mut out_token)),
                ("uc_registrar_seats", uc_registrar_seats(token, &seat, 1)),
                ("uc_grant_submit", uc_grant_submit(s, &grant, &mut grant_admission)),
                ("uc_grant_read", uc_grant_read(s, UC_SEAT, 17, 1, 0, &mut view)),
                ("uc_stop", uc_stop(s)),
                ("uc_registrar_destroy", uc_registrar_destroy(token)),
                ("uc_destroy", uc_destroy(s)),
            ];
            assert_eq!(out_session, sentinel, "no session handle written");
            assert!(api.iter().all(|&w| w == 0), "no API table written");
            assert_eq!(
                (admission.code, publication.tick, st.tick, schedule.sealed_tick, required, sample.tick, rows[0].tick),
                (77, 77, 77, 77, 77, 77, 77),
                "no output written"
            );
            assert_eq!((receipt.tick, out_token, grant_admission.code, view.tick), (77, 77, 77, 77), "no output written");
            calls
        };
        assert_eq!(refused.len(), 21, "every export of ucsim.h");
        for (what, code) in &refused {
            assert_eq!(*code, UC_BAD_FP_MODE, "{what}");
        }
        // In the default mode again: the session, its pending command and the registrar are as they were.
        assert_eq!(checkpoint_of(s), before, "the session's state");
        let after = status_of(s);
        assert_eq!(
            (after.tick, after.pending, after.stopped, after.terminal_error),
            (status.tick, status.pending, status.stopped, status.terminal_error)
        );
        assert_eq!(after.pending, 1);
        assert_eq!(uc_registrar_seats(token, &seat, 1), UC_OK, "the registrar is live");
        assert_eq!(uc_stop(s), UC_OK);
        assert_eq!(uc_destroy(s), UC_OK);
        assert_eq!(uc_registrar_destroy(token), UC_OK);
    }
}

/// Raised exception flags are status, not mode: a call made with every flag set is served.
#[test]
fn raised_exception_flags_are_no_reason_to_refuse() {
    unsafe {
        let mut s = ptr::null_mut();
        let _fake = fake::Scope::new(UC_MXCSR_DEFAULT | UC_MXCSR_FLAGS);
        assert_eq!(uc_create(&route_config(), &mut s), UC_OK);
        assert_eq!(uc_step(s, 2), UC_OK);
        assert_eq!(status_of(s).tick, 2);
        assert_eq!(uc_destroy(s), UC_OK);
    }
}

/// A live session whose workers start in another mode: the scheduler never ticks, and the session ends with the terminal
/// error `UC_BAD_FP_MODE` (stopped; status, stop and destroy still served). The workers inherit the substituted value of
/// the thread that creates the session, which here creates it below the entry point (the entry point would refuse).
#[test]
fn a_live_worker_started_in_another_mode_ends_its_session() {
    unsafe {
        let config = UcConfig { mode: UC_LIVE, ..route_config() };
        let s = {
            let _fake = fake::Scope::new(FTZ_DAZ);
            Box::into_raw(create_session(config, None).ok().expect("a live session"))
        };
        let until = Instant::now() + Duration::from_secs(5);
        let st = loop {
            let st = status_of(s);
            if st.terminal_error != UC_OK {
                break st;
            }
            assert!(Instant::now() < until, "the workers check at start");
            thread::sleep(Duration::from_millis(2));
        };
        assert_eq!((st.terminal_error, st.stopped, st.tick), (UC_BAD_FP_MODE, 1, 0));
        assert_eq!(uc_step(s, 1), UC_POISONED);
        assert_eq!(uc_stop(s), UC_OK);
        assert_eq!(uc_destroy(s), UC_OK);
    }
}
