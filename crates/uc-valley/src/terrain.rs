//! Centred valley grids, joined heights and surface fields.

use serde::Serialize;
use uc_pack::{Point, Triangle};

use crate::{
    integer::{ONE, bands, mul, ramp, round},
    kit::{GroundUse, Key, Kit},
    rotation::slope_mdeg,
    scatter::Fields,
};

#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum Grid {
    Core,
    Ring,
}

impl Grid {
    pub(crate) const ALL: [Self; 2] = [Self::Core, Self::Ring];

    pub(crate) fn name(self) -> &'static str {
        match self {
            Self::Core => "core",
            Self::Ring => "ring",
        }
    }

    fn index(self) -> usize {
        match self {
            Self::Core => 0,
            Self::Ring => 1,
        }
    }
}

#[derive(Clone, Copy, Serialize)]
pub(crate) struct Spec {
    pub posts: i32,
    pub step_mm: i32,
    pub tile_quads: i32,
}

impl Spec {
    pub fn half(self) -> i32 {
        (self.posts - 1) / 2 * self.step_mm
    }
    pub fn tile_edge(self) -> i32 {
        self.tile_quads * self.step_mm
    }
    pub fn tile_count(self) -> i32 {
        (self.posts - 1) / self.tile_quads
    }
    pub fn coord(self, post: i32) -> i32 {
        post * self.step_mm - self.half()
    }
}

pub(crate) const FULL: [Spec; 2] = [
    Spec {
        posts: 513,
        step_mm: 1000,
        tile_quads: 64,
    },
    Spec {
        posts: 257,
        step_mm: 8000,
        tile_quads: 32,
    },
];

pub(crate) const SMALL: [Spec; 2] = [
    Spec {
        posts: 129,
        step_mm: 1000,
        tile_quads: 64,
    },
    Spec {
        posts: 33,
        step_mm: 8000,
        tile_quads: 8,
    },
];

// The C2 reaches 52.6 m from its origin. Leave clearance around it on level ground.
const PAD_MM: i64 = 72_000;
pub(crate) const CLEARANCE_MM: i64 = 60_000;

pub(crate) fn clearing_regrowth([x, y]: [i32; 2]) -> i64 {
    let [x, y] = [x, y].map(i64::from);
    let distance = x * x + y * y;
    let outer = CLEARANCE_MM + 32_000;
    if (CLEARANCE_MM * CLEARANCE_MM..outer * outer).contains(&distance) {
        mul(3 * ONE / 4, ramp(outer, CLEARANCE_MM, distance.isqrt()))
    } else {
        0
    }
}

pub(crate) struct Terrain<'a> {
    pub key: &'a Key,
    specs: [Spec; 2],
    heights: [Option<Vec<i32>>; 2],
    pub ground: Vec<(usize, GroundUse)>,
}

impl<'a> Terrain<'a> {
    pub fn new(key: &'a Key, kit: &Kit, specs: [Spec; 2]) -> Self {
        let mut ground = Vec::new();
        for usage in [GroundUse::Soil, GroundUse::Scree, GroundUse::Bedrock] {
            if let Some((index, _)) = kit
                .ground
                .iter()
                .enumerate()
                .find(|(_, layer)| layer.usage == usage)
            {
                ground.push((index, usage));
            }
        }
        if let Some((index, layer)) = kit
            .ground
            .iter()
            .enumerate()
            .find(|(i, _)| !ground.iter().any(|(j, _)| i == j))
        {
            ground.push((index, layer.usage));
        }
        Self {
            key,
            specs,
            heights: [None, None],
            ground,
        }
    }

    pub fn spec(&self, grid: Grid) -> Spec {
        self.specs[grid.index()]
    }

    pub fn has_tile(&self, grid: Grid, ix: i32, iy: i32) -> bool {
        let spec = self.spec(grid);
        let within = 0..spec.tile_count();
        if !within.contains(&ix) || !within.contains(&iy) {
            return false;
        }
        let centre = spec.tile_edge() / 2;
        grid == Grid::Core
            || self.grid_at([
                spec.coord(ix * spec.tile_quads) + centre,
                spec.coord(iy * spec.tile_quads) + centre,
            ]) == Some(Grid::Ring)
    }

    pub fn grid_at(&self, p: [i32; 2]) -> Option<Grid> {
        Grid::ALL.into_iter().find(|&grid| {
            let half = self.spec(grid).half();
            p.into_iter().all(|v| (-half..half).contains(&v))
        })
    }

    pub fn cache_heights(&mut self) {
        for grid in Grid::ALL {
            let n = self.spec(grid).posts;
            self.heights[grid.index()] = Some(
                (0..n)
                    .flat_map(|iy| (0..n).map(move |ix| (ix, iy)))
                    .map(|(ix, iy)| self.uncached(grid, ix, iy))
                    .collect(),
            );
        }
    }

    pub fn height(&self, grid: Grid, ix: i32, iy: i32) -> i32 {
        self.heights[grid.index()].as_ref().map_or_else(
            || self.uncached(grid, ix, iy),
            |h| h[(iy * self.spec(grid).posts + ix) as usize],
        )
    }

    fn uncached(&self, grid: Grid, ix: i32, iy: i32) -> i32 {
        let spec = self.spec(grid);
        let [x, y] = [spec.coord(ix), spec.coord(iy)];
        let half = self.spec(Grid::Core).half();
        let on_core_border = x.abs().max(y.abs()) == half;
        if grid == Grid::Ring || !on_core_border {
            let height = self.relief([x, y]);
            return if on_core_border {
                (round(i64::from(height), 8) * 8) as i32
            } else {
                height
            };
        }
        let coarse = |p| (round(i64::from(self.relief(p)), 8) * 8) as i32;
        let step = self.spec(Grid::Ring).step_mm;
        let [axis, v] = if x.abs() == half { [1, y] } else { [0, x] };
        let offset = v.rem_euclid(step);
        let mut p = [x, y];
        p[axis as usize] -= offset;
        let a = coarse(p);
        p[axis as usize] += step;
        let b = coarse(p);
        a + (b - a) * (offset / spec.step_mm) / (step / spec.step_mm)
    }

    fn relief(&self, p: [i32; 2]) -> i32 {
        let [x, y] = p.map(i64::from);
        let radius = (x * x + y * y).isqrt();
        if radius <= PAD_MM {
            return 0;
        }
        let rim = (x * x / 9 + y * y).isqrt();
        let seed = self.key.seed;
        let warp = bands(seed, p, 30, [68_000, 10_000, 1_000]);
        let hills = 23_000 + bands(seed, p, 31, [28_000, 6_000, 650]);
        let horizon = mul(ramp(85_000, 950_000, rim + warp), 205_000 + warp);
        mul(ramp(PAD_MM, 275_000, radius), hills + horizon) as i32
    }

    fn post(&self, grid: Grid, ix: i32, iy: i32) -> Point {
        let spec = self.spec(grid);
        [spec.coord(ix), spec.coord(iy), self.height(grid, ix, iy)]
    }

    pub fn triangles(&self, grid: Grid, ix: i32, iy: i32) -> [Triangle; 2] {
        let a = self.post(grid, ix, iy);
        let b = self.post(grid, ix + 1, iy);
        let c = self.post(grid, ix + 1, iy + 1);
        let d = self.post(grid, ix, iy + 1);
        [[a, b, c], [a, c, d]]
    }

    pub fn sample(&self, grid: Grid, p: [i32; 2]) -> (i32, [i64; 2]) {
        let spec = self.spec(grid);
        let [ix, iy] = p.map(|x| ((x + spec.half()) / spec.step_mm).clamp(0, spec.posts - 2));
        let [x, y] = [p[0] - spec.coord(ix), p[1] - spec.coord(iy)];
        let a = self.height(grid, ix, iy);
        let c = self.height(grid, ix + 1, iy + 1);
        let slope = if x >= y {
            let b = self.height(grid, ix + 1, iy);
            [b - a, c - b]
        } else {
            let d = self.height(grid, ix, iy + 1);
            [c - d, d - a]
        }
        .map(i64::from);
        let step = i64::from(spec.step_mm);
        let z = round(
            i64::from(a) * step + i64::from(x) * slope[0] + i64::from(y) * slope[1],
            step,
        );
        (z as i32, slope.map(|v| round(v * ONE, step)))
    }

    pub fn fields(&self, p: [i32; 2], z: i32, gradient: [i64; 2]) -> Fields {
        let z = i64::from(z);
        let slope = slope_mdeg(gradient);
        let key = self.key;
        let temperature = bands(key.seed, p, 32, [690, 180, 34]);
        let rain = bands(key.seed, p, 33, [110, 30, 7]);
        let soil = bands(key.seed, p, 34, [420, 230, 35]);
        let rock = bands(key.seed, p, 35, [90_000, 75_000, 18_000]);
        let soil_mm = (i64::from(key.soil_mm) - z / 200 - slope / 36 + soil).max(0);
        let exposed = (i64::from(key.soil_mm) - soil_mm).max(0) * 120;
        Fields {
            height_mm: i64::from(key.height_mm) + z,
            temperature_mc: i64::from(key.temperature_mc) - round(z * 3, 1000) + temperature,
            rain_mm: (i64::from(key.rain_mm) - z / 750 + rain).max(0),
            soil_mm,
            rock_ppm: (slope * 9 + exposed + rock).clamp(0, ONE),
            slope_mdeg: slope,
            light_ppm: ONE,
            canopy_ppm: 0,
            regrowth_ppm: 0,
        }
    }

    pub fn weights(&self, grid: Grid, ix: i32, iy: i32) -> [u8; 4] {
        let [x, y, z] = self.post(grid, ix, iy);
        let (_, gradient) = self.sample(grid, [x, y]);
        let f = self.fields([x, y], z, gradient);
        let stone = ramp(150_000, 680_000, f.rock_ppm);
        let bedrock = mul(stone, ramp(18_000, 42_000, f.slope_mdeg));
        let weight = |usage| match usage {
            GroundUse::Soil => ONE - stone,
            GroundUse::Scree => stone - bedrock,
            GroundUse::Bedrock => bedrock,
        };
        let mut values = [0; 4];
        for (i, &(_, usage)) in self.ground.iter().enumerate() {
            values[i] = weight(usage);
        }
        let last = self.ground.len() - 1;
        if let Some(first) = self.ground[..last]
            .iter()
            .position(|&(_, u)| u == self.ground[last].1)
        {
            values[last] = mul(
                values[first],
                ramp(-80, 80, f.rain_mm - i64::from(self.key.rain_mm)),
            );
            values[first] -= values[last];
        }
        let total: i64 = values.iter().sum();
        if total == 0 {
            return [255, 0, 0, 0];
        }
        let mut cumulative = 0;
        values.map(|v| {
            let start = round(cumulative * 255, total);
            cumulative += v;
            (round(cumulative * 255, total) - start) as u8
        })
    }
}
