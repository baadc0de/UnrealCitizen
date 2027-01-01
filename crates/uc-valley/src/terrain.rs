//! Centred valley grids, joined heights and surface fields.

use anyhow::Result;
use serde::Serialize;
use uc_pack::{Point, Triangle};

use crate::{
    PatchTerrain,
    integer::{ONE, bands, mul, noise, ramp, round},
    kit::{GroundUse, Key, Kit},
    land_shape::Shape,
    rotation::slope_mdeg,
    scatter::Fields,
};

#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum Grid {
    Core,
    Ring,
    Far,
}

impl Grid {
    pub(crate) const ALL: [Self; 2] = [Self::Core, Self::Ring];

    pub(crate) fn name(self) -> &'static str {
        match self {
            Self::Core => "core",
            Self::Ring => "ring",
            Self::Far => "far",
        }
    }

    fn index(self) -> usize {
        match self {
            Self::Core => 0,
            Self::Ring => 1,
            Self::Far => 2,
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

pub(crate) fn clearing_regrowth(seed: u64, point: [i32; 2]) -> i64 {
    let [x, y] = point.map(i64::from);
    let distance = x * x + y * y;
    let outer = CLEARANCE_MM + 50_000;
    if (CLEARANCE_MM * CLEARANCE_MM..outer * outer).contains(&distance) {
        let patch = ramp(260_000, 570_000, noise(seed, 0, point, 16_000, 37));
        mul(patch, ramp(outer, CLEARANCE_MM + 15_000, distance.isqrt()))
    } else {
        0
    }
}

pub(crate) struct Terrain<'a> {
    pub key: &'a Key,
    specs: [Spec; 3],
    heights: [Option<Vec<i32>>; 3],
    pub ground: Vec<(usize, GroundUse)>,
    bedrock_slope_mdeg: i64,
    patch: Option<&'a PatchTerrain>,
}

impl<'a> Terrain<'a> {
    pub fn new(key: &'a Key, kit: &Kit, [core, ring]: [Spec; 2]) -> Self {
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
        let far_step = ring.step_mm * 4;
        let far = Spec {
            posts: 8 * ring.half() / far_step + 1,
            step_mm: far_step,
            tile_quads: ring.half() / far_step,
        };
        Self {
            key,
            specs: [core, ring, far],
            heights: [None, None, None],
            ground,
            bedrock_slope_mdeg: i64::from(kit.bedrock_slope_mdeg.unwrap_or(26_000)),
            patch: None,
        }
    }

    pub fn viewer_patch(key: &'a Key, kit: &Kit, patch: &'a PatchTerrain) -> Self {
        let [core, mut ring] = FULL;
        ring.posts = (ring.posts - 1) * 2 + 1;
        ring.step_mm /= 2;
        ring.tile_quads *= 2;
        let mut terrain = Self::new(key, kit, [core, ring]);
        terrain.patch = Some(patch);
        terrain
    }

    pub fn is_viewer_patch(&self) -> bool {
        self.patch.is_some()
    }

    pub fn grids(&self) -> &'static [Grid] {
        if self.is_viewer_patch() {
            &[Grid::Core, Grid::Ring, Grid::Far]
        } else {
            &Grid::ALL
        }
    }

    pub fn valley_shelter(&self, [x, y]: [i32; 2], z: i32) -> i64 {
        let spread = 112_000;
        let nearby = [
            [x - spread, y],
            [x + spread, y],
            [x, y - spread],
            [x, y + spread],
        ];
        let mean = nearby.into_iter().map(|p| i64::from(self.relief(p))).sum::<i64>() / 4;
        ramp(27_000, -9_000, i64::from(z) - mean)
    }

    pub(crate) fn landform(&self, point: [i32; 2]) -> Shape {
        let Some(patch) = self.patch else { return Shape::default() };
        let [x, y] = point.map(i64::from);
        let change = ramp(110_000, 240_000, (x * x + y * y).isqrt());
        let Shape { wet, crest, talus } = patch.shape(point);
        Shape { wet: mul(wet, change), crest: mul(crest, change), talus: mul(talus, change) }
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
        self.grid_at([
            spec.coord(ix * spec.tile_quads) + centre,
            spec.coord(iy * spec.tile_quads) + centre,
        ]) == Some(grid)
    }

    pub fn grid_at(&self, p: [i32; 2]) -> Option<Grid> {
        self.grids().iter().copied().find(|&grid| {
            let half = self.spec(grid).half();
            p.into_iter().all(|v| (-half..half).contains(&v))
        })
    }

    pub fn cache_heights(
        &mut self,
        grid: Grid,
        mut check_row: impl FnMut(i32) -> Result<()>,
    ) -> Result<()> {
        let n = self.spec(grid).posts;
        let mut heights = Vec::with_capacity((n * n) as usize);
        for iy in 0..n {
            if iy % 16 == 0 {
                check_row(iy)?;
            }
            heights.extend((0..n).map(|ix| self.uncached(grid, ix, iy)));
        }
        self.heights[grid.index()] = Some(heights);
        Ok(())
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
        let edge = x.abs().max(y.abs());
        let index = grid.index();
        if index > 0 && edge == self.specs[index - 1].half() {
            return self.seam_post([x, y], spec.step_mm / self.specs[index - 1].step_mm);
        }
        if edge != spec.half() || grid == Grid::Far {
            return self.relief([x, y]);
        }
        let step = self.specs[index + 1].step_mm;
        let stride = step / spec.step_mm;
        let [axis, v] = if x.abs() == edge { [1, y] } else { [0, x] };
        let offset = v.rem_euclid(step);
        let mut p = [x, y];
        p[axis as usize] -= offset;
        let a = self.seam_post(p, stride);
        p[axis as usize] += step;
        let b = self.seam_post(p, stride);
        a + (b - a) * (offset / spec.step_mm) / stride
    }

    fn seam_post(&self, p: [i32; 2], ratio: i32) -> i32 {
        let ratio = i64::from(ratio);
        (round(i64::from(self.relief(p)), ratio) * ratio) as i32
    }

    fn relief(&self, p: [i32; 2]) -> i32 {
        self.patch.map_or_else(|| valley_relief(self.key.seed, p, false), |patch| patch.height_mm(p))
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
        let shape = self.landform(p);
        let soil_mm = (i64::from(key.soil_mm) - z / 200 - slope / 36 + soil
            + mul(480, shape.wet) - mul(320, shape.crest)).max(0);
        let exposed = (i64::from(key.soil_mm) - soil_mm).max(0) * 120;
        Fields {
            height_mm: i64::from(key.height_mm) + z,
            temperature_mc: i64::from(key.temperature_mc) - round(z * 3, 1000) + temperature,
            rain_mm: (i64::from(key.rain_mm) - z / 750 + rain).max(0),
            soil_mm,
            rock_ppm: (slope * 9 + exposed + rock + mul(390_000, shape.crest)
                + mul(280_000, shape.talus) - mul(200_000, shape.wet)).clamp(0, ONE),
            slope_mdeg: slope,
            light_ppm: ONE,
            canopy_ppm: 0,
            regrowth_ppm: 0,
        }
    }

    pub fn weights(&self, grid: Grid, ix: i32, iy: i32) -> [u8; 4] {
        let [x, y, z] = self.post(grid, ix, iy);
        let edge = x.abs().max(y.abs());
        if self.is_viewer_patch() && grid != Grid::Far && edge == self.spec(grid).half() {
            let next_grid = if grid == Grid::Core {
                Grid::Ring
            } else {
                Grid::Far
            };
            let next = self.spec(next_grid);
            let [sx, sy] = [x, y].map(|p| (p + next.half()) / next.step_mm);
            let axis = usize::from(x.abs() == edge);
            let offset = [x, y][axis].rem_euclid(next.step_mm);
            let a = self.weights(next_grid, sx, sy);
            if offset == 0 {
                return a;
            }
            let [dx, dy] = if axis == 0 { [1, 0] } else { [0, 1] };
            let b = self.weights(next_grid, sx + dx, sy + dy);
            let mut sum = 0;
            let mut previous = 0;
            return std::array::from_fn(|i| {
                sum += i64::from(a[i]) * i64::from(next.step_mm - offset)
                    + i64::from(b[i]) * i64::from(offset);
                let rounded = round(sum, i64::from(next.step_mm));
                let weight = (rounded - previous) as u8;
                previous = rounded;
                weight
            });
        }
        let (_, mut gradient) = self.sample(grid, [x, y]);
        if self.is_viewer_patch()
            && [Grid::Core, Grid::Ring].into_iter().any(|g| edge == self.spec(g).half())
        {
            // Use one surface field for the paint on both sides of each join.
            let a = self.relief([x - 2_500, y]);
            let b = self.relief([x + 2_500, y]);
            let c = self.relief([x, y - 2_500]);
            let d = self.relief([x, y + 2_500]);
            gradient = [b - a, d - c].map(|v| round(i64::from(v) * ONE, 5_000));
        }
        let f = self.fields([x, y], z, gradient);
        let shape = self.landform([x, y]);
        let [soil, scree, bedrock] = surface_mix(
            self.bedrock_slope_mdeg - mul(9_000, shape.crest), f.slope_mdeg, f.rock_ppm,
        );
        let weight = |usage| match usage {
            GroundUse::Soil => soil,
            GroundUse::Scree => scree,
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
                ramp(-80, 80, f.rain_mm - i64::from(self.key.rain_mm))
                    .max(mul(shape.wet, 900_000)),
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

pub(crate) fn valley_relief(seed: u64, p: [i32; 2], viewer: bool) -> i32 {
    valley_relief_with_detail(seed, p, viewer, ONE)
}

pub(crate) fn valley_relief_with_detail(seed: u64, p: [i32; 2], viewer: bool, detail: i64) -> i32 {
    let [x, y] = p.map(i64::from);
    let radius = (x * x + y * y).isqrt();
    if radius <= PAD_MM {
        return 0;
    }
    let rim = (x * x / 9 + y * y).isqrt();
    let warp = bands(seed, p, 30, [68_000, mul(detail, 10_000), mul(detail, 1_000)]);
    let hills = 23_000 + bands(seed, p, 31, [28_000, mul(detail, 6_000), mul(detail, 650)]);
    let horizon = mul(ramp(85_000, 950_000, rim + warp), 205_000 + warp);
    let shelter = if viewer && detail != 0 {
        let bend = mul(36_000, 2 * noise(seed, 0, p, 135_000, 41) - ONE) as i32;
        let seam = noise(seed, 0, [p[0] + bend, p[1]], 48_000, 42);
        let channels = mul(-14_000, ramp(220_000, 12_000, (2 * seam - ONE).abs()));
        let faces = mul(8_000, 2 * noise(seed, 0, p, 26_000, 43) - ONE);
        let ribs = mul(1_800, 2 * noise(seed, 0, p, 9_000, 44) - ONE);
        mul(mul(detail, ramp(105_000, 410_000, radius)), channels + faces + ribs)
    } else {
        0
    };
    mul(ramp(PAD_MM, 275_000, radius), hills + horizon + shelter) as i32
}

fn surface_mix(cutoff: i64, slope: i64, aggregate: i64) -> [i64; 3] {
    let bedrock = ramp(cutoff - 6_000, cutoff + 6_000, slope);
    let scree = mul(ONE - bedrock, ramp(150_000, 680_000, aggregate));
    [ONE - scree - bedrock, scree, bedrock]
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn slope_exposes_bedrock_while_level_ground_retains_its_aggregate() {
        assert_eq!(surface_mix(26_000, 35_000, 0), [0, 0, ONE]);
        assert_eq!(surface_mix(26_000, 0, ONE), [0, ONE, 0]);
        assert_eq!(surface_mix(26_000, 0, 0), [ONE, 0, 0]);
    }

    #[test]
    fn distant_ground_continues_the_relief_at_the_playable_ring() {
        let (key, kit) = crate::kit::read(
            include_bytes!("../tests/fixtures/key.json"),
            include_bytes!("../tests/fixtures/kit_min/kit.json"),
        )
        .unwrap();
        let terrain = Terrain::new(&key, &kit, FULL);
        let ring = terrain.spec(Grid::Ring);
        let far = terrain.spec(Grid::Far);
        let seam = far.half() / far.step_mm + ring.half() / far.step_mm;
        let cut = (far.half() - ring.half()) / far.step_mm;
        let stride = far.step_mm / ring.step_mm;
        for x in 0..ring.posts {
            let first = terrain.height(Grid::Far, cut + x / stride, seam);
            let next = terrain.height(Grid::Far, cut + x / stride + 1, seam);
            assert_eq!(
                terrain.height(Grid::Ring, x, ring.posts - 1),
                first + (next - first) * (x % stride) / stride,
            );
        }
        assert_ne!(
            terrain.height(Grid::Far, cut, seam + 1),
            terrain.height(Grid::Far, cut, seam)
        );
        assert_eq!(terrain.grid_at([ring.half() + 1, 0]), None);
    }

    #[test]
    fn viewer_patch_keeps_paint_and_heights_joined_at_the_distant_ring() {
        let (key, kit) = crate::kit::read(
            include_bytes!("../tests/fixtures/key.json"),
            include_bytes!("../tests/fixtures/kit_min/kit.json"),
        )
        .unwrap();
        let patch = PatchTerrain::small(crate::Landscape::Fluvial, key.seed);
        let terrain = Terrain::viewer_patch(&key, &kit, &patch);
        let ring = terrain.spec(Grid::Ring);
        let far = terrain.spec(Grid::Far);
        let stride = far.step_mm / ring.step_mm;
        let inner = (far.half() - ring.half()) / far.step_mm;
        assert_eq!(terrain.grid_at([ring.half(), 0]), Some(Grid::Far));
        assert!(terrain.has_tile(Grid::Far, 0, 0));
        assert!(!terrain.has_tile(Grid::Far, 3, 3));
        for x in (0..ring.posts).step_by(stride as usize) {
            let a = (x, ring.posts - 1);
            let b = (inner + x / stride, inner + (ring.posts - 1) / stride);
            assert_eq!(terrain.height(Grid::Ring, a.0, a.1), terrain.height(Grid::Far, b.0, b.1));
            assert_eq!(terrain.weights(Grid::Ring, a.0, a.1), terrain.weights(Grid::Far, b.0, b.1));
        }
    }

    #[test]
    fn eroded_surroundings_preserve_the_clearing_and_join_in_integer_height() {
        use crate::{Landscape, PatchTerrain};

        let patch = PatchTerrain::small(Landscape::Fluvial, 1);
        let same = PatchTerrain::small(Landscape::Fluvial, 1);
        let world = (-512_000..=512_000).step_by(4_000);
        for y in world.clone() {
            for x in world.clone() {
                assert_eq!(patch.height_mm([x, y]).to_le_bytes(), same.height_mm([x, y]).to_le_bytes());
            }
        }
        for p in [[0, 0], [72_000, 0], [-60_000, 91_000], [110_000, 0]] {
            assert_eq!(patch.height_mm(p), valley_relief(1, p, true));
        }
        for x in [-110_000, 110_000, -600_000, 600_000] {
            assert!(patch.height_mm([x, 0]).abs_diff(patch.height_mm([x + 1, 0])) <= 2);
        }
        assert_ne!(patch.height_mm([600_000, 0]), valley_relief(1, [600_000, 0], true));
    }
}
