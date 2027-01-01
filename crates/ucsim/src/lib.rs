//! Fixed-width C entry points. All Rust unwinding ends inside this module.
#![deny(unsafe_op_in_unsafe_fn)]
mod checkpoint;
mod content_query;
mod corpus;
/// The floating-point mode check of every entry point: Rust only (its codes are in `records`).
///
/// cbindgen:ignore
pub mod fpmode;
mod host;
mod planet;
mod records;
pub mod registrar;
mod session;
mod sky;
pub mod toy;
pub use corpus::{CORPUS_SEED, Witness, replay_log, replay_log_model, replay_log_on};
pub use host::create_words;
pub use planet::UcPlanet;
/// UC_CAP_PLANET: the nine slots' own entry points (tests and the header name them directly).
pub use planet::{
    uc_planet_body, uc_planet_bound, uc_planet_cancel, uc_planet_close, uc_planet_height, uc_planet_map,
    uc_planet_open, uc_planet_render_height, uc_planet_status, uc_planet_tile,
};
/// Rust-only cache counters and test hooks for planet integration tests; not part of the C ABI.
///
/// cbindgen:ignore
pub use planet::{PlanetSaveHold, planet_cache_report, planet_hold_save};
pub use records::*;
pub use session::UcSession;

/// WP-F9 §4.3: the privately stepped strict fixture for the incarnation corpus. Compiled only with the `fixtures`
/// feature (enabled by `uc-conformance` and this crate's own tests), never in the library built for the game; `UcApi`
/// is unchanged by it.
#[cfg(any(test, feature = "fixtures"))]
pub mod fixtures {
    use super::*;

    /// Open an **offline** session attached **strict** to the offline registrar `registrar_token` as `actor`, on the
    /// built-in content `config` names or on `pack` (an encoded bundle whose digest `config.pack_digest` names). It
    /// runs the production registrar decision, registration, retirement and detach paths; only the clock differs (the
    /// caller steps it with `uc_step`). Release it with `uc_stop` and `uc_destroy`.
    pub fn open_strict_offline(
        registrar_token: u64,
        actor: u64,
        config: UcConfig,
        pack: Option<&[u8]>,
    ) -> Result<*mut UcSession, u32> {
        if registrar_token == 0 || actor == 0 {
            return Err(UC_INVALID);
        }
        let cfg = UcConfig { mode: UC_OFFLINE, registrar: registrar_token, actor, ..config };
        let content = match pack {
            None => None,
            Some(bytes) => Some(uc_pack::Bundle::decode(bytes).map_err(|_| UC_INCOMPATIBLE)?),
        };
        Ok(Box::into_raw(create_session(cfg, content, true, 0)?))
    }

    /// The registrar's rules under its lock (white-box checks of the stored values, WP-F9 §9).
    pub use crate::registrar::{hold, hold_then_poison, poison, with_rules};

    /// A ship's stored pilot epoch in a session's world (WP-F9 §9: the Rust pilot-transition test), and whether that
    /// incarnation is live. Takes the session by reference (review r4 #13): the caller turns its handle into one, under
    /// its own `unsafe`, where it knows the handle is live.
    pub fn stored_pilot_epoch(session: &UcSession, ship: u64, generation: u64) -> Option<u64> {
        let host = session.shared.host.lock().ok()?;
        let e = host.world.entities().get(&uc_protocol::PersistId(ship))?;
        (u64::from(e.generation) == generation).then(|| e.ship.as_ref().map(|s| s.pilot.epoch)).flatten()
    }
}

use host::Host;
use std::{
    panic::{AssertUnwindSafe, catch_unwind},
    ptr,
    sync::atomic::Ordering::SeqCst,
};
type CallResult = Result<(), u32>;

// Every entry point but `uc_get_api` runs through `guard` or `session_call`, which first refuse a call made in another
// floating-point mode than the default (`UC_BAD_FP_MODE`, `fpmode`), before any argument, handle or state is read. The
// default mode is the caller's obligation (Windows) or a ucsim precondition (Linux); the refusal is best-effort detection
// of a caller that breaks it, not a guarantee (`docs/04-persistent-universe.md` §3).
fn guard(f: impl FnOnce() -> CallResult) -> u32 {
    if let Err(code) = fpmode::check() {
        return code;
    }
    caught(f)
}
/// Run `f`, ending any unwind here.
fn caught(f: impl FnOnce() -> CallResult) -> u32 {
    match catch_unwind(AssertUnwindSafe(f)) {
        Ok(Ok(())) => UC_OK,
        Ok(Err(e)) => e,
        Err(_) => UC_PANIC,
    }
}
#[derive(Clone, Copy, PartialEq, Eq)]
enum Access {
    Read,
    Mutate,
    Stop,
}

fn session_call(
    handle: *mut UcSession,
    access: Access,
    call: impl FnOnce(&UcSession) -> CallResult,
) -> u32 {
    if let Err(code) = fpmode::check() {
        return code;
    }
    // A non-null handle remains live until all calls are detached for destroy.
    let Some(session) = (unsafe { handle.as_ref() }) else {
        return UC_INVALID;
    };
    let result = catch_unwind(AssertUnwindSafe(|| {
        if access != Access::Stop && session.shared.terminal.load(SeqCst) != UC_OK {
            return Err(UC_POISONED);
        }
        call(session)
    }));
    match result {
        Ok(result) => result.err().unwrap_or(UC_OK),
        Err(_) => {
            if access != Access::Read {
                session.shared.poison();
            }
            UC_PANIC
        }
    }
}
fn offline(session: *mut UcSession, f: impl FnOnce(&mut Host, &UcSession) -> CallResult) -> u32 {
    session_call(session, Access::Mutate, |session_ref| {
        if session_ref.shared.mode != UC_OFFLINE {
            return Err(UC_UNSUPPORTED);
        }
        let mut host = session_ref.shared.lock()?;
        session_ref.shared.active()?;
        f(&mut host, session_ref)
    })
}

/// The published sizes of a record that may grow (WP-F1 §3); every other record has one, its v3.0 size.
trait Sizes: Copy + Default {
    const SIZES: &'static [u32];
}
macro_rules! v30 {
    ($($t:ty = $size:expr),*) => {$(
        impl Sizes for $t { const SIZES: &'static [u32] = &[$size]; }
        const _: () = assert!(size_of::<$t>() == $size as usize);
    )*};
}
v30!(
    UcConfig = UC_CONFIG_SIZE_V3_0,
    UcCursor = UC_CURSOR_SIZE_V3_0,
    UcGrantCommand = UC_GRANT_COMMAND_SIZE_V3_0,
    UcSeatSpec = UC_SEAT_SPEC_SIZE_V3_0,
    UcSchedule = UC_SCHEDULE_SIZE_V3_0,
    UcGrantView = UC_GRANT_VIEW_SIZE_V3_0,
    UcGrantAdmission = UC_GRANT_ADMISSION_SIZE_V3_0,
    UcSendSample = UC_SEND_SAMPLE_SIZE_V3_0,
    UcReceipt = UC_RECEIPT_SIZE_V3_0,
    UcFrame = UC_FRAME_SIZE_V3_0,
    UcEntityView = UC_ENTITY_VIEW_SIZE_V3_0,
    UcEvent = UC_EVENT_SIZE_V3_0,
    UcTombstone = UC_TOMBSTONE_SIZE_V3_0,
    UcMotion = UC_MOTION_SIZE_V3_0,
    UcActuation = UC_ACTUATION_SIZE_V3_0,
    UcQuantum = UC_QUANTUM_SIZE_V3_0,
    UcWalker = UC_WALKER_SIZE_V3_0,
    UcLiftState = UC_LIFT_STATE_SIZE_V3_0,
    UcAperture = UC_APERTURE_SIZE_V3_0,
    UcContentItem = UC_CONTENT_ITEM_SIZE_V3_0,
    UcSkyBody = UC_SKY_BODY_SIZE_V3_0,
    UcSun = UC_SUN_SIZE_V3_0,
    UcLocalSun = UC_LOCAL_SUN_SIZE_V3_0,
    UcPlanetConfig = UC_PLANET_CONFIG_SIZE_V3_0,
    UcPlanetStatus = UC_PLANET_STATUS_SIZE_V3_0,
    UcPlanetTile = UC_PLANET_TILE_SIZE_V3_0
);
impl Sizes for UcPlanetBodyInfo {
    const SIZES: &'static [u32] = &[UC_PLANET_BODY_INFO_SIZE_V3_0, UC_PLANET_BODY_INFO_SIZE_V3_1];
}
impl Sizes for UcStatus {
    const SIZES: &'static [u32] = &[UC_STATUS_SIZE_V3_0, UC_STATUS_SIZE_V3_4];
}
const _: () = assert!(UC_CHECKPOINT_MAX_BYTES as usize == checkpoint::MAX_BYTES);
// A plain array element (fixed for the major), published like the others.
const _: () = assert!(size_of::<UcAdmission>() == UC_ADMISSION_SIZE_V3_0 as usize);
impl Sizes for UcBuffers {
    const SIZES: &'static [u32] =
        &[UC_BUFFERS_SIZE_V3_0, UC_BUFFERS_SIZE_V3_1, UC_BUFFERS_SIZE_V3_2, UC_BUFFERS_SIZE_V3_3, UC_BUFFERS_SIZE_V3_4];
}
impl Sizes for UcPublication {
    const SIZES: &'static [u32] =
        &[UC_PUBLICATION_SIZE_V3_0, UC_PUBLICATION_SIZE_V3_1, UC_PUBLICATION_SIZE_V3_2, UC_PUBLICATION_SIZE_V3_3, UC_PUBLICATION_SIZE_V3_4];
}
/// The largest published size not above `size` (the selected prefix), if any.
fn prefix(sizes: &[u32], size: u32) -> Option<u32> {
    sizes.iter().copied().filter(|&s| s <= size).max()
}

// Pointers must refer to aligned, disjoint storage live for this call, as specified in ucsim.h.
/// An input record under the extension rule: a published size, or larger with a zero tail; fields beyond the caller's
/// size read as zero. Returns the record and the selected prefix.
unsafe fn record_sized<T: Sizes>(p: *const T) -> Result<(T, u32), u32> {
    if p.is_null() || !(p as usize).is_multiple_of(align_of::<T>()) {
        return Err(UC_INVALID);
    }
    let [size, version] = unsafe { p.cast::<[u32; 2]>().read() };
    if version != UC_ABI_VERSION {
        return Err(UC_INVALID);
    }
    let own = size_of::<T>() as u32;
    let selected = if T::SIZES.contains(&size) {
        size
    } else if size > own {
        let tail = unsafe { std::slice::from_raw_parts(p.cast::<u8>().add(own as usize), (size - own) as usize) };
        if tail.iter().any(|&b| b != 0) {
            return Err(UC_INVALID);
        }
        own
    } else {
        return Err(UC_INVALID);
    };
    let mut value = T::default();
    unsafe {
        ptr::copy_nonoverlapping(p.cast::<u8>(), (&raw mut value).cast::<u8>(), selected as usize);
    }
    Ok((value, selected))
}
unsafe fn record<T: Sizes>(p: *const T) -> Result<T, u32> {
    Ok(unsafe { record_sized(p)? }.0)
}
/// An output record under the extension rule: the caller's `size` (at least the v3.0 size) bounds the write; the
/// largest published prefix that fits is copied, the rest of the caller's size zeroed, and `size` set to the prefix.
unsafe fn write_record<T: Sizes>(p: *mut T, v: T) -> CallResult {
    if p.is_null() || !(p as usize).is_multiple_of(align_of::<T>()) {
        return Err(UC_INVALID);
    }
    let size = unsafe { p.cast::<u32>().read() };
    let selected = prefix(T::SIZES, size).ok_or(UC_INVALID)?;
    unsafe { place(p.cast::<u8>(), size, selected, v) };
    Ok(())
}
/// Copy `selected` bytes of `v`, zero to `extent`, and stamp the record's `size` with `selected`.
unsafe fn place<T: Copy>(at: *mut u8, extent: u32, selected: u32, v: T) {
    unsafe {
        ptr::copy_nonoverlapping((&raw const v).cast::<u8>(), at, selected as usize);
        ptr::write_bytes(at.add(selected as usize), 0, (extent - selected) as usize);
        at.cast::<u32>().write(selected);
    }
}
/// Check a strided output array: aligned base, stride a multiple of 8 and at least the v3.0 size.
fn strided<T: Sizes>(p: *mut T, stride: u32, n: u32) -> CallResult {
    output(p, n)?;
    if stride % 8 != 0 || stride < T::SIZES[0] || (!p.is_null() && !(p as usize).is_multiple_of(8)) {
        return Err(UC_INVALID);
    }
    Ok(())
}
/// Write elements at `stride`, each as an output record of that extent.
unsafe fn write_strided<T: Sizes>(p: *mut T, stride: u32, values: &[T]) {
    let selected = prefix(T::SIZES, stride).expect("strides are checked first");
    for (i, v) in values.iter().enumerate() {
        unsafe { place(p.cast::<u8>().add(i * stride as usize), stride, selected, *v) };
    }
}
unsafe fn input<'a, T>(p: *const T, n: u32) -> Result<&'a [T], u32> {
    if n == 0 {
        return Ok(&[]);
    }
    if p.is_null() {
        return Err(UC_INVALID);
    }
    Ok(unsafe { std::slice::from_raw_parts(p, n as usize) })
}
/// One aligned output value (holistic review F9-8): null or misaligned is UC_INVALID, as for the record outputs.
fn aligned<T>(p: *mut T) -> CallResult {
    if p.is_null() || !(p as usize).is_multiple_of(align_of::<T>()) {
        Err(UC_INVALID)
    } else {
        Ok(())
    }
}
fn output<T>(p: *mut T, n: u32) -> CallResult {
    if n > 0 && p.is_null() {
        Err(UC_INVALID)
    } else {
        Ok(())
    }
}
unsafe fn write<T>(p: *mut T, v: T) -> CallResult {
    output(p, 1)?;
    unsafe {
        p.write(v);
    }
    Ok(())
}
unsafe fn copy<T: Copy>(p: *mut T, values: &[T]) {
    if !values.is_empty() {
        unsafe {
            ptr::copy_nonoverlapping(values.as_ptr(), p, values.len());
        }
    }
}

/// Negotiated bootstrap prefix followed by complete function pointer slots in declaration order.
#[repr(C)]
pub struct UcApi {
    pub size: u32,
    pub version: u32,
    pub capabilities: u64,
    pub toy_config: UcConfig,
    pub create: unsafe extern "C" fn(config: *const UcConfig, out: *mut *mut UcSession) -> u32,
    pub connect: unsafe extern "C" fn(session: *mut UcSession, config: *const UcConfig) -> u32,
    pub submit: unsafe extern "C" fn(
        session: *mut UcSession,
        commands: *const UcCommand,
        count: u32,
        out: *mut UcAdmission,
    ) -> u32,
    pub read: unsafe extern "C" fn(
        session: *mut UcSession,
        since: *const UcCursor,
        buffers: *const UcBuffers,
        out: *mut UcPublication,
    ) -> u32,
    pub status: unsafe extern "C" fn(session: *mut UcSession, out: *mut UcStatus) -> u32,
    pub stop: unsafe extern "C" fn(session: *mut UcSession) -> u32,
    pub destroy: unsafe extern "C" fn(session: *mut UcSession) -> u32,
    pub step: unsafe extern "C" fn(session: *mut UcSession, ticks: u32) -> u32,
    pub checkpoint: unsafe extern "C" fn(
        session: *mut UcSession,
        bytes: *mut u8,
        capacity: u32,
        required: *mut u32,
    ) -> u32,
    pub restore: unsafe extern "C" fn(session: *mut UcSession, bytes: *const u8, len: u32) -> u32,
    pub diagnostics: unsafe extern "C" fn(session: *mut UcSession, out: *mut UcSendSample) -> u32,
    pub run_corpus: unsafe extern "C" fn(
        session: *mut UcSession,
        commands: *const UcCorpusCommand,
        count: u32,
        ticks: u32,
        out: *mut UcCorpusTick,
        capacity: u32,
    ) -> u32,
    pub registrar_create: unsafe extern "C" fn(
        delay_ticks: u32,
        seats: *const UcSeatSpec,
        count: u32,
        out: *mut u64,
    ) -> u32,
    pub registrar_destroy: extern "C" fn(token: u64) -> u32,
    pub grant_submit: unsafe extern "C" fn(
        session: *mut UcSession,
        command: *const UcGrantCommand,
        out: *mut UcGrantAdmission,
    ) -> u32,
    pub grant_read: unsafe extern "C" fn(
        session: *mut UcSession,
        kind: u32,
        resource: u64,
        actor: u64,
        request_id: u64,
        out: *mut UcGrantView,
    ) -> u32,
    pub create_with_pack: unsafe extern "C" fn(
        config: *const UcConfig,
        bytes: *const u8,
        len: u32,
        out: *mut *mut UcSession,
    ) -> u32,
    pub schedule: unsafe extern "C" fn(session: *mut UcSession, out: *mut UcSchedule) -> u32,
    pub registrar_seats:
        unsafe extern "C" fn(token: u64, seats: *const UcSeatSpec, count: u32) -> u32,
    pub lane_receipt:
        unsafe extern "C" fn(session: *mut UcSession, lane: u64, out: *mut UcReceipt) -> u32,
    // WP-F9 PR 1 (§Numbering): seven slots after lane_receipt, in this order.
    pub create_strict_with_pack: unsafe extern "C" fn(
        config: *const UcConfig,
        bytes: *const u8,
        len: u32,
        out: *mut *mut UcSession,
    ) -> u32,
    pub registrar_register: unsafe extern "C" fn(
        session: *mut UcSession,
        ship: u64,
        generation: u64,
        rows: *const UcShipResource,
        count: u32,
        handle: *mut u64,
    ) -> u32,
    pub registrar_retire: unsafe extern "C" fn(session: *mut UcSession, ship: u64, generation: u64) -> u32,
    pub admitted_counts: unsafe extern "C" fn(session: *mut UcSession, commands: *mut u64, grants: *mut u64) -> u32,
    pub content_count: unsafe extern "C" fn(session: *mut UcSession, kind: u32, out: *mut u32) -> u32,
    pub content_item:
        unsafe extern "C" fn(session: *mut UcSession, kind: u32, index: u32, out: *mut UcContentItem) -> u32,
    pub content_id: unsafe extern "C" fn(
        session: *mut UcSession,
        kind: u32,
        index: u32,
        bytes: *mut u8,
        capacity: u32,
        required: *mut u32,
    ) -> u32,
    // UC_CAP_SKY: three slots after content_id.
    pub create_at: unsafe extern "C" fn(
        config: *const UcConfig,
        bytes: *const u8,
        len: u32,
        strict: u32,
        start_tick: u64,
        out: *mut *mut UcSession,
    ) -> u32,
    pub sun: unsafe extern "C" fn(body: *const UcSkyBody, tick: u64, out: *mut UcSun) -> u32,
    pub local_sun:
        unsafe extern "C" fn(body: *const UcSkyBody, up: *const i32, tick: u64, out: *mut UcLocalSun) -> u32,
    // UC_CAP_PLANET (WP-W9 §5.2): nine slots after local_sun.
    pub planet_open:
        unsafe extern "C" fn(config: *const UcPlanetConfig, out: *mut *mut UcPlanet) -> u32,
    pub planet_status: unsafe extern "C" fn(planet: *mut UcPlanet, out: *mut UcPlanetStatus) -> u32,
    pub planet_cancel: unsafe extern "C" fn(planet: *mut UcPlanet) -> u32,
    pub planet_close: unsafe extern "C" fn(planet: *mut UcPlanet) -> u32,
    pub planet_body:
        unsafe extern "C" fn(planet: *mut UcPlanet, body: u32, out: *mut UcPlanetBodyInfo) -> u32,
    pub planet_tile: unsafe extern "C" fn(
        planet: *mut UcPlanet,
        body: u32,
        face: u32,
        level: u32,
        i: u32,
        j: u32,
        tile: *mut UcPlanetTile,
        posts: *mut UcPlanetPost,
    ) -> u32,
    pub planet_bound: unsafe extern "C" fn(
        planet: *mut UcPlanet,
        body: u32,
        face: u32,
        level: u32,
        i: u32,
        j: u32,
        out: *mut i32,
    ) -> u32,
    pub planet_height: unsafe extern "C" fn(
        planet: *mut UcPlanet,
        body: u32,
        direction: *const f64,
        out: *mut i32,
    ) -> u32,
    pub planet_map: unsafe extern "C" fn(
        planet: *mut UcPlanet,
        body: u32,
        face: u32,
        level: u32,
        texels: *mut UcPlanetTexel,
        capacity: u32,
        required: *mut u32,
    ) -> u32,
    pub planet_render_height: unsafe extern "C" fn(
        planet: *mut UcPlanet,
        body: u32,
        direction: *const f64,
        out: *mut i32,
    ) -> u32,
}

/// Negotiate UC_ABI_VERSION. Supply space for at least 16 bytes of metadata. Only complete slots are copied.
/// size reports bytes written. Inspect size before loading any optional slot.
///
/// # Safety
/// `out` must point to exclusive storage aligned for `UcApi` and writable for
/// `table_size` bytes. Read only the initialized prefix reported in `size`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_get_api(major: u32, table_size: u32, out: *mut UcApi) -> u32 {
    // The bootstrap runs no rules code and is exempt from the mode check: any client can negotiate and read
    // UC_CAP_FP_MODE, and a v3 client sees the bootstrap it always saw.
    caught(|| {
        if major != UC_ABI_VERSION {
            return Err(UC_INCOMPATIBLE);
        }
        let identity_offset = std::mem::offset_of!(UcApi, toy_config);
        let slots_offset = std::mem::offset_of!(UcApi, create);
        if (table_size as usize) < identity_offset {
            return Err(UC_TOO_SMALL);
        }
        output(out, 1)?;
        let size = if (table_size as usize) < slots_offset {
            identity_offset
        } else {
            (table_size as usize).min(size_of::<UcApi>()) & !(size_of::<usize>() - 1)
        };
        let api = UcApi {
            size: size as u32,
            version: UC_ABI_VERSION,
            capabilities: UC_CAP_OFFLINE
                | UC_CAP_LIVE
                | UC_CAP_LOOPBACK
                | UC_CAP_CORPUS
                | UC_CAP_GRANTS
                | UC_CAP_PACK
                | UC_CAP_SCHEDULE
                | UC_CAP_RENEW
                | UC_CAP_SEAT_CATALOG
                | UC_CAP_SET
                | UC_CAP_LIFT
                | UC_CAP_REGISTRY
                | UC_CAP_TOMBSTONES
                | UC_CAP_FLIGHT
                | UC_CAP_ENVIRONMENT
                | UC_CAP_QUANTUM
                | UC_CAP_FP_MODE
                | UC_CAP_WALK
                | UC_CAP_INCARNATION
                | UC_CAP_CONTENT
                | UC_CAP_SKY
                | UC_CAP_PLANET,
            toy_config: UcConfig::toy(),
            create: uc_create,
            connect: uc_connect,
            submit: uc_submit,
            read: uc_read,
            status: uc_status,
            stop: uc_stop,
            destroy: uc_destroy,
            step: uc_step,
            checkpoint: uc_checkpoint,
            restore: uc_restore,
            diagnostics: uc_diagnostics,
            run_corpus: uc_run_corpus,
            registrar_create: uc_registrar_create,
            registrar_destroy: uc_registrar_destroy,
            grant_submit: uc_grant_submit,
            grant_read: uc_grant_read,
            create_with_pack: uc_create_with_pack,
            schedule: uc_schedule,
            registrar_seats: uc_registrar_seats,
            lane_receipt: uc_lane_receipt,
            create_strict_with_pack: uc_create_strict_with_pack,
            registrar_register: uc_registrar_register,
            registrar_retire: uc_registrar_retire,
            admitted_counts: uc_admitted_counts,
            content_count: uc_content_count,
            content_item: uc_content_item,
            content_id: uc_content_id,
            create_at: uc_create_at,
            sun: uc_sun,
            local_sun: uc_local_sun,
            planet_open: planet::uc_planet_open,
            planet_status: planet::uc_planet_status,
            planet_cancel: planet::uc_planet_cancel,
            planet_close: planet::uc_planet_close,
            planet_body: planet::uc_planet_body,
            planet_tile: planet::uc_planet_tile,
            planet_bound: planet::uc_planet_bound,
            planet_height: planet::uc_planet_height,
            planet_map: planet::uc_planet_map,
            planet_render_height: planet::uc_planet_render_height,
        };
        unsafe {
            ptr::copy_nonoverlapping((&raw const api).cast::<u8>(), out.cast::<u8>(), size);
        }
        Ok(())
    })
}

/// Create a local offline or independently scheduled live session. On failure the handle is null, except on
/// UC_BAD_FP_MODE: that refusal writes nothing, and the output keeps the value it had.
///
/// # Safety
/// `config` must point to an aligned, initialized config and remain readable for the call.
/// `out` must point to a separate, exclusively writable session pointer slot.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_create(config: *const UcConfig, out: *mut *mut UcSession) -> u32 {
    guard(|| unsafe {
        write(out, ptr::null_mut())?;
        let cfg = record(config)?;
        write(out, Box::into_raw(create_session(cfg, None, false, 0)?))
    })
}

fn create_session(
    cfg: UcConfig,
    content: Option<(uc_pack::Bundle, uc_pack::Digest)>,
    strict: bool,
    start: u64,
) -> Result<Box<UcSession>, u32> {
    let toy = UcConfig::toy();
    // Without a pack the config names a built-in content by its digest: the toy's, or the world toy's (WP-F5).
    let digest_ok = match &content {
        Some((_, d)) => cfg.pack_digest == *d.as_bytes(),
        None => toy::built_in(&cfg.pack_digest).is_some(),
    };
    if cfg.rules_version != toy.rules_version || cfg.rules_digest != toy.rules_digest || !digest_ok {
        return Err(UC_INCOMPATIBLE);
    }
    if !matches!(cfg.mode, UC_OFFLINE | UC_LIVE) {
        return Err(UC_UNSUPPORTED);
    }
    // The ruleset's required sections are checked before any session exists (WP-F1 §1 "Content").
    let (rules_content, pack) = match content {
        None => (toy::built_in(&cfg.pack_digest).expect("checked above"), None),
        Some((bundle, digest)) => (
            std::sync::Arc::new(
                uc_rules::Content::new(
                    bundle.clone(),
                    *digest.as_bytes(),
                    &uc_rules::Requirements::rules(),
                )
                .map_err(|_| UC_INCOMPATIBLE)?,
            ),
            Some(bundle),
        ),
    };
    let mut session = UcSession::new(cfg, rules_content, strict, start)?;
    session.pack = pack;
    Ok(session)
}

/// Create a session using the supplied simulation content. The caller may release the input after return.
///
/// # Safety
/// The config and output follow uc_create's contract: on failure the handle is null, except on UC_BAD_FP_MODE, which
/// writes nothing. The byte array must be readable for len bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_create_with_pack(
    config: *const UcConfig,
    bytes: *const u8,
    len: u32,
    out: *mut *mut UcSession,
) -> u32 {
    guard(|| unsafe {
        write(out, ptr::null_mut())?;
        let cfg = record(config)?;
        let content = uc_pack::Bundle::decode(input(bytes, len)?).map_err(|_| UC_INCOMPATIBLE)?;
        write(out, Box::into_raw(create_session(cfg, Some(content), false, 0)?))
    })
}

/// WP-F9 §7.1 (UC_CAP_INCARNATION): uc_create_with_pack's contract, plus mode UC_LIVE and a nonzero registrar and
/// actor (else UC_INVALID, the handle null). The only way to open a strict attachment: its actor may not use UC_SEAT,
/// UC_LIFT or UC_POSE, its ship resources are UC_SHIP_* under its own handles, and the attach first releases the actor's
/// own legacy UC_SEAT and UC_LIFT leases. uc_create and uc_create_with_pack always attach legacy.
///
/// # Safety
/// As uc_create_with_pack.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_create_strict_with_pack(
    config: *const UcConfig,
    bytes: *const u8,
    len: u32,
    out: *mut *mut UcSession,
) -> u32 {
    guard(|| unsafe {
        write(out, ptr::null_mut())?;
        let cfg = record(config)?;
        if cfg.mode != UC_LIVE || cfg.registrar == 0 || cfg.actor == 0 {
            return Err(UC_INVALID);
        }
        let content = uc_pack::Bundle::decode(input(bytes, len)?).map_err(|_| UC_INCOMPATIBLE)?;
        write(out, Box::into_raw(create_session(cfg, Some(content), true, 0)?))
    })
}

/// UC_CAP_SKY: the three creates with a start label. The first publication is the state labelled `start_tick`, and the
/// ticks go on from it, so the bodies' spin, and all that follows from it, stands where that tick has it; the creates
/// without one start at 0. `len` 0 names a built-in content (uc_create), else `bytes` is the pack (uc_create_with_pack);
/// `strict` is 0, or 1 for uc_create_strict_with_pack's attachment. UC_INVALID for another `strict` and for the last
/// tick. A checkpoint carries its own tick: a restored session goes on there. A registrar's ticks do not move with it.
///
/// # Safety
/// As uc_create_with_pack.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_create_at(
    config: *const UcConfig,
    bytes: *const u8,
    len: u32,
    strict: u32,
    start_tick: u64,
    out: *mut *mut UcSession,
) -> u32 {
    guard(|| unsafe {
        write(out, ptr::null_mut())?;
        let cfg = record(config)?;
        if strict > 1 || (strict == 1 && (len == 0 || cfg.mode != UC_LIVE || cfg.registrar == 0 || cfg.actor == 0)) {
            return Err(UC_INVALID);
        }
        let content = match len {
            0 => None,
            _ => Some(uc_pack::Bundle::decode(input(bytes, len)?).map_err(|_| UC_INCOMPATIBLE)?),
        };
        write(out, Box::into_raw(create_session(cfg, content, strict == 1, start_tick)?))
    })
}

/// UC_CAP_SKY: the direction to the sun in the body frame for the state labelled `tick`, from the rules' own spin. Needs
/// no session. UC_INVALID for a broken body (UcSkyBody).
///
/// # Safety
/// `body` must point to an aligned, initialized record, `out` to separate aligned storage for one UcSun whose size field
/// is set, both for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_sun(body: *const UcSkyBody, tick: u64, out: *mut UcSun) -> u32 {
    guard(|| unsafe {
        let direction = sky::Body::new(&record(body)?)?.sun(tick);
        write_record(out, UcSun { direction, ..Default::default() })
    })
}

/// UC_CAP_SKY: the local hour at a place on a body at `tick`, and the ticks of its next sunrise and sunset (UcLocalSun).
/// `up` is the place's vertical: three i32, a unit vector in the body frame scaled by 2^30. Needs no session. Dearer than
/// uc_sun (about a hundred of them): for a clock, not for every frame. UC_INVALID for a broken body or `up`, and in the
/// last two days before the end of the tick counter.
///
/// # Safety
/// As uc_sun; `up` must be aligned and readable for three i32.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_local_sun(body: *const UcSkyBody, up: *const i32, tick: u64, out: *mut UcLocalSun) -> u32 {
    guard(|| unsafe {
        aligned(up.cast_mut())?;
        let up = up.cast::<[i32; 3]>().read();
        write_record(out, sky::Body::new(&record(body)?)?.local(up, tick)?)
    })
}

/// WP-F9 §4.1, §7.1: register ship incarnation (ship, generation), live in this strict session, with exactly `rows`
/// (0 to UC_SHIP_ROWS_MAX distinct (kind, index) pairs); atomic: on UC_OK the new handle is written, else nothing
/// changes. UC_INVALID for a legacy session, a dead incarnation, a second registration or a broken row; UC_FULL at a
/// registrar capacity; UC_UNSUPPORTED unbound; UC_BUSY retries.
///
/// # Safety
/// Use a live handle. For nonzero `count`, `rows` must be an aligned array of `count` initialized rows; `handle`
/// exclusively writable storage for one u64 (null or misaligned: UC_INVALID, nothing changes).
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_registrar_register(
    session: *mut UcSession,
    ship: u64,
    generation: u64,
    rows: *const UcShipResource,
    count: u32,
    handle: *mut u64,
) -> u32 {
    session_call(session, Access::Mutate, |s| unsafe {
        aligned(handle)?;
        if count > UC_SHIP_ROWS_MAX || (!rows.is_null() && !(rows as usize).is_multiple_of(align_of::<UcShipResource>()))
        {
            return Err(UC_INVALID);
        }
        let rows = content_query::ship_rows(input(rows, count)?)?;
        let b = s.shared.binding.as_ref().ok_or(UC_UNSUPPORTED)?;
        if !b.strict {
            return Err(UC_INVALID);
        }
        let mut host = s.shared.lock()?;
        s.shared.active()?;
        if !content_query::live(&host, ship, generation) {
            return Err(UC_INVALID);
        }
        let h = b.registrar.register(b.actor, ship, generation, &rows)?;
        host.handles.insert((ship, generation), h);
        handle.write(h);
        Ok(())
    })
}

/// WP-F9 §4.4, §7.1: retire this session's handle for (ship, generation): none is a no-op (UC_OK); the incarnation
/// still live in this session is UC_INVALID; else every lease held under it is released (a held seat stands its
/// holder) and everything under the handle removed. Nonblocking: UC_BUSY changes nothing; retry.
///
/// # Safety
/// Use a live handle.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_registrar_retire(session: *mut UcSession, ship: u64, generation: u64) -> u32 {
    session_call(session, Access::Mutate, |s| {
        let b = s.shared.binding.as_ref().ok_or(UC_UNSUPPORTED)?;
        let mut host = s.shared.lock()?;
        s.shared.active()?;
        let live = content_query::live(&host, ship, generation);
        if b.registrar.retire(b.actor, ship, generation, live)?.is_some() {
            host.handles.remove(&(ship, generation));
        }
        Ok(())
    })
}

/// WP-F9 §5, §7.1: the caller commands this session's host admitted (UC_ACCEPTED), and the grant requests the registrar
/// first admitted for this session's attachment (0 unbound; an exact retry is not counted), each counted at admission.
/// Both written, or neither.
///
/// # Safety
/// Use a live handle; both outputs exclusively writable storage for one u64 (null or misaligned: UC_INVALID).
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_admitted_counts(session: *mut UcSession, commands: *mut u64, grants: *mut u64) -> u32 {
    session_call(session, Access::Read, |s| unsafe {
        aligned(commands)?;
        aligned(grants)?;
        let host = s.shared.lock()?;
        let g = match &s.shared.binding {
            Some(b) => b.registrar.admitted(b.actor)?,
            None => 0,
        };
        commands.write(host.admitted);
        grants.write(g);
        Ok(())
    })
}

/// WP-F9 §7.2 (UC_CAP_CONTENT): the number of items of a content kind (UC_CONTENT_*). Pads: UC_UNSUPPORTED.
///
/// # Safety
/// Use a live handle; `out` aligned, exclusively writable storage for one u32.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_content_count(session: *mut UcSession, kind: u32, out: *mut u32) -> u32 {
    session_call(session, Access::Read, |s| unsafe {
        output(out, 1)?;
        let n = content_query::count(&s.shared.content, kind)?;
        out.write(n);
        Ok(())
    })
}

/// WP-F9 §7.2: one content item by the output-prefix rule; UC_INVALID out of range.
///
/// # Safety
/// Use a live handle; `out` an aligned UcContentItem whose size is set.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_content_item(session: *mut UcSession, kind: u32, index: u32, out: *mut UcContentItem) -> u32 {
    session_call(session, Access::Read, |s| unsafe {
        if out.is_null() || !(out as usize).is_multiple_of(align_of::<UcContentItem>()) {
            return Err(UC_INVALID);
        }
        prefix(UcContentItem::SIZES, out.cast::<u32>().read()).ok_or(UC_INVALID)?;
        let item = content_query::item(&s.shared.content, kind, index)?;
        write_record(out, item)
    })
}

/// WP-F9 §7.2: a content item's id, UTF-8 without a terminator. `*required` is its length; UC_TOO_SMALL (writing only
/// `*required`) when `capacity` is below it. A sizing call passes `bytes` null and `capacity` 0.
///
/// # Safety
/// Use a live handle; `required` aligned writable storage for one u32; for nonzero `capacity`, `bytes` exclusively
/// writable for `capacity` bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_content_id(
    session: *mut UcSession,
    kind: u32,
    index: u32,
    bytes: *mut u8,
    capacity: u32,
    required: *mut u32,
) -> u32 {
    session_call(session, Access::Read, |s| unsafe {
        output(required, 1)?;
        output(bytes, capacity)?;
        let id = content_query::id(&s.shared.content, kind, index)?;
        let len = u32::try_from(id.len()).map_err(|_| UC_INVALID)?;
        required.write(len);
        if capacity < len {
            return Err(UC_TOO_SMALL);
        }
        copy(bytes, id.as_bytes());
        Ok(())
    })
}

/// Remote admission is unsupported in this local implementation.
///
/// # Safety
/// Use a live handle from `uc_create`. No caller may destroy it during this call.
/// The local implementation ignores `config`, which may be null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_connect(session: *mut UcSession, config: *const UcConfig) -> u32 {
    let _ = config;
    session_call(session, Access::Read, |_| Err(UC_UNSUPPORTED))
}

/// Admit at most UC_QUEUE_CAPACITY commands in array order. UC_BUSY admits nothing. On UC_OK inspect every admission. Sequence and request IDs must both increase per actor. Use status.now_ns for a live thrust sample or zero to stamp at admission.
///
/// # Safety
/// Use a live handle from `uc_create`. No caller may destroy it during this call.
/// For nonzero `count`, `commands` must be an aligned array of `count` initialized
/// commands, and `out` a separate, exclusively writable array of `count` admissions.
/// Keep both arrays valid for the call and the commands unchanged.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_submit(
    session: *mut UcSession,
    commands: *const UcCommand,
    count: u32,
    out: *mut UcAdmission,
) -> u32 {
    session_call(session, Access::Mutate, |session_ref| unsafe {
        if count > UC_QUEUE_CAPACITY {
            return Err(UC_INVALID);
        }
        let batch = input(commands, count)?;
        output(out, count)?;
        let mut host = session_ref.shared.lock()?;
        session_ref.shared.active()?;
        let now = session_ref.shared.now();
        for (i, c) in batch.iter().enumerate() {
            out.add(i).write(host.admit(*c, now));
        }
        Ok(())
    })
}

/// Read the oldest successor of the cursor or the latest full state on expiry. UC_NO_DATA means caught up. A zero token selects the latest baseline, including its transitions. Retry UC_BUSY.
///
/// # Safety
/// Use a live handle from `uc_create`. No caller may destroy it during this call.
/// `since` and `buffers` must point to aligned, initialized records readable for the call.
/// `out` must hold one writable publication header. Each nonempty output array must
/// be aligned and writable for its declared capacity in elements. Keep all output
/// storage exclusive, disjoint from the inputs and valid for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_read(
    session: *mut UcSession,
    since: *const UcCursor,
    buffers: *const UcBuffers,
    out: *mut UcPublication,
) -> u32 {
    let mut result = UC_OK;
    let rc = session_call(session, Access::Read, |session_ref| unsafe {
        output(out, 1)?;
        if !(out as usize).is_multiple_of(align_of::<UcPublication>()) {
            return Err(UC_INVALID);
        }
        let cursor = record(since)?;
        let (b, buffers_prefix) = record_sized(buffers)?;
        let out_prefix = prefix(UcPublication::SIZES, out.cast::<u32>().read()).ok_or(UC_INVALID)?;
        // An optional array is used when both selected prefixes cover it; mixed coverage is invalid. The prefixes are
        // tiered: v3.1 adds the tombstones, v3.2 the motions and actuations, v3.3 the quantum array (WP-F6 §8.1).
        let tier = |sizes: &[u32], selected: u32| sizes.iter().position(|&s| s == selected);
        let (Some(buffers_tier), Some(out_tier)) = (
            tier(UcBuffers::SIZES, buffers_prefix),
            tier(UcPublication::SIZES, out_prefix),
        ) else {
            return Err(UC_INVALID);
        };
        if buffers_tier != out_tier {
            return Err(UC_INVALID);
        }
        let tombstones = out_tier >= 1;
        let flight = out_tier >= 2;
        let quantum = out_tier >= 3;
        // v3.4: the walker, lift and aperture arrays (WP-F8 §7.4), covered together.
        let walk = out_tier >= 4;
        let (code, p) = session_ref.shared.lock()?.read(cursor)?;
        let mut header = p.header;
        if !tombstones {
            header.tombstone_count = 0;
        }
        if !flight {
            header.motion_count = 0;
            header.actuation_count = 0;
        }
        if !quantum {
            header.quantum_count = 0;
        }
        if !walk {
            header.walker_count = 0;
            header.lift_count = 0;
            header.aperture_count = 0;
        }
        if b.frame_capacity < header.frame_count
            || b.entity_capacity < header.entity_count
            || b.receipt_capacity < header.receipt_count
            || b.event_capacity < header.event_count
            || (tombstones && b.tombstone_capacity < header.tombstone_count)
            || (flight && (b.motion_capacity < header.motion_count || b.actuation_capacity < header.actuation_count))
            || (quantum && b.quantum_capacity < header.quantum_count)
            || (walk
                && (b.walker_capacity < header.walker_count
                    || b.lift_capacity < header.lift_count
                    || b.aperture_capacity < header.aperture_count))
        {
            header.cursor = cursor;
            write_record(out, header)?;
            return Err(UC_TOO_SMALL);
        }
        // Check every pointer and stride before the first copy.
        strided(b.frames, b.frame_stride, header.frame_count)?;
        strided(b.entities, b.entity_stride, header.entity_count)?;
        strided(b.receipts, b.receipt_stride, header.receipt_count)?;
        strided(b.events, b.event_stride, header.event_count)?;
        if tombstones {
            strided(b.tombstones, b.tombstone_stride, header.tombstone_count)?;
        }
        if flight {
            strided(b.motions, b.motion_stride, header.motion_count)?;
            strided(b.actuations, b.actuation_stride, header.actuation_count)?;
        }
        if quantum {
            strided(b.quantums, b.quantum_stride, header.quantum_count)?;
        }
        if walk {
            strided(b.walkers, b.walker_stride, header.walker_count)?;
            strided(b.lifts, b.lift_stride, header.lift_count)?;
            strided(b.apertures, b.aperture_stride, header.aperture_count)?;
        }
        write_strided(b.frames, b.frame_stride, &p.frames);
        write_strided(b.entities, b.entity_stride, &p.entities);
        write_strided(b.receipts, b.receipt_stride, &p.receipts);
        write_strided(b.events, b.event_stride, &p.events);
        if tombstones {
            write_strided(b.tombstones, b.tombstone_stride, &p.tombstones);
        }
        if flight {
            write_strided(b.motions, b.motion_stride, &p.motions);
            write_strided(b.actuations, b.actuation_stride, &p.actuations);
        }
        if quantum {
            write_strided(b.quantums, b.quantum_stride, &p.quantums);
        }
        if walk {
            write_strided(b.walkers, b.walker_stride, &p.walkers);
            write_strided(b.lifts, b.lift_stride, &p.lifts);
            write_strided(b.apertures, b.aperture_stride, &p.apertures);
        }
        write_record(out, header)?;
        result = code;
        Ok(())
    });
    if rc == UC_OK { result } else { rc }
}

/// Read lifecycle and queue state, including terminal error after a panic. Retry UC_BUSY.
///
/// # Safety
/// Use a live handle from `uc_create`. No caller may destroy it during this call.
/// `out` must point to aligned storage exclusively writable for one `UcStatus`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_status(session: *mut UcSession, out: *mut UcStatus) -> u32 {
    guard(|| unsafe {
        let session_ref = session.as_ref().ok_or(UC_INVALID)?;
        let shared = &session_ref.shared;
        let host = match shared.host.try_lock() {
            Ok(host) => host,
            Err(std::sync::TryLockError::Poisoned(e)) => e.into_inner(),
            Err(std::sync::TryLockError::WouldBlock) => return Err(UC_BUSY),
        };
        let now = shared.now();
        write_record(
            out,
            UcStatus {
                mode: shared.mode,
                connection: UC_CONNECTION_LOCAL,
                lease: UC_LEASE_NONE,
                tick: host.tick,
                now_ns: now,
                publication_age_ns: now.saturating_sub(host.latest().header.published_ns),
                pending: host.pending.len() as u32,
                stopped: shared.stopped.load(SeqCst) as u32,
                terminal_error: shared.terminal.load(SeqCst),
                dropped_sends: shared.dropped.load(SeqCst),
                last_tick_lateness_ns: shared.lateness.load(SeqCst),
                walk_carry_refusals: host.world.walk_counts().carry_refusals,
                walk_overlaps: host.world.walk_counts().overlaps,
                walk_blocked: host.world.walk_counts().blocked,
                ..Default::default()
            },
        )
    })
}

/// Read the scheduler's timeline: the sealed tick, the first admissible target tick and its deadline, and the
/// tick-to-time mapping since the last discarded wall-clock debt. next_deadline_ns is the scheduled sealing time of
/// next_tick. Admission returns UC_LATE when the target has actually been sealed, which is expected after that time
/// but not guaranteed by it: near the deadline, target a later tick. Retry UC_BUSY.
///
/// # Safety
/// Use a live handle from `uc_create`. No caller may destroy it during this call.
/// `out` must point to aligned storage exclusively writable for one `UcSchedule`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_schedule(session: *mut UcSession, out: *mut UcSchedule) -> u32 {
    session_call(session, Access::Read, |session_ref| unsafe {
        output(out, 1)?;
        let shared = &session_ref.shared;
        // The scheduler writes the timeline with this lock held.
        let host = shared.lock()?;
        let live = shared.mode == UC_LIVE;
        let pick = |v: &std::sync::atomic::AtomicU64| if live { v.load(SeqCst) } else { 0 };
        write_record(
            out,
            UcSchedule {
                sealed_tick: host.tick,
                // At the last tick there is no next one (WP-F6 §8.1): next_tick 0 and no deadline.
                next_tick: host.tick.checked_add(1).unwrap_or(0),
                next_deadline_ns: if host.tick == u64::MAX { 0 } else { pick(&shared.next_deadline) },
                origin_tick: pick(&shared.origin_tick),
                origin_ns: pick(&shared.origin_ns),
                interval_ns: uc_core::executor::TICK_NANOS,
                debt_resets: pick(&shared.debt_resets),
                now_ns: shared.now(),
                ..Default::default()
            },
        )
    })
}

/// Stop scheduling and cancel queued requests in a final publication. Idempotent even under saturation or poison.
///
/// # Safety
/// Use a live handle from `uc_create`. No caller may destroy it during this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_stop(session: *mut UcSession) -> u32 {
    session_call(session, Access::Stop, |session_ref| session_ref.stop())
}

/// Detach callers before passing exclusive ownership. Stops, joins all workers, detaches the actor from its registrar, then
/// releases the handle. Never reuse the pointer. `UC_POISONED`: the registrar was poisoned, so the detach ran no cleanup (the
/// handle is released all the same).
///
/// # Safety
/// Pass a live handle returned by `uc_create` exactly once. All other calls using
/// it must have returned. Prevent any new calls, including concurrent destruction.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_destroy(session: *mut UcSession) -> u32 {
    guard(|| {
        if session.is_null() {
            return Err(UC_INVALID);
        }
        // Exclusive ownership is returned exactly once by the detached caller. The detach's result is the call's (review r5 #5:
        // a cleanup that could not run on a poisoned registrar is reported, never a clean destroy).
        let mut owned = unsafe { Box::from_raw(session) };
        owned.join_workers();
        let detached = owned.shared.binding.as_ref().map_or(Ok(()), |b| b.detach());
        drop(owned);
        detached
    })
}

/// Advance an offline session by an exact number of fixed ticks.
///
/// # Safety
/// Use a live handle from `uc_create`. No caller may destroy it during this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_step(session: *mut UcSession, ticks: u32) -> u32 {
    offline(session, |host, session_ref| {
        // The counter exhaustion policy (WP-F6 §8.1): the whole call, before any mutation; a refusal is terminal.
        session_ref.shared.preflight(host, u64::from(ticks))?;
        #[cfg(test)]
        if session_ref.shared.fail_step.swap(false, SeqCst) {
            panic!("injected mutating entry panic")
        }
        for _ in 0..ticks {
            session_ref.shared.step(host)?;
        }
        Ok(())
    })
}

/// Copy a versioned offline checkpoint including pending input and admission watermarks. Required is a byte count.
///
/// # Safety
/// Use a live handle from `uc_create`. No caller may destroy it during this call.
/// `required` must be exclusively writable and aligned for one `u32`. For nonzero
/// `capacity`, `bytes` must be a separate, exclusively writable buffer of that many bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_checkpoint(
    session: *mut UcSession,
    bytes: *mut u8,
    capacity: u32,
    required: *mut u32,
) -> u32 {
    session_call(session, Access::Read, |session_ref| unsafe {
        if session_ref.shared.mode != UC_OFFLINE || session_ref.shared.binding.is_some() {
            return Err(UC_UNSUPPORTED);
        }
        let host = session_ref.shared.lock()?;
        session_ref.shared.active()?;
        let data = checkpoint::encode(&host);
        write(required, data.len() as u32)?;
        if capacity < data.len() as u32 {
            return Err(UC_TOO_SMALL);
        }
        output(bytes, data.len() as u32)?;
        copy(bytes, &data);
        Ok(())
    })
}

/// Atomically install a validated offline checkpoint with matching identities and seed. Starts a new publication revision.
///
/// # Safety
/// Use a live handle from `uc_create`. No caller may destroy it during this call.
/// For nonzero `len`, `bytes` must point to `len` initialized bytes that remain
/// readable and unchanged for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_restore(session: *mut UcSession, bytes: *const u8, len: u32) -> u32 {
    offline(session, |host, session_ref| unsafe {
        if session_ref.shared.binding.is_some() {
            return Err(UC_UNSUPPORTED);
        }
        if len > UC_CHECKPOINT_MAX_BYTES {
            return Err(UC_INVALID);
        }
        let replacement = checkpoint::decode(host, input(bytes, len)?, session_ref.shared.now())?;
        // The admission count is the session's, not the checkpoint's (WP-F9 §5).
        let admitted = host.admitted;
        *host = replacement;
        host.admitted = admitted;
        Ok(())
    })
}

/// Pop the next timestamped local loopback send. UC_NO_DATA means the channel is empty.
///
/// # Safety
/// Use a live handle from `uc_create`. No caller may destroy it during this call.
/// `out` must point to aligned storage exclusively writable for one `UcSendSample`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_diagnostics(session: *mut UcSession, out: *mut UcSendSample) -> u32 {
    session_call(session, Access::Mutate, |session_ref| unsafe {
        output(out, 1)?;
        write_record(out, session_ref.sample()?)
    })
}

/// Run a corpus log from an offline session through the live admission path (WP-F1 §5): each command is submitted
/// after its admit_after tick is sealed; refused admissions are witnessed, not errors. admit_after must not decrease
/// and lie within the run. Output requires one row per tick.
///
/// # Safety
/// Use a live handle from `uc_create`. No caller may destroy it during this call.
/// For nonzero `count`, `commands` must be aligned and readable for `count`
/// initialized corpus commands throughout the call. For nonzero `capacity`, `out` must
/// be a separate, aligned, exclusively writable array of `capacity` tick records.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_run_corpus(
    session: *mut UcSession,
    commands: *const UcCorpusCommand,
    count: u32,
    ticks: u32,
    out: *mut UcCorpusTick,
    capacity: u32,
) -> u32 {
    offline(session, |host, session_ref| unsafe {
        if session_ref.shared.binding.is_some() {
            return Err(UC_UNSUPPORTED);
        }
        if capacity < ticks {
            return Err(UC_TOO_SMALL);
        }
        output(out, ticks)?;
        let commands = input(commands, count)?;
        // The counter exhaustion policy (WP-F6 §8.1): every tick of the run, before its first admission or row.
        session_ref.shared.preflight(host, u64::from(ticks))?;
        let mut index = 0;
        corpus::run(
            host,
            commands,
            ticks,
            |_| session_ref.shared.now(),
            |_, w| {
                out.add(index).write(w.row);
                index += 1;
            },
        )
    })
}

/// The lane's latest terminal receipt (WP-F1 §3 recovery). UC_NO_DATA when the lane has none yet.
///
/// # Safety
/// Use a live handle from `uc_create`. No caller may destroy it during this call. `out` must point to aligned storage
/// for one UcReceipt whose size field is set.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_lane_receipt(session: *mut UcSession, lane: u64, out: *mut UcReceipt) -> u32 {
    session_call(session, Access::Read, |session_ref| unsafe {
        output(out, 1)?;
        let host = session_ref.shared.lock()?;
        let receipt = host
            .lanes
            .get(&lane)
            .and_then(|l| l.receipt)
            .ok_or(UC_NO_DATA)?;
        write_record(out, receipt)
    })
}

// Count initialized seat records, validated before any is used.
unsafe fn seat_catalog(
    seats: *const UcSeatSpec,
    count: u32,
) -> Result<Vec<(u64, uc_rules::grants::Seat)>, u32> {
    let mut catalog = Vec::new();
    for spec in unsafe { input(seats, count)? } {
        let s = unsafe { record(spec)? };
        if s.pilot > 1 || s.reserved != 0 {
            return Err(UC_INVALID);
        }
        catalog.push((
            s.seat,
            uc_rules::grants::Seat {
                ship: s.ship,
                pilot: s.pilot == 1,
            },
        ));
    }
    Ok(catalog)
}

/// Create a process registrar and copy its seat catalog. Delay is in ticks. Several registrars may
/// live at once; each token names one.
/// # Safety
/// Supply count initialized seat records and a disjoint writable token.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_registrar_create(
    delay_ticks: u32,
    seats: *const UcSeatSpec,
    count: u32,
    out: *mut u64,
) -> u32 {
    guard(|| unsafe {
        write(out, 0)?;
        let catalog = seat_catalog(seats, count)?;
        write(out, registrar::create(delay_ticks, catalog)?)
    })
}

/// Add seat mappings to a live registrar (Phase 0: game instances register a ship's seats as it is
/// placed). The same mapping again succeeds. A zero id or ship, or a different mapping for a known
/// seat, returns UC_INVALID and adds none of the batch.
/// # Safety
/// Supply count initialized seat records.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_registrar_seats(
    token: u64,
    seats: *const UcSeatSpec,
    count: u32,
) -> u32 {
    guard(|| unsafe { registrar::add_seats(token, seat_catalog(seats, count)?) })
}

/// Retire the registrar after all attached sessions are destroyed. UC_BUSY leaves it live.
#[unsafe(no_mangle)]
pub extern "C" fn uc_registrar_destroy(token: u64) -> u32 {
    guard(|| registrar::destroy(token))
}

/// Submit or replay a grant admission. UC_BUSY and UC_FULL admit nothing.
/// # Safety
/// Pass a live attached session, initialized command and disjoint writable admission.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_grant_submit(
    session: *mut UcSession,
    command: *const UcGrantCommand,
    out: *mut UcGrantAdmission,
) -> u32 {
    session_call(session, Access::Mutate, |s| unsafe {
        output(out, 1)?;
        let b = s.shared.binding.as_ref().ok_or(UC_UNSUPPORTED)?;
        let request = registrar::decode(b.actor, record(command)?)?;
        let _host = s.shared.lock()?;
        s.shared.active()?;
        write_record(out, b.registrar.submit(request)?)
    })
}

/// Read one resource and actor atomically. Request zero queries state only. A nonzero
/// request also retrieves its immutable terminal result once sealed.
/// # Safety
/// Pass a live attached session and writable view.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_grant_read(
    session: *mut UcSession,
    kind: u32,
    resource: u64,
    actor: u64,
    request_id: u64,
    out: *mut UcGrantView,
) -> u32 {
    session_call(session, Access::Read, |s| unsafe {
        let b = s.shared.binding.as_ref().ok_or(UC_UNSUPPORTED)?;
        write_record(
            out,
            b.registrar
                .observe(registrar::target(kind, resource)?, actor, request_id)?,
        )
    })
}

// ABI v3 is defined for 64-bit targets. Keep both sides of the boundary pinned (WP-F1 §3 layout table).
const _: () = {
    use std::mem::offset_of;
    assert!(size_of::<UcConfig>() == 128);
    assert!(size_of::<UcSeatSpec>() == 32);
    assert!(size_of::<UcGrantCommand>() == 48);
    assert!(size_of::<UcGrantAdmission>() == 56);
    assert!(size_of::<UcGrantView>() == 136);
    assert!(size_of::<UcCommandHeader>() == 80);
    assert!(size_of::<UcThrust>() == 24);
    assert!(size_of::<UcCreate>() == 80 && offset_of!(UcCreate, orientation) == 64);
    assert!(size_of::<UcPilot>() == 16);
    assert!(size_of::<UcDemand>() == 64);
    assert!(offset_of!(UcDemand, linear) == 16 && offset_of!(UcDemand, angular) == 40);
    assert!(offset_of!(UcDemand, mode) == 52 && offset_of!(UcDemand, hold_ticks) == 56);
    assert!(size_of::<UcMotion>() == 96);
    assert!(offset_of!(UcMotion, s_um3600) == 24 && offset_of!(UcMotion, vel_v) == 48 && offset_of!(UcMotion, ang_w) == 72);
    assert!(size_of::<UcActuation>() == 88);
    assert!(offset_of!(UcActuation, mode) == 24 && offset_of!(UcActuation, demanded) == 32);
    assert!(offset_of!(UcActuation, applied) == 56 && offset_of!(UcActuation, pilot) == 80);
    assert!(size_of::<UcPayload>() == 96);
    assert!(size_of::<UcCommand>() == 176);
    assert!(offset_of!(UcCommand, payload) == 80);
    assert!(offset_of!(UcCreate, pos_mm) == 16 && offset_of!(UcCreate, vel_mm_s) == 40);
    assert!(size_of::<UcAdmission>() == 48);
    assert!(size_of::<UcCursor>() == 32);
    assert!(size_of::<UcFrame>() == 104);
    assert!(offset_of!(UcFrame, owner) == 24 && offset_of!(UcFrame, pos_mm) == 40);
    assert!(offset_of!(UcFrame, sub_mm) == 64 && offset_of!(UcFrame, orientation) == 88);
    assert!(size_of::<UcEntityView>() == 192);
    assert!(offset_of!(UcEntityView, entity) == 16 && offset_of!(UcEntityView, content) == 48);
    assert!(offset_of!(UcEntityView, pos_mm) == 56 && offset_of!(UcEntityView, sub_mm) == 80);
    assert!(offset_of!(UcEntityView, vel_mm_s) == 104 && offset_of!(UcEntityView, orientation) == 128);
    assert!(offset_of!(UcEntityView, angular_velocity) == 144 && offset_of!(UcEntityView, seat_holder) == 168);
    assert!(offset_of!(UcEntityView, sample_tick) == 184);
    assert!(size_of::<UcReceipt>() == 56);
    assert!(offset_of!(UcReceipt, lane) == 16 && offset_of!(UcReceipt, result) == 48);
    assert!(size_of::<UcEvent>() == 64);
    assert!(size_of::<UcTombstone>() == 32);
    assert!(size_of::<UcPublication>() == UC_PUBLICATION_SIZE_V3_4 as usize);
    assert!(offset_of!(UcPublication, walker_count) == UC_PUBLICATION_SIZE_V3_3 as usize);
    assert!(size_of::<UcBuffers>() == UC_BUFFERS_SIZE_V3_4 as usize);
    assert!(offset_of!(UcBuffers, walkers) == UC_BUFFERS_SIZE_V3_3 as usize);
    assert!(offset_of!(UcBuffers, lifts) == 152 && offset_of!(UcBuffers, apertures) == 168);
    assert!(size_of::<UcWalker>() == 176 && offset_of!(UcWalker, pose_epoch) == 40 && offset_of!(UcWalker, jump_seq) == 64);
    assert!(size_of::<UcLiftState>() == 80 && offset_of!(UcLiftState, generation) == 16 && offset_of!(UcLiftState, start) == 48);
    assert!(offset_of!(UcLiftState, vel) == 64 && offset_of!(UcLiftState, queue) == 72);
    assert!(size_of::<UcAperture>() == 48 && offset_of!(UcAperture, generation) == 16 && offset_of!(UcAperture, collision_open) == 28);
    assert!(offset_of!(UcAperture, credit) == 36 && offset_of!(UcAperture, since) == 40);
    assert!(size_of::<UcWalk>() == 72 && offset_of!(UcWalk, place_mm) == 48);
    assert!(size_of::<UcDoorOrder>() == 24 && size_of::<UcLiftCall>() == 24);
    assert!(size_of::<UcStatus>() == UC_STATUS_SIZE_V3_4 as usize);
    assert!(offset_of!(UcPublication, quantum_count) == UC_PUBLICATION_SIZE_V3_2 as usize);
    assert!(offset_of!(UcPublication, tombstone_count) == UC_PUBLICATION_SIZE_V3_0 as usize);
    assert!(offset_of!(UcPublication, motion_count) == UC_PUBLICATION_SIZE_V3_1 as usize);
    assert!(offset_of!(UcPublication, actuation_count) == 124);
    assert!(offset_of!(UcBuffers, quantums) == UC_BUFFERS_SIZE_V3_2 as usize);
    assert!(offset_of!(UcBuffers, quantum_capacity) == 128 && offset_of!(UcBuffers, quantum_stride) == 132);
    assert!(size_of::<UcQuantum>() == 104 && size_of::<UcQuantumOrder>() == 24);
    assert!(offset_of!(UcQuantum, state) == 24 && offset_of!(UcQuantum, departure_tick) == 56);
    assert!(offset_of!(UcQuantum, travelled_mm) == 80 && offset_of!(UcQuantum, speed_mm_s) == 96);
    assert!(offset_of!(UcBuffers, tombstones) == UC_BUFFERS_SIZE_V3_0 as usize);
    assert!(offset_of!(UcBuffers, motions) == UC_BUFFERS_SIZE_V3_1 as usize);
    assert!(offset_of!(UcBuffers, motion_capacity) == 96 && offset_of!(UcBuffers, motion_stride) == 100);
    assert!(offset_of!(UcBuffers, actuations) == 104 && offset_of!(UcBuffers, actuation_capacity) == 112);
    assert!(offset_of!(UcBuffers, actuation_stride) == 116);
    assert!(size_of::<UcSendSample>() == 32);
    assert!(size_of::<UcCorpusTick>() == 112);
    assert!(size_of::<UcCorpusCommand>() == 184);
    // WP-F9 §Numbering: F9 PR 1's seven slots immediately after lane_receipt (no other package added a slot since).
    assert!(offset_of!(UcApi, lane_receipt) == 296);
    assert!(offset_of!(UcApi, create_strict_with_pack) == 304);
    assert!(offset_of!(UcApi, registrar_register) == 312);
    assert!(offset_of!(UcApi, registrar_retire) == 320);
    assert!(offset_of!(UcApi, admitted_counts) == 328);
    assert!(offset_of!(UcApi, content_count) == 336);
    assert!(offset_of!(UcApi, content_item) == 344);
    assert!(offset_of!(UcApi, content_id) == 352);
    assert!(offset_of!(UcApi, create_at) == 360);
    assert!(offset_of!(UcApi, sun) == 368);
    assert!(offset_of!(UcApi, local_sun) == 376);
    // WP-W9 §5.2: nine slots after local_sun (no other package has added a slot since).
    assert!(offset_of!(UcApi, planet_open) == 384);
    assert!(offset_of!(UcApi, planet_status) == 392);
    assert!(offset_of!(UcApi, planet_cancel) == 400);
    assert!(offset_of!(UcApi, planet_close) == 408);
    assert!(offset_of!(UcApi, planet_body) == 416);
    assert!(offset_of!(UcApi, planet_tile) == 424);
    assert!(offset_of!(UcApi, planet_bound) == 432);
    assert!(offset_of!(UcApi, planet_height) == 440);
    assert!(offset_of!(UcApi, planet_map) == 448);
    assert!(offset_of!(UcApi, planet_render_height) == 456);
    assert!(size_of::<UcApi>() == 464);
    assert!(size_of::<UcPlanetConfig>() == UC_PLANET_CONFIG_SIZE_V3_0 as usize && align_of::<UcPlanetConfig>() == 8);
    assert!(offset_of!(UcPlanetConfig, bodies) == 16 && offset_of!(UcPlanetConfig, pieces) == 40);
    assert!(offset_of!(UcPlanetConfig, cache) == 56);
    assert!(size_of::<UcPlanetBody>() == UC_PLANET_BODY_SIZE_V3_0 as usize && align_of::<UcPlanetBody>() == 8);
    assert!(size_of::<UcPlanetStatus>() == UC_PLANET_STATUS_SIZE_V3_0 as usize && align_of::<UcPlanetStatus>() == 8);
    assert!(offset_of!(UcPlanetStatus, pieces_digest) == 32 && offset_of!(UcPlanetStatus, map_digests) == 64);
    assert!(UC_PLANET_BODIES_MAX == 8 && size_of::<UcPlanetStatus>() == 64 + 32 * 8);
    assert!(size_of::<UcPlanetBodyInfo>() == UC_PLANET_BODY_INFO_SIZE_V3_1 as usize && align_of::<UcPlanetBodyInfo>() == 8);
    assert!(offset_of!(UcPlanetBodyInfo, orbit_key) == UC_PLANET_BODY_INFO_SIZE_V3_0 as usize);
    assert!(size_of::<UcPlanetTile>() == UC_PLANET_TILE_SIZE_V3_0 as usize);
    assert!(offset_of!(UcPlanetTile, center_mm) == 32 && offset_of!(UcPlanetTile, axes) == 56);
    assert!(offset_of!(UcPlanetTile, height_range_mm) == 128 && offset_of!(UcPlanetTile, skirt_mm) == 136);
    assert!(size_of::<UcPlanetPost>() == 32 && align_of::<UcPlanetPost>() == 8);
    assert!(size_of::<UcPlanetTexel>() == 24 && align_of::<UcPlanetTexel>() == 8);
    assert!(UC_PLANET_TILE_SIDE == uc_planet::TILE_SIDE as u32);
    assert!(UC_PLANET_TILE_POSTS == UC_PLANET_TILE_SIDE * UC_PLANET_TILE_SIDE);
    assert!(offset_of!(UcSkyBody, period_ms) == 8 && offset_of!(UcSkyBody, orientation) == 16 && offset_of!(UcSkyBody, star) == 32);
    assert!(offset_of!(UcSun, direction) == 8);
    assert!(offset_of!(UcLocalSun, day) == 8 && offset_of!(UcLocalSun, hour_ms) == 12 && offset_of!(UcLocalSun, sin_height) == 16);
    assert!(offset_of!(UcLocalSun, sunrise_tick) == 24 && offset_of!(UcLocalSun, sunset_tick) == 32);
    assert!(size_of::<UcShipResource>() == UC_SHIP_RESOURCE_SIZE_V3_0 as usize && align_of::<UcShipResource>() == 8);
    assert!(offset_of!(UcShipResource, kind) == 8 && offset_of!(UcShipResource, index) == 12);
    assert!(offset_of!(UcShipResource, pilot) == 16 && offset_of!(UcShipResource, reserved) == 20);
    assert!(size_of::<UcContentItem>() == UC_CONTENT_ITEM_SIZE_V3_0 as usize && align_of::<UcContentItem>() == 8);
    assert!(offset_of!(UcContentItem, frame) == 16 && offset_of!(UcContentItem, owner) == 20);
    assert!(offset_of!(UcContentItem, flags) == 24 && offset_of!(UcContentItem, local) == 28);
    assert!(offset_of!(UcContentItem, resource) == 32 && offset_of!(UcContentItem, value_mm) == 40);
    assert!(offset_of!(UcContentItem, translation) == 56 && offset_of!(UcContentItem, orientation) == 104);
    assert!(size_of::<UcI128>() == 16);

    assert!(size_of::<UcSchedule>() == 72);
    assert!(offset_of!(UcApi, create) == 144);
    assert!(offset_of!(UcCommandHeader, entity) == 16);
};

#[cfg(test)]
mod panic_tests;

#[cfg(test)]
mod schedule_tests;

#[cfg(test)]
mod quantum_tests;

#[cfg(test)]
mod fpmode_tests;

#[cfg(test)]
mod incarnation_tests;

/// PR 2 review r2: one configured identity installs one set of content frames, whichever call creates the session.
#[cfg(test)]
mod identity_tests {
    use super::*;
    fn checkpoint(s: *mut UcSession) -> Vec<u8> {
        let mut len = 0;
        assert_eq!(unsafe { uc_checkpoint(s, ptr::null_mut(), 0, &mut len) }, UC_TOO_SMALL);
        let mut bytes = vec![0; len as usize];
        assert_eq!(unsafe { uc_checkpoint(s, bytes.as_mut_ptr(), len, &mut len) }, UC_OK);
        bytes
    }
    #[test]
    fn the_toy_bundle_binds_its_frames_alike_through_either_create() {
        let cfg = UcConfig::toy();
        let bytes = toy::encoded();
        let (mut a, mut b) = (ptr::null_mut(), ptr::null_mut());
        assert_eq!(unsafe { uc_create(&cfg, &mut a) }, UC_OK);
        assert_eq!(unsafe { uc_create_with_pack(&cfg, bytes.as_ptr(), bytes.len() as u32, &mut b) }, UC_OK);
        let (ca, cb) = (checkpoint(a), checkpoint(b));
        assert_eq!(ca, cb);
        let frames = uc_rules::content::bundle_frames(&uc_pack::Bundle::decode(bytes).unwrap().0).unwrap();
        assert_eq!(frames.len(), 1);
        assert_eq!((frames[0].id, frames[0].environment), (1, Some(0)));
        for s in [a, b] {
            assert_eq!(unsafe { uc_stop(s) }, UC_OK);
            assert_eq!(unsafe { uc_destroy(s) }, UC_OK);
        }
    }
}
