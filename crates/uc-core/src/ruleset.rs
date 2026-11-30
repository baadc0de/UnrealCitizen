//! The `Ruleset` contract (docs/06 §3).
//! Origin: orrery afc8eef crates/orrery_core/src/ruleset.rs (MIT, Copyright (c) 2026 Bojan Šernek).
//! Changed in UnrealCitizen WP-F1: `step` reads the session's immutable content through
//! `StateView::content` (the ruleset's associated `Content` type).
//!
//! A game implements this once; the same build links into peers, field hosts
//! and `persistd`. Every method here is pure — no I/O, no clocks, no globals
//! (VC-8) — because the whole adjudication story is "re-run it somewhere else
//! and get the same answer".

use uc_protocol::{PersistId, RulesetId, Tick};

use crate::invariants::Invariant;
use crate::quantize::Quantized;
use crate::rng::TickRng;

/// Canonical encoding: `encode` is a pure function of the value, and it is what
/// gets hashed.
///
/// "Canonical" is the whole requirement. Two builds that encode the same state
/// differently produce different state hashes and therefore a false deviation,
/// so field order is fixed and nothing may depend on map iteration order
/// (VC-4).
pub trait CoreCodec: Sized {
    /// Append the canonical encoding to `out`.
    fn encode(&self, out: &mut Vec<u8>);

    /// Decode from canonical bytes.
    ///
    /// # Errors
    ///
    /// Returns [`CodecError`] when the bytes are not a valid encoding.
    fn decode(bytes: &[u8]) -> Result<Self, CodecError>;

    /// The canonical bytes as a fresh vector.
    fn to_canonical(&self) -> Vec<u8> {
        let mut out = Vec::new();
        self.encode(&mut out);
        out
    }
}

/// A canonical decoding failed.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct CodecError(pub &'static str);

impl core::fmt::Display for CodecError {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.write_str(self.0)
    }
}

impl core::error::Error for CodecError {}

/// The only writable state for this entity's sealed tick, and the session's
/// read-only content (the simulation pack the session was created with).
pub struct StateView<'a, S, C = ()> {
    pub entity: PersistId,
    pub own: &'a mut S,
    pub tick: Tick,
    pub content: &'a C,
}
/// This entity's inputs for this tick, in the total order the authority fixed
/// (VC-2).
///
/// Iteration is log order, always. Replay applies records in log sequence;
/// validators check the order is *legal* but never re-sort — a replay that
/// sorted differently from the authority would manufacture deviations.
pub struct OrderedInputs<'a, I> {
    inputs: &'a [I],
}

impl<'a, I> OrderedInputs<'a, I> {
    /// Wrap a slice already in log order.
    #[must_use]
    pub fn new(inputs: &'a [I]) -> Self {
        Self { inputs }
    }

    /// Iterate in log order.
    pub fn iter(&self) -> core::slice::Iter<'_, I> {
        self.inputs.iter()
    }

    /// How many inputs this tick carries.
    #[must_use]
    pub fn len(&self) -> usize {
        self.inputs.len()
    }

    /// Whether the tick has no inputs.
    #[must_use]
    pub fn is_empty(&self) -> bool {
        self.inputs.is_empty()
    }
}

impl<'a, I> IntoIterator for &'a OrderedInputs<'a, I> {
    type Item = &'a I;
    type IntoIter = core::slice::Iter<'a, I>;

    fn into_iter(self) -> Self::IntoIter {
        self.inputs.iter()
    }
}

/// What one step produced.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct StepOutput<E> {
    /// Emission order is part of determinism — a `Vec`, never a set.
    ///
    /// Cross-entity effects travel only as events: an attacker's step emits
    /// `DamageApplied(target)`; the target consumes it as an input at the next
    /// tick. That is what keeps each entity's replay self-contained.
    pub events: Vec<E>,
}

impl<E> Default for StepOutput<E> {
    fn default() -> Self {
        Self { events: Vec::new() }
    }
}

/// The game's deterministic kernel.
pub trait Ruleset: Send + Sync + 'static {
    /// Per-entity verifiable state — the only state `step` may touch.
    /// Discrete fields are integers or fixed-point; continuous fields are
    /// quantized at tick boundaries (VC-7).
    type CoreState: CoreCodec + Clone + Quantized;

    /// One input to a core rule: a player command, or an inbound event from
    /// another entity's previous tick.
    type CoreInput: CoreCodec + Clone;

    /// A deterministic outcome event.
    type CoreEvent: CoreCodec;

    /// The session's immutable content, identified by its digest before play.
    /// Read-only in `step`; never written by the rules.
    type Content: Sync + 'static;

    /// Whether integer overflow is part of this ruleset's canonical state.
    ///
    /// D43 clause (f)(3), as amended 2026-08-31 (#628): overflow-canonicity
    /// is a **required per-ruleset declaration**, not a blanket requirement.
    /// This constant deliberately has **no default** — a ruleset that states
    /// neither `true` nor `false` fails to compile, so a game that does
    /// economically meaningful arithmetic and declares nothing is
    /// unrepresentable rather than merely undocumented.
    ///
    /// `true` obliges the ruleset to carry occurrence as a per-entity
    /// discrete field of [`Ruleset::CoreState`], set during canonical stage
    /// S2 at the point of occurrence and encoded by its [`CoreCodec`], so
    /// that the bit is inside `bytes(e, t)` and therefore inside
    /// `hash(e, t)`. A flag the hash never sees would let two hosts diverge —
    /// one flagged, one not — while `hash(e, t)` still matches, and would
    /// prove nothing precisely when it matters.
    ///
    /// `false` is a positive statement, not an omission: overflow is not part
    /// of this ruleset's canonical state and therefore not part of its
    /// adjudication surface. It does **not** relax clauses (f)(1) and (f)(2) —
    /// canonical arithmetic still must not resolve overflow by panicking, and
    /// still must behave identically across build profiles.
    const OVERFLOW_IS_CANONICAL: bool;

    /// This build's version identity, pinned into every frame, claim and
    /// bundle.
    fn id(&self) -> RulesetId;

    /// Advance the entity by exactly one fixed tick in sealed input order.
    fn step(
        &self,
        view: &mut StateView<'_, Self::CoreState, Self::Content>,
        inputs: &OrderedInputs<'_, Self::CoreInput>,
        rng: &mut TickRng,
    ) -> StepOutput<Self::CoreEvent>;

    /// Stateless checks declared by this ruleset.
    fn invariants(&self) -> &[Invariant<Self::CoreState>] {
        &[]
    }
}

/// The canonical state hash committed to by a state claim.
///
/// blake3 over the canonical encoding of the **quantized** state (VC-7), so a
/// claim commits to exactly what replication and persistence saw.
#[must_use]
pub fn state_hash<S: CoreCodec>(state: &S) -> [u8; 32] {
    *blake3::hash(&state.to_canonical()).as_bytes()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[derive(Debug, Clone, PartialEq, Eq)]
    struct Bag(u32);

    impl CoreCodec for Bag {
        fn encode(&self, out: &mut Vec<u8>) {
            out.extend_from_slice(&self.0.to_le_bytes());
        }
        fn decode(bytes: &[u8]) -> Result<Self, CodecError> {
            let raw: [u8; 4] = bytes.try_into().map_err(|_| CodecError("bad length"))?;
            Ok(Self(u32::from_le_bytes(raw)))
        }
    }

    #[test]
    fn state_hash_is_over_canonical_bytes() {
        assert_eq!(
            state_hash(&Bag(7)),
            *blake3::hash(&7u32.to_le_bytes()).as_bytes()
        );
        assert_eq!(state_hash(&Bag(7)), state_hash(&Bag(7)));
        assert_ne!(state_hash(&Bag(7)), state_hash(&Bag(8)));
    }

    #[test]
    fn ordered_inputs_iterate_in_log_order() {
        // Never sorted: the authority's order is normative (VC-2).
        let inputs = [Bag(3), Bag(1), Bag(2)];
        let ordered = OrderedInputs::new(&inputs);
        assert_eq!(
            ordered.iter().cloned().collect::<Vec<_>>(),
            vec![Bag(3), Bag(1), Bag(2)]
        );
    }
}
