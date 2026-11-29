//! Nested-grid identity (docs/01-spatial-model.md §13).
//! Origin: orrery afc8eef crates/orrery_protocol/src/grid.rs (MIT, Copyright (c) 2026 Bojan Šernek).
//!
//! Each moving reference frame (ship, planet, station) is its own cell
//! space. A [`GridId`] is carried alongside a cell wherever a cell
//! reference can cross frames — wire messages, journal records, storage keys,
//! log records. The root universe grid is 0.

use serde::{Deserialize, Serialize};

/// Identifies one nested grid (one cell space). The root universe grid is
/// `0`.
#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Hash, Serialize, Deserialize)]
pub struct GridId(pub u32);

impl GridId {
    /// The root universe grid.
    pub const ROOT: Self = Self(0);

    /// A grid id for a nested reference frame.
    pub const fn new(id: u32) -> Self {
        Self(id)
    }
}
