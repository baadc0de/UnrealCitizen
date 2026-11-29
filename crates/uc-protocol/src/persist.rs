//! Canonical persistence scalars (D15).
//! Origin: orrery afc8eef crates/orrery_protocol/src/persist.rs (MIT, Copyright (c) 2026 Bojan Šernek).
use serde::{Deserialize, Serialize};

/// A universe-global simulation tick (D8): u64, 60 Hz, anchored to a
/// coordinator-issued universe epoch. Signed logs, RNG seeds, witness epochs,
/// and journal records all reference absolute ticks.
#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Hash, Serialize, Deserialize)]
pub struct Tick(pub u64);

impl Tick {
    /// A tick from a raw u64.
    #[must_use]
    pub const fn new(tick: u64) -> Self {
        Self(tick)
    }
}

/// A stable, cluster-minted persistent entity id (D11, D15).
#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Hash, Serialize, Deserialize)]
pub struct PersistId(pub u64);

impl PersistId {
    /// A `PersistId` from a raw u64.
    #[must_use]
    pub const fn new(id: u64) -> Self {
        Self(id)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn scalar_newtypes_are_ordered() {
        assert!(Tick::new(1) < Tick::new(2));
        assert!(PersistId::new(1) < PersistId::new(2));
    }

    #[test]
    fn journal_identity_fields_roundtrip() {
        let identity = (PersistId::new(42), Tick::new(123_456));
        let bytes = postcard::to_stdvec(&identity).unwrap();
        assert_eq!(
            postcard::from_bytes::<(PersistId, Tick)>(&bytes).unwrap(),
            identity
        );
    }
}
