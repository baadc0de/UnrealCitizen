//! Commands of the tick's first stage and their terminal outcomes (WP-F1 §2). Admission (the host) checks only shape,
//! duplicates and timing; every precondition here is checked when the command executes.
use crate::flight::Demand;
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
    /// `(x, y, z, w)`; all zeros is the identity, anything else is normalised (WP-F4 §2).
    pub orientation: [i32; 4],
}

/// A ship incarnation: the subject of `UC_PILOT` and `UC_DEMAND` (its frame and membership are not fenced).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Incarnation {
    pub entity: PersistId,
    pub generation: u64,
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
    /// The registrar's post-transition pilot state (WP-F4 §3): `actor` zero clears it.
    Pilot {
        ship: Incarnation,
        actor: u64,
        epoch: u64,
    },
    /// A pilot's demand, held for `hold` ticks.
    Demand {
        ship: Incarnation,
        pilot: u64,
        epoch: u64,
        demand: Demand,
        hold: u32,
    },
    /// A pilot's quantum order (WP-F6 §4.2, `UC_QUANTUM`): applied only when `(pilot, epoch)` is the ship's occupied
    /// pilot; `destination` is Target's ordinal in the world section.
    Quantum {
        ship: Incarnation,
        pilot: u64,
        epoch: u64,
        action: crate::quantum::Action,
        destination: u32,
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

/// A terminal outcome. `generation` is the subject's (a create's: the new one); `result` is a create's id, or a refused
/// quantum order's tagged code (WP-F6 §8.1).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Outcome {
    pub code: Code,
    pub generation: u32,
    pub result: u64,
    /// The entity this outcome concerns (the created one for a create), zero when there is none.
    pub entity: PersistId,
    /// Set when the command destroyed an entity: its id and last generation (the tombstone published this tick).
    pub destroyed: Option<(PersistId, u32)>,
    /// The quantum events the command emitted (WP-F6 §8.1: at most two), in emission order.
    pub events: crate::quantum::Events,
}
impl Outcome {
    pub(crate) fn of(code: Code, entity: PersistId, generation: u32) -> Self {
        Self {
            code,
            generation,
            result: 0,
            entity,
            destroyed: None,
            events: Default::default(),
        }
    }
}
