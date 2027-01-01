//! Fixed-width, caller-owned Win64 ABI v3 records (`docs/work-packages/WP-F1-entity-registry.md` §3; v3.2 in
//! `WP-F4-flight-rules.md` §5: pilot and demand commands, create orientation, the motion and actuation arrays). v3.3 in
//! `WP-F6-quantum-leg.md` §8.1: `UC_QUANTUM`, the `UcQuantum` array, the quantum events and `UC_EVENTS_PER_TICK_MAX`.
//! Records that may grow publish their sizes (`UC_*_SIZE_V3_*`); see the extension rule in `ucsim.h`.

pub const UC_ABI_VERSION: u32 = 3;
pub const UC_CAP_GRANTS: u64 = 16;
pub const UC_CAP_PACK: u64 = 32;
pub const UC_CAP_SCHEDULE: u64 = 64;
/// N5b: the UC_RENEW grant operation (a holder extends its lease under its fence).
pub const UC_CAP_RENEW: u64 = 128;
/// N5b: uc_registrar_seats adds seat mappings to a live registrar.
pub const UC_CAP_SEAT_CATALOG: u64 = 256;
/// N5b review: UC_SET, one atomic fenced write of an unheld resource's value (a door's target).
pub const UC_CAP_SET: u64 = 512;
/// N5b review: UC_LIFT, a lift carriage as one claimable resource.
pub const UC_CAP_LIFT: u64 = 1024;
/// F1: the entity registry (create, destroy, reframe), three-axis motion, uc_lane_receipt.
pub const UC_CAP_REGISTRY: u64 = 2048;
/// F1: the tombstone array (UcBuffers and UcPublication v3.1).
pub const UC_CAP_TOMBSTONES: u64 = 4096;
/// F4: flight (UC_PILOT, UC_DEMAND, UC_CREATE orientation, UcMotion and UcActuation in v3.2, filled orientation and
/// angular velocity).
pub const UC_CAP_FLIGHT: u64 = 8192;
/// F5: the environment (WP-F5 §2.6): content frames may turn between publications (a spinning body's
/// `UcFrame.orientation` is its orientation at the publication's tick), and stage 6 may reframe entities across a body's
/// grid (visible as their frame and membership epoch).
pub const UC_CAP_ENVIRONMENT: u64 = 16384;
/// F6: the quantum drive (WP-F6 §8.1): `UC_QUANTUM` orders, the `UcQuantum` array (UcBuffers and UcPublication v3.3), the
/// quantum events (codes 64–71) and tagged refusal receipts (`result = (21 << 32) | code`).
pub const UC_CAP_QUANTUM: u64 = 32768;
/// The floating-point mode check (`docs/04-persistent-universe.md` §3): every call requires the default x86-64 SSE mode
/// (Windows: the caller's obligation under the x64 calling convention; Linux: a ucsim precondition); every entry point
/// but `uc_get_api` detects a call made in another mode and refuses it with `UC_BAD_FP_MODE`.
pub const UC_CAP_FP_MODE: u64 = 65536;
/// F8 (WP-F8 §7): the walker kind, `UC_WALK`, `UC_DOOR_ORDER`, `UC_LIFT_CALL`, the sensors and the lift's phase machine,
/// the `UcWalker`, `UcLiftState` and `UcAperture` arrays (UcBuffers and UcPublication v3.4) and `UcStatus` v3.4.
pub const UC_CAP_WALK: u64 = 131072;
/// F8 Part B (PR 3): seats, ladders, walking samples and the registrar's retention. Reserved: never advertised by PR 2.
pub const UC_CAP_WALK_GRANTS: u64 = 262144;
/// F9 (WP-F9 §4, §7.1): incarnation handles — `uc_create_strict_with_pack` (strict attachments), registration and
/// retirement of ship incarnations under handles (kinds `UC_SHIP_SEAT`, `UC_SHIP_DOOR`, `UC_SHIP_LIFT`, ids
/// `(handle << 24) | index`), detach retiring a strict attachment's handles, `uc_admitted_counts`, and `uc_stop`'s
/// `UC_POISONED` for a poisoned registrar.
pub const UC_CAP_INCARNATION: u64 = 2097152;
/// F9 (WP-F9 §7.2): the content queries `uc_content_count`, `uc_content_item` (`UcContentItem`) and `uc_content_id`.
pub const UC_CAP_CONTENT: u64 = 4194304;
/// F9 Part B (WP-F9 §18.1): the host command log. Reserved: never advertised by F9 PR 1.
pub const UC_CAP_LOG: u64 = 8388608;
/// The sky's clock (`docs/07-sky-and-weather.md` §5): a session's start label (`uc_create_at`), and the calls without a
/// session `uc_sun` (`UcSkyBody`, `UcSun`) and `uc_local_sun` (`UcLocalSun`).
pub const UC_CAP_SKY: u64 = 16777216;
/// The planet handle (`docs/work-packages/WP-W9-planet-in-unreal.md` §5.2): `planet_open` bakes seeded round bodies
/// on its own threads and answers queries from any thread, without a session and without a callback into the host.
pub const UC_CAP_PLANET: u64 = 33554432;
const _: () = {
    // WP-F9 §Numbering: F9's three bits (the reserved one included) are disjoint from the merged mask and from WP-F7's
    // bits (524,288 and its conditional 1,048,576; WP-F7 is not merged, so its values are stated here).
    const F7: [u64; 2] = [524288, 1048576];
    let f9 = UC_CAP_INCARNATION | UC_CAP_CONTENT | UC_CAP_LOG;
    assert!(f9 & (F7[0] | F7[1]) == 0);
    assert!(F7[0].is_power_of_two() && F7[1].is_power_of_two() && F7[0] != F7[1]);
    assert!(f9 & (UC_CAP_FP_MODE | UC_CAP_WALK | UC_CAP_WALK_GRANTS) == 0);
};
const _: () = {
    let caps = [
        UC_CAP_OFFLINE,
        UC_CAP_LIVE,
        UC_CAP_LOOPBACK,
        UC_CAP_CORPUS,
        UC_CAP_GRANTS,
        UC_CAP_PACK,
        UC_CAP_SCHEDULE,
        UC_CAP_RENEW,
        UC_CAP_SEAT_CATALOG,
        UC_CAP_SET,
        UC_CAP_LIFT,
        UC_CAP_REGISTRY,
        UC_CAP_TOMBSTONES,
        UC_CAP_FLIGHT,
        UC_CAP_ENVIRONMENT,
        UC_CAP_QUANTUM,
        UC_CAP_FP_MODE,
        UC_CAP_WALK,
        UC_CAP_WALK_GRANTS,
        UC_CAP_INCARNATION,
        UC_CAP_CONTENT,
        UC_CAP_LOG,
        UC_CAP_SKY,
        UC_CAP_PLANET,
    ];
    let mut i = 0;
    while i < caps.len() {
        assert!(caps[i].is_power_of_two());
        let mut j = i + 1;
        while j < caps.len() {
            assert!(caps[i] & caps[j] == 0, "capability bits are pairwise disjoint");
            j += 1;
        }
        i += 1;
    }
};
pub const UC_SEAT: u32 = 1;
pub const UC_DOOR: u32 = 2;
pub const UC_PAD: u32 = 3;
pub const UC_GARAGE: u32 = 4;
pub const UC_FLIGHT_CONTROL: u32 = 5;
pub const UC_CONTACT_GROUP: u32 = 6;
pub const UC_POSE: u32 = 7;
pub const UC_LIFT: u32 = 8;
/// WP-F9 §4.1 (UC_CAP_INCARNATION): a registered ship incarnation's seat, door and lift, id `(handle << 24) | index`;
/// only strict attachments, only their own handles' exact registered rows.
pub const UC_SHIP_SEAT: u32 = 9;
pub const UC_SHIP_DOOR: u32 = 10;
pub const UC_SHIP_LIFT: u32 = 11;
/// WP-F9 §7.1: rows per registration (a per-call shape limit: above it UC_INVALID).
pub const UC_SHIP_ROWS_MAX: u32 = 256;
/// WP-F9 §7.2 (UC_CAP_CONTENT): content query kinds. Pads are F9 Part B's (UC_UNSUPPORTED until then).
pub const UC_CONTENT_VEHICLE: u32 = 1;
pub const UC_CONTENT_ENVIRONMENT: u32 = 2;
pub const UC_CONTENT_PAD: u32 = 3;
pub const UC_CONTENT_DESTINATION: u32 = 4;
pub const UC_CONTENT_BODY: u32 = 5;
pub const UC_CONTENT_SEAT: u32 = 6;
pub const UC_CONTENT_FRAME: u32 = 7;
/// UcContentItem.flags: a destination on its parent's surface.
pub const UC_CONTENT_ON_PARENT_SURFACE: u32 = 1;
/// UcContentItem.flags: reserved for a seat's pilot flag; zero in v3.0 (the content carries none).
pub const UC_CONTENT_SEAT_PILOT: u32 = 2;
/// UcContentItem.flags: a frame spins.
pub const UC_CONTENT_SPINS: u32 = 4;
/// UcContentItem.flags: reserved for "seat flag known"; zero in v3.0.
pub const UC_CONTENT_SEAT_FLAG_KNOWN: u32 = 0x8000_0000;
pub const UC_USE: u32 = 4;
pub const UC_RENEW: u32 = 5;
pub const UC_SET: u32 = 6;
pub const UC_WALKING: u32 = 1;
pub const UC_SEATED: u32 = 2;
pub const UC_CAP_OFFLINE: u64 = 1;
pub const UC_CAP_LIVE: u64 = 2;
pub const UC_CAP_LOOPBACK: u64 = 4;
pub const UC_CAP_CORPUS: u64 = 8;
pub const UC_QUEUE_CAPACITY: u32 = 128;
/// The most events one tick can publish (WP-F6 §8.1): 3 × UC_QUEUE_CAPACITY + 3 × the live-entity limit 65,536.
pub const UC_EVENTS_PER_TICK_MAX: u64 = 196_992;
pub const UC_HISTORY_CAPACITY: u32 = 32;
/// Live thrust sample lifetime on the session clock.
pub const UC_INPUT_LIFETIME_NS: u64 = 100_000_000;
pub const UC_CONNECTION_LOCAL: u32 = 1;
pub const UC_LEASE_NONE: u32 = 0;
pub const UC_OK: u32 = 0;
pub const UC_INVALID: u32 = 1;
pub const UC_UNSUPPORTED: u32 = 2;
pub const UC_BUSY: u32 = 3;
pub const UC_TOO_SMALL: u32 = 4;
pub const UC_RESYNC: u32 = 5;
pub const UC_NO_DATA: u32 = 6;
pub const UC_STOPPED: u32 = 7;
pub const UC_PANIC: u32 = 8;
pub const UC_POISONED: u32 = 9;
pub const UC_INCOMPATIBLE: u32 = 10;
/// The calling thread's MXCSR control bits are not those of `UC_MXCSR_DEFAULT` (FTZ, DAZ, another rounding mode or an
/// unmasked exception), which breaks the contract of every call (`UC_CAP_FP_MODE`): detected, the call was refused, and
/// no state read or changed, no output written. Set the default mode around every call (the exception flags may be anything) and repeat it.
pub const UC_BAD_FP_MODE: u32 = 11;
/// The floating-point mode every call requires: MXCSR with every exception masked, round to nearest, FTZ and DAZ off.
pub const UC_MXCSR_DEFAULT: u32 = 0x1F80;
/// MXCSR's sticky exception flags (bits 0-5): status, not mode; the check ignores them.
pub const UC_MXCSR_FLAGS: u32 = 0x3F;
pub const UC_OFFLINE: u32 = 0;
pub const UC_LIVE: u32 = 1;
/// Command kinds. Claim and release share their values with the grant operations.
pub const UC_THRUST: u32 = 1;
pub const UC_CLAIM: u32 = 2;
pub const UC_RELEASE: u32 = 3;
pub const UC_CREATE: u32 = 16;
pub const UC_DESTROY: u32 = 17;
pub const UC_REFRAME: u32 = 18;
/// F4: the registrar's post-transition pilot state; trusted (refused from callers of a bound session).
pub const UC_PILOT: u32 = 19;
/// F4: a pilot's demand, held for hold_ticks.
pub const UC_DEMAND: u32 = 20;
/// F6: a pilot's quantum order (UcQuantumOrder): applied only when (pilot, flight_epoch) is the ship's occupied pilot.
pub const UC_QUANTUM: u32 = 21;
/// F8: a walker's input and action (UcWalk), fenced by the header's frame and frame_epoch and the payload's pose_epoch.
pub const UC_WALK: u32 = 22;
/// F8: an order for one aperture of a ship incarnation (UcDoorOrder); the header names the ship (frame and frame_epoch
/// zero), the acting actor rides in the payload.
pub const UC_DOOR_ORDER: u32 = 24;
/// F8: a lift call or close (UcLiftCall), as UC_DOOR_ORDER. Command 23 is reserved for UC_SEATING (F8 Part B) and refused
/// at admission until then.
pub const UC_LIFT_CALL: u32 = 25;
/// UcWalk.action.
pub const UC_WALK_NONE: u32 = 0;
pub const UC_WALK_MOUNT_LADDER: u32 = 1;
pub const UC_WALK_PLACE: u32 = 2;
/// UcDoorOrder.action.
pub const UC_DOOR_OPEN: u32 = 1;
pub const UC_DOOR_CLOSE: u32 = 2;
pub const UC_DOOR_LOCK: u32 = 3;
pub const UC_DOOR_UNLOCK: u32 = 4;
pub const UC_DOOR_CLOSE_AND_LOCK: u32 = 5;
pub const UC_DOOR_OPEN_AND_UNLOCK: u32 = 6;
/// UcLiftCall.action.
pub const UC_LIFT_CALL_STOP: u32 = 0;
pub const UC_LIFT_CLOSE: u32 = 1;
/// UcQuantumOrder.action.
pub const UC_QT_SPOOL: u32 = 1;
pub const UC_QT_UNSPOOL: u32 = 2;
pub const UC_QT_TARGET: u32 = 3;
pub const UC_QT_CLEAR_TARGET: u32 = 4;
pub const UC_QT_ENGAGE: u32 = 5;
pub const UC_QT_ABORT: u32 = 6;
/// Quantum event codes (UcEvent.code; actor and request_id zero), after the tick's command events.
pub const UC_QT_SPOOLED: u32 = 64;
pub const UC_QT_CALIBRATED: u32 = 65;
pub const UC_QT_CALIBRATION_LOST: u32 = 66;
pub const UC_QT_DEPARTED: u32 = 67;
pub const UC_QT_ARRIVED: u32 = 68;
pub const UC_QT_ABORTED: u32 = 69;
pub const UC_QT_DROPPED: u32 = 70;
pub const UC_QT_READY: u32 = 71;
/// A refused UC_QUANTUM receipt's result: `(UC_QUANTUM_REFUSAL_TAG << 32) | code`, code 1 to 21 (WP-F6 §4.4).
/// The tag is a 64-bit literal (`21ull`), so the shift is defined in C and C++; the header's trailer asserts refusal 1.
pub const UC_QUANTUM_REFUSAL_TAG: u64 = 21u64;
/// Flight modes (UcDemand.mode, UcActuation.mode).
pub const UC_MODE_SCM: u32 = 0;
pub const UC_MODE_BOOST: u32 = 1;
pub const UC_MODE_MAXIMUM: u32 = 2;
pub const UC_MODE_PRECISION: u32 = 3;
/// The longest demand hold, in ticks.
pub const UC_HOLD_MAX: u32 = 600;
/// Entity kinds (UcCreate.kind, UcEntityView.kind).
pub const UC_KIND_SHIP: u32 = 1;
pub const UC_KIND_BODY: u32 = 2;
/// F8: a walker; its content is its actor ordinal (UC_CAP_WALK).
pub const UC_KIND_WALKER: u32 = 3;
/// Frame kinds (UcFrame.kind).
pub const UC_FRAME_ROOT: u32 = 0;
pub const UC_FRAME_CONTENT: u32 = 1;
pub const UC_FRAME_SHIP: u32 = 2;
pub const UC_ACCEPTED: u32 = 1;
pub const UC_DUPLICATE: u32 = 2;
pub const UC_STALE: u32 = 3;
pub const UC_LATE: u32 = 4;
pub const UC_FULL: u32 = 5;
pub const UC_BAD_COMMAND: u32 = 6;
pub const UC_APPLIED: u32 = 7;
pub const UC_GRANTED: u32 = 8;
pub const UC_DENIED: u32 = 9;
pub const UC_RELEASED: u32 = 10;
/// Defined, unused since v3: every thrust executes in log order (WP-F1 §2).
pub const UC_SUPERSEDED: u32 = 11;
pub const UC_CANCELLED: u32 = 12;

/// Published sizes of the records under the extension rule (WP-F1 §3). A record grows only by a new published size.
pub const UC_BUFFERS_SIZE_V3_0: u32 = 72;
pub const UC_BUFFERS_SIZE_V3_1: u32 = 88;
pub const UC_BUFFERS_SIZE_V3_2: u32 = 120;
pub const UC_BUFFERS_SIZE_V3_3: u32 = 136;
pub const UC_BUFFERS_SIZE_V3_4: u32 = 184;
pub const UC_PUBLICATION_SIZE_V3_0: u32 = 112;
pub const UC_PUBLICATION_SIZE_V3_1: u32 = 120;
pub const UC_PUBLICATION_SIZE_V3_2: u32 = 128;
pub const UC_PUBLICATION_SIZE_V3_3: u32 = 136;
pub const UC_PUBLICATION_SIZE_V3_4: u32 = 152;
pub const UC_ADMISSION_SIZE_V3_0: u32 = 48;
pub const UC_STATUS_SIZE_V3_0: u32 = 72;
pub const UC_STATUS_SIZE_V3_4: u32 = 104;
pub const UC_WALKER_SIZE_V3_0: u32 = 176;
pub const UC_LIFT_STATE_SIZE_V3_0: u32 = 80;
pub const UC_APERTURE_SIZE_V3_0: u32 = 48;
pub const UC_SCHEDULE_SIZE_V3_0: u32 = 72;
pub const UC_SEND_SAMPLE_SIZE_V3_0: u32 = 32;
pub const UC_GRANT_COMMAND_SIZE_V3_0: u32 = 48;
pub const UC_GRANT_ADMISSION_SIZE_V3_0: u32 = 56;
pub const UC_GRANT_VIEW_SIZE_V3_0: u32 = 136;
pub const UC_SEAT_SPEC_SIZE_V3_0: u32 = 32;
/// WP-F9 §7.1: a plain input array element, fixed for the major.
pub const UC_SHIP_RESOURCE_SIZE_V3_0: u32 = 24;
/// WP-F9 §7.2: an output record under the extension rule.
pub const UC_CONTENT_ITEM_SIZE_V3_0: u32 = 120;
/// UC_CAP_SKY: an input record and two output records under the extension rule.
pub const UC_SKY_BODY_SIZE_V3_0: u32 = 48;
pub const UC_SUN_SIZE_V3_0: u32 = 24;
pub const UC_LOCAL_SUN_SIZE_V3_0: u32 = 40;
pub const UC_FRAME_SIZE_V3_0: u32 = 104;
pub const UC_ENTITY_VIEW_SIZE_V3_0: u32 = 192;
pub const UC_RECEIPT_SIZE_V3_0: u32 = 56;
pub const UC_EVENT_SIZE_V3_0: u32 = 64;
pub const UC_TOMBSTONE_SIZE_V3_0: u32 = 32;
pub const UC_MOTION_SIZE_V3_0: u32 = 96;
pub const UC_ACTUATION_SIZE_V3_0: u32 = 88;
pub const UC_QUANTUM_SIZE_V3_0: u32 = 104;
/// Frozen for v3 (embedded in UcPublication and the API table): their only size.
pub const UC_CURSOR_SIZE_V3_0: u32 = 32;
pub const UC_CONFIG_SIZE_V3_0: u32 = 128;
/// The checkpoint byte ceiling under the session limits (WP-F1 §3); uc_restore refuses a longer one before decoding.
pub const UC_CHECKPOINT_MAX_BYTES: u32 = 405_289_256;

/// Local session identity. Copy the bootstrap table's toy_config before changing mode or seed. Frozen for v3.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcConfig {
    pub size: u32,
    pub version: u32,
    pub mode: u32,
    pub rules_version: u32,
    pub rules_digest: [u8; 32],
    pub pack_digest: [u8; 32],
    pub seed: [u8; 32],
    /// Process registrar token and persistent actor. Both zero select the isolated N1 fixture.
    pub registrar: u64,
    pub actor: u64,
}

/// Header for one fixed-stride command. Size covers the entire UcCommand. Entity is the command's lane: its subject,
/// a create's requested id, or zero for a minted create.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcCommandHeader {
    pub size: u32,
    pub version: u32,
    pub kind: u32,
    pub frame: u32,
    pub entity: u64,
    pub generation: u64,
    pub frame_epoch: u64,
    pub authority_epoch: u64,
    pub source_seq: u64,
    pub request_id: u64,
    pub target_tick: u64,
    pub sample_ns: u64,
}

/// UC_THRUST: one velocity increment in mm/s, in the subject's frame (a test and corpus input; F4 flies by demand).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct UcThrust {
    pub delta_v_mm_s: [i64; 3],
}

/// UC_CREATE: a ship's content is its zero-based vehicle ordinal; a body's is zero. Orientation `(x, y, z, w)`: all
/// zeros is the identity, anything else is normalised (UC_CAP_FLIGHT; an older library refuses a non-zero one).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct UcCreate {
    pub kind: u32,
    pub frame: u32,
    pub content: u32,
    pub reserved: u32,
    pub pos_mm: [i64; 3],
    pub vel_mm_s: [i64; 3],
    pub orientation: [i32; 4],
}

/// UC_PILOT: the registrar's post-transition state of the ship's FlightControl (actor zero when vacant). Applied only
/// when its epoch advances the ship's; the header's entity and generation name the ship incarnation.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct UcPilot {
    pub actor: u64,
    pub flight_epoch: u64,
}

/// UC_DEMAND: ppm of each axis limit (precision mode: v-units, 1/60 µm/s), angular ppm, the mode and the hold. Applied
/// only when (pilot, flight_epoch) is the ship's occupied pilot; the header names the ship incarnation.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct UcDemand {
    pub pilot: u64,
    pub flight_epoch: u64,
    pub linear: [i64; 3],
    pub angular: [i32; 3],
    pub mode: u32,
    pub hold_ticks: u32,
    pub reserved: u32,
}

/// UC_QUANTUM: the pilot and epoch (the ship's occupied pilot), the action (UC_QT_*) and, for UC_QT_TARGET only, the
/// destination's ordinal in the world section. Every other payload byte, and the header's frame and frame_epoch, zero.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct UcQuantumOrder {
    pub pilot: u64,
    pub flight_epoch: u64,
    pub action: u32,
    pub destination: u32,
}

/// UC_WALK (F8, WP-F8 §7.2): the walker's input, held for hold_ticks (1 to 60), and its action. Fenced by the header's
/// frame and frame_epoch (its membership) and pose_epoch (at least 1). move_ppm: forward, right, each within ±10⁶;
/// facing µdeg below 360,000,000; gait 0 to 5; crouch 0 or 1; action 0 none, 1 MountLadder (F8 Part B: DENIED), 2 Place
/// (action_ref the target frame, place_mm the feet there); every other byte zero.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct UcWalk {
    pub pose_epoch: u64,
    pub move_ppm: [i32; 2],
    pub facing: u32,
    pub gait: u32,
    pub jump_seq: u32,
    pub crouch: u32,
    pub hold_ticks: u32,
    pub action: u32,
    pub action_ref: u32,
    pub action_end: u32,
    pub place_mm: [i64; 3],
}

/// UC_DOOR_ORDER (F8, WP-F8 §7.3): the acting actor (non-zero; a bound session's own), the aperture ordinal, the action
/// (UC_DOOR_*) and access (reserved, zero).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct UcDoorOrder {
    pub actor: u64,
    pub aperture: u32,
    pub action: u32,
    pub access: u32,
    pub reserved: u32,
}

/// UC_LIFT_CALL (F8, WP-F8 §7.3): the acting actor, the lift and stop ordinals, the action (UC_LIFT_CALL_STOP or
/// UC_LIFT_CLOSE) and the call source + 1 (0 a bare call; zero with UC_LIFT_CLOSE).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct UcLiftCall {
    pub actor: u64,
    pub lift: u32,
    pub stop: u32,
    pub action: u32,
    pub source: u32,
}

/// A walker (UC_CAP_WALK, v3.4; WP-F8 §7.4), entity id order: its mode (0 Walking), stance (0 Stand, 1 Crouch), facing
/// (µdeg), grounded flag, pose epoch, discontinuity, transition sequence and last consumed jump sequence. Bytes 68–175
/// are reserved for F8 Part B and zero unless UC_CAP_WALK_GRANTS is advertised.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcWalker {
    pub size: u32,
    pub version: u32,
    pub entity: u64,
    pub generation: u64,
    pub mode: u32,
    pub stance: u32,
    pub facing: u32,
    pub grounded: u32,
    pub pose_epoch: u64,
    pub discontinuity: u64,
    pub transition_seq: u64,
    pub jump_seq: u32,
    pub reserved: [u32; 27],
}

/// A lift (UC_CAP_WALK, v3.4; WP-F8 §7.4), ship then lift order: phase (0 Idle, 1 Closing, 2 Waiting, 3 Moving,
/// 4 Opening, 5 Open), the stop it is at, its destination, the stop + 1 whose gateway retry is spent, the phase's
/// duration and start, the carriage's offset from the rest stop and its last displacement (s-units, v-units; the ship's
/// frame) and the queued stops + 1 in insertion order.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcLiftState {
    pub size: u32,
    pub version: u32,
    pub ship: u64,
    pub generation: u64,
    pub lift: u32,
    pub phase: u32,
    pub at: u32,
    pub dest: u32,
    pub retry_stop: u32,
    pub duration: u32,
    pub start: u64,
    pub offset: i64,
    pub vel: i64,
    pub queue: [u8; 5],
    pub reserved: [u8; 3],
}

/// An aperture row that differs from its initial row (UC_CAP_WALK, v3.4; WP-F8 §7.4), ship then aperture order: the
/// collision the row gives at the published tick, its target, lock, deferral, sensor mark, settling, whether a lift binds
/// it, its playback credit and the tick its stroke began.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcAperture {
    pub size: u32,
    pub version: u32,
    pub ship: u64,
    pub generation: u64,
    pub aperture: u32,
    pub collision_open: u8,
    pub reserved: u8,
    pub target_open: u8,
    pub locked: u8,
    pub deferred: u8,
    pub by_sensor: u8,
    pub settled: u8,
    pub lift_bound: u8,
    pub credit: u32,
    pub since: u64,
}

/// UC_REFRAME: the frame to move into.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct UcReframe {
    pub frame: u32,
    pub reserved: u32,
}

/// UC_CLAIM, UC_RELEASE: the ship whose test seat is claimed or released, and its generation.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct UcSeatTarget {
    pub ship: u64,
    pub ship_generation: u64,
}

/// The 96-byte command payload. Every byte a kind does not use must be zero.
#[repr(C)]
#[derive(Clone, Copy)]
pub union UcPayload {
    pub thrust: UcThrust,
    pub create: UcCreate,
    pub reframe: UcReframe,
    pub seat: UcSeatTarget,
    pub pilot: UcPilot,
    pub demand: UcDemand,
    pub quantum: UcQuantumOrder,
    pub walk: UcWalk,
    pub door: UcDoorOrder,
    pub lift: UcLiftCall,
    pub raw: [u64; 12],
}

/// Fixed-stride tagged command.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct UcCommand {
    pub header: UcCommandHeader,
    pub payload: UcPayload,
}

/// Immediate receipt, stamped at the last sealed tick and at admission on the session clock.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcAdmission {
    pub size: u32,
    pub version: u32,
    pub code: u32,
    pub reserved: u32,
    pub entity: u64,
    pub request_id: u64,
    pub tick: u64,
    pub admitted_ns: u64,
}

/// Pass an initial zero token for the latest baseline. Otherwise pass back the successful publication cursor. Frozen
/// for v3 (embedded in UcPublication).
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcCursor {
    pub size: u32,
    pub version: u32,
    pub epoch: u64,
    pub revision: u64,
    pub serial: u64,
}

/// A frame: the root (self-parented), a content frame, or a ship's frame (its translation and orientation are its
/// ship's). Translation in the parent: floor millimetres plus sixtieths. Orientation `(x, y, z, w)` scaled by 2^30.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcFrame {
    pub size: u32,
    pub version: u32,
    pub frame: u32,
    pub parent: u32,
    pub kind: u32,
    pub reserved: u32,
    pub owner: u64,
    pub epoch: u64,
    pub pos_mm: [i64; 3],
    pub sub_mm: [i64; 3],
    pub orientation: [i32; 4],
}

/// One entity in its frame. Position = pos_mm + sub_mm / 60 (floor; UcMotion has the exact remainder); vel_mm_s is
/// rounded half away. Orientation `(x, y, z, w)` scaled by 2^30; angular velocity µdeg/s about body X, Y, Z, rounded
/// half away (UC_CAP_FLIGHT). A vacant test seat has a zero holder.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcEntityView {
    pub size: u32,
    pub version: u32,
    pub kind: u32,
    pub frame: u32,
    pub entity: u64,
    pub generation: u64,
    pub membership_epoch: u64,
    pub authority_epoch: u64,
    pub content: u32,
    pub reserved: u32,
    pub pos_mm: [i64; 3],
    pub sub_mm: [i64; 3],
    pub vel_mm_s: [i64; 3],
    pub orientation: [i32; 4],
    pub angular_velocity: [i64; 3],
    pub seat_holder: u64,
    pub seat_holder_generation: u64,
    pub sample_tick: u64,
}

/// Terminal result for (lane, request_id) at its tick. A create's result is its id and generation its generation.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcReceipt {
    pub size: u32,
    pub version: u32,
    pub code: u32,
    pub reserved: u32,
    pub lane: u64,
    pub request_id: u64,
    pub tick: u64,
    pub generation: u64,
    pub result: u64,
}

/// Transition identified by publication epoch/revision and (emitter entity, generation, authority_epoch, tick, seq).
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcEvent {
    pub size: u32,
    pub version: u32,
    pub code: u32,
    pub seq: u32,
    pub entity: u64,
    pub generation: u64,
    pub authority_epoch: u64,
    pub tick: u64,
    pub actor: u64,
    pub request_id: u64,
}

/// An entity destroyed in the publication's tick, with its last generation (UC_CAP_TOMBSTONES).
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcTombstone {
    pub size: u32,
    pub version: u32,
    pub entity: u64,
    pub generation: u64,
    pub tick: u64,
}

/// An entity's exact motion (UC_CAP_FLIGHT, v3.2): exact position = pos_mm × 3,600,000 + s_um3600 in s-units
/// (1/3,600 µm), velocity in v-units (1/60 µm/s), body angular velocity in w-units (1/60 µdeg/s). Entity id order.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcMotion {
    pub size: u32,
    pub version: u32,
    pub entity: u64,
    pub generation: u64,
    pub s_um3600: [i64; 3],
    pub vel_v: [i64; 3],
    pub ang_w: [i64; 3],
}

/// A ship's actuation summary for the tick (UC_CAP_FLIGHT, v3.2): signed ppm demanded and applied on linear X, Y, Z
/// then angular X, Y, Z, and the canonical pilot (zero when vacant). Entity id order.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcActuation {
    pub size: u32,
    pub version: u32,
    pub entity: u64,
    pub generation: u64,
    pub mode: u32,
    pub reserved: u32,
    pub demanded: [i32; 6],
    pub applied: [i32; 6],
    pub pilot: u64,
}

/// A ship's quantum drive (UC_CAP_QUANTUM, v3.3; WP-F6 §8.1), a function of its stored state. In Transit: state 3, the phase
/// of the tick just moved (stage one 1, stage two 2, cruise 3, braking 4), the leg's destination + 1, flags bit 5 when
/// cut, the route frame, the departure and predicted arrival ticks, the distance travelled and the route length (mm,
/// floor) and the last tick's speed (mm/s, half away). Outside Transit: the target (destination + 1), the spool, the
/// cooldown's end and, from the last calibration sample, flags bit 0 calibrated, 1 within the process angle, 2 within
/// the warning angle, 3 the delay elapsed, 4 inside an obstruction sphere, 6 the sample unavailable, and the
/// calibration in ppm of its requirement. Entity id order; ships only.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcQuantum {
    pub size: u32,
    pub version: u32,
    pub entity: u64,
    pub generation: u64,
    pub state: u32,
    pub phase: u32,
    pub destination: u32,
    pub flags: u32,
    pub spool: u32,
    pub spool_ticks: u32,
    pub calibration_ppm: u32,
    pub route_frame: u32,
    pub departure_tick: u64,
    pub arrival_tick: u64,
    pub cooldown_end: u64,
    pub travelled_mm: i64,
    pub length_mm: i64,
    pub speed_mm_s: i64,
}

/// Full state at tick. Counts are required element counts on UC_TOO_SMALL. Only consume cursor on UC_OK or UC_RESYNC.
/// Set size to a published size before the call. tombstone_count is v3.1; motion_count and actuation_count v3.2;
/// quantum_count v3.3.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcPublication {
    pub size: u32,
    pub version: u32,
    pub cursor: UcCursor,
    pub tick: u64,
    pub published_ns: u64,
    pub event_watermark: u64,
    pub state_hash: [u8; 32],
    pub frame_count: u32,
    pub entity_count: u32,
    pub receipt_count: u32,
    pub event_count: u32,
    pub tombstone_count: u32,
    pub reserved: u32,
    pub motion_count: u32,
    pub actuation_count: u32,
    pub quantum_count: u32,
    pub reserved2: u32,
    /// v3.4 (UC_CAP_WALK).
    pub walker_count: u32,
    pub lift_count: u32,
    pub aperture_count: u32,
    pub reserved3: u32,
}

/// Caller-owned output arrays. Capacities are elements; strides are bytes, multiples of 8, at least each element's
/// v3.0 size. Null with zero capacity is a size query. The tombstone triple is v3.1; the motion and actuation triples
/// are v3.2 and covered together; the quantum triple is v3.3.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct UcBuffers {
    pub size: u32,
    pub version: u32,
    pub frames: *mut UcFrame,
    pub entities: *mut UcEntityView,
    pub receipts: *mut UcReceipt,
    pub events: *mut UcEvent,
    pub frame_capacity: u32,
    pub entity_capacity: u32,
    pub receipt_capacity: u32,
    pub event_capacity: u32,
    pub frame_stride: u32,
    pub entity_stride: u32,
    pub receipt_stride: u32,
    pub event_stride: u32,
    pub tombstones: *mut UcTombstone,
    pub tombstone_capacity: u32,
    pub tombstone_stride: u32,
    pub motions: *mut UcMotion,
    pub motion_capacity: u32,
    pub motion_stride: u32,
    pub actuations: *mut UcActuation,
    pub actuation_capacity: u32,
    pub actuation_stride: u32,
    pub quantums: *mut UcQuantum,
    pub quantum_capacity: u32,
    pub quantum_stride: u32,
    /// v3.4 (UC_CAP_WALK): the walker, lift and aperture arrays, covered together.
    pub walkers: *mut UcWalker,
    pub walker_capacity: u32,
    pub walker_stride: u32,
    pub lifts: *mut UcLiftState,
    pub lift_capacity: u32,
    pub lift_stride: u32,
    pub apertures: *mut UcAperture,
    pub aperture_capacity: u32,
    pub aperture_stride: u32,
}

/// Current local state. Age, send, admission, and publication timestamps use monotonic nanoseconds since session creation.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcStatus {
    pub size: u32,
    pub version: u32,
    pub mode: u32,
    pub stopped: u32,
    pub terminal_error: u32,
    pub pending: u32,
    pub connection: u32,
    pub lease: u32,
    pub tick: u64,
    pub now_ns: u64,
    pub publication_age_ns: u64,
    pub dropped_sends: u64,
    pub last_tick_lateness_ns: u64,
    /// v3.4 (UC_CAP_WALK): host diagnostics in walker-ticks, zero at creation and after every successful uc_restore,
    /// never state: moves a link refused, ticks with an overlap, ticks blocked; registrar_skips is F8 Part B's (zero).
    pub walk_carry_refusals: u64,
    pub walk_overlaps: u64,
    pub walk_blocked: u64,
    pub registrar_skips: u64,
}

/// The live scheduler's own timeline. next_deadline_ns is when next_tick is scheduled to be sealed. Admission is LATE only
/// once a target is actually sealed (a delayed scheduler can still admit next_tick after its deadline).
/// Tick T is scheduled at origin_ns + (T - origin_tick) * interval_ns, for T from origin_tick until the next debt reset.
/// Offline sessions report zero deadlines and origin. Times are session-clock nanoseconds.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcSchedule {
    pub size: u32,
    pub version: u32,
    pub sealed_tick: u64,
    pub next_tick: u64,
    pub next_deadline_ns: u64,
    pub origin_tick: u64,
    pub origin_ns: u64,
    pub interval_ns: u64,
    pub debt_resets: u64,
    pub now_ns: u64,
}

/// One dequeued loopback message. Byte count includes the publication header and all rows.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcSendSample {
    pub size: u32,
    pub version: u32,
    pub bytes: u32,
    pub reserved: u32,
    pub tick: u64,
    pub sent_ns: u64,
}

/// One corpus command: submitted after tick admit_after is sealed (WP-F1 §5).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct UcCorpusCommand {
    pub admit_after: u64,
    pub command: UcCommand,
}

/// Canonical per-tick results for cross-run comparison. The admission hash covers every admission submitted before the
/// tick; the receipt hash every terminal receipt in publication order.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcCorpusTick {
    pub size: u32,
    pub version: u32,
    pub tick: u64,
    pub state_hash: [u8; 32],
    pub receipt_hash: [u8; 32],
    pub admission_hash: [u8; 32],
}

/// Pack-supplied seat mapping, copied at registrar creation or added later with uc_registrar_seats. Pilot is zero or one.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct UcSeatSpec {
    pub size: u32,
    pub version: u32,
    pub seat: u64,
    pub ship: u64,
    pub pilot: u32,
    pub reserved: u32,
}

/// One row of a ship incarnation's registration (WP-F9 §7.1, UC_CAP_INCARNATION), a plain input array element fixed
/// for the major: size exactly UC_SHIP_RESOURCE_SIZE_V3_0, version 3, kind UC_SHIP_SEAT, UC_SHIP_DOOR or UC_SHIP_LIFT,
/// index below 2^24 (a seat's pose index in its vehicle's complete pose array; a door's or lift's ordinal on the
/// prepared actor), pilot 0 or 1 (seats only), reserved zero. The row's id is (handle << 24) | index. Aligned to 8
/// bytes like every record (its fields alone would align it to 4).
#[repr(C, align(8))]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcShipResource {
    pub size: u32,
    pub version: u32,
    pub kind: u32,
    pub index: u32,
    pub pilot: u32,
    pub reserved: u32,
}

/// One content item (WP-F9 §7.2, UC_CAP_CONTENT), an output record under the extension rule. kind and index name it;
/// frame: an environment's binding content frame (0: no frame binds it), a destination's, body's or pad's frame, a
/// frame's own id; owner: a seat's vehicle ordinal, a pad's environment ordinal, a frame's parent; flags:
/// UC_CONTENT_*; local: a seat's index in its vehicle's complete pose array; resource: a pad's content resource id;
/// value_mm: a body's reference radius and atmosphere height (floor mm); translation: an i128 per axis in s-units as
/// (lo, hi) words (a frame's exact translation in its parent; a pad's position); orientation: a frame's static
/// orientation at 2^30 (a spinning frame's at tick 0; a pad's in its frame). Every field is copied or exactly derived
/// from the session's content.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcContentItem {
    pub size: u32,
    pub version: u32,
    pub kind: u32,
    pub index: u32,
    pub frame: u32,
    pub owner: u32,
    pub flags: u32,
    pub local: u32,
    pub resource: u64,
    pub value_mm: [i64; 2],
    pub translation: [UcI128; 3],
    pub orientation: [i32; 4],
}

/// A body as its sky sees it (UC_CAP_SKY), an input record under the extension rule: the spin period in ms (0: it does not
/// turn; else 1,000 to 2^53), the frame's orientation at tick 0 in the system frame, (x, y, z, w) at 2^30 (all zeros: the
/// identity), and the direction to its star in the system frame, a unit vector at 2^30, constant: no body orbits. reserved
/// is zero.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcSkyBody {
    pub size: u32,
    pub version: u32,
    pub period_ms: i64,
    pub orientation: [i32; 4],
    pub star: [i32; 3],
    pub reserved: u32,
}

/// The direction to the sun in the body frame, a unit vector at 2^30 (UC_CAP_SKY).
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcSun {
    pub size: u32,
    pub version: u32,
    pub direction: [i32; 3],
    pub reserved: u32,
}

/// `UcLocalSun.day`: the sun rises and sets at the place; it never rises; it never sets.
pub const UC_SUN_RISES: u32 = 0;
pub const UC_SUN_NEVER_RISES: u32 = 1;
pub const UC_SUN_NEVER_SETS: u32 = 2;
/// `UcLocalSun.hour_ms` where there is no hour: on a pole, on a body that does not turn, under a star over a pole.
pub const UC_NO_HOUR: u32 = u32::MAX;

/// The sun at a place (UC_CAP_SKY). day: UC_SUN_*. hour_ms: the local hour on a dial of 24 h a turn, in ms (43,200,000 is
/// noon), or UC_NO_HOUR. sin_height: the sine of the sun's height at 2^30, negative below the horizon. sunrise_tick,
/// sunset_tick: the first tick after the asked one where the sun is up again, and where it is down again; both 0 unless
/// day is UC_SUN_RISES. Up means the middle of the disc on or over the level horizon, without refraction.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcLocalSun {
    pub size: u32,
    pub version: u32,
    pub day: u32,
    pub hour_ms: u32,
    pub sin_height: i32,
    pub reserved: u32,
    pub sunrise_tick: u64,
    pub sunset_tick: u64,
}

/// A signed 128-bit integer as two little-endian words (WP-F9 §7.2): value = hi × 2^64 + lo.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct UcI128 {
    pub lo: u64,
    pub hi: i64,
}
impl UcI128 {
    pub fn new(v: i128) -> Self {
        Self { lo: v as u64, hi: (v >> 64) as i64 }
    }
    pub fn get(self) -> i128 {
        (i128::from(self.hi) << 64) | i128::from(self.lo)
    }
}

/// UC_CAP_PLANET: the phases of a bake (`UcPlanetStatus.phase`; WP-W9 §5.2): the bodies' ground maps one after
/// another, then each body's six orbit maps, then ready.
pub const UC_PLANET_PHASE_MAPS: u32 = 0;
pub const UC_PLANET_PHASE_ORBIT: u32 = 1;
pub const UC_PLANET_PHASE_READY: u32 = 2;
/// UC_CAP_PLANET: the free return code 12 (`docs/pu/allocations.md` §2): a cancelled bake's answer in
/// `UcPlanetStatus.result` after `planet_cancel`. The receipt code `UC_CANCELLED`'s 12 is another space.
pub const UC_PLANET_CANCELLED: u32 = 12;
/// UC_CAP_PLANET: bodies per handle; `UcPlanetStatus.map_digests` has this many slots.
pub const UC_PLANET_BODIES_MAX: u32 = 8;
/// UC_CAP_PLANET: a tile's row width and post count (uc-planet's `TILE_SIDE`; asserted in lib.rs), row-major with a
/// one-post border whose four corners stay zero.
pub const UC_PLANET_TILE_SIDE: u32 = 67;
pub const UC_PLANET_TILE_POSTS: u32 = 4489;
/// UC_CAP_PLANET: an orbit map's finest level (`planet_map`): 11 is 2,048² a face; the bake paints level 10, or
/// k - 6 on a smaller body.
pub const UC_PLANET_MAP_LEVEL_MAX: u32 = 11;
/// UC_CAP_PLANET: a production body's radius bounds and relief ceiling (uc-planet's `Planet::new` refuses outside
/// them). With the corpus flag the radius may go down to `UC_PLANET_TEST_RADIUS_MIN_M` (test bodies).
pub const UC_PLANET_RADIUS_MIN_M: u32 = 100_000;
pub const UC_PLANET_RADIUS_MAX_M: u32 = 1_300_000;
pub const UC_PLANET_TEST_RADIUS_MIN_M: u32 = 1_000;
pub const UC_PLANET_RELIEF_MAX_Q16: u32 = 65_536;
/// UC_CAP_PLANET: the bake's worker count per handle.
pub const UC_PLANET_THREADS_MAX: u32 = 128;
/// UC_CAP_PLANET: the star's latitude for the paint rule, in radians scaled by 2^22; the bound is π/2.
pub const UC_PLANET_SUN_LAT_MAX_Q22: i32 = 6_587_193;

/// UC_CAP_PLANET: what to bake, an input record under the extension rule. `seed` feeds the generator. `bodies`:
/// an aligned array of `body_count` (1 to `UC_PLANET_BODIES_MAX`) `UcPlanetBody` rows, each validated whole.
/// `threads`: the bake's worker count, 1 to `UC_PLANET_THREADS_MAX`. `corpus` 1 bakes with the embedded sample
/// pieces (tests; the pieces folder must then be null) and lets the radius go down to
/// `UC_PLANET_TEST_RADIUS_MIN_M`. `sun_lat_q22`: the star's latitude for the paint rule. `pieces`: the piece
/// library's folder as UTF-8, `pieces_len` bytes without a terminator, read before the call returns (a missing or
/// wrong folder is UC_INVALID). `cache`: folder where each body's ground maps and six orbit maps are cached as
/// verified files (null or `cache_len == 0`: nothing is read or written; a damaged, short, foreign, older, or
/// key-mismatched file is logged, ignored and baked anew). `reserved` zero.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct UcPlanetConfig {
    pub size: u32,
    pub version: u32,
    pub seed: u64,
    pub bodies: *const UcPlanetBody,
    pub body_count: u32,
    pub threads: u32,
    pub corpus: u32,
    /// The star's latitude in radians scaled by 2^22, at most `UC_PLANET_SUN_LAT_MAX_Q22`.
    pub sun_lat_q22: i32,
    pub pieces: *const u8,
    pub pieces_len: u32,
    pub cache: *const u8,
    pub cache_len: u32,
    pub reserved: u32,
}

/// UC_CAP_PLANET: one body to bake, a plain input array element fixed for the major (as `UcShipResource` is):
/// size exactly `UC_PLANET_BODY_SIZE_V3_0`, version 3. `id`: the body's own id, 0 to 255, unique in the array; the
/// crate's node addresses carry it. `radius_m`: the reference sphere's radius. `sea_mm`: the sea level above it.
/// `relief_q16`: the relief's share of the generator's full relief, 65,536 = 1. `reserved` zero.
#[repr(C, align(8))]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct UcPlanetBody {
    pub id: u32,
    pub radius_m: u32,
    pub sea_mm: i32,
    pub relief_q16: u32,
    pub reserved: u32,
}

/// UC_CAP_PLANET: the bake's progress, an output record under the extension rule. Polled from any thread; no
/// callback ever runs from the library. `phase`: `UC_PLANET_PHASE_*`. `body`: the index of the body the bake is
/// working on, `body_count` when none is (ready, cancelled, failed). `done`: weighted steps finished across the
/// configured bodies' ground maps and orbit maps; `total`: weighted steps in all (`done == total` once ready).
/// `result`: UC_OK while the bake runs, the failure's code if a body could not be baked, `UC_PLANET_CANCELLED`
/// once a `planet_cancel` has stopped the bake. `pieces_digest`: the piece library's; `map_digests`: each body's
/// ground maps, index order, zeros until baked; `generator_version`: the crate's generator (part of the cache key).
#[repr(C, align(8))]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcPlanetStatus {
    pub size: u32,
    pub version: u32,
    pub phase: u32,
    pub body: u32,
    pub done: u32,
    pub total: u32,
    pub result: u32,
    pub generator_version: u32,
    pub pieces_digest: [u8; 32],
    /// One per configured body, index order; `UC_PLANET_BODIES_MAX` slots (asserted in lib.rs).
    pub map_digests: [[u8; 32]; 8],
}

/// UC_CAP_PLANET: one baked body, an output record under the extension rule. `id`: the body's own id. `k`: its
/// lattice level (the finest posts). `levels`: the tile levels it serves, 0 to k - 6 inclusive (k - 5 of them).
/// `radius_m`, `sea_mm`, `relief_q16`: the config's row. `reserved`, `reserved2` zero.
/// v3.1 (`UC_PLANET_BODY_INFO_SIZE_V3_1`, 72 bytes) adds `orbit_key`: BLAKE3 identity digest over the body's cache
/// key (generator and paint versions, seed, body parameters, painter sun, pieces digest) and colour palette.
#[repr(C, align(8))]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcPlanetBodyInfo {
    pub size: u32,
    pub version: u32,
    pub id: u32,
    pub k: u32,
    pub levels: u32,
    pub radius_m: u32,
    pub sea_mm: i32,
    pub relief_q16: u32,
    pub reserved: u32,
    pub reserved2: u32,
    pub orbit_key: [u8; 32],
}

/// UC_CAP_PLANET: one tile of WP-W9 §5.1, an output record under the extension rule; the posts go to a separate
/// array of `UC_PLANET_TILE_POSTS` `UcPlanetPost`. `body`, `face`, `level`, `i`, `j`: the node as passed.
/// `center_mm`: the tile's frame origin in body axes, binary64. `axes`: that frame's X, Y and Z (Z radial) unit
/// vectors, binary64. `height_range_mm`: the least and greatest radial height over the 65 by 65 interior posts.
/// `skirt_mm`: the measured skirt depth. Heights are millimetres above the reference sphere; positions are
/// millimetres in the tile's radial frame.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct UcPlanetTile {
    pub size: u32,
    pub version: u32,
    pub body: u32,
    pub face: u32,
    pub level: u32,
    pub i: u32,
    pub j: u32,
    pub reserved: u32,
    pub center_mm: [f64; 3],
    pub axes: [[f64; 3]; 3],
    pub height_range_mm: [i32; 2],
    pub skirt_mm: u32,
    pub reserved2: u32,
}

/// UC_CAP_PLANET: one tile post, a plain output array element fixed for the major. `position_mm`: in the tile's
/// radial frame, binary32, centred at the middle post. `height_mm`: above the reference sphere. `record`: the
/// painted surface shares — soil, scree, rock, sand, cover, litter, moisture, warmth, each 0..255 of the post (the
/// four layers sum to 255). `rock_tint`: the landscape's warm tint in sRGB steps of the rock's red channel. All
/// millimetres. `reserved[0]`: 0 for ground, 1 for sea ice, 2 for lasting snow.
/// `reserved[1]`: 1 where the drawn bed was raised under a sea ice lead, otherwise 0.
/// Row-major in the tile; the four border corners stay zero.
#[repr(C, align(8))]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct UcPlanetPost {
    pub position_mm: [f32; 3],
    pub height_mm: i32,
    pub record: [u8; 8],
    pub rock_tint: i8,
    pub reserved: [u8; 7],
}

/// UC_CAP_PLANET: one orbit map texel, a plain output array element fixed for the major, row-major over the face.
/// `record`: the painted shares as in `UcPlanetPost`. `normal_q15`: the unit normal in body axes, 32,767 = 1.
/// `height_mm`: above the reference sphere. `rock_tint`: as in `UcPlanetPost`.
#[repr(C, align(8))]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct UcPlanetTexel {
    pub record: [u8; 8],
    pub normal_q15: [i16; 3],
    pub height_mm: i32,
    pub rock_tint: i8,
    pub reserved: [u8; 3],
}

/// UC_CAP_PLANET: published sizes under the extension rule (`UcPlanetBody`, `UcPlanetPost` and `UcPlanetTexel` are
/// plain array elements, fixed for the major).
pub const UC_PLANET_CONFIG_SIZE_V3_0: u32 = 72;
pub const UC_PLANET_BODY_SIZE_V3_0: u32 = 24;
pub const UC_PLANET_STATUS_SIZE_V3_0: u32 = 320;
pub const UC_PLANET_BODY_INFO_SIZE_V3_0: u32 = 40;
pub const UC_PLANET_BODY_INFO_SIZE_V3_1: u32 = 72;
pub const UC_PLANET_TILE_SIZE_V3_0: u32 = 144;


/// Actor is bound by Config. Epoch compares against the selected resource (pose for UC_POSE).
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct UcGrantCommand {
    pub size: u32,
    pub version: u32,
    pub operation: u32,
    pub kind: u32,
    pub resource: u64,
    pub request_id: u64,
    pub epoch: u64,
    pub value: i64,
}

/// Immutable first admission, also returned on exact retry. All ticks use the registrar clock.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcGrantAdmission {
    pub size: u32,
    pub version: u32,
    pub code: u32,
    pub reserved: u32,
    pub actor: u64,
    pub request_id: u64,
    pub tick: u64,
    pub epoch: u64,
    pub due_tick: u64,
}

/// One coherent registrar baseline for a resource and actor, plus the requested terminal receipt.
/// Zero terminal means no decision yet. The receipt's effective tick and epoch survive later handoffs.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcGrantView {
    pub size: u32,
    pub version: u32,
    pub movement: u32,
    pub terminal: u32,
    pub tick: u64,
    pub holder: u64,
    pub epoch: u64,
    pub expires: u64,
    pub value: i64,
    pub seat: u64,
    pub frame: u64,
    pub pose_epoch: u64,
    pub x_mm: i64,
    pub effective_tick: u64,
    pub terminal_epoch: u64,
    /// Secondary fence carried by a granted pilot-seat claim, zero otherwise.
    pub flight_ship: u64,
    pub flight_epoch: u64,
    pub actor: u64,
    pub request_id: u64,
}

macro_rules! zero_record {
    ($($t:ty),*) => {$(
        impl Default for $t {
            fn default()->Self {
                // All fields are integers, integer arrays, records of integers, or raw pointers.
                let mut result:Self=unsafe{std::mem::zeroed()};
                result.size=size_of::<Self>() as u32;
                result.version=UC_ABI_VERSION;
                result
            }
        }
    )*};
}
zero_record!(
    UcShipResource,
    UcContentItem,
    UcSkyBody,
    UcSun,
    UcLocalSun,
    UcPlanetConfig,
    UcPlanetStatus,
    UcPlanetBodyInfo,
    UcPlanetTile,
    UcSeatSpec,

    UcGrantCommand,
    UcGrantAdmission,
    UcGrantView,
    UcConfig,
    UcCommandHeader,
    UcAdmission,
    UcCursor,
    UcFrame,
    UcEntityView,
    UcReceipt,
    UcEvent,
    UcTombstone,
    UcMotion,
    UcActuation,
    UcQuantum,
    UcWalker,
    UcLiftState,
    UcAperture,
    UcPublication,
    UcBuffers,
    UcStatus,
    UcSchedule,
    UcSendSample,
    UcCorpusTick
);

impl Default for UcPayload {
    fn default() -> Self {
        UcPayload { raw: [0; 12] }
    }
}
impl UcPayload {
    /// The payload's words; every bit pattern is a valid `[u64; 12]`.
    pub fn words(&self) -> [u64; 12] {
        // SAFETY: each variant is plain integers occupying a prefix of the 96 bytes; reading them as words is defined.
        unsafe { self.raw }
    }
}
impl std::fmt::Debug for UcPayload {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.debug_tuple("UcPayload").field(&self.words()).finish()
    }
}
impl PartialEq for UcPayload {
    fn eq(&self, other: &Self) -> bool {
        self.words() == other.words()
    }
}
impl Eq for UcPayload {}
impl std::fmt::Debug for UcCommand {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.debug_struct("UcCommand")
            .field("header", &self.header)
            .field("payload", &self.payload)
            .finish()
    }
}
impl PartialEq for UcCommand {
    fn eq(&self, other: &Self) -> bool {
        self.header == other.header && self.payload == other.payload
    }
}
impl Eq for UcCommand {}

impl UcConfig {
    /// The toy session: this build's rules and the synthetic toy content (`crate::toy`).
    pub fn toy() -> Self {
        let id = uc_rules::rules_id();
        Self {
            mode: UC_OFFLINE,
            rules_version: id.version,
            rules_digest: id.digest,
            pack_digest: crate::toy::digest(),
            ..Self::default()
        }
    }
}
impl UcCommand {
    /// A zeroed command of `kind` on `lane`, with the v3 size and version.
    pub fn new(kind: u32, lane: u64) -> Self {
        Self {
            header: UcCommandHeader {
                size: size_of::<Self>() as u32,
                kind,
                entity: lane,
                authority_epoch: 1,
                ..Default::default()
            },
            payload: UcPayload::default(),
        }
    }
}
impl UcBuffers {
    pub fn empty() -> Self {
        Self {
            frame_stride: size_of::<UcFrame>() as u32,
            entity_stride: size_of::<UcEntityView>() as u32,
            receipt_stride: size_of::<UcReceipt>() as u32,
            event_stride: size_of::<UcEvent>() as u32,
            tombstone_stride: size_of::<UcTombstone>() as u32,
            motion_stride: size_of::<UcMotion>() as u32,
            actuation_stride: size_of::<UcActuation>() as u32,
            quantum_stride: size_of::<UcQuantum>() as u32,
            walker_stride: size_of::<UcWalker>() as u32,
            lift_stride: size_of::<UcLiftState>() as u32,
            aperture_stride: size_of::<UcAperture>() as u32,
            ..Self::default()
        }
    }
}
