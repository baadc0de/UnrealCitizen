//! Commands of the tick's first stage and their terminal outcomes (WP-F1 §2). Admission (the host) checks only shape,
//! duplicates and timing; every precondition here is checked when the command executes.
use crate::registry::Kind;
use uc_protocol::PersistId;

/// What a targeted command says about its subject: checked at execution against the live entity.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Fence {
    pub entity: PersistId,
    /// The wire generation (`u64`); one above `u32::MAX` never matches.
    pub generation: u64,
    pub frame: u32,
    pub membership: u64,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Create {
    /// `None` mints an id.
    pub id: Option<PersistId>,
    pub kind: Kind,
    pub frame: u32,
    pub content: u32,
    pub pos_mm: [i64; 3],
    pub vel_mm_s: [i64; 3],
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Op {
    Create(Create),
    Destroy(Fence),
    Reframe(Fence, u32),
    Thrust(Fence, [i64; 3]),
    Claim {
        claimant: Fence,
        ship: PersistId,
        ship_generation: u64,
    },
    Release {
        claimant: Fence,
        ship: PersistId,
        ship_generation: u64,
    },
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Code {
    Applied,
    Granted,
    Released,
    Denied,
    Stale,
}

/// A terminal outcome. `generation` is the subject's (a create's: the new one); `result` is a create's id.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Outcome {
    pub code: Code,
    pub generation: u32,
    pub result: u64,
    /// The entity this outcome concerns (the created one for a create), zero when there is none.
    pub entity: PersistId,
    /// Set when the command destroyed an entity: its id and last generation (the tombstone published this tick).
    pub destroyed: Option<(PersistId, u32)>,
}
impl Outcome {
    pub(crate) fn of(code: Code, entity: PersistId, generation: u32) -> Self {
        Self {
            code,
            generation,
            result: 0,
            entity,
            destroyed: None,
        }
    }
}
