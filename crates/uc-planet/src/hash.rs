//! SplitMix64 finaliser and independent streams keyed by the full seed.

pub(crate) fn mix(z: u64) -> u64 {
    let z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
    let z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
    z ^ (z >> 31)
}

const STREAM_STEP: u64 = 0x9E37_79B9_7F4A_7C15;

pub(crate) fn body_seed(seed: u64, body: u8) -> u64 {
    seed.wrapping_add(STREAM_STEP.wrapping_mul(u64::from(body) << 32))
}

pub(crate) fn stream(seed: u64, body: u8, salt: u32) -> u64 {
    seed_stream(body_seed(seed, body), salt)
}

pub(crate) fn seed_stream(seed: u64, salt: u32) -> u64 {
    mix(seed.wrapping_add(STREAM_STEP.wrapping_mul(u64::from(salt) + 1)))
}
