//! The fixed-tick executor (VC-1).
//! Origin: orrery afc8eef crates/orrery_core/src/executor.rs (MIT, Copyright (c) 2026 Bojan Šernek).
//! Changed in UnrealCitizen WP-F1: entities can be removed (the registry's destroy), state can be
//! read and written between steps by the world-level command stage, and `step_entity` passes the
//! session's content to the ruleset.
//!
//! Core state advances only here, and only in whole 60 Hz ticks. There is no
//! `dt` parameter anywhere in this module, because a variable one is the single
//! easiest way to make two builds disagree — and the authority's live execution
//! is what *produces* the log a witness will replay, so the two paths have to
//! be the same code driving the same `step`.
//!
//! What the executor guarantees on every tick, so a `Ruleset` cannot forget:
//!
//! - the RNG is derived from `(universe_seed, entity, absolute tick)` (VC-3);
//! - own state is quantized *after* the step and before anything hashes it
//!   (VC-7).

use crate::quantize::Quantized;
use crate::rng::tick_rng;
use crate::ruleset::{OrderedInputs, Ruleset, StateView, StepOutput};
use std::collections::BTreeMap;
use uc_protocol::{PersistId, Tick, UniverseSeed};

/// The fixed simulation rate (VC-1, D8).
pub const TICK_HZ: u32 = 60;

/// One tick's duration in nanoseconds. A constant, never a measurement.
pub const TICK_NANOS: u64 = 1_000_000_000 / TICK_HZ as u64;

#[cfg(test)]
mod tests;

/// Drives a ruleset in persistent ID order. N1a rules need only own-state access.
pub struct Executor<R: Ruleset> {
    ruleset: R,
    seed: UniverseSeed,
    states: BTreeMap<PersistId, R::CoreState>,
}
impl<R: Ruleset> Executor<R> {
    pub fn new(ruleset: R, seed: UniverseSeed) -> Self {
        Self {
            ruleset,
            seed,
            states: BTreeMap::new(),
        }
    }
    pub fn insert(&mut self, entity: PersistId, mut state: R::CoreState) {
        state.quantize();
        self.states.insert(entity, state);
    }
    pub fn states(&self) -> &BTreeMap<PersistId, R::CoreState> {
        &self.states
    }
    /// Remove an entity; its state is returned.
    pub fn remove(&mut self, entity: PersistId) -> Option<R::CoreState> {
        self.states.remove(&entity)
    }
    /// Change an entity between steps. The state is quantized again afterwards.
    pub fn update<T>(
        &mut self,
        entity: PersistId,
        f: impl FnOnce(&mut R::CoreState) -> T,
    ) -> Option<T> {
        let own = self.states.get_mut(&entity)?;
        let result = f(own);
        own.quantize();
        Some(result)
    }
    pub fn ruleset(&self) -> &R {
        &self.ruleset
    }
    pub fn seed(&self) -> UniverseSeed {
        self.seed
    }
    pub fn step_entity(
        &mut self,
        entity: PersistId,
        tick: Tick,
        inputs: &[R::CoreInput],
        content: &R::Content,
    ) -> Option<StepOutput<R::CoreEvent>> {
        let own = self.states.get_mut(&entity)?;
        let mut rng = tick_rng(self.seed, entity, tick);
        let output = self.ruleset.step(
            &mut StateView {
                entity,
                own,
                tick,
                content,
            },
            &OrderedInputs::new(inputs),
            &mut rng,
        );
        own.quantize();
        Some(output)
    }
}
