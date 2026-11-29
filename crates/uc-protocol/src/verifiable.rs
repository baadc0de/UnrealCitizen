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

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn frame_and_claim_ruleset_ids_roundtrip() {
        for ruleset in [
            RulesetId {
                version: 3,
                digest: [9; 32],
            },
            RulesetId {
                version: 1,
                digest: [0; 32],
            },
        ] {
            let bytes = postcard::to_stdvec(&ruleset).unwrap();
            assert_eq!(postcard::from_bytes::<RulesetId>(&bytes).unwrap(), ruleset);
            assert!(postcard::from_bytes::<RulesetId>(&bytes[..bytes.len() - 1]).is_err());
        }
    }

    #[test]
    fn universe_seed_retains_all_32_bytes() {
        for raw in [0x11, 0x12, 0x5a, 0x77] {
            let seed = UniverseSeed([raw; 32]);
            let bytes = postcard::to_stdvec(&seed).unwrap();
            assert_eq!(bytes, seed.0);
            assert_eq!(postcard::from_bytes::<UniverseSeed>(&bytes).unwrap(), seed);
        }
    }
}
