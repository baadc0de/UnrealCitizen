//! The floating-point mode check at the C ABI (`fpmode`, `docs/04-persistent-universe.md` §3). The register is never
//! written here: the check reads a substituted value (`fpmode::fake`), so no Rust code runs in another mode. Every entry
//! point but the bootstrap refuses a call made under FTZ | DAZ with `UC_BAD_FP_MODE`, before it reads its arguments or
//! touches any state (outputs untouched, the session's checkpoint, status and registrar unchanged); the bootstrap
//! negotiates as it always did and announces `UC_CAP_FP_MODE` (an old client's view, review r2); raised exception flags
//! alone are no reason to refuse; debug builds assert a live worker's mode at start. The hostile mode itself, set for
//! real around real calls, is tested from C++ (`UnrealCitizen.Sim.FpMode`).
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
fn every_entry_point_but_the_bootstrap_refuses_another_mode_before_touching_anything() {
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
            // WP-F9 §7: the seven slots, each with sentinel outputs.
            let live = UcConfig { mode: UC_LIVE, registrar: token, actor: 5, ..config };
            let row = UcShipResource { kind: UC_SHIP_SEAT, index: 1, pilot: 1, ..Default::default() };
            let mut handle = 77u64;
            let (mut commands, mut grants) = (77u64, 77u64);
            let mut count = 77u32;
            let mut item = UcContentItem { index: 77, ..Default::default() };
            let mut id_bytes = [77u8; 8];
            let mut id_required = 77u32;
            let sky = UcSkyBody { star: [1 << 30, 0, 0], ..Default::default() };
            let (mut sun, mut local) = (UcSun { reserved: 77, ..Default::default() }, UcLocalSun { reserved: 77, ..Default::default() });
            // UC_CAP_PLANET: a dangling handle and sentinel outputs; the mode refusal comes before any is read.
            let planet_config = UcPlanetConfig::default();
            let planet = ptr::dangling_mut::<UcPlanet>();
            let mut out_planet = ptr::dangling_mut::<UcPlanet>();
            let mut planet_status = UcPlanetStatus { phase: 77, ..Default::default() };
            let mut body_info = UcPlanetBodyInfo { id: 77, ..Default::default() };
            let mut tile = UcPlanetTile { skirt_mm: 77, ..Default::default() };
            let mut post = UcPlanetPost {
                position_mm: [77.0; 3],
                height_mm: 77,
                record: [77; 8],
                rock_tint: 77,
                limestone: 77,
                reserved: [77; 6],
            };
            let mut bound = [77i32; 2];
            let mut height = 77i32;
            let mut map_required = 77u32;
            let direction = [77.0f64; 3];
            let calls: Vec<(&str, u32)> = vec![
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
                (
                    "uc_create_strict_with_pack",
                    uc_create_strict_with_pack(&live, pack.as_ptr(), pack.len() as u32, &mut out_session),
                ),
                ("uc_registrar_register", uc_registrar_register(s, 1, 1, &row, 1, &mut handle)),
                ("uc_registrar_retire", uc_registrar_retire(s, 1, 1)),
                ("uc_admitted_counts", uc_admitted_counts(s, &mut commands, &mut grants)),
                ("uc_content_count", uc_content_count(s, UC_CONTENT_VEHICLE, &mut count)),
                ("uc_content_item", uc_content_item(s, UC_CONTENT_VEHICLE, 0, &mut item)),
                ("uc_content_id", uc_content_id(s, UC_CONTENT_VEHICLE, 0, id_bytes.as_mut_ptr(), 8, &mut id_required)),
                ("uc_create_at", uc_create_at(&config, ptr::null(), 0, 0, 9, &mut out_session)),
                ("uc_sun", uc_sun(&sky, 9, &mut sun)),
                ("uc_local_sun", uc_local_sun(&sky, sky.star.as_ptr(), 9, &mut local)),
                ("uc_planet_open", uc_planet_open(&planet_config, &mut out_planet)),
                ("uc_planet_status", uc_planet_status(planet, &mut planet_status)),
                ("uc_planet_cancel", uc_planet_cancel(planet)),
                ("uc_planet_close", uc_planet_close(planet)),
                ("uc_planet_body", uc_planet_body(planet, 0, &mut body_info)),
                ("uc_planet_tile", uc_planet_tile(planet, 0, 0, 0, 0, 0, &mut tile, &mut post)),
                ("uc_planet_bound", uc_planet_bound(planet, 0, 0, 0, 0, 0, bound.as_mut_ptr())),
                ("uc_planet_height", uc_planet_height(planet, 0, direction.as_ptr(), &mut height)),
                ("uc_planet_map", uc_planet_map(planet, 0, 0, 0, ptr::null_mut(), 0, &mut map_required)),
                ("uc_stop", uc_stop(s)),
                ("uc_registrar_destroy", uc_registrar_destroy(token)),
                ("uc_destroy", uc_destroy(s)),
            ];
            assert_eq!(out_session, sentinel, "no session handle written");
            assert_eq!(
                (admission.code, publication.tick, st.tick, schedule.sealed_tick, required, sample.tick, rows[0].tick),
                (77, 77, 77, 77, 77, 77, 77),
                "no output written"
            );
            assert_eq!((receipt.tick, out_token, grant_admission.code, view.tick), (77, 77, 77, 77), "no output written");
            assert_eq!((handle, commands, grants, count, item.index, id_required), (77, 77, 77, 77, 77, 77), "no output written");
            assert_eq!((id_bytes, sun.reserved, local.reserved), ([77; 8], 77, 77), "no output written");
            assert_eq!(
                (
                    out_planet,
                    planet_status.phase,
                    body_info.id,
                    tile.skirt_mm,
                    post.height_mm,
                    post.record[0],
                    post.rock_tint,
                    bound,
                    height,
                    map_required
                ),
                (
                    ptr::dangling_mut::<UcPlanet>(),
                    77,
                    77,
                    77,
                    77,
                    77,
                    77,
                    [77; 2],
                    77,
                    77
                ),
                "no planet output written"
            );
            calls
        };
        assert_eq!(refused.len(), 39, "every export of ucsim.h but uc_get_api");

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

/// An old v3 client in another mode (review r2): the bootstrap negotiates as it always did, the whole table copied and
/// `UC_CAP_FP_MODE` announced, so the client can learn why its next call, a step, is refused with code 11.
#[test]
fn an_old_client_in_another_mode_negotiates_and_learns_why_its_calls_are_refused() {
    unsafe {
        let mut s = ptr::null_mut();
        assert_eq!(uc_create(&route_config(), &mut s), UC_OK);
        {
            let _fake = fake::Scope::new(FTZ_DAZ);
            // Plain words, not a UcApi: a zeroed table would hold null function pointers.
            let mut words = [0u64; size_of::<UcApi>() / 8];
            let rc = uc_get_api(UC_ABI_VERSION, size_of::<UcApi>() as u32, words.as_mut_ptr().cast());
            assert_eq!(rc, UC_OK, "the bootstrap is exempt");
            let api = &*words.as_ptr().cast::<UcApi>();
            assert_eq!((api.size, api.version), (size_of::<UcApi>() as u32, UC_ABI_VERSION));
            assert_ne!(api.capabilities & UC_CAP_FP_MODE, 0, "the capability is announced");
            assert_eq!((api.step)(s, 1), UC_BAD_FP_MODE, "the table's step refuses the mode");
            assert_eq!(uc_step(s, 1), UC_BAD_FP_MODE);
        }
        assert_eq!(status_of(s).tick, 0, "nothing stepped");
        assert_eq!(uc_step(s, 1), UC_OK, "served in the default mode");
        assert_eq!(uc_destroy(s), UC_OK);
    }
}

/// Debug builds assert a live worker's mode at start (a thread Rust spawns starts in the platform default): a worker that
/// reads another mode panics, which ends its session with the terminal `UC_PANIC` before any tick. The workers inherit the
/// substituted value of the thread that creates the session, which here creates it below the entry point (the entry
/// point would refuse).
#[cfg(debug_assertions)]
#[test]
fn debug_builds_assert_the_live_workers_mode_at_start() {
    unsafe {
        let config = UcConfig { mode: UC_LIVE, ..route_config() };
        let s = {
            let _fake = fake::Scope::new(FTZ_DAZ);
            Box::into_raw(create_session(config, None, false, 0).ok().expect("a live session"))
        };
        let until = Instant::now() + Duration::from_secs(5);
        let st = loop {
            let st = status_of(s);
            if st.terminal_error != UC_OK {
                break st;
            }
            assert!(Instant::now() < until, "the workers assert at start");
            thread::sleep(Duration::from_millis(2));
        };
        assert_eq!((st.terminal_error, st.stopped, st.tick), (UC_PANIC, 1, 0));
        assert_eq!(uc_step(s, 1), UC_POISONED);
        assert_eq!(uc_stop(s), UC_OK);
        assert_eq!(uc_destroy(s), UC_OK);
    }
}

/// WP-F8 §10 PR 2 "the floating-point mode" (findings r32-6, r36-a7): on the walk bundle, with a walker aboard a ship whose
/// lift was called, `UC_WALK`, `UC_DOOR_ORDER` and `UC_LIFT_CALL` submissions, a step and a v7 `uc_restore` made under
/// FTZ | DAZ | round-toward-zero are each `UC_BAD_FP_MODE`, the state byte-equal to before; `uc_get_api` still
/// negotiates.
#[test]
fn the_walker_commands_and_a_walking_step_refuse_another_mode() {
    unsafe {
        let config = UcConfig { pack_digest: toy::walk_digest(), seed: CORPUS_SEED, ..UcConfig::toy() };
        let mut s = ptr::null_mut();
        assert_eq!(uc_create(&config, &mut s), UC_OK);
        let mut a = UcAdmission::default();
        let mut ship = UcCommand::new(UC_CREATE, 40);
        (ship.header.source_seq, ship.header.request_id, ship.header.target_tick) = (1, 1, 1);
        ship.payload = UcPayload { raw: crate::host::create_words(UC_KIND_SHIP, 1, 0, [0, 0, 10_000], [0; 3]) };
        assert_eq!(uc_submit(s, &ship, 1, &mut a), UC_OK);
        assert_eq!(uc_step(s, 2), UC_OK);
        // The ship's frame is the first after the content frames (the hangar is 1).
        let mut walker = UcCommand::new(UC_CREATE, 7);
        (walker.header.source_seq, walker.header.request_id, walker.header.target_tick) = (1, 1, 3);
        walker.payload = UcPayload { raw: crate::host::create_words(UC_KIND_WALKER, 2, 0, [3_000, 0, 0], [0; 3]) };
        assert_eq!(uc_submit(s, &walker, 1, &mut a), UC_OK);
        assert_eq!(a.code, UC_ACCEPTED);
        let mut call = UcCommand::new(UC_LIFT_CALL, 40);
        (call.header.generation, call.header.source_seq, call.header.request_id, call.header.target_tick) = (1, 2, 2, 5);
        call.payload.raw[0] = 7;
        assert_eq!(uc_submit(s, &call, 1, &mut a), UC_OK);
        assert_eq!(a.code, UC_ACCEPTED);
        assert_eq!(uc_step(s, 40), UC_OK);
        let before = checkpoint_of(s);
        let mut walk = UcCommand::new(UC_WALK, 7);
        (walk.header.generation, walk.header.frame, walk.header.frame_epoch) = (1, 2, 1);
        (walk.header.source_seq, walk.header.request_id, walk.header.target_tick) = (2, 2, 50);
        walk.payload.raw[0] = 1;
        walk.payload.raw[4] = 30;
        let mut door = UcCommand::new(UC_DOOR_ORDER, 40);
        (door.header.generation, door.header.source_seq, door.header.request_id, door.header.target_tick) = (1, 3, 3, 50);
        door.payload.raw[0] = 7;
        door.payload.raw[1] = 1 | u64::from(UC_DOOR_OPEN) << 32;
        let mut call2 = call;
        (call2.header.source_seq, call2.header.request_id, call2.header.target_tick) = (4, 4, 50);
        let refused = {
            let _fake = fake::Scope::new(FTZ_DAZ | 3 << 13);
            let mut adm = UcAdmission { code: 77, ..Default::default() };
            let codes = [
                ("UC_WALK", uc_submit(s, &walk, 1, &mut adm)),
                ("UC_DOOR_ORDER", uc_submit(s, &door, 1, &mut adm)),
                ("UC_LIFT_CALL", uc_submit(s, &call2, 1, &mut adm)),
                ("a walking step", uc_step(s, 1)),
                ("a v7 restore", uc_restore(s, before.as_ptr(), before.len() as u32)),
            ];
            assert_eq!(adm.code, 77, "no admission written");
            let mut words = vec![0u64; size_of::<UcApi>().div_ceil(8)];
            assert_eq!(uc_get_api(UC_ABI_VERSION, size_of::<UcApi>() as u32, words.as_mut_ptr().cast()), UC_OK, "the bootstrap still negotiates");
            codes
        };
        for (what, code) in refused {
            assert_eq!(code, UC_BAD_FP_MODE, "{what}");
        }
        assert_eq!(checkpoint_of(s), before, "the state is as it was");
        assert_eq!(uc_destroy(s), UC_OK);
    }
}
