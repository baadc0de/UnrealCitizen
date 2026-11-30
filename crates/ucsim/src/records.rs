//! Fixed-width, caller-owned Win64 ABI records.
use uc_core::ruleset::Ruleset;
use uc_rules::Toy;

pub const UC_ABI_VERSION: u32 = 2;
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
pub const UC_SEAT: u32 = 1;
pub const UC_DOOR: u32 = 2;
pub const UC_PAD: u32 = 3;
pub const UC_GARAGE: u32 = 4;
pub const UC_FLIGHT_CONTROL: u32 = 5;
pub const UC_CONTACT_GROUP: u32 = 6;
pub const UC_POSE: u32 = 7;
pub const UC_LIFT: u32 = 8;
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
pub const UC_OFFLINE: u32 = 0;
pub const UC_LIVE: u32 = 1;
pub const UC_THRUST: u32 = 1;
pub const UC_CLAIM: u32 = 2;
pub const UC_RELEASE: u32 = 3;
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
pub const UC_SUPERSEDED: u32 = 11;
pub const UC_CANCELLED: u32 = 12;

/// Local session identity. Copy the bootstrap table's toy_config before changing mode or seed.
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

/// Header for one fixed-stride command. Size covers the entire UcCommand.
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

/// One-tick velocity increment along frame X, in mm/s.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct UcThrust {
    pub delta_vx_mm_s: i64,
}

/// Fixed-stride tagged command. Claim and release use a zero payload.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcCommand {
    pub header: UcCommandHeader,
    pub thrust: UcThrust,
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

/// Pass an initial zero token for the latest baseline. Otherwise pass back the successful publication cursor.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcCursor {
    pub size: u32,
    pub version: u32,
    pub epoch: u64,
    pub revision: u64,
    pub serial: u64,
}

/// Root frame is self-parented. Identity basis, no rotation, local integer millimetres.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcFrame {
    pub size: u32,
    pub version: u32,
    pub frame: u32,
    pub parent: u32,
    pub frame_epoch: u64,
}

/// Frame-local X and velocity along positive X in mm/s. Y and Z are zero. Seat owner zero means vacant.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcEntityView {
    pub size: u32,
    pub version: u32,
    pub frame: u32,
    pub reserved: u32,
    pub entity: u64,
    pub generation: u64,
    pub authority_epoch: u64,
    pub x_mm: i64,
    pub vx_mm_s: i64,
    pub seat_owner: u64,
    pub sample_tick: u64,
}

/// Terminal result for (entity, request_id) at its effective tick.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcReceipt {
    pub size: u32,
    pub version: u32,
    pub code: u32,
    pub reserved: u32,
    pub entity: u64,
    pub request_id: u64,
    pub tick: u64,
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

/// Full state at tick. Counts are required element counts on UC_TOO_SMALL. Only consume cursor on UC_OK or UC_RESYNC.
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
}

/// Caller-owned output arrays. Set each capacity in elements. Null with zero capacity is a size query.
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

/// Canonical per-tick results for cross-run comparison. Receipt hash covers every terminal receipt in publication order.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UcCorpusTick {
    pub size: u32,
    pub version: u32,
    pub tick: u64,
    pub state_hash: [u8; 32],
    pub receipt_hash: [u8; 32],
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
    UcPublication,
    UcBuffers,
    UcStatus,
    UcSchedule,
    UcSendSample,
    UcCorpusTick
);

impl UcConfig {
    pub fn toy() -> Self {
        let id = Toy.id();
        Self {
            mode: UC_OFFLINE,
            rules_version: id.version,
            rules_digest: id.digest,
            pack_digest: uc_rules::pack_digest(),
            ..Self::default()
        }
    }
}
impl UcCommand {
    pub fn toy() -> Self {
        Self {
            header: UcCommandHeader {
                size: size_of::<Self>() as u32,
                generation: 1,
                authority_epoch: 1,
                frame_epoch: 1,
                ..Default::default()
            },
            thrust: UcThrust::default(),
        }
    }
}
impl UcBuffers {
    pub fn empty() -> Self {
        Self::default()
    }
}
