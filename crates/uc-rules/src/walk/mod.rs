//! WP-F8 PR 2: the walker's capsule motor (§4), its frames (§5) and its share of the tick (§4.1).
//! - `input`: input to desired velocity and the facing rows (F8-3, F8-4, F8-5, F8-6, F8-12).
pub mod geom;
pub mod input;
pub mod motor;
pub mod query;
pub mod scene;
pub mod start;
pub mod solve;
pub mod sweep;
pub mod tread;

/// A walker's position bound (§3.4, §9.2): ±2²² mm of its frame's origin.
pub const POSITION_MAX_MM: i64 = 1 << 22;
