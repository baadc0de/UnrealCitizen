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
    /// `UC_WALK` (WP-F8 §7.2): the walker's input, latched for `hold_ticks`, and its action, fenced by the header's
    /// `(frame, membership)` and the payload's pose epoch.
    Walk(Fence, Walk),
    /// `UC_DOOR_ORDER` (WP-F8 §7.3): an order for one aperture of a ship incarnation.
    DoorOrder {
        ship: Incarnation,
        actor: u64,
        aperture: u32,
        action: DoorAction,
        access: u32,
    },
    /// `UC_LIFT_CALL` (WP-F8 §7.3): action 0 calls `stop` (from call source `source − 1`, or a bare call), action 1
    /// closes the doors at `stop`.
    LiftCall {
        ship: Incarnation,
        actor: u64,
        lift: u32,
        stop: u32,
        close: bool,
        source: u32,
    },
}

/// `UC_WALK`'s payload as the rules see it (admission checked every range).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Walk {
    pub pose_epoch: u64,
    pub move_ppm: [i32; 2],
    pub facing: u32,
    pub gait: u32,
    pub jump_seq: u32,
    pub crouch: u32,
    pub hold_ticks: u32,
    /// 0 none, 1 `MountLadder` (Part B: `DENIED` in PR 2), 2 `Place`.
    pub action: u32,
    pub action_ref: u32,
    pub action_end: u32,
    pub place_mm: [i64; 3],
}

impl Walk {
    /// The payload's shape (WP-F8 §7.2), shared by the ABI's admission and `World::apply` (Astra r4 of PR #107, finding 9):
    /// a pose epoch of at least 1, each move component within ±10⁶ ppm, a facing below 360°, a gait 0–5, crouch 0 or 1,
    /// `hold_ticks` 1–60, and an action's own fields only (none: no reference, end or place; `MountLadder`: an end 0 or
    /// 1, no place; `Place`: no end).
    pub fn shape_ok(&self) -> bool {
        let in_range = |x: i32| (-1_000_000..=1_000_000).contains(&x);
        self.pose_epoch >= 1
            && in_range(self.move_ppm[0])
            && in_range(self.move_ppm[1])
            && self.facing < 360_000_000
            && self.gait <= 5
            && self.crouch <= 1
            && (1..=60).contains(&self.hold_ticks)
            && match self.action {
                0 => self.action_ref == 0 && self.action_end == 0 && self.place_mm == [0; 3],
                1 => self.action_end <= 1 && self.place_mm == [0; 3],
                2 => self.action_end == 0,
                _ => false,
            }
    }
}

/// `UC_DOOR_ORDER`'s action (§7.3).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum DoorAction {
    Open = 1,
    Close = 2,
    Lock = 3,
    Unlock = 4,
    CloseAndLock = 5,
    OpenAndUnlock = 6,
}
impl DoorAction {
    pub fn from_code(c: u32) -> Option<Self> {
        Some(match c {
            1 => DoorAction::Open,
            2 => DoorAction::Close,
            3 => DoorAction::Lock,
            4 => DoorAction::Unlock,
            5 => DoorAction::CloseAndLock,
            6 => DoorAction::OpenAndUnlock,
            _ => return None,
        })
    }
    /// The verb: `Some(true)` open, `Some(false)` close, `None` for a lock change alone.
    pub fn verb(self) -> Option<bool> {
        match self {
            DoorAction::Open | DoorAction::OpenAndUnlock => Some(true),
            DoorAction::Close | DoorAction::CloseAndLock => Some(false),
            DoorAction::Lock | DoorAction::Unlock => None,
        }
    }
    /// The lock after the order, from the lock before it.
    pub fn lock(self, locked: bool) -> bool {
        match self {
            DoorAction::Lock | DoorAction::CloseAndLock => true,
            DoorAction::Unlock | DoorAction::OpenAndUnlock => false,
            DoorAction::Open | DoorAction::Close => locked,
        }
    }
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
