//! The entity registry's canonical state (WP-F1 §1): entities by persistent id with generations, the frame tree,
//! tombstones, the mint cursor and the frame allocator, and the session limits that bound all of them. WP-F4 adds each
//! entity's orientation and angular velocity, and each ship's canonical pilot, latched demand and actuation summary.
use crate::flight::{Actuation, Demand, Quat};
use crate::position::Exact;
use std::collections::BTreeMap;
use uc_core::{
    quantize::Quantized,
    ruleset::{CodecError, CoreCodec},
};
use uc_protocol::PersistId;

/// Session limits (WP-F1 §1, §4 register; provisional).
pub mod limits {
    /// Live entities in a session.
    pub const LIVE: usize = 65_536;
    /// Frame depth below the root.
    pub const DEPTH: usize = 16;
    /// Distinct ids ever created in a session (live or tombstoned).
    pub const IDENTITY_SLOTS: usize = 1 << 20;
    /// Duplicate lanes ever used in a session.
    pub const LANES: usize = 1 << 20;
    /// Content frames (from the world section).
    pub const CONTENT_FRAMES: usize = 65_536;
    /// Every frame that can exist: the root, the content frames and one per live ship.
    pub const FRAMES: usize = 1 + CONTENT_FRAMES + LIVE;
    /// The flight model's state slot, per ship.
    pub const MODEL_STATE_BYTES: usize = 4096;
}

pub const ROOT: u32 = 0;

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub enum Kind {
    Ship = 1,
    Body = 2,
}
impl Kind {
    pub fn code(self) -> u32 {
        self as u32
    }
    pub fn from_code(code: u32) -> Option<Self> {
        match code {
            1 => Some(Kind::Ship),
            2 => Some(Kind::Body),
            _ => None,
        }
    }
}

/// A test seat's holder, fenced by its incarnation.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Holder {
    pub id: PersistId,
    pub generation: u32,
}
impl Holder {
    pub const VACANT: Holder = Holder {
        id: PersistId(0),
        generation: 0,
    };
    pub fn is_vacant(self) -> bool {
        self.id.0 == 0
    }
}

/// The flight model's state: tagged with the model's identity, encoded by its codec (`WP-F0` "Flight-model seam").
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct ModelState {
    pub tag: u32,
    pub bytes: Vec<u8>,
}

/// A ship's canonical pilot (WP-F4 §3): the holder (zero when vacant) and the latest registrar epoch seen for its
/// `FlightControl`. A vacant pilot keeps its epoch.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Pilot {
    pub holder: u64,
    pub epoch: u64,
}

/// An applied demand, with the `(pilot, epoch)` that authorised it and the tick it stops at.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Latched {
    pub pilot: u64,
    pub epoch: u64,
    pub demand: Demand,
    pub expires: u64,
}

/// What only a ship has.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct ShipPart {
    /// The ship's own frame.
    pub frame: u32,
    pub seat: Holder,
    pub pilot: Pilot,
    pub demand: Option<Latched>,
    /// The last step's actuation summary (published as `UcActuation`).
    pub actuation: Actuation,
    pub model: ModelState,
    /// The quantum drive's canonical state (WP-F6 §4.1), after the model state in the encoding.
    pub quantum: crate::quantum::QuantumState,
}

/// One entity: the executor's per-entity state. Its id is the executor's key.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Entity {
    pub generation: u32,
    pub kind: Kind,
    /// A ship's vehicle ordinal (zero-based, among the bundle's vehicle sections); zero for a body.
    pub content: u32,
    pub frame: u32,
    pub membership: u64,
    /// s-units in the entity's frame.
    pub pos: Exact,
    /// v-units in the entity's frame.
    pub vel: [i64; 3],
    /// The orientation in the entity's frame.
    pub orientation: Quat,
    /// Body angular velocity relative to the frame, w-units.
    pub angular: [i64; 3],
    /// Present exactly when `kind` is `Ship`.
    pub ship: Option<ShipPart>,
}

impl Quantized for Entity {
    /// Every field is already on its lattice.
    fn quantize(&mut self) {}
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum FrameKind {
    Root,
    /// A content frame (F3's world section): a fixed rigid transform in its parent, translation in s-units and a
    /// canonical orientation (WP-F3 §6). Its environment (an ordinal among the bundle's environment sections) is part
    /// of the canonical state, so a checkpoint is refused by content that binds the frame otherwise (WP-F4 §6).
    Content { translation: Exact, orientation: crate::flight::Quat, environment: Option<u32> },
    /// A ship's frame: its translation is its owner's position.
    Ship { owner: PersistId },
}
impl FrameKind {
    pub fn code(self) -> u32 {
        match self {
            FrameKind::Root => 0,
            FrameKind::Content { .. } => 1,
            FrameKind::Ship { .. } => 2,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Frame {
    pub parent: u32,
    pub epoch: u64,
    pub kind: FrameKind,
}

/// The registry's world-level state; entities live in the executor.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Registry {
    /// The next minted id candidate (at least 1).
    pub mint: u64,
    /// The next ship frame id.
    pub next_frame: u32,
    /// Destroyed ids and their last generation; never evicted.
    pub tombstones: BTreeMap<PersistId, u32>,
    pub frames: BTreeMap<u32, Frame>,
}

/// The per-entity codec is the entity's part of the registry encoding (`encoding.rs`), so a single entity can be
/// checked on its own; the state hash covers the whole registry.
impl CoreCodec for Entity {
    fn encode(&self, out: &mut Vec<u8>) {
        crate::encoding::entity_fields(self, out);
    }
    fn decode(bytes: &[u8]) -> Result<Self, CodecError> {
        let mut reader = crate::encoding::Reader::new(bytes);
        let entity = crate::encoding::read_entity_fields(&mut reader)?;
        reader.finish()?;
        Ok(entity)
    }
}
