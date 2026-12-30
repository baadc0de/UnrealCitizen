//! Climate from latitude alone, until the body maps carry it: three cells of wind, a wet equator, dry belts, wet middle
//! latitudes, dry poles. Every reader takes the climate of a place, so a map can stand in for the table.
use super::sample::aloft;
use crate::{
    climate,
    sky::fixed::{mul, sqrt},
};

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

/// Mean rain at |sine of latitude| = 0/16 to 16/16, 1/256 mm a day.
const RAIN: [[i64; 1]; 17] = [
    [2000],
    [1850],
    [1400],
    [900],
    [480],
    [220],
    [110],
    [80],
    [110],
    [260],
    [500],
    [740],
    [900],
    [880],
    [620],
    [330],
    [180],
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
    /// The same to the east and to the north at the height of the low clouds, 1,500 m.
    pub cloud: [i64; 2],
}

impl Belt {
    /// `z`: the sine of the latitude at 2^30.
    pub(super) fn at(z: i64) -> Self {
        let [rain] = climate::between(&RAIN, z);
        let [low, high, north] = climate::speeds(z);
        let share = aloft(1_500 << 16);
        Self {
            rain,
            moist: sqrt((rain << 32) / 2048),
            temperature: climate::temperature(z >> 14, 0).into(),
            east: [low, high],
            north,
            // (at 8 km none blows to the north)
            cloud: [low + mul(high - low, share), north - mul(north, share)],
        }
    }

    pub(super) fn climate(&self) -> Climate {
        Climate {
            rain: (self.rain >> 4).min(255) as u8,
            temperature: self.temperature as i16,
            ground_m: 0,
        }
    }
}

#[cfg(test)]
mod tests {
    //! The belts that the pictures and the storms count on.
    use super::*;
    use crate::climate::UNIT;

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
