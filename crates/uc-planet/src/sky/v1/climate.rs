//! Climate from latitude alone, until the body maps carry it: three cells of wind, a wet equator, dry belts, wet middle
//! latitudes, dry poles. Every reader takes the climate of a place, so a map can stand in for the table.
use crate::sky::fixed::{ONE, UNIT, Vec3, mul, smooth, sqrt};

/// The fixed part of a node's weather.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Climate {
    /// Mean precipitation, steps of 1/16 mm a day.
    pub rain: u8,
    /// Mean temperature at sea level, 0.01 degrees Celsius.
    pub temperature: i16,
    /// Mean ground height, metres. The wind's heights count from it.
    pub ground_m: i16,
}

/// Rows at |sine of latitude| = 0/16 to 16/16: rain in 1/256 mm a day; the wind to the east at 10 m and at 8 km and
/// the poleward wind at 10 m, in cm/s, all divided by the cosine of the latitude, so that no pole is special.
const TABLE: [[i64; 4]; 17] = [
    [2000, -400, -200, 0],
    [1850, -480, -150, -1500],
    [1400, -565, 0, -1300],
    [900, -630, 260, -1050],
    [480, -640, 620, -780],
    [220, -550, 1160, -520],
    [110, -390, 1830, -270],
    [80, -170, 2450, -40],
    [110, 70, 3000, 130],
    [260, 360, 3380, 230],
    [500, 670, 3460, 280],
    [740, 970, 3300, 300],
    [900, 1180, 3030, 280],
    [880, 1110, 2570, 180],
    [620, 620, 2060, 0],
    [330, -250, 1700, -150],
    [180, -300, 1500, -150],
];

/// The climate at a place and the prevailing wind over it.
pub(super) struct Belt {
    /// Mean rain, 1/256 mm a day.
    pub rain: i64,
    /// The square root of the mean rain, 2^16 at 8 mm a day.
    pub moist: i64,
    /// 0.01 degrees Celsius.
    pub temperature: i64,
    /// Wind to the east over the cosine of the latitude, cm/s: at 10 m and at 8 km.
    pub east: [i64; 2],
    /// Wind to the north over the cosine of the latitude at 10 m, cm/s.
    pub north: i64,
}

impl Belt {
    /// `z`: the sine of the latitude at 2^30. A uniform cubic B-spline over the rows: smooth, and never beyond them.
    pub(super) fn at(z: i64) -> Self {
        let x = z.abs().min(UNIT);
        let row = (x >> 26).min(15);
        let f = (x - (row << 26)) >> 10;
        let (f2, f3) = (mul(f, f), mul(mul(f, f), f));
        let weights = [
            ONE - 3 * f + 3 * f2 - f3,
            4 * ONE - 6 * f2 + 3 * f3,
            ONE + 3 * f + 3 * f2 - 3 * f3,
            f3,
        ];
        let mut sums = [0; 4];
        for (k, w) in weights.into_iter().enumerate() {
            // Mirrored at the equator, held at the pole.
            let r = (row + k as i64 - 1).abs().min(16) as usize;
            for (sum, value) in sums.iter_mut().zip(TABLE[r]) {
                *sum += w * value;
            }
        }
        let [rain, low, high, poleward] = sums.map(|s| s / (6 * ONE));
        // Poleward changes its side at the equator, over 4 degrees, where the table is small.
        let side = 2 * smooth(z, -UNIT >> 4, UNIT >> 4) - ONE;
        Self {
            rain,
            moist: sqrt((rain << 32) / 2048),
            temperature: 2800 - ((((z >> 14) * (z >> 14)) >> 16) * 5300 >> 16),
            east: [low, high],
            north: mul(poleward, side),
        }
    }

    pub(super) fn climate(&self) -> Climate {
        Climate {
            rain: (self.rain >> 4).min(255) as u8,
            temperature: self.temperature as i16,
            ground_m: 0,
        }
    }

    /// The prevailing wind at 10 m and at 8 km at a place `u` (2^30), body axes, cm/s.
    pub(super) fn winds(&self, u: Vec3) -> [Vec3; 2] {
        let [x, y, z] = u;
        let east = |speed: i64| [(-y * speed) >> 30, (x * speed) >> 30, 0];
        let mut low = east(self.east[0]);
        let north = [-((x * z) >> 30), -((y * z) >> 30), UNIT - ((z * z) >> 30)];
        for axis in 0..3 {
            low[axis] += (north[axis] * self.north) >> 30;
        }
        [low, east(self.east[1])]
    }
}

#[cfg(test)]
mod tests {
    //! The belts that the pictures and the storms count on.
    use super::*;

    #[test]
    fn belts() {
        let at = |degrees: f64| Belt::at((libm::sin(degrees.to_radians()) * UNIT as f64) as i64);
        assert!(at(0.0).rain > 6 * at(25.0).rain && at(50.0).rain > 5 * at(25.0).rain);
        for side in [-1.0, 1.0] {
            // From the sunrise side in the tropics, from the west in the middle latitudes.
            assert!(at(side * 12.0).east[0] < -400 && at(side * 48.0).east[0] > 700);
        }
        assert!(at(12.0).north < 0 && at(-12.0).north > 0);
        assert_eq!(at(0.0).north, 0);
        assert!(at(0.0).climate().temperature > 2700 && at(80.0).climate().temperature < -2000);
    }
}
