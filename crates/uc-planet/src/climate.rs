//! Prevailing winds in the rotating body's axes. The rain of the maps and the weather (`sky`) both take them from here.

const Q: i64 = 1 << 16;
pub(crate) const UNIT: i64 = 1 << 30;
/// Width of a stored rain cell in map texels.
pub(crate) const RAIN_TILE: usize = 4;
/// Relative erosion rain units per sixteenth of a millimetre per day.
pub(crate) const UNITS_PER_RAIN_STEP: u32 = 4;

pub(crate) fn latitude(place: [i64; 3]) -> i64 {
    let length = place
        .iter()
        .map(|a| u128::from(a.unsigned_abs()).pow(2))
        .sum::<u128>()
        .isqrt();
    ((i128::from(place[2]) * i128::from(Q)) / length.max(1) as i128) as i64
}

/// Temperature in centidegrees Celsius at a Q16 sine of latitude and a
/// height in millimetres above sea level.
pub fn temperature(sine_latitude: i64, height_mm: i64) -> i16 {
    let z = sine_latitude.clamp(-Q, Q);
    let at_sea = 2800 - (5300 * ((z * z) >> 16) >> 16);
    // The lapse rate is 6.5 degrees Celsius per kilometre.
    let cooling = height_mm.max(0).saturating_mul(650) / 1_000_000;
    (at_sea - cooling).clamp(i16::MIN.into(), i16::MAX.into()) as i16
}

/// Speeds by absolute sine of latitude, in sixteenths. Columns are east at
/// 10 m, east at 8 km, and poleward at 10 m, in cm/s divided by latitude cosine.
const WIND: [[i64; 3]; 17] = [
    [-400, -200, 0],
    [-480, -150, -90],
    [-565, 0, -170],
    [-630, 260, -220],
    [-640, 620, -230],
    [-550, 1160, -190],
    [-390, 1830, -110],
    [-170, 2450, -20],
    [70, 3000, 70],
    [360, 3380, 130],
    [670, 3460, 170],
    [970, 3300, 190],
    [1180, 3030, 180],
    [1110, 2570, 110],
    [620, 2060, 0],
    [-250, 1700, -80],
    [-300, 1500, -80],
];

/// To the east at a place, as long as the place is far from the axis. At +X, negative body spin brings the Sun up from
/// -Y, so east is -Y.
pub(crate) fn east([x, y, _]: [i64; 3]) -> [i64; 3] {
    [y, -x, 0]
}

/// A row between the rows of a table by the absolute sine of latitude (Q30), in sixteenths: a uniform cubic B-spline,
/// smooth and never beyond the rows. Mirrored at the equator, held at the pole.
pub(crate) fn between<const N: usize>(table: &[[i64; N]; 17], z: i64) -> [i64; N] {
    let latitude = z.abs().min(UNIT);
    let row = (latitude >> 26).min(15);
    let f = (latitude - (row << 26)) >> 10;
    let f2 = (f * f) >> 16;
    let f3 = (f2 * f) >> 16;
    let weights = [
        Q - 3 * f + 3 * f2 - f3,
        4 * Q - 6 * f2 + 3 * f3,
        Q + 3 * f + 3 * f2 - 3 * f3,
        f3,
    ];
    let mut sums = [0; N];
    for (offset, weight) in weights.into_iter().enumerate() {
        let belt = (row + offset as i64 - 1).abs().min(16) as usize;
        for (sum, value) in sums.iter_mut().zip(table[belt]) {
            *sum += weight * value;
        }
    }
    sums.map(|sum| sum / (6 * Q))
}

/// Speeds of the prevailing winds at a sine of latitude (Q30), in cm/s divided by latitude cosine: to the east at 10 m
/// and at 8 km, and to the north at 10 m.
pub(crate) fn speeds(z: i64) -> [i64; 3] {
    let [low, high, poleward] = between(&WIND, z);
    let t = (((z + UNIT / 16) << 16) / (UNIT / 8)).clamp(0, Q);
    let side = 2 * ((t * t * (3 * Q - 2 * t)) >> 32) - Q;
    [low, high, (poleward * side) >> 16]
}

/// Prevailing wind vectors at 10 m and 8 km, in cm/s, for a Q30 unit direction.
pub fn winds(place: [i64; 3]) -> [[i64; 3]; 2] {
    let [x, y, z] = place;
    let [low, high, northward] = speeds(z);
    let east = |speed| east(place).map(|c| (c * speed) >> 30);
    let north = [-((x * z) >> 30), -((y * z) >> 30), UNIT - ((z * z) >> 30)];
    let low = east(low);
    [
        std::array::from_fn(|axis| low[axis] + ((north[axis] * northward) >> 30)),
        east(high),
    ]
}

#[cfg(test)]
mod tests {
    //! Checks of the rotating frame and its latitude bands.
    use super::*;

    #[test]
    fn trades_come_from_the_sunrise_side() {
        let sun = [-1, -1, 0];
        let before = [1, 0, 0];
        let after = [0, -1, 0];
        let dot = |a: [i64; 3], b: [i64; 3]| a.into_iter().zip(b).map(|(a, b)| a * b).sum::<i64>();
        assert!(dot(before, sun) < 0 && dot(after, sun) > 0);
        assert!(dot(winds([UNIT, 0, 0])[0], sun) < 0);
    }

    #[test]
    fn middle_latitudes_reverse_the_trades_in_both_hemispheres() {
        let (x, z) = (UNIT * 3 / 5, UNIT * 4 / 5);
        let north = winds([x, 0, z])[0];
        let south = winds([x, 0, -z])[0];
        assert!(north[1] < 0 && south[1] < 0);
        assert!(north[2] > 0 && south[2] < 0);
        assert_eq!(winds([0, 0, UNIT]), [[0; 3]; 2]);
    }

    #[test]
    fn temperature_falls_with_elevation_and_absolute_latitude() {
        assert_eq!(temperature(0, 0), 2800);
        assert_eq!(temperature(0, 1_000_000), 2150);
        assert_eq!(temperature(Q, 0), -2500);
        assert_eq!(temperature(-Q, 0), temperature(Q, 0));
    }
}
