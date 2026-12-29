//! SplitMix64 finaliser and independent streams keyed by the full seed.

pub(crate) fn mix(z: u64) -> u64 {
    let z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
    let z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
    z ^ (z >> 31)
}

pub(crate) fn stream(seed: u64, body: u8, salt: u32) -> u64 {
    let key = (u64::from(body) << 32) | u64::from(salt);
    mix(seed.wrapping_add(0x9E37_79B9_7F4A_7C15u64.wrapping_mul(key + 1)))
}
