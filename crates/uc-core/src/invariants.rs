//! Stage-1 invariant checks (docs/06 §3, D10 stage 1).
//! Origin: orrery afc8eef crates/orrery_core/src/invariants.rs (MIT, Copyright (c) 2026 Bojan Šernek).
//!
//! Rulesets declare their checks alongside the state they describe.
//!
//! The contract is deliberately narrow — pure, cheap, `O(received state)`, no
//! history beyond the previous sample. A check that needed a trajectory would
//! be doing the replay harness's job at 20 Hz on every peer's hot path.
//!
//! A violation here is a *signal*, never a verdict. Stage 1 escalates; only
//! replay adjudication (§7) proves anything, and only that can strike.

use uc_protocol::{PersistId, Tick};
/// Kinds are coarse on purpose: the escalation path only needs to know *what
/// kind of impossible* was observed, and a finer taxonomy would be a promise
/// about attribution that stage 1 cannot keep.
#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub enum InvariantKind {
    /// Displacement implies a speed the archetype cannot reach.
    SpeedCap,
    /// Velocity changed faster than the archetype can accelerate.
    AccelerationCap,
    /// Position jumped further than any continuous motion allows.
    Teleport,
    /// An action repeated faster than its rate limit.
    RateLimit,
    /// A field left its legal range — negative health, impossible currency.
    ValueRange,
}

/// One failed check.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct InvariantViolation {
    /// Which check failed.
    pub kind: InvariantKind,
    /// The validator that reported it, for telemetry and triage.
    pub validator: &'static str,
}

impl InvariantViolation {
    /// A violation of `kind`, attributed to `validator`.
    #[must_use]
    pub const fn new(kind: InvariantKind, validator: &'static str) -> Self {
        Self { kind, validator }
    }
}

impl core::fmt::Display for InvariantViolation {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        write!(f, "{:?} reported by {}", self.kind, self.validator)
    }
}

/// What a check gets to look at: this sample, and at most the previous one.
///
/// `previous` is `None` for the first sample of an entity a peer has just
/// started watching — a check that cannot decide without history must pass
/// rather than accuse, because "I only just met this entity" is not evidence.
pub struct InvariantSample<'a, S> {
    /// The entity being checked.
    pub entity: PersistId,
    /// The state just received, and the tick it is stamped with.
    pub current: &'a S,
    /// The tick `current` is stamped with.
    pub tick: Tick,
    /// The previous sample this peer holds, if any.
    pub previous: Option<&'a S>,
    /// Ticks between `previous` and `current`. Zero when there is no previous.
    ///
    /// Samples arrive at the replication rate, not the simulation rate, and
    /// under loss the gap widens — so every rate-derived check must divide by
    /// this rather than assume adjacency.
    pub elapsed_ticks: u32,
}

/// One registered stateless check.
///
/// A plain function pointer, not a trait object: these run on every interested
/// peer for every received sample, so the contract is that they are pure and
/// cheap enough to have no allocation and no dynamic dispatch cost worth
/// naming. It also makes `Send + Sync` automatic rather than a bound a game
/// has to satisfy.
pub struct Invariant<S> {
    /// Name reported in a violation, for telemetry and triage.
    pub name: &'static str,
    /// The check. `Ok(())` passes.
    pub check: fn(&InvariantSample<'_, S>) -> Result<(), InvariantViolation>,
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_check_needing_no_history_still_runs_on_a_first_sample() {
        let health = Invariant {
            name: "health",
            check: |sample: &InvariantSample<'_, i32>| {
                if *sample.current < 0 {
                    return Err(InvariantViolation::new(InvariantKind::ValueRange, "health"));
                }
                Ok(())
            },
        };
        let first = InvariantSample {
            entity: PersistId::new(1),
            current: &100,
            tick: Tick::new(100),
            previous: None,
            elapsed_ticks: 0,
        };
        assert_eq!((health.check)(&first), Ok(()));
        let invalid = InvariantSample {
            current: &-1,
            ..first
        };
        assert_eq!(
            (health.check)(&invalid),
            Err(InvariantViolation::new(
                InvariantKind::ValueRange,
                health.name
            ))
        );
    }
}
