//! Shore relief follows the bedrock from headlands down to joints.
use super::{Ground, Q, Spot, Texel, corner, rivers::Beds, surface::land_coord};
use crate::noise::{Noise, smooth16};

pub(super) const MAX_COAST_DETAIL_MM: i64 = 470_000;
pub(super) const COAST_WINDOW_MM: i64 = 115_000;

pub(super) fn noise_fields(seed: u64) -> [Noise; 5] {
    let salt = seed ^ 0x7f18_26e9_1b31_28cb;
    // Lattice widths from two kilometres down to sixteen metres.
    [(0, 21), (11, 19), (23, 17), (37, 15), (53, 14)]
        .map(|(shift, size)| Noise::new(salt.rotate_left(shift), size))
}

fn slope_range(rows: &[[Texel; 4]; 4], x: i64, y: i64) -> i64 {
    let pairs = rows.map(|row| {
        let [a, b, c, d] = row.map(|t| t.h.max(0));
        let (lo, hi) = (b.min(c), b.max(c));
        [(lo.min(a), hi.max(a)), (lo.min(d), hi.max(d))]
    });
    let range = |x: usize, y: usize| {
        let [(a, b), (c, d), (e, f)] = [pairs[y][x], pairs[y + 1][x], pairs[y + 2][x]];
        i64::from(b.max(d).max(f) - a.min(c).min(e))
    };
    let mix = |a, b, t| a + ((b - a) * t >> 16);
    mix(
        mix(range(0, 0), range(1, 0), corner(x)),
        mix(range(0, 1), range(1, 1), corner(x)),
        corner(y),
    )
}

impl Ground {
    pub(super) fn shore_detail(
        &self,
        at: &Spot,
        rows: &[[Texel; 4]; 4],
        place: [i64; 3],
        height: i64,
        lake_weight: i64,
        beds: &Beds,
        detail: u8,
    ) -> i64 {
        let height = height.abs();
        if height >= COAST_WINDOW_MM || self.land.is_empty() {
            return 0;
        }
        let coast = beds.share(20_000) * (Q - corner(lake_weight)) >> 16;
        if coast == 0 || self.face_fit_weight(at) == 0 {
            return 0;
        }
        let (i, u) = land_coord(at.ti, at.x);
        let (j, v) = land_coord(at.tj, at.y);
        let (u, v) = (corner(u), corner(v));
        let rock = |k| {
            let resistance = [65536, 36_000, 61_000][usize::from(self.land[3 * k])];
            [
                resistance * (255 - i64::from(self.land[3 * k + 1]) / 2) / 255,
                i64::from(self.land[3 * k + 2]),
            ]
        };
        let [a, b, c, d] = self.land_quad(at.f, i, j, rock);
        let mix = |k| (a[k] * (Q - u) + b[k] * u) * (Q - v) + (c[k] * (Q - u) + d[k] * u) * v;
        let distance = mix(1) >> 16;
        if distance >= 95 * Q {
            return 0;
        }
        let resistance = mix(0) >> 32;
        let range = slope_range(rows, at.x, at.y);
        let rock = smooth16(resistance, 26_000, 44_000);
        let steep = if rock > 0 {
            smooth16(self.terrain_slope(at, rows, 0, 0), 16_000, 60_000)
        } else {
            0
        };
        let exposed = ((smooth16(range, 30_000, 115_000) * rock >> 16) * steep) >> 16;
        let window = range.clamp(28_000, COAST_WINDOW_MM);
        let near = smooth16(95 * Q - distance, 0, 75 * Q);
        let fade = (coast * self.face_fit_weight(at) >> 16) * near >> 16;
        let band = |shift, width| shift * (Q - smooth16(height, width / 3, width)) >> 16;
        let p = Self::warp_axes(place);
        let broad = self.shore_noise[0].sample_at::<21>(p);
        let mut shift = band(broad * (1400 + (158_600 * exposed >> 16)), window);
        if exposed > 0 {
            let mut joints = 0;
            if detail >= 14 && height < 90_000 {
                joints += band(self.shore_noise[1].sample_at::<19>(p) * 130_000, 90_000);
            }
            if detail >= 16 && height < 55_000 {
                joints += band(self.shore_noise[2].sample_at::<17>(p) * 95_000, 55_000);
            }
            if detail >= 18 && height < 32_000 {
                joints += band(self.shore_noise[3].sample_at::<15>(p) * 55_000, 32_000);
            }
            if detail >= 19 && height < 20_000 {
                joints += band(self.shore_noise[4].sample_at::<14>(p) * 30_000, 20_000);
            }
            shift += joints * exposed >> 16;
        }
        ((shift >> 22) * fade) >> 16
    }
}
