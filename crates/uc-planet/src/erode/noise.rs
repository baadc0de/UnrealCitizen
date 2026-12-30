//! Repeatable chance and smooth noise over the plane, in binary64.
use crate::hash::mix;

fn scatter(x: u64) -> u64 {
    mix(x.wrapping_add(0x9E37_79B9_7F4A_7C15))
}

/// The number that everything about a square is drawn from.
pub(super) fn seed_of(name: &str, seed: u64) -> u64 {
    let name = name.bytes().fold(0, |sum, b| sum * 131 + u64::from(b));
    scatter(seed ^ 0xC_1A55 ^ name)
}

/// A number in 0..1 for a pair of whole numbers.
pub(super) fn chance(seed: u64, x: i64, y: i64) -> f64 {
    let first = scatter(seed ^ (x as u64).wrapping_mul(0x8CB9_2BA7_2F3D_8DD7));
    let both = scatter(first ^ (y as u64).wrapping_mul(0xD6E8_FEB8_6659_FD93));
    (both >> 11) as f64 / (1u64 << 53) as f64
}

/// Noise in -1..=1: a number for each corner of the unit grid, joined without a crease.
pub(super) fn noise(seed: u64, x: f64, y: f64) -> f64 {
    let (left, low) = (libm::floor(x), libm::floor(y));
    let (i, j) = (left as i64, low as i64);
    let ease = |t: f64| t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
    let (u, v) = (ease(x - left), ease(y - low));
    let (a, b) = (chance(seed, i, j), chance(seed, i + 1, j));
    let (c, d) = (chance(seed, i, j + 1), chance(seed, i + 1, j + 1));
    2.0 * (a + (b - a) * u + (c - a + (a - b - c + d) * u) * v) - 1.0
}

/// Noise in -1..=1 with finer noise on it, each octave half as strong as the one before.
pub(super) fn octaves(seed: u64, x: f64, y: f64, count: u32) -> f64 {
    let (mut sum, mut strengths, mut strength, mut scale) = (0.0, 0.0, 1.0, 1.0);
    for o in 0..count {
        // Not quite 2, and shifted: the corners of two octaves do not fall together.
        let shift = f64::from(o);
        let (px, py) = (x * scale + 31.7 * shift, y * scale - 17.3 * shift);
        sum += strength * noise(seed.wrapping_add(u64::from(o) * 977), px, py);
        strengths += strength;
        strength *= 0.5;
        scale *= 2.03;
    }
    sum / strengths
}

/// `f64::min` may return either zero for 0.0 and -0.0; these three are comparisons only.
pub(super) fn least(a: f64, b: f64) -> f64 {
    if b < a { b } else { a }
}

pub(super) fn greatest(a: f64, b: f64) -> f64 {
    if b > a { b } else { a }
}

pub(super) fn limit(x: f64, low: f64, high: f64) -> f64 {
    greatest(low, least(x, high))
}
