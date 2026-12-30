//! Height envelopes from map texels and piece ranges.
use super::{
    CHANNEL_SHIFT_M, CREST_HALF_MM, GENTLE_STRENGTH_Q6, Ground, MAP_SHIFT_PER_MILLE, NONE,
    OCTAVE_MM, PIECE_SPACING, SMALL_CREST_HALF_MM, SMALL_SCALE_SHIFT, STARTS, WALL_RIBS_Q8, rivers,
};
use crate::{Node, PostAddr};

const TANGENT_ONE: i64 = 1 << 30;
/// Padding in texels for pieces blended across an edge and small pieces' shifted choices.
const CHOICE_MARGIN: i64 = 8;
/// An upper bound on the river metric's diagonal in quarter metres.
const METRIC_DIAGONAL_Q2: i64 = 9_000;
/// Combined millimetres of rounding in the map curves and up to 48 river weights.
const MAP_ROUNDING_MM: i64 = 64;

impl Ground {
    pub(crate) fn bound(&self, node: Node, radius_m: u32) -> (i64, i64) {
        let (body, face, level, i, j) = node.parts();
        let middle = PostAddr::new(body, face, level + 1, i * 2 + 1, j * 2 + 1).place(radius_m);
        let centre = self.shifted(middle);
        // The unit direction moves at most one unit per radian along either grid axis.
        // Sum the two angular half widths, allowing for rounding both positions.
        let divisor = (1 << level) * 1_000_000;
        let radius = (i64::from(radius_m) * 1024 * 1_570_797 + divisor - 1) / divisor + 2;
        let amplitudes = [
            (MAP_SHIFT_PER_MILLE * 1229, 22),
            (MAP_SHIFT_PER_MILLE * 3072, 24),
            (CHANNEL_SHIFT_M * 1024, 20),
        ];
        let full = amplitudes.iter().map(|(amp, _)| 2 * amp).sum::<i64>();
        // Each noise derivative is at most 7 per cell along each axis. A displacement
        // of length r has L1 length below 2r; 128 units cover quantisation and shifts.
        let local = amplitudes
            .iter()
            .map(|(amp, m)| (14 * radius * amp) >> m)
            .sum::<i64>();
        let reach = radius + full.min(local + 128);

        let n = self.texels as i64;
        let cells = self.texels / PIECE_SPACING;
        let edge = self.lines[self.texels - 1];
        let normal = centre
            .iter()
            .map(|c| (c.abs() - reach).max(0))
            .max()
            .unwrap_or(0);
        // Rivers may read the next face. A small piece can also take a sheet
        // across the next edge, so allow two near-edge projections.
        let min_normal = ((normal * edge >> 30) * edge >> 30).max(1);
        let mut lo = i64::MAX;
        let mut hi = i64::MIN;
        let mut amp = 0u8;
        let mut tilt = 0u8;
        let mut big = [0i32; 2];
        let mut small = [0i32; 2];
        let mut near_edge = false;
        for g in 0..6 {
            let a = g / 2;
            let sign = if g & 1 == 0 { 1 } else { -1 };
            let den = sign * centre[a];
            let (den_lo, den_hi) = ((den - reach).max(min_normal), den + reach);
            if den_hi < den_lo {
                continue;
            }
            let cells_at = |v: i64| {
                let min = v - reach;
                let max = v + reach;
                let lo = if min < 0 { den_lo } else { den_hi };
                let hi = if max < 0 { den_hi } else { den_lo };
                let line = |t: i64| {
                    self.lines
                        .partition_point(|&v| v <= t)
                        .saturating_sub(1)
                        .min(self.texels - 1) as i64
                };
                (
                    line((min * TANGENT_ONE).div_euclid(lo)),
                    line((max * TANGENT_ONE).div_euclid(hi)),
                )
            };
            let (i0, i1) = cells_at(centre[(a + 1) % 3]);
            let (j0, j1) = cells_at(sign * centre[(a + 2) % 3]);
            near_edge |= i0 == 0 || j0 == 0 || i1 == n - 1 || j1 == n - 1;
            for tj in j0 - 1..=j1 + 2 {
                for ti in i0 - 1..=i1 + 2 {
                    let k = self.index(g, ti, tj);
                    let texel = self.map[k];
                    lo = lo.min(texel.h.into());
                    hi = hi.max(texel.h.into());
                    amp = amp.max(texel.amp);
                    tilt = tilt.max(self.tilt[k]);
                }
            }

            let choice_cell = |t: i64| (t.max(0) as usize / PIECE_SPACING).min(cells - 1);
            for y in choice_cell(j0 - CHOICE_MARGIN)..=choice_cell(j1 + CHOICE_MARGIN) {
                for x in choice_cell(i0 - CHOICE_MARGIN)..=choice_cell(i1 + CHOICE_MARGIN) {
                    let choice = self.choice[(g * cells + y) * cells + x];
                    if choice != NONE {
                        let (s, sy, sx) = (choice >> 16, (choice >> 10) & 63, (choice >> 4) & 63);
                        let s = s as usize;
                        include(
                            &mut big,
                            self.reach[(s * STARTS + sy as usize) * STARTS + sx as usize],
                        );
                        include(&mut small, self.sheet_reach[s]);
                    }
                }
            }
        }

        // The river cubic stays between its endpoints. The extension rises by at
        // most a tangent before a source and falls by at most an eighth after an end.
        let tangent = (rivers::fall_of(tilt) * METRIC_DIAGONAL_Q2 / 256).min(3 * (hi - lo));
        let amp = i64::from(amp);
        let blend = if near_edge { 250 } else { 200 };
        let stamp = |x: i32| i64::from(x).abs() * blend + 12;
        let strength = amp.clamp(GENTLE_STRENGTH_Q6, 64) * 308;
        let big_mm = |x| (stamp(x) * strength + 64 * 256 - 1) / (64 * 256);
        let small_mm = |x| {
            let scale = amp.clamp(24, 96) * 330 * (256 + WALL_RIBS_Q8);
            let divisor = (64 << SMALL_SCALE_SHIFT) * 256 * 256;
            (stamp(x) * scale + divisor - 1) / divisor
        };
        let crest = |x: i64, half: i64| x * half / (half + x);
        let octave = OCTAVE_MM.iter().sum::<i64>() * amp.clamp(40, 140) * 330 / (64 * 256) + 2;
        let fine = octave + if amp > 40 { 7_400 } else { 0 };
        (
            lo - (tangent + 7) / 8
                - MAP_ROUNDING_MM
                - rivers::MAX_CUT_MM
                - big_mm(big[0])
                - small_mm(small[0])
                - fine,
            hi + tangent
                + MAP_ROUNDING_MM
                + crest(big_mm(big[1]), CREST_HALF_MM)
                + crest(small_mm(small[1]), SMALL_CREST_HALF_MM)
                + fine,
        )
    }
}

fn include(a: &mut [i32; 2], b: [i32; 2]) {
    a[0] = a[0].min(b[0]);
    a[1] = a[1].max(b[1]);
}
