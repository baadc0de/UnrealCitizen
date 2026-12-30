//! Shared real-library fixture for the night and the cost measurement.
use std::{path::PathBuf, sync::Arc};
use uc_planet::{Body, Pieces};

pub const SEED: u64 = 0x7C3A_91E5_0000_0001;
pub const BODY: Body = Body {
    id: 3,
    radius_m: 1_000_000,
    sea_mm: 0,
    relief_q16: 65_536,
};

pub fn pieces() -> Arc<Pieces> {
    let folder = std::env::var_os("UC_PLANET_PIECES").map_or_else(
        || PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../out/planet/pieces"),
        PathBuf::from,
    );
    Arc::new(Pieces::open(&folder).expect("open the canonical planet piece library"))
}

pub fn mix(z: u64) -> u64 {
    let z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
    let z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
    z ^ (z >> 31)
}

pub fn indexes(z: u64, side: u32) -> (u32, u32) {
    (z as u32 % side, (z >> 32) as u32 % side)
}
