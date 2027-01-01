//! An eroded landscape. Fluvial relief is fitted around the existing clearing.

use uc_planet::erode::{Landscape, local_square};

use crate::{
    integer::{ONE, lerp, mul, ramp},
    land_shape::{LandShape, Shape},
    terrain::{valley_relief, valley_relief_with_detail},
};

const VIEW_HALF_MM: i32 = 4_096_000;
const STEP_MM: i32 = 16_000;
const SHELTER_MM: i64 = 110_000;
const JOIN_MM: i64 = 600_000;
const VIEW_HEIGHT_MM: i32 = 230_000;
const SKYLINE_SAMPLES: [i32; 9] = [
    1_400_000, 1_700_000, 2_000_000, 2_300_000, 2_600_000, 2_900_000, 3_200_000, 3_500_000,
    3_800_000,
];

pub struct PatchTerrain {
    relief: Relief,
    shape: LandShape,
}

struct Relief {
    seed: u64,
    datum_mm: i32,
    centre: [i32; 2],
    detail_centre: [i32; 2],
    grade_axis: [i64; 2],
    grade_ppm: i64,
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
        // The forest needs room to find a sheltered view inside the worn square.
        let first = if landscape == Landscape::Fluvial {
            48
        } else {
            40
        };
        Self::square(landscape, seed, first, check)
    }

    #[cfg(test)]
    pub(crate) fn small(landscape: Landscape, seed: u64) -> Self {
        Self::square(landscape, seed, 6, || Ok::<_, std::convert::Infallible>(())).unwrap()
    }

    fn square<E>(
        landscape: Landscape,
        seed: u64,
        first: usize,
        mut check: impl FnMut() -> Result<(), E>,
    ) -> Result<Self, E> {
        let surface = |height: &[f64], side, step| Surface {
            side,
            step,
            height: height
                .iter()
                .map(|m| libm::round(m * 1_000.0) as i32)
                .collect(),
        };
        let mut centre = [0; 2];
        let mut datum_mm = 0;
        let worn = local_square(
            landscape,
            seed,
            first,
            |height| {
                if landscape == Landscape::Fluvial {
                    (centre, datum_mm) = fit_shelter(seed, &surface(height, first * 16, STEP_MM));
                }
                centre.map(|v| v / STEP_MM)
            },
            &mut check,
        )?;
        check()?;
        let mut relief = Relief {
            seed,
            datum_mm,
            centre,
            detail_centre: worn.detail_centre.map(|v| v * STEP_MM),
            grade_axis: [0; 2],
            grade_ppm: 0,
            landscape,
            ground: surface(&worn.height, first * 16, STEP_MM),
            detail: surface(&worn.detail, worn.detail_side, STEP_MM / 2),
        };
        if landscape != Landscape::Fluvial {
            relief.datum_mm = relief.worn([0; 2]);
        } else if half_width(&relief.ground) > VIEW_HALF_MM {
            (relief.grade_axis, relief.grade_ppm) = relief.fit_grade();
        }
        let half = VIEW_HALF_MM.min((first as i32 - 2) * 128_000);
        let shape = LandShape::new(half, |point| relief.height_mm(point), check)?;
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
    // Fit a regional grade where the downstream view would expose the edge of the square.
    fn fit_grade(&self) -> ([i64; 2], i64) {
        let sites = view_rays().map(|direction| {
            SKYLINE_SAMPLES.map(|distance| {
                let [x, y] = ray_point(direction, distance);
                let h = self.worn([x + self.centre[0], y + self.centre[1]]) - self.datum_mm;
                ([x, y], i64::from((VIEW_HEIGHT_MM - h).max(0)))
            })
        });
        let deficit = sites.map(|ray| ray.iter().map(|site| site.1).min().unwrap());
        let mut axis = [0; 2];
        for (dir, d) in view_rays().into_iter().zip(deficit) {
            axis[0] += mul(dir[0], d);
            axis[1] += mul(dir[1], d);
        }
        let length = (axis[0] * axis[0] + axis[1] * axis[1]).isqrt();
        if length == 0 {
            return ([0; 2], 0);
        }
        let axis = axis.map(|v| v * ONE / length);
        let grade = sites
            .into_iter()
            .zip(deficit)
            .filter(|(_, deficit)| *deficit > 0)
            .filter_map(|(ray, _)| {
                ray.into_iter()
                    .filter_map(|(point, rise)| {
                        let run = grade_run(point, axis);
                        (run > 0).then(|| rise * ONE / run)
                    })
                    .min()
            })
            .max()
            .unwrap_or(0);
        (axis, grade.min(115_000))
    }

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
            return worn + mul(grade_run(point, self.grade_axis), self.grade_ppm) as i32;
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
        let local = [
            point[0] - self.detail_centre[0],
            point[1] - self.detail_centre[1],
        ];
        let edge = i64::from(local[0].abs().max(local[1].abs()));
        let half = (self.detail.side as i64 - 1) * i64::from(self.detail.step) / 2;
        let h = if edge < half {
            lerp(
                base,
                i64::from(self.detail.sample(local)),
                ramp(half, half * 3 / 4, edge),
            )
        } else {
            base
        };
        // The forest is a foothill landscape. Keep the steep relief of the arid scarps and glacial troughs.
        if self.landscape == Landscape::Fluvial {
            foothill(h as i32)
        } else {
            h as i32
        }
    }
}

fn foothill(z: i32) -> i32 {
    z * 4 / 5
}

fn grade_run(point: [i32; 2], axis: [i64; 2]) -> i64 {
    let [x, y] = point.map(i64::from);
    let run = mul(x, axis[0]) + mul(y, axis[1]);
    mul((run - 800_000).max(0), ramp(800_000, 2_000_000, run))
}

fn half_width(surface: &Surface) -> i32 {
    surface.side as i32 * surface.step / 2
}

fn view_rays() -> [[i64; 2]; 32] {
    std::array::from_fn(|i| {
        let angle = i as f64 * std::f64::consts::TAU / 32.0;
        [libm::cos(angle), libm::sin(angle)].map(|v| (v * ONE as f64) as i64)
    })
}

fn ray_point(direction: [i64; 2], distance: i32) -> [i32; 2] {
    direction.map(|v| mul(v, i64::from(distance)) as i32)
}

fn fit_shelter(seed: u64, ground: &Surface) -> ([i32; 2], i32) {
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
        (p, valley_relief_with_detail(seed, p, true, 0))
    });
    let margin = half_width(ground) - VIEW_HALF_MM - 1_024_000;
    let rays = view_rays();
    let rays = if margin > 0 { &rays[..] } else { &rays[..0] };
    let height = |p| foothill(ground.sample(p));
    // Find a bench that fits the existing shelter and has upstream ridges inside the view.
    let mut best = (i64::MAX, [0; 2], 0);
    let span = margin.max(512_000);
    let step = if rays.is_empty() { 64_000 } else { 128_000 };
    for y in (-span..=span).step_by(step) {
        for x in (-span..=span).step_by(step) {
            let base = height([x, y]);
            let differences = sites.map(|([dx, dy], h)| height([x + dx, y + dy]) - h);
            let datum = (differences.iter().sum::<i32>() / 8).clamp(base - 25_000, base + 25_000);
            let mismatch = differences
                .into_iter()
                .map(|v| i64::from(v.abs_diff(datum)))
                .sum::<i64>();
            let exposed: i64 = rays
                .iter()
                .map(|direction| {
                    let ridge = SKYLINE_SAMPLES
                        .into_iter()
                        .map(|distance| {
                            let [dx, dy] = ray_point(*direction, distance);
                            height([x + dx, y + dy])
                        })
                        .max()
                        .unwrap();
                    i64::from((VIEW_HEIGHT_MM + datum - ridge).max(0))
                })
                .sum();
            let score = mismatch + exposed * 3 + i64::from(x.abs() + y.abs()) / 24;
            if score < best.0 {
                best = (score, [x, y], datum);
            }
        }
    }
    (best.1, best.2)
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
