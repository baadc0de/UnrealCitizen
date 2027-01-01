//! An eroded landscape fitted around the existing clearing.

use uc_planet::erode::{Landscape, local_square};

use crate::{
    integer::{lerp, ramp},
    land_shape::{LandShape, Shape},
    terrain::{valley_relief, valley_relief_with_detail},
};

// 8,192 m of visible terrain and 1,024 m of runoff margin on each side.
const FIRST_CELLS: usize = 40;
const STEP_MM: i32 = 16_000;
const SHELTER_MM: i64 = 110_000;
const JOIN_MM: i64 = 600_000;

pub struct PatchTerrain {
    relief: Relief,
    shape: LandShape,
}

struct Relief {
    seed: u64,
    datum_mm: i32,
    centre: [i32; 2],
    landscape: Landscape,
    ground: Surface,
    detail: Surface,
}

struct Surface {
    side: usize,
    step: i32,
    height: Vec<i32>,
}

impl PatchTerrain {
    pub fn new<E>(
        landscape: Landscape,
        seed: u64,
        check: impl FnMut() -> Result<(), E>,
    ) -> Result<Self, E> {
        Self::square(landscape, seed, FIRST_CELLS, check)
    }

    #[cfg(test)]
    pub(crate) fn small(landscape: Landscape, seed: u64) -> Self {
        Self::square(landscape, seed, 6, || Ok::<_, std::convert::Infallible>(())).unwrap()
    }

    fn square<E>(
        landscape: Landscape,
        seed: u64,
        first: usize,
        check: impl FnMut() -> Result<(), E>,
    ) -> Result<Self, E> {
        let worn = local_square(landscape, seed, first, check)?;
        let surface = |height: Vec<f64>, side, step| Surface {
            side,
            step,
            height: height
                .into_iter()
                .map(|m| libm::round(m * 1_000.0) as i32)
                .collect(),
        };
        let mut relief = Relief {
            seed,
            datum_mm: 0,
            centre: [0; 2],
            landscape,
            ground: surface(worn.height, first * 16, STEP_MM),
            detail: surface(worn.detail, worn.detail_side, STEP_MM / 2),
        };
        if landscape == Landscape::Fluvial {
            (relief.centre, relief.datum_mm) = relief.fit_shelter();
        } else {
            relief.datum_mm = relief.worn([0; 2]);
        }
        let half = (first as i32 - 8).max(4) * 128_000;
        let shape = LandShape::new(half, |point| relief.height_mm(point));
        Ok(Self { relief, shape })
    }

    pub fn height_mm(&self, point: [i32; 2]) -> i32 {
        self.relief.height_mm(point)
    }

    pub(crate) fn shape(&self, point: [i32; 2]) -> Shape {
        self.shape.sample(point)
    }
}

impl Relief {
    fn height_mm(&self, point: [i32; 2]) -> i32 {
        let worn =
            |[x, y]: [i32; 2]| self.worn([x + self.centre[0], y + self.centre[1]]) - self.datum_mm;
        if self.landscape != Landscape::Fluvial {
            return worn(point);
        }
        let [x, y] = point.map(i64::from);
        let radius = (x * x + y * y).isqrt();
        if radius <= SHELTER_MM {
            return valley_relief(self.seed, point, true);
        }
        let worn = worn(point);
        if radius >= JOIN_MM {
            return worn;
        }
        let fine = ramp(175_000, SHELTER_MM, radius);
        let shelter = valley_relief_with_detail(self.seed, point, true, fine);
        lerp(
            i64::from(shelter),
            i64::from(worn),
            ramp(SHELTER_MM, JOIN_MM, radius),
        ) as i32
    }

    fn worn(&self, point: [i32; 2]) -> i32 {
        let base = i64::from(self.ground.sample(point));
        let edge = i64::from(point[0].abs().max(point[1].abs()));
        let half = (self.detail.side as i64 - 1) * i64::from(self.detail.step) / 2;
        let h = if edge < half {
            lerp(
                base,
                i64::from(self.detail.sample(point)),
                ramp(half, half * 3 / 4, edge),
            )
        } else {
            base
        };
        // The forest is a foothill landscape. Keep the steep relief of the arid scarps and glacial troughs.
        if self.landscape == Landscape::Fluvial {
            (h * 3 / 5) as i32
        } else {
            h as i32
        }
    }

    fn fit_shelter(&self) -> ([i32; 2], i32) {
        let sites = [
            [-340, 0],
            [340, 0],
            [0, -340],
            [0, 340],
            [-240, -240],
            [-240, 240],
            [240, -240],
            [240, 240],
        ]
        .map(|p| {
            let p = p.map(|x| x * 1_000);
            (p, valley_relief_with_detail(self.seed, p, true, 0))
        });
        // Find a nearby bench where the existing shelter meets the worn slopes with the least reshaping.
        let mut best = (i64::MAX, [0; 2], 0);
        for y in (-512_000..=512_000).step_by(64_000) {
            for x in (-512_000..=512_000).step_by(64_000) {
                let base = self.worn([x, y]);
                let differences = sites.map(|([dx, dy], h)| self.worn([x + dx, y + dy]) - h);
                let datum =
                    (differences.iter().sum::<i32>() / 8).clamp(base - 25_000, base + 25_000);
                let mismatch = differences
                    .into_iter()
                    .map(|v| i64::from(v.abs_diff(datum)))
                    .sum::<i64>();
                let score = mismatch + i64::from(x.abs() + y.abs()) / 8;
                if score < best.0 {
                    best = (score, [x, y], datum);
                }
            }
        }
        (best.1, best.2)
    }
}

impl Surface {
    fn sample(&self, point: [i32; 2]) -> i32 {
        let last = self.side as i32 - 1;
        let step = self.step;
        let [x, y] = point.map(|p| (p + last * step / 2).clamp(0, last * step - 1));
        let row = |iy: i32| {
            let h = |ix: i32| {
                i64::from(
                    self.height
                        [iy.clamp(0, last) as usize * self.side + ix.clamp(0, last) as usize],
                )
            };
            let i = x / step;
            cubic([h(i - 1), h(i), h(i + 1), h(i + 2)], x % step, step)
        };
        let i = y / step;
        cubic([row(i - 1), row(i), row(i + 1), row(i + 2)], y % step, step) as i32
    }
}

// Interpolate the worn surface with a continuous tangent on slopes. Bound the curve at ridges and channels.
fn cubic([a, b, c, d]: [i64; 4], remainder: i32, step: i32) -> i64 {
    let t = i64::from(remainder);
    let step = i64::from(step);
    let times_t = |v| crate::integer::round(t * v, step);
    let delta = times_t(c - a + times_t(2 * a - 5 * b + 4 * c - d + times_t(3 * (b - c) + d - a)));
    (b + delta / 2).clamp(b.min(c), b.max(c))
}

#[test]
#[ignore]
fn height_witness() {
    let dir = std::env::var_os("UC_HILLS_WITNESS_DIR").map_or_else(
        || std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../out/hills"),
        std::path::PathBuf::from,
    );
    std::fs::create_dir_all(&dir).unwrap();
    for (name, landscape) in [
        ("before", None),
        ("forest", Some(Landscape::Fluvial)),
        ("arid", Some(Landscape::Arid)),
        ("glacial", Some(Landscape::Glacial)),
    ] {
        let start = std::time::Instant::now();
        let patch = landscape.map(|kind| PatchTerrain::new(kind, 1, || Ok::<_, ()>(())).unwrap());
        eprintln!("{name} {:.2}s", start.elapsed().as_secs_f64());
        for width in [8192, 1024] {
            let step = width * 1000 / 1024;
            let mut bytes = Vec::new();
            for y in 0..1024 {
                for x in 0..1024 {
                    let p = [(x - 512) * step, (y - 512) * step];
                    let z = patch
                        .as_ref()
                        .map_or_else(|| valley_relief(1, p, true), |patch| patch.height_mm(p));
                    bytes.extend(z.to_le_bytes());
                }
            }
            std::fs::write(dir.join(format!("{name}-{width}.raw")), bytes).unwrap();
        }
    }
}
