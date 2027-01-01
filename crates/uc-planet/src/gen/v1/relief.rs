//! Wind and bedrock relief masked by the sediment and geology fields.

use super::{Ground, Q, Spot, Texel, rivers::Beds};
use crate::{climate, hash::mix, noise::smooth16, paint::RockKind};

const TURN: i64 = 1 << 30;
const WAVELENGTH_M: i64 = 128;
pub(super) const MAX_DRY_RELIEF_MM: i64 = 18_000;
pub(super) const MAX_STACK_MM: i64 = 54_000;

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

fn dune_profile(phase: i64, run: i64) -> i64 {
    let crest = Q - run.clamp(Q / 3, Q / 2);
    let x = phase & (Q - 1);
    if x < crest {
        rounded_ramp(x * Q / crest)
    } else {
        rounded_ramp((Q - x) * Q / (Q - crest))
    }
}

fn strength(x: i64, lo: i64, hi: i64) -> i64 {
    smooth16(x, lo, hi)
}

fn terrace_footprint(spacing_mm: i64, slope: i64) -> i64 {
    // Five intervals include the rounded shoulders of the face. The grade
    // allowance covers the regional dip and local warping of the strata.
    5 * spacing_mm * (slope + slope / 4 + (1 << 16)) >> 18
}

/// One resistant bed in each irregular packet. The weaker beds weather to
/// shallow steps, and the next few downslope are buried under the apron.
fn strata(seed: u64, level: i64, footprint: i64) -> [i64; 3] {
    const PACKET: i64 = 96_000;
    let key = |i: i64| mix(seed ^ i as u64);
    let boundary = |i| i * PACKET + (key(i) & 32_767) as i64;
    let mut i = level.div_euclid(PACKET);
    if level < boundary(i) {
        i -= 1;
    }
    let floor = boundary(i);
    let height = boundary(i + 1) - floor;
    let k = key(i);
    let tail = ((k >> 32) & 255) as i64;
    let cliff = 8_000 + (22_000 * tail * tail >> 16);
    let room = height - cliff;
    let shale = room * (80 + ((k >> 40) & 95) as i64) >> 8;
    let z = level - floor;
    let face = z - shale;
    let apron = (strength(face, -26_000, -7_000) * (Q - strength(face, -6_000, 1_000)) >> 16)
        * strength(z, 0, 5_000)
        >> 16;
    // Spread the same resistant bed over the sampling footprint. The broad
    // opposing ramp lets its shoulders return smoothly to the original slope.
    let center = shale + cliff / 2;
    let offset = z - center;
    let outer = (2 * center.min(height - center)).min(cliff.max(3 * footprint));
    if footprint >= outer {
        return [0; 3];
    }
    let rise = outer.min((cliff * 3 / 8).max(footprint));
    let ramp = |width: i64| rounded_ramp((Q / 2 + offset * Q / width).clamp(0, Q));
    let resolved = Q - strength(footprint, outer / 2, outer);
    let mut shift = (ramp(rise) - ramp(outer)) * cliff >> 16;
    let tread = (Q / 2 + offset * Q / rise).clamp(0, Q);
    let bare =
        ((strength(tread, 0, Q / 4) * (Q - strength(tread, Q * 3 / 4, Q)) >> 16) * resolved) >> 16;
    if !(0..cliff).contains(&face) {
        let thin = if face < 0 { shale } else { room - shale };
        let into = if face < 0 { z } else { face - cliff };
        let count = (thin / (3_600 + ((k >> 48) & 4095) as i64)).max(1);
        let ratio = (footprint * count * Q / thin).min(Q);
        if ratio < Q {
            let tread = (into * count * Q / thin) & (Q - 1);
            let edge = (Q - ratio.max(Q / 2)) / 2;
            let tilt = strength(tread, edge, Q - edge) - tread;
            let exposed = strength(offset.abs(), rise / 2, outer / 2 + 1);
            let thin = ((Q - strength(ratio, Q / 2, Q)) * exposed >> 16) * (Q - apron) >> 16;
            shift += ((tilt * thin >> 16) * 750) >> 16;
        }
    }
    [shift, bare, apron * resolved >> 16]
}

impl Ground {
    /// Resistant knobs in patches on the shallow shelf, away from river mouths.
    pub(super) fn sea_stacks(
        &self,
        at: &Spot,
        rows: &[[Texel; 4]; 4],
        place: [i64; 3],
        base: i64,
        coast: i64,
        [far, mid]: [i64; 2],
    ) -> i64 {
        if !(-52_000..-3000).contains(&base) || coast <= Q / 4 || self.land.is_empty() {
            return 0;
        }
        let group = strength(far + mid / 2, -(1 << 20), 1 << 20);
        if group == 0 {
            return 0;
        }
        let end = (self.texels as i64) << 16;
        let edge = |i: i64, t: i64| {
            let p = (i << 16) + t;
            strength(p.min(end - p), 0, Q)
        };
        let edge = edge(at.ti, at.x) * edge(at.tj, at.y) >> 16;
        let mix = |a, b, t| a + ((b - a) * t >> 16);
        let [u, v] = [at.x, at.y].map(|t| strength(t, 0, Q));
        let nearby = |x: usize, y: usize| {
            rows[y..y + 3]
                .iter()
                .map(|r| r[x].h.max(r[x + 1].h).max(r[x + 2].h))
                .max()
                .unwrap() as i64
        };
        let head = mix(
            mix(nearby(0, 0), nearby(1, 0), u),
            mix(nearby(0, 1), nearby(1, 1), u),
            v,
        );
        let cliff = (strength(head, 38_000, 120_000) * edge) >> 16;
        if cliff == 0 {
            return 0;
        }
        let (i, x) = super::surface::land_coord(at.ti, at.x);
        let (j, y) = super::surface::land_coord(at.tj, at.y);
        let wet_rock = |index| {
            let rock = self.land[3 * index];
            let sediment = i64::from(self.land[3 * index + 1]);
            [i64::from(rock != RockKind::Limestone as u8) * (Q - sediment * 190)]
        };
        let [[a], [b], [c], [d]] = self.land_quad(at.f, i, j, wet_rock);
        let hard = ((a * (Q - x) + b * x) * (Q - y) + (c * (Q - x) + d * x) * y) >> 32;
        let rock = strength(hard, 11_000, 35_000);
        if rock == 0 {
            return 0;
        }
        let place = Self::warp_axes(place);
        let knob = self.wobble.sample_at::<18>(place);
        let blocks = self.field[1].sample_at::<20>(place);
        let crest = strength(knob + blocks / 3, 340_000, 2_340_000);
        let slot = base - (blocks * 28_000 >> 22);
        let shelf = strength(slot, -52_000, -26_000) * (Q - strength(slot, -9000, -3000)) >> 16;
        let shore = strength(base, -52_000, -39_000) * (Q - strength(base, -9000, -3000)) >> 16;
        let mouth = strength(coast, Q / 4, Q / 2);
        let rise =
            ((crest * shelf >> 16) * (group * rock >> 16) >> 16) * (cliff * shore >> 16) >> 16;
        ((rise * mouth >> 16) * MAX_STACK_MM) >> 16
    }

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
        let (i, x) = super::surface::land_coord(at.ti, at.x);
        let (j, y) = super::surface::land_coord(at.tj, at.y);
        let (x, y) = (x >> 8, y >> 8);
        let decode = |index: usize| {
            let sand = if dune {
                i64::from(self.sand[index]) << 8
            } else {
                0
            };
            let rock = self.land[3 * index];
            let sediment = i64::from(self.land[3 * index + 1]);
            [
                sand,
                (Q - ((sediment * sediment) >> 1))
                    * i64::from(stone && rock == RockKind::Limestone as u8),
                Q * i64::from(stone && rock == RockKind::Granite as u8),
            ]
        };
        let [a, b, c, d] = self.land_quad(at.f, i, j, decode);
        let w = [(256 - x) * (256 - y), x * (256 - y), (256 - x) * y, x * y];
        std::array::from_fn(|axis| {
            (a[axis] * w[0] + b[axis] * w[1] + c[axis] * w[2] + d[axis] * w[3]) >> 16
        })
    }

    pub(super) fn dry_relief<const FIELDS: bool>(
        &self,
        at: &Spot,
        place: [i64; 3],
        beds: &Beds,
        height: i64,
        slope: i64,
        regional: [i64; 2],
        spacing_mm: i64,
    ) -> DryRelief {
        if self.land.is_empty() || height < 9_000 {
            return DryRelief::default();
        }
        let [far, mid] = regional;
        // Keep the map slope's fractional bits through the relief ramps.
        // Whole thousandths of grade can leave steps along a dune margin.
        let grade = slope * 1000;
        let extends = strength((mid + far / 2) >> 6, -15_000, 28_000);
        let dune_gate =
            ((Q - strength(grade, 75 << 18, 215 << 18)) * strength(height, 18_000, 45_000) >> 16)
                * extends
                >> 16;
        let rock_gate =
            strength(grade, 225 << 18, 600 << 18) * strength(height, 9_000, 55_000) >> 16;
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
                let phase = phase + (patch * 3 >> 2) + (mid >> 3);
                let run = if spacing_mm <= 2500 {
                    0
                } else {
                    5 * spacing_mm * Q * Q / (WAVELENGTH_M * 1000 * wind.cosine.max(1))
                };
                let visible = |run| Q - strength(run, Q * 5 / 12, Q / 2);
                let crest = dune_profile(phase, run) * visible(run) >> 16;
                let tips = strength(patch + (mid >> 7), -12_000, 14_000);
                let nested =
                    dune_profile(2 * phase + Q / 3 - tips / 2, 2 * run) * visible(2 * run) >> 16;
                let belt = strength(dry, 8_000, 25_000);
                let fork = strength((far >> 6) + patch / 2, 6_000, 32_000);
                let long = (belt * (Q - fork)) >> 16;
                let wave = (nested * tips >> 16) * (Q - long) + crest * long;
                // Shorter waves and isolated tips rise less than the longer crests.
                let cap = WAVELENGTH_M * wind.cosine * ((550 << 18) - grade).max(0) / (5 * Q << 18);
                let amplitude = (cap * dry >> 16) * (Q / 2 + long / 2) >> 16;
                relief.height_mm += amplitude * wave >> 32;
                if FIELDS {
                    // Coarser geometry leaves out small crests. The ground
                    // material still shows the sand between them.
                    let cover = long + (tips * (Q - long) >> 16);
                    relief.dune = ((amplitude * cover >> 16) * 255 / 5_000).min(255) as u8;
                }
            }
        }

        let shelf = (limestone * stone >> 16) * strength(grade, 410 << 18, 735 << 18) >> 16;
        let shoulders = (granite * stone >> 16) * strength(far >> 6, -23_000, 26_000) >> 16;
        if shelf > 0 || shoulders > 0 {
            let weathering = self.wobble.sample_at::<18>(place) >> 6;
            if shelf > 0 {
                let exposure = strength(weathering + (mid >> 8), 3_000, 18_000);
                let gully = strength(height - beds.base, -26_000, 2_000);
                let shelf = (shelf * exposure >> 16) * gully >> 16;
                if shelf > 0 {
                    // The regional fields dip and fold the same stack across the hillside.
                    let level = height + (far * 165_000 >> 22) + (mid * 28_000 >> 22);
                    let footprint = terrace_footprint(spacing_mm, slope);
                    let [shift, mut bare, mut apron] = strata(self.seed, level, footprint);
                    relief.height_mm += shift * shelf >> 16;
                    if FIELDS {
                        if spacing_mm != self.finest_post_mm {
                            let finest = terrace_footprint(self.finest_post_mm, slope);
                            [_, bare, apron] = strata(self.seed, level, finest);
                        }
                        relief.riser = (bare * shelf >> 24).min(255) as u8;
                        relief.bench = (apron * shelf >> 24).min(255) as u8;
                    }
                }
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
    fn steep_beds_fit_the_omission_envelope_at_every_detail() {
        use super::{strata, terrace_footprint};
        use crate::planet::{LEFT_OUT_MM, MAP_ONLY_LEFT_OUT_MM, REFERENCE_DETAIL};
        let mut worst = [0; REFERENCE_DETAIL as usize + 1];
        for spacing in [501, 749, 1000] {
            for slope in [1, 2, 3, 5].map(|s| s << 18) {
                for seed in 0..8 {
                    for z in (-192_000..192_000).step_by(173) {
                        let fine = strata(seed, z, terrace_footprint(spacing, slope))[0];
                        for shift in 1..=REFERENCE_DETAIL {
                            let h = if REFERENCE_DETAIL - shift >= 16 {
                                strata(seed, z, terrace_footprint(spacing << shift, slope))[0]
                            } else {
                                0
                            };
                            let slot = &mut worst[usize::from(shift)];
                            *slot = (*slot).max((fine - h).abs());
                        }
                    }
                }
            }
        }
        for (shift, &mm) in worst.iter().enumerate() {
            let bound = LEFT_OUT_MM
                .get(shift)
                .copied()
                .unwrap_or(MAP_ONLY_LEFT_OUT_MM);
            assert!(
                mm <= bound,
                "bed envelope {worst:?} mm, shift {shift} exceeds {bound}"
            );
        }
    }

    #[test]
    fn oblique_riser_foot_does_not_zip_across_tiles() {
        // Packet zero of seed zero has its first resistant bed at 27.971 m.
        let mut teeth = Vec::new();
        for detail in 0..=21 {
            let spacing = 750i64 << (21 - detail);
            for (angle, sin, cos) in [(20, 342, 940), (45, 707, 707), (70, 940, 342)] {
                let height = |x: i64, y: i64, foot| {
                    let z = foot + 3 * (-(x - 3 * spacing / 8) * sin + y * cos) / 1000;
                    z + if detail >= 16 {
                        super::strata(0, z, super::terrace_footprint(spacing, 3 << 18))[0]
                    } else {
                        0
                    }
                };
                let sample = |x: i64, y: i64, foot| {
                    let (i, j) = (
                        x.div_euclid(spacing) * spacing,
                        y.div_euclid(spacing) * spacing,
                    );
                    let (u, v) = (x - i, y - j);
                    let a = height(i, j, foot);
                    let d = height(i + spacing, j + spacing, foot);
                    if u >= v {
                        (a * (spacing - u) + height(i + spacing, j, foot) * (u - v) + d * v)
                            / spacing
                    } else {
                        (a * (spacing - v) + height(i, j + spacing, foot) * (v - u) + d * u)
                            / spacing
                    }
                };
                let mut worst = 0;
                for foot in (29_500..=32_500).step_by(250) {
                    let along: Vec<_> = (-32..=32)
                        .map(|p| {
                            let t = p * spacing / 4;
                            sample(3 * spacing / 8 + t * cos / 1000, t * sin / 1000, foot)
                        })
                        .collect();
                    let second: Vec<_> = along.windows(3).map(|w| w[0] + w[2] - 2 * w[1]).collect();
                    let alternations = second
                        .windows(3)
                        .filter(|w| {
                            w[0].signum() == w[2].signum()
                                && w[0].signum() != w[1].signum()
                                && w.iter().all(|d| d.abs() > (spacing / 16).max(10))
                        })
                        .count();
                    worst = worst.max(alternations);
                }
                if worst != 0 {
                    teeth.push((angle, detail, worst));
                }
            }
        }
        assert!(teeth.is_empty(), "alternating riser curvature {teeth:?}");
    }

    #[test]
    fn longitude_resolves_each_metre_in_a_dune_field() {
        let angles = (0..24)
            .map(|i| longitude([1_024_000_000, i * 1024, 0]))
            .collect::<Vec<_>>();
        assert!(angles.windows(2).all(|a| a[0] > a[1]));
    }

    #[test]
    fn lee_face_is_steeper_and_within_the_nominal_repose_budget() {
        let heights: Vec<_> = (0..=96).map(|i| dune_profile(i * Q / 96, 0)).collect();
        let (windward, lee) = heights.windows(2).fold((0, 0), |(up, down), h| {
            (up.max(h[1] - h[0]), down.max(h[0] - h[1]))
        });
        assert_eq!(heights[0], heights[96]);
        assert!(lee > windward);
        // The largest permitted amplitude is 110 mm per metre of wavelength.
        assert!(lee * 96 * 110 < 625 * Q);
    }
}
