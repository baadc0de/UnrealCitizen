//! Whole-number arithmetic of the weather: shares at 2^16, unit vectors at 2^30, a turn as a wrapping `u32`.

pub(super) const ONE: i64 = 1 << 16;
pub(super) const UNIT: i64 = 1 << 30;
pub(super) const TURN: i64 = 1 << 32;

pub(super) type Vec3 = [i64; 3];

/// Sine at 2^30: the series to the ninth power on a quarter turn, its last factor set so that a quarter is exactly 1.
pub(super) fn sin(turn: u32) -> i64 {
    const C: [i64; 5] = [1_686_629_713, -693_598_668, 85_569_306, -5_026_995, 168_468];
    let t = i64::from(turn as i32);
    let x = if t > UNIT {
        2 * UNIT - t
    } else if t < -UNIT {
        -2 * UNIT - t
    } else {
        t
    };
    let s = (x * x) >> 30;
    let y = C.iter().rev().fold(0, |y, c| c + ((y * s) >> 30));
    (y * x) >> 30
}

pub(super) fn cos(turn: u32) -> i64 {
    sin(turn.wrapping_add(1 << 30))
}

pub(super) fn sqrt(x: i64) -> i64 {
    x.max(0).isqrt()
}

pub(super) const fn mul(x: i64, share: i64) -> i64 {
    (x * share) >> 16
}

/// A smooth step from 0 at `lo` to 2^16 at `hi`.
pub(super) fn smooth(x: i64, lo: i64, hi: i64) -> i64 {
    let t = (((x - lo) << 16) / (hi - lo)).clamp(0, ONE);
    (t * t * (3 * ONE - 2 * t)) >> 32
}

/// The share under either of two independent decks.
pub(super) fn either(p: i64, q: i64) -> i64 {
    p + q - mul(p, q)
}

pub(super) fn add(p: Vec3, q: Vec3) -> Vec3 {
    std::array::from_fn(|x| p[x] + q[x])
}

pub(super) fn sub(p: Vec3, q: Vec3) -> Vec3 {
    std::array::from_fn(|x| p[x] - q[x])
}

pub(super) fn dot(p: Vec3, q: Vec3) -> i64 {
    p[0] * q[0] + p[1] * q[1] + p[2] * q[2]
}

/// The cross product of two vectors of which one is at 2^30.
pub(super) fn cross(p: Vec3, q: Vec3) -> Vec3 {
    [
        (p[1] * q[2] - p[2] * q[1]) >> 30,
        (p[2] * q[0] - p[0] * q[2]) >> 30,
        (p[0] * q[1] - p[1] * q[0]) >> 30,
    ]
}

/// `p * a + q * b`, with the vectors or the factors at 2^30.
pub(super) fn blend(p: Vec3, a: i64, q: Vec3, b: i64) -> Vec3 {
    std::array::from_fn(|x| (p[x] * a + q[x] * b) >> 30)
}

/// East and poleward at a place that is not a pole; both unit vectors at 2^30. A body turns by a falling angle about +z
/// (`uc-rules`, `spin`), so at +x the sun rises at -y, and that is east.
pub(super) fn axes(place: Vec3) -> [Vec3; 2] {
    let [x, y, z] = place;
    let level = sqrt(x * x + y * y).max(1);
    let east = [(y << 30) / level, -(x << 30) / level, 0];
    let north = cross(east, place);
    [east, if z < 0 { north.map(|c| -c) } else { north }]
}

/// The base-2 logarithm at 2^16, right to 0.01.
const fn log2(x: i64) -> i64 {
    let whole = x.ilog2() as i64;
    let f = ((x << 16) >> whole) - ONE;
    (whole << 16) + f + mul(mul(f, ONE - f), 22_600)
}

/// About eleven doublings lie between 50 m and 100 km.
const SIGHT_DOUBLINGS: i64 = log2(100_000 * 64) - log2(50 * 64);

/// Metres of sight as the code of a node, at 2^16.
pub(super) fn sight_code(metres: i64) -> i64 {
    let above = log2(metres.clamp(50, 100_000) * 64) - log2(50 * 64);
    (above * (255 << 16) / SIGHT_DOUBLINGS).clamp(0, 255 << 16)
}

/// The inverse of `sight_code`.
pub(super) fn sight_m(code: i64) -> i64 {
    let above = code * SIGHT_DOUBLINGS / (255 << 16);
    let f = above & (ONE - 1);
    let mantissa = ONE + f - mul(mul(f, ONE - f), 22_600);
    ((50 * mantissa) << (above >> 16)) >> 16
}

#[cfg(test)]
mod tests {
    //! The approximations against `libm`.
    use super::*;

    #[test]
    fn sine() {
        for step in 0..10_007u32 {
            let turn = step.wrapping_mul(429_197);
            let exact = libm::sin(f64::from(turn) / TURN as f64 * std::f64::consts::TAU);
            assert!(
                (sin(turn) as f64 / UNIT as f64 - exact).abs() < 5e-6,
                "{turn}"
            );
        }
        assert_eq!([0, 1 << 30, 3 << 30].map(sin), [0, UNIT, -UNIT]);
    }

    #[test]
    fn sight() {
        for metres in [50, 51, 99, 1000, 4000, 33_333, 100_000] {
            let back = sight_m(sight_code(metres));
            assert!(
                (back - metres).abs() * 50 <= metres.max(50),
                "{metres} {back}"
            );
        }
        assert_eq!([50, 100_000].map(sight_code), [0, 255 << 16]);
    }
}
