//! Integer interpolation and coordinate noise, independent of the surface.

pub const ONE: i64 = 1_000_000;

pub fn round(numerator: i64, denominator: i64) -> i64 {
    let adjust = numerator.signum() * (denominator / 2);
    (numerator + adjust) / denominator
}

pub fn mul(a: i64, b: i64) -> i64 {
    round(a * b, ONE)
}

pub fn lerp(a: i64, b: i64, t: i64) -> i64 {
    a + mul(b - a, t)
}

pub fn smooth(t: i64) -> i64 {
    let t = t.clamp(0, ONE);
    round(t * t * (3 * ONE - 2 * t), ONE * ONE)
}

pub fn ramp(lo: i64, hi: i64, value: i64) -> i64 {
    let span = (hi - lo).abs();
    let distance = (value - lo) * (hi - lo).signum();
    smooth(round(distance.clamp(0, span) * ONE, span))
}

pub fn hash(seed: u64, level: u32, ix: i32, iy: i32, salt: u32) -> u32 {
    let mixed = (seed as u32)
        ^ ((seed >> 32) as u32).rotate_left(13)
        ^ level.wrapping_mul(0x9e37_79b9)
        ^ (ix as u32).wrapping_mul(0x85eb_ca6b)
        ^ (iy as u32).wrapping_mul(0xc2b2_ae35)
        ^ salt.wrapping_mul(0x27d4_eb2d);
    let mixed = (mixed ^ (mixed >> 16)).wrapping_mul(0x7feb_352d);
    let mixed = (mixed ^ (mixed >> 15)).wrapping_mul(0x846c_a68b);
    mixed ^ (mixed >> 16)
}

pub fn draw(bits: u32, upper: i64) -> i64 {
    ((u128::from(bits) * upper as u128) >> 32) as i64
}

pub const NOISE_SIZES: [i32; 3] = [200_000, 20_000, 2_000];

pub fn noise(seed: u64, level: u32, [x, y]: [i32; 2], edge_mm: i32, salt: u32) -> i64 {
    let (ix, iy) = (x.div_euclid(edge_mm), y.div_euclid(edge_mm));
    let ease = |p: i32| smooth(i64::from(p.rem_euclid(edge_mm)) * ONE / i64::from(edge_mm));
    let at = |ix, iy| draw(hash(seed, level, ix, iy, salt), ONE + 1);
    let (sx, sy) = (ease(x), ease(y));
    lerp(
        lerp(at(ix, iy), at(ix + 1, iy), sx),
        lerp(at(ix, iy + 1), at(ix + 1, iy + 1), sx),
        sy,
    )
}

pub fn bands(seed: u64, point: [i32; 2], salt: u32, amplitudes: [i64; 3]) -> i64 {
    NOISE_SIZES
        .into_iter()
        .zip(amplitudes)
        .enumerate()
        .map(|(level, (size, amplitude))| {
            mul(
                2 * noise(seed, level as u32, point, size, salt) - ONE,
                amplitude,
            )
        })
        .sum()
}
