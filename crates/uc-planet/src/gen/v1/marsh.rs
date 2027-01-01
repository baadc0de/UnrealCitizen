//! Low wetland surfaces from wind-sheltered depressions and branching creeks.

use super::{Ground, LakeAt, Q, Spot, rivers::Beds};
use crate::SurfaceFields;
use crate::noise::{Noise, ONE, smooth16};

pub(super) const MARSH_RELIEF_MM: i64 = 7_000;
pub(super) const MAX_GRADE: i64 = 8_912; // 3.4%, Q18

pub(super) fn noise_fields(seed: u64) -> [Noise; 5] {
    [(0x1557, 20), (0x7d, 18), (0xc3, 18), (0xad, 16), (0x4f, 17)]
        .map(|(salt, scale)| Noise::new(seed ^ salt, scale))
}

impl Ground {
    pub(super) fn floodplain(
        &self,
        at: &Spot,
        place: [i64; 3],
        [base, height]: [i64; 2],
        grade: i64,
        lake: Option<LakeAt>,
        beds: &Beds,
        over: i64,
        land: Option<&SurfaceFields>,
    ) -> (i64, u8, Option<i32>) {
        let plane =
            lake.map(|lake| (lake.level, smooth16(lake.weight, 0, Q / 3), false))
                .or_else(|| (base.abs() < 7800).then_some((0, Q, false)))
                .or_else(|| {
                    (over < 11_000).then(|| beds.wetland_stage()).flatten().map(
                        |(level, support)| {
                            let grade = (Q - smooth16(over, 8000, 11_000))
                                * smooth16(level, 7800, 11_000)
                                >> 16;
                            (level, support * grade >> 16, true)
                        },
                    )
                });
        let Some((level, support, river)) = plane else {
            return (height, 0, None);
        };
        let relative = base - level;
        let flood = smooth16(relative, -6500, -1800) * (Q - smooth16(relative, 2600, 7800)) >> 16;
        if flood == 0 {
            return (height, 0, None);
        }
        let mut sampled;
        let fields = if let Some(fields) = land {
            fields
        } else {
            sampled = SurfaceFields::default();
            self.sample_land(at, &mut sampled);
            &sampled
        };
        let rain = i64::from(fields.rain);
        let sediment = i64::from(fields.sediment);
        let supply = smooth16(rain * 3 + sediment / 3, 83, 134);
        let flat = Q - smooth16(grade, 1_840, MAX_GRADE);
        let shore = if !river && lake.is_none() {
            Q - smooth16(i64::from(fields.coast_m), 2700, 3500)
        } else {
            Q
        };
        let quiet = (((supply * flat >> 16) * support >> 16) * shore) >> 16;
        if quiet == 0 {
            return (height, 0, None);
        }
        let pattern = self.marsh_noise[0].sample_at::<20>(place);
        let patch = smooth16(pattern, -ONE / 7, ONE / 4);
        let weight = ((flood * quiet >> 16) * patch) >> 16;
        if weight == 0 {
            return (height, 0, None);
        }
        let next = surface(&self.marsh_noise, place, height, level, weight);
        // The small creeks can lower a bank, and never dam the main channel.
        let protected = smooth16(beds.cut, 0, 500);
        let h = next - ((next - height).max(0) * protected >> 16);
        let creek = river.then_some(level as i32);
        (h, (weight * 255 >> 16) as u8, creek)
    }
}

/// Height relative to the water surface. Spurs wind away from the larger
/// creeks, pools occupy hollows, and the remaining ground forms low hummocks.
fn profile(fields: &[Noise; 5], place: [i64; 3]) -> i64 {
    let [x, y, z] = place;
    let u = (3 * x + 4 * y) / 5;
    let place = [
        (3 * u + 4 * z) / 5,
        (3 * y - 4 * x) / 5,
        (3 * z - 4 * u) / 5,
    ];
    let turns = fields[1].sample_at::<18>(place);
    let mut bent = place;
    bent[0] += turns * 34_816 >> 22;
    bent[2] += turns * 26_624 >> 22;
    let creek = fields[2].sample_at::<18>(bent).abs();
    let hollows = fields[4].sample_at::<17>(place);
    let bank = 350 + (1_350 * smooth16(hollows, -ONE / 2, ONE / 3) >> 16);
    let cut = (Q - smooth16(creek, ONE / 38, ONE / 8))
        * (Q - smooth16(hollows, ONE / 8, ONE / 2) / 2)
        >> 16;
    let branch_room = Q - smooth16(creek, ONE / 11, ONE / 2);
    // Sample the branch field only when it can cut deeper than the creek.
    let channel = if branch_room > cut {
        let spur = fields[3].sample_at::<16>(bent).abs();
        cut.max((Q - smooth16(spur, ONE / 45, ONE / 12)) * branch_room >> 16)
    } else {
        cut
    };
    let pool = smooth16(-hollows, ONE / 4, ONE * 3 / 5);
    bank - ((channel * 1_650 + pool * 900) >> 16)
}

fn surface(fields: &[Noise; 5], place: [i64; 3], height: i64, level: i64, strength: i64) -> i64 {
    let target = level + profile(fields, place);
    let offset = (target - height).clamp(-MARSH_RELIEF_MM, MARSH_RELIEF_MM);
    height + ((offset * strength) >> 16)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn flats_hold_water_in_creeks_and_keep_low_ground_between() {
        let level = 50_000;
        let noise = noise_fields(1);
        let form = |x: i64, y: i64| {
            surface(
                &noise,
                [x * 1024, y * 1024, 791_402],
                level + 4000,
                level,
                Q,
            )
        };
        let mut wet = 0;
        let mut dry = 0;
        for y in (0..400).step_by(8) {
            for x in (0..400).step_by(8) {
                let h = form(x, y);
                assert!(h <= level + 2000);
                if h < level {
                    wet += 1;
                } else {
                    dry += 1;
                }
            }
        }
        assert!(wet > 100 && dry > wet);
        assert_eq!(surface(&noise, [8000, -90000, -3000], 5000, level, 0), 5000);
    }
}
