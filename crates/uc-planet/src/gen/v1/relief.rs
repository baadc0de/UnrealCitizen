//! Dry relief in the body frame, masked by the coarse sediment and geology fields.

use super::{Ground, Q, Spot, rivers::Beds};
use crate::{climate, noise::smooth16, paint::RockKind};

const TURN: i64 = 1 << 30;
const WAVELENGTH_M: i64 = 128;
pub(super) const MAX_DRY_RELIEF_MM: i64 = 18_000;

#[derive(Default)]
pub(super) struct DryRelief {
    pub height_mm: i64,
    pub dune: u8,
    pub riser: u8,
    pub bench: u8,
    pub granite: u8,
}

#[derive(Clone, Copy, Default)]
struct WindLine {
    meridian: i64,
    east: i64,
    cosine: i64,
}

pub(super) struct WindPhase {
    lines: [WindLine; 129],
    pub radius_units: i64,
    turns: i64,
}

impl WindPhase {
    pub fn new(radius_m: u32) -> Self {
        let mut meridian = 0;
        let mut previous = 0;
        let lines = std::array::from_fn(|i| {
            let z = (i as i64 - 64) * (climate::UNIT / 64);
            let cosine = ((climate::UNIT * climate::UNIT - z * z) as u64).isqrt() as i64;
            let [_, east, north] = climate::winds([cosine, 0, z])[0];
            let east = -east;
            let rate = if cosine > climate::UNIT / 2 && east.abs() >= 24 {
                let ratio = (north * climate::UNIT / cosine) * Q / east;
                let cos2 = (cosine * cosine) >> 46;
                // Integrate the north/east wind ratio with respect to the sine
                // of latitude. A longitude turn spans twice pi radians.
                (ratio * (6519 << 6) / cos2).clamp(-(40_000 << 6), 40_000 << 6)
            } else {
                0
            };
            meridian += (rate + previous) / 2;
            previous = rate;
            WindLine {
                meridian,
                east,
                cosine: cosine >> 14,
            }
        });
        Self {
            lines,
            radius_units: i64::from(radius_m) * 1024,
            turns: i64::from(radius_m) * 6283 / (1000 * WAVELENGTH_M),
        }
    }

    fn sample(&self, latitude: i64) -> WindLine {
        const STEP_SHIFT: u32 = 24;
        let index = (latitude + climate::UNIT).clamp(0, 2 * climate::UNIT - 1);
        let a = self.lines[(index >> STEP_SHIFT) as usize];
        let b = self.lines[(index >> STEP_SHIFT) as usize + 1];
        let t = index & ((1 << STEP_SHIFT) - 1);
        let mix = |x, y| x + ((y - x) * t >> STEP_SHIFT);
        WindLine {
            meridian: mix(a.meridian, b.meridian),
            east: mix(a.east, b.east),
            cosine: mix(a.cosine, b.cosine),
        }
    }
}

/// Angular turns in Q30 in the body-frame east direction. Metre-scale detail
/// needs more angular precision than the climate's Q16 temperature bands.
fn longitude([x, y, _]: [i64; 3]) -> i64 {
    let (a, b) = (x.abs(), y.abs());
    let t = (a.min(b) << 30) / a.max(b).max(1);
    // Rational argument reduction to the first octant. The octants agree
    // at their endpoints and the integer number of crests wraps at one turn.
    let mut angle = (t * (TURN / 8 + ((729_000 << 6) * (TURN - t) >> 30))) >> 30;
    if b > a {
        angle = TURN / 4 - angle;
    }
    if x < 0 {
        angle = TURN / 2 - angle;
    }
    if y > 0 { -angle } else { angle }
}

/// A nearly linear face with rounded toes and crests.
fn rounded_ramp(x: i64) -> i64 {
    const EDGE: i64 = Q / 8;
    let v = if x < EDGE {
        x * x / (2 * EDGE)
    } else if x > Q - EDGE {
        Q - EDGE - (Q - x) * (Q - x) / (2 * EDGE)
    } else {
        x - EDGE / 2
    };
    (v * Q) / (Q - EDGE)
}

fn dune_profile(phase: i64) -> i64 {
    const CREST: i64 = Q * 2 / 3;
    let x = phase & (Q - 1);
    if x < CREST {
        rounded_ramp(x * Q / CREST)
    } else {
        rounded_ramp((Q - x) * Q / (Q - CREST))
    }
}

fn strength(x: i64, lo: i64, hi: i64) -> i64 {
    smooth16(x, lo, hi)
}

impl Ground {
    pub(super) fn init_sand(&mut self) {
        self.sand = self
            .land
            .chunks_exact(3)
            .zip(&self.rain)
            .map(|(cell, &rain)| {
                let wet = strength(i64::from(rain), 15, 41);
                let mobile = strength(i64::from(cell[1]), 65, 175);
                let inland = i64::from(cell[2].min(45));
                (((Q - wet) * mobile >> 16) * inland * 255 / (45 * Q)) as u8
            })
            .collect();
    }

    fn relief_controls(&self, at: &Spot, dune: bool, stone: bool) -> [i64; 3] {
        let coord = |line: i64, within: i64| {
            let t = ((line * Q + within) >> 2) - Q / 2;
            (t >> 16, (t & (Q - 1)) >> 8)
        };
        let (i, x) = coord(at.ti, at.x);
        let (j, y) = coord(at.tj, at.y);
        let side = self.texels / crate::climate::RAIN_TILE;
        let n = side as i64 - 1;
        let decode = |index: usize| {
            let sand = if dune {
                i64::from(self.sand[index]) << 8
            } else {
                0
            };
            let rock = self.land[3 * index];
            [
                sand,
                Q * i64::from(stone && rock == RockKind::Limestone as u8),
                Q * i64::from(stone && rock == RockKind::Granite as u8),
            ]
        };
        let [a, b, c, d] = if (0..n).contains(&i) && (0..n).contains(&j) {
            let first = (at.f * side + j as usize) * side + i as usize;
            [first, first + 1, first + side, first + side + 1].map(decode)
        } else {
            let read = |x: i64, y: i64| {
                if !(0..=n).contains(&x) && !(0..=n).contains(&y) {
                    let (i, j) = (x.clamp(0, n), y.clamp(0, n));
                    let [a, b, c] =
                        [(x, j), (i, y), (i, j)].map(|(i, j)| decode(self.land_index(at.f, i, j)));
                    std::array::from_fn(|axis| (a[axis] + b[axis] + c[axis]) / 3)
                } else {
                    decode(self.land_index(at.f, x, y))
                }
            };
            [
                read(i, j),
                read(i + 1, j),
                read(i, j + 1),
                read(i + 1, j + 1),
            ]
        };
        let w = [(256 - x) * (256 - y), x * (256 - y), (256 - x) * y, x * y];
        std::array::from_fn(|axis| {
            (a[axis] * w[0] + b[axis] * w[1] + c[axis] * w[2] + d[axis] * w[3]) >> 16
        })
    }

    pub(super) fn dry_relief(
        &self,
        at: &Spot,
        place: [i64; 3],
        beds: &Beds,
        height: i64,
        grade: i64,
        regional: [i64; 2],
    ) -> DryRelief {
        if self.land.is_empty() || height < 9_000 {
            return DryRelief::default();
        }
        let [far, mid] = regional;
        let extends = strength((mid + far / 2) >> 6, 3_000, 24_000);
        let dune_gate = ((Q - strength(grade, 75, 215)) * strength(height, 18_000, 45_000) >> 16)
            * extends
            >> 16;
        let rock_gate = strength(grade, 225, 600) * strength(height, 9_000, 55_000) >> 16;
        if dune_gate == 0 && rock_gate == 0 {
            return DryRelief::default();
        }
        let [sand, limestone, granite] = self.relief_controls(at, dune_gate > 0, rock_gate > 0);
        if sand == 0 && limestone == 0 && granite == 0 {
            return DryRelief::default();
        }
        let banks = beds.share(36_000);
        let sandy = (sand * dune_gate >> 16) * banks >> 16;
        let stone = rock_gate * banks >> 16;
        let mut relief = DryRelief::default();

        if sandy > 0 {
            let lat = place[2] * climate::UNIT / self.wind_phase.radius_units;
            let wind = self.wind_phase.sample(lat);
            let warm = i64::from(climate::temperature(lat >> 14, height));
            let dry = (sandy * strength(warm, 600, 1_550) >> 16)
                * strength(wind.east.abs(), 26, 160)
                >> 16;
            if dry > 0 {
                let patch = self.wobble.sample_at::<18>(place) >> 6;
                let turns = self.wind_phase.turns;
                let arc = longitude(place) + wind.meridian;
                let downwind = if wind.east < 0 { -1 } else { 1 };
                let phase = (arc * turns >> 14) * downwind;
                let crest = dune_profile(phase + patch);
                let fork_phase = ((arc + (lat >> 5)) * (turns + turns / 5) >> 14) * downwind;
                let fork = dune_profile(fork_phase + (patch >> 1) + Q / 3);
                let join = strength((far >> 7) + patch, -20_000, 24_000);
                let wave = crest + ((fork - crest) * join >> 16);
                // Leave room for both the ground grade and phase bending in
                // the lee face's dry-sand repose budget.
                let cap = WAVELENGTH_M * wind.cosine * (550 - grade).max(0) / (5 * Q);
                let amplitude = cap * dry >> 16;
                relief.height_mm += amplitude * wave >> 16;
                relief.dune = (amplitude * 255 / 5_000).min(255) as u8;
            }
        }

        let shelf = (limestone * stone >> 16) * strength(mid >> 6, -12_000, 24_000) >> 16;
        let shoulders = (granite * stone >> 16) * strength(far >> 6, -23_000, 26_000) >> 16;
        if shelf > 0 || shoulders > 0 {
            let weathering = self.wobble.sample_at::<18>(place) >> 6;
            if shelf > 0 {
                // Uneven beds dip, and fade where incision has opened a gully.
                let level = height + (far * 21_000 >> 22) + (weathering * 5_000 >> 16);
                let mut bed = level.rem_euclid(68_000);
                let mut step = 8_000;
                for layer in [9_000, 5_000, 11_000, 7_000, 12_000, 6_000, 10_000, 8_000] {
                    if bed < layer {
                        step = layer;
                        break;
                    }
                    bed -= layer;
                }
                let tread = bed * Q / step;
                let rise = strength(tread, Q * 3 / 10, Q * 7 / 10);
                let offset = (rise * step >> 16) - bed;
                let broken = strength(weathering, -42_000, 5_000);
                let gully = strength(height - beds.base, -47_000, 8_000);
                let shelf = (shelf * broken >> 16) * gully >> 16;
                relief.height_mm += offset * shelf >> 16;
                let face = strength(tread, Q * 3 / 10, Q * 5 / 12)
                    * (Q - strength(tread, Q * 7 / 12, Q * 7 / 10))
                    >> 16;
                relief.riser = (face * shelf >> 24).min(255) as u8;
                let foot =
                    strength(tread, Q / 9, Q / 4) * (Q - strength(tread, Q / 3, Q / 2)) >> 16;
                relief.bench = (foot * shelf >> 24).min(255) as u8;
            }
            if shoulders > 0 {
                let lobe = strength(weathering, -31_000, 29_000);
                relief.height_mm += (lobe - Q / 2) * shoulders * 11_000 >> 32;
                relief.granite = (lobe * shoulders >> 24).min(255) as u8;
            }
        }

        relief.height_mm = relief
            .height_mm
            .clamp(-MAX_DRY_RELIEF_MM, MAX_DRY_RELIEF_MM);
        relief
    }
}

#[cfg(test)]
mod tests {
    //! Shape constraints on an active dune's local cross-section.
    use super::{Q, dune_profile, longitude};

    #[test]
    fn longitude_resolves_each_metre_in_a_dune_field() {
        let angles = (0..24)
            .map(|i| longitude([1_024_000_000, i * 1024, 0]))
            .collect::<Vec<_>>();
        assert!(angles.windows(2).all(|a| a[0] > a[1]));
    }

    #[test]
    fn lee_face_is_steeper_and_within_the_nominal_repose_budget() {
        let heights: Vec<_> = (0..=96).map(|i| dune_profile(i * Q / 96)).collect();
        let (windward, lee) = heights.windows(2).fold((0, 0), |(up, down), h| {
            (up.max(h[1] - h[0]), down.max(h[0] - h[1]))
        });
        assert_eq!(heights[0], heights[96]);
        assert!(lee > windward);
        // The largest permitted amplitude is 110 mm per metre of wavelength.
        assert!(lee * 96 * 110 < 625 * Q);
    }
}
