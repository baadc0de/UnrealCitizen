//! Coarse ground fields across the connected faces of the cube.

use super::{Ground, Q, Spot};
use crate::{
    BakeError, Progress, SurfaceFields, climate::RAIN_TILE, paint::RockKind, progress::check,
};

const COAST_LIMIT_M: usize = 25_000;

/// A Q16 position in the land grid, between cell centres.
pub(super) fn land_coord(t: i64, frac: i64) -> (i64, i64) {
    let p = ((t * Q + frac) / RAIN_TILE as i64) - Q / 2;
    (p >> 16, p & (Q - 1))
}

impl Ground {
    /// Multi-source flood from the sea in face-centre coarse-cell steps.
    pub(super) fn coast_distances(&mut self, progress: &dyn Progress) -> Result<(), BakeError> {
        let side = self.texels / RAIN_TILE;
        let step_m = (self.slope_run_m * RAIN_TILE as i64 / 2).max(1) as usize;
        let cap = COAST_LIMIT_M.div_ceil(step_m).min(255);
        let mut queue: Vec<u32> = self
            .land
            .chunks_exact(3)
            .enumerate()
            .filter_map(|(i, cell)| (cell[2] == 0).then_some(i as u32))
            .collect();
        let mut cursor = 0;
        while cursor < queue.len() {
            if cursor & 4095 == 0 {
                check(progress)?;
            }
            let cell = queue[cursor] as usize;
            cursor += 1;
            let depth = usize::from(self.land[3 * cell + 2]) + 1;
            if depth >= cap {
                continue;
            }
            let (f, x, y) = (
                cell / (side * side),
                (cell % side) as i64,
                (cell / side % side) as i64,
            );
            for (dx, dy) in [(-1, 0), (1, 0), (0, -1), (0, 1)] {
                let i = self.land_index(f, x + dx, y + dy);
                if self.land[3 * i + 2] == 255 {
                    self.land[3 * i + 2] = depth as u8;
                    queue.push(i as u32);
                }
            }
        }
        for cell in self.land.chunks_exact_mut(3) {
            let m = if cell[2] == 255 {
                COAST_LIMIT_M
            } else {
                step_m * usize::from(cell[2])
            };
            // Finer steps at the shore and wider steps inland.
            cell[2] = if m >= COAST_LIMIT_M {
                255
            } else if m < 4_000 {
                (m / 32) as u8
            } else {
                (125 + (m - 4_000) / 162) as u8
            };
        }
        Ok(())
    }

    #[inline]
    pub(super) fn land_index(&self, face: usize, x: i64, y: i64) -> usize {
        let n = (self.texels / RAIN_TILE - 1) as i64;
        let (f, i, j) = if (0..=n).contains(&x) && (0..=n).contains(&y) {
            (face, x, y)
        } else if x < 0 || x > n {
            self.across(face, usize::from(x > n), y.clamp(0, n), 0, n)
        } else {
            self.across(face, 2 + usize::from(y > n), x, 0, n)
        };
        (f * (n as usize + 1) + j as usize) * (n as usize + 1) + i as usize
    }

    pub(super) fn land_quad<const N: usize>(
        &self,
        face: usize,
        i: i64,
        j: i64,
        read: impl Fn(usize) -> [i64; N],
    ) -> [[i64; N]; 4] {
        let side = self.texels / RAIN_TILE;
        let end = side as i64 - 1;
        if (0..end).contains(&i) && (0..end).contains(&j) {
            let first = (face * side + j as usize) * side + i as usize;
            [first, first + 1, first + side, first + side + 1].map(read)
        } else {
            let edge = |x: i64, y: i64| {
                if !(0..=end).contains(&x) && !(0..=end).contains(&y) {
                    let (i, j) = (x.clamp(0, end), y.clamp(0, end));
                    let [a, b, c] = [(x, j), (i, y), (i, j)]
                        .map(|(x, y)| read(self.land_index(face, x, y)));
                    std::array::from_fn(|k| (a[k] + b[k] + c[k]) / 3)
                } else {
                    read(self.land_index(face, x, y))
                }
            };
            [edge(i, j), edge(i + 1, j), edge(i, j + 1), edge(i + 1, j + 1)]
        }
    }

    /// Coastal deformation dies out inland even in low river valleys.
    pub(super) fn coast_envelope(&self, at: &Spot) -> i64 {
        let (i, u) = land_coord(at.ti, at.x);
        let (j, v) = land_coord(at.tj, at.y);
        let [[a], [b], [c], [d]] =
            self.land_quad(at.f, i, j, |k| [i64::from(self.land[3 * k + 2])]);
        if a.max(b).max(c).max(d) <= 125 {
            return Q;
        }
        if a.min(b).min(c).min(d) >= 157 {
            return 0;
        }
        // The stored coast scale uses wider distance steps beyond four kilometres.
        let u = crate::noise::smooth16(u, 0, Q);
        let v = crate::noise::smooth16(v, 0, Q);
        let coast = ((a * (Q - u) + b * u) * (Q - v) + (c * (Q - u) + d * u) * v) >> 16;
        crate::noise::smooth16(157 * Q - coast, 0, 32 * Q)
    }

    pub(super) fn sample_land(&self, at: &Spot, fields: &mut SurfaceFields) {
        let (i, u) = land_coord(at.ti, at.x);
        let (j, v) = land_coord(at.tj, at.y);
        let (u, v) = (u >> 8, v >> 8);
        let decode = |index: usize| {
            let [rock, sediment, coast] = self.land[3 * index..3 * index + 3].try_into().unwrap();
            let coast = i64::from(coast);
            let metres = if coast == 255 {
                COAST_LIMIT_M as i64
            } else if coast < 125 {
                coast * 32
            } else {
                4_000 + (coast - 125) * 162
            };
            [
                i64::from(self.rain[index]),
                i64::from(sediment),
                metres,
                [0, -50, 80][rock as usize],
            ]
        };
        let [a, b, c, d] = self.land_quad(at.f, i, j, decode);
        let [rain, sediment, coast, hardness] = std::array::from_fn(|k| {
            ((a[k] * (256i64 - u) + b[k] * u) * (256i64 - v)
                + (c[k] * (256i64 - u) + d[k] * u) * v
                + 32_768)
                >> 16
        });
        fields.rain = rain as u8;
        fields.sediment = sediment as u8;
        fields.coast_m = coast as u16;
        fields.rock_bias = hardness as i8;
        let index = self.land_index(at.f, i + i64::from(u >= 128i64), j + i64::from(v >= 128i64));
        fields.rock_kind = RockKind::from_byte(self.land[3 * index]);
    }
}
