//! Verifiable-core identities (D9).
//! Origin: orrery afc8eef crates/orrery_protocol/src/verifiable.rs (MIT, Copyright (c) 2026 Bojan Šernek).
use serde::{Deserialize, Serialize};

/// Ruleset version identity: pinned into handshakes, log frames, state claims
/// and evidence bundles (docs/06 §3).
///
/// `version` is the game-assigned monotonic rules version; `digest` is the
/// 32-byte build digest. Adjudication routes a bundle to the matching build
/// and answers `Unadjudicable` rather than guessing when it has none (D11).
#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Hash, Serialize, Deserialize)]
pub struct RulesetId {
    /// Game-assigned monotonic rules version.
    pub version: u32,
    /// 32-byte build digest.
    pub digest: [u8; 32],
}

/// The per-universe randomness key (VC-3).
///
/// Every `TickRng` is derived from this by a keyed hash over
/// `entity ‖ absolute tick`, so a replay anywhere reproduces the same draws.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub struct UniverseSeed(pub [u8; 32]);
