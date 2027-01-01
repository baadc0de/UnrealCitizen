//! Height envelopes from map texels and piece ranges.
use super::{
    CHANNEL_SHIFT, CHANNEL_SHIFT_M, CREST_HALF_MM, Ground, INLET_SHIFT_M, LAKE,
    MAP_SHIFT_PER_MILLE, NONE, PIECE_SPACING, Q, ROUGHNESS_MM, SMALL_CREST_HALF_MM,
    SMALL_SCALE_SHIFT, STARTS, big_strength, fine_strength,
    marsh::MARSH_RELIEF_MM,
    octave_strength,
    relief::{MAX_DRY_RELIEF_MM, MAX_STACK_MM},
    rivers, small_amp, small_wall_strength,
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
    fn min_face_normal(&self, normal: i64) -> i64 {
        // A small cell may pick a sheet four half-texel cells away.
        // The fade extends its post reach by 1/16 texel, and an edge hop
        // can add another 1/8 along the edge. Three texels cover all three.
        let edge = self.lines[self.texels - 3];
        (normal * edge >> 30).max(1)
    }

    pub(crate) fn bound(&self, node: Node, radius_m: u32) -> (i64, i64, bool) {
        let (body, face, level, i, j) = node.parts();
        let middle = PostAddr::new(body, face, level + 1, i * 2 + 1, j * 2 + 1).place(radius_m);
        let (centre, _, _) = self.map_place(middle);
        // The unit direction moves at most one unit per radian along either grid axis.
        // Sum the two angular half widths, allowing for rounding both positions.
        let divisor = (1 << level) * 1_000_000;
        let radius = (i64::from(radius_m) * 1024 * 1_570_797 + divisor - 1) / divisor + 2;
        let amplitudes = [
            (MAP_SHIFT_PER_MILLE * 1229, 22),
            (MAP_SHIFT_PER_MILLE * 3072, 24),
            (CHANNEL_SHIFT_M * 1024, CHANNEL_SHIFT),
        ];
        let full = amplitudes.iter().map(|(amp, _)| 2 * amp).sum::<i64>();
        // Each noise derivative is at most 7 per cell along each axis. A displacement
        // of length r has L1 length below 2r; 128 units cover quantisation and shifts.
        let local = amplitudes
            .iter()
            .map(|(amp, m)| (14 * radius * amp) >> m)
            .sum::<i64>();
        // The coastal mask can remove the short bend and add the inlet bend.
        let reach = radius + full.min(local + 128) + 2 * (CHANNEL_SHIFT_M + INLET_SHIFT_M) * 1024;

        let n = self.texels as i64;
        let cells = self.texels / PIECE_SPACING;
        let normal = centre
            .iter()
            .map(|c| (c.abs() - reach).max(0))
            .max()
            .unwrap_or(0);
        let min_normal = self.min_face_normal(normal);
        let mut lo = i64::MAX;
        let mut hi = i64::MIN;
        let mut amp = 0u8;
        let mut tilt = 0u8;
        let mut big = [0i32; 2];
        let mut small = [0i32; 2];
        let mut near_edge = false;
        let mut wet = false;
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
                    wet |= texel.link & (LAKE | rivers::LINK) != 0;
                    lo = lo.min(texel.h.into());
                    hi = hi.max(texel.h.into());
                    amp = amp.max(texel.amplitude());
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
        let amp_q8 = amp << 8;
        let strength = big_strength(amp_q8, Q);
        let big_mm = |x| (stamp(x) * strength + Q - 1) / Q;
        let fine_k = fine_strength(Q);
        let small_mm = |x| {
            let base = (stamp(x) * small_amp(amp_q8) + (1 << (14 + SMALL_SCALE_SHIFT)) - 1)
                >> (14 + SMALL_SCALE_SHIFT);
            let uneven = (base * fine_k + Q - 1) / Q;
            (uneven * small_wall_strength(Q, Q) + Q - 1) / Q
        };
        let crest = |x: i64, half: i64| x * half / (half + x);
        let octave = ROUGHNESS_MM * octave_strength(amp_q8, fine_k) / (64 << 8) + 2;
        let extra = if lo <= 18_000 && hi >= -18_000 {
            MARSH_RELIEF_MM + 12_500
        } else if wet {
            MARSH_RELIEF_MM + 7750
        } else {
            0
        };
        let fine = octave + MAX_DRY_RELIEF_MM + extra;
        let low = lo
            - (tangent + 7) / 8
            - MAP_ROUNDING_MM
            - rivers::MAX_CUT_MM
            - big_mm(big[0])
            - small_mm(small[0])
            - fine;
        let high = hi
            + tangent
            + MAP_ROUNDING_MM
            + crest(big_mm(big[1]), CREST_HALF_MM)
            + crest(small_mm(small[1]), SMALL_CREST_HALF_MM)
            + fine;
        let stack = if low < -3000 && high >= -52_000 {
            MAX_STACK_MM
        } else {
            0
        };
        let shore = if low < super::shore::COAST_WINDOW_MM && high > -super::shore::COAST_WINDOW_MM
        {
            super::shore::MAX_COAST_DETAIL_MM
        } else {
            0
        };
        (
            low - shore,
            high + stack + shore,
            crate::ice::polar(middle[2].abs() + radius, radius_m),
        )
    }
}

fn include(a: &mut [i32; 2], b: [i32; 2]) {
    a[0] = a[0].min(b[0]);
    a[1] = a[1].max(b[1]);
}

#[cfg(test)]
mod tests {
    //! Regressions for the corner-hop face and the rounded strength envelope.
    use super::super::Q;
    use super::*;
    use crate::{Body, Pieces, lattice};
    use std::sync::Arc;

    fn fixture(texels: usize, radius_m: u32) -> Ground {
        let stride = texels + 3;
        let body = Body {
            id: 0,
            radius_m,
            sea_mm: 0,
            relief_q16: 65_536,
        };
        Ground::new(1, body, texels, stride, Arc::new(Pieces::sample()))
    }

    #[test]
    fn includes_face_read_by_small_pieces_two_texels_in() {
        let n = 256;
        let mut ground = fixture(n, 100_000);
        let cells = n / PIECE_SPACING;
        let k = ground.hops[0][0].face as usize;
        ground.choice = vec![NONE; 6 * cells * cells];
        ground.choice[k * cells * cells..(k + 1) * cells * cells].fill(0);
        ground.map = vec![Default::default(); 6 * ground.stride * ground.stride];
        let x = 2 * Q + Q / 100;
        let y = (n as i64 / 2 * Q..)
            .step_by((Q / 2) as usize)
            .take(16)
            .find(|&y| {
                ground.gather::<true>(0, x, y, &mut [super::super::PieceHit::default(); 4]) != 0
            })
            .expect("a small choice across the edge");
        let tc = |q: i64| {
            libm::tan(std::f64::consts::FRAC_PI_4 * (2.0 * q as f64 / (n as i64 * Q) as f64 - 1.0))
        };
        let p = lattice::place(lattice::direction_uv(0, tc(x), tc(y)), 100_000);
        let reach = 2 * 1024;
        assert!(p[k / 2].abs() + reach >= ground.min_face_normal(p[0] - reach));
    }

    #[test]
    fn encloses_big_pieces_at_rounded_strength() {
        let n = 16;
        let mut ground = fixture(n, 10_000);
        let count = 6 * ground.stride * ground.stride;
        ground.map = vec![
            super::super::Texel {
                amp: 16,
                ..Default::default()
            };
            count
        ];
        ground.tilt = vec![0; count];
        ground.choice = vec![0; 6 * (n / PIECE_SPACING).pow(2)];
        ground.reach = vec![[0, 2500]; STARTS * STARTS];
        ground.sheet_reach = vec![[0, 0]];
        let (_, hi, _) = ground.bound(Node::new(0, 0, 14, 8192, 8192), 10_000);
        let raw = 500_000 * 20_944 / Q;
        assert!(hi >= raw * CREST_HALF_MM / (CREST_HALF_MM + raw), "{hi}");
    }
}
