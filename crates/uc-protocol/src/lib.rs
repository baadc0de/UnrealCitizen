//! Stable identities shared by the deterministic kernel and the host.
#![forbid(unsafe_code)]
mod grid;
mod persist;
mod verifiable;
pub use grid::GridId;
pub use persist::{PersistId, Tick};
pub use verifiable::{RulesetId, UniverseSeed};
